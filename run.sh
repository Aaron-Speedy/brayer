#!/bin/sh
# The one test runner. Every build's exit status is checked (set -e, no
# pipes), and a warning fails the build (-Werror).
#
#   ./run.sh          release check: the header alone and the
#                     implementation, pedantic C99, under gcc and clang;
#                     the CPU tests under ASan and UBSan with both; the
#                     GPU image tests (UBSan; skipped without headless GL
#                     4.5); the fuzz corpus replayed under ASan and UBSan;
#                     the tests built with avcc too; the GPU tests on the
#                     GLES3 profile; the web build in headless Chromium and
#                     Firefox (web/test.mjs; skipped without avcc, node or
#                     a browser)
#   ./run.sh quick    the fast loop: avcc builds of the tests, run
set -e
cd "$(dirname "$0")"
mkdir -p .work
STD="-std=c99 -D_POSIX_C_SOURCE=200809L"
WARN="-pedantic -Wall -Wextra -Werror"
# code using the descriptors leaves fields out on purpose (zero is the
# default): clang -Wextra would warn about vectors given 3 of 4 values
USE="$WARN -Wno-missing-field-initializers"
LIBS="-lm -lpthread -ldl"
SAN="-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined"

if [ "$1" = quick ]; then
    avcc $STD -O1 -o .work/t_core tests/core.c $LIBS
    avcc $STD -O1 -o .work/t_render tests/render.c $LIBS
    .work/t_core
    .work/t_render
    echo "quick tests passed"
    exit 0
fi

echo "== builds: interface and implementation, pedantic C99, warnings are errors"
printf '#include "../brayer.h"\nint main(void) { return BRAYER_VERSION_NUMBER == 0; }\n' > .work/hdr.c
for cc in gcc clang; do
    $cc -std=c99 $WARN -c -o .work/hdr_$cc.o .work/hdr.c
    $cc $STD $WARN -DBRAYER_IMPLEMENTATION -x c -c -o .work/core_$cc.o brayer.h
    $cc $STD $WARN -DBRAYER_IMPLEMENTATION -DBRAYER_HOSTED -x c -c -o .work/hosted_$cc.o brayer.h
    $cc $STD $USE -O2 -o .work/bench_$cc bench/bench.c $LIBS
    if pkg-config --exists sdl3; then   # the window of br_start, and the examples that use it
        $cc $STD $WARN $(pkg-config --cflags sdl3) -DBRAYER_IMPLEMENTATION -DBRAYER_SDL -x c -c -o .work/sdl_$cc.o brayer.h
        for x in hello_cube shaders; do
            $cc -std=c99 $USE -O1 -o .work/${x}_$cc examples/$x.c $(pkg-config --cflags --libs sdl3) $LIBS
        done
    fi
    echo "   $cc: clean"
done
printf '#include "../brayer.h"\nint main() { br_str s = BR_S("x"); br_desc d = {}; (void)d; return (int)s.len - 1; }\n' > .work/hdr.cpp
g++ -std=c++11 $WARN -c -o .work/hdr_cpp.o .work/hdr.cpp
clang++ -std=c++11 $WARN -c -o .work/hdr_clangpp.o .work/hdr.cpp
echo "   the interface from C++11 (g++, clang++): clean"

echo "== CPU tests, ASan and UBSan"
for cc in gcc clang; do
    $cc $STD $USE $SAN -o .work/t_core_$cc tests/core.c $LIBS
    .work/t_core_$cc
done

echo "== GPU image tests"
gcc $STD $USE -g -O1 -fsanitize=undefined -fno-sanitize-recover=undefined -o .work/t_render tests/render.c $LIBS
.work/t_render

echo "== the GLES3 profile (WebGL 2's) on the desktop context; then without clip control and depth clamp"
gcc $STD $USE -g -O1 -fsanitize=undefined -fno-sanitize-recover=undefined -DBRAYER_GLES3 -o .work/t_render_es tests/render.c $LIBS
gcc $STD $USE -O1 -DBRAYER_GLES3 -DBRAYER_GLES3_NOCLIP -o .work/t_render_esnc tests/render.c $LIBS
.work/t_render_es > .work/t_render_es.log
.work/t_render_esnc > .work/t_render_esnc.log
tail -n 1 .work/t_render_es.log .work/t_render_esnc.log

echo "== fuzz corpus, ASan and UBSan"
clang $STD $USE $SAN -DSTANDALONE -o .work/t_fuzz fuzz/fuzz.c $LIBS
.work/t_fuzz fuzz/corpus/*
echo "   $(ls fuzz/corpus | wc -l) inputs replayed clean"

if command -v avcc >/dev/null; then
    echo "== avcc builds"
    avcc $STD -O1 -o .work/t_core_avcc tests/core.c $LIBS
    avcc $STD -O1 -o .work/t_render_avcc tests/render.c $LIBS
    .work/t_core_avcc
    .work/t_render_avcc > /dev/null
    echo "   avcc: tests passed"
fi
if command -v avcc >/dev/null && command -v node >/dev/null && { command -v chromium >/dev/null || command -v firefox >/dev/null; }; then
    echo "== web: wasm32 by avcc, WebGL 2 in headless browsers, against the goldens"
    AVCC=avcc sh web/build.sh
    browsers=""
    for b in chromium firefox; do command -v $b >/dev/null && browsers="$browsers $b"; done
    NOBENCH=1 node web/test.mjs $browsers
fi
echo "all tests passed"
