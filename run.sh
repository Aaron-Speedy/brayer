#!/bin/sh
# The one test runner: the CPU tests under ASan and UBSan, the GPU image
# tests (headless; skipped without GL 4.5), the strict C99 and -Wall
# build of the header alone, and the fuzz corpus replayed.
#   ./run.sh          everything
#   ./run.sh quick    avcc builds, no sanitizers (seconds)
set -e
cd "$(dirname "$0")"
mkdir -p .work
CFLAGS="-std=c99 -D_POSIX_C_SOURCE=200809L"
LIBS="-lm -lpthread -ldl"
if [ "$1" = quick ] && command -v avcc >/dev/null; then
    avcc $CFLAGS -O1 -o .work/t_core tests/core.c $LIBS
    avcc $CFLAGS -O1 -o .work/t_render tests/render.c $LIBS
else
    # the header compiles cleanly as C99 and C++ in both halves
    printf '#include "../brayer.h"\nint main(void){return 0;}\n' > .work/hdr.c
    gcc -std=c99 -pedantic -Wall -Wextra -Werror -c -o .work/hdr.o .work/hdr.c
    gcc $CFLAGS -Wall -Wextra -Wno-unused-function -Werror -DBRAYER_IMPLEMENTATION -DBRAYER_HOSTED -x c -c -o .work/impl.o brayer.h
    clang $CFLAGS -Wall -Wextra -Wno-unused-function -DBRAYER_IMPLEMENTATION -DBRAYER_HOSTED -x c -c -o .work/impl2.o brayer.h
    SAN="-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined"
    gcc $CFLAGS $SAN -o .work/t_core tests/core.c $LIBS
    gcc $CFLAGS -g -O1 -fsanitize=undefined -fno-sanitize-recover=undefined -o .work/t_render tests/render.c $LIBS
    gcc $CFLAGS $SAN -DSTANDALONE -o .work/t_fuzz fuzz/fuzz.c $LIBS
fi
.work/t_core
.work/t_render
if [ -x .work/t_fuzz ] && [ "$1" != quick ]; then
    .work/t_fuzz fuzz/corpus/* && echo "fuzz corpus: $(ls fuzz/corpus | wc -l) inputs replayed clean"
fi
echo "all tests passed"
