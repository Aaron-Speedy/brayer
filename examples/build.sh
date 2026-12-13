#!/bin/sh
# Builds the examples into examples/build/. Needs SDL3 (pkg-config sdl3)
# and the assets: run examples/fetch_assets.py once first.
#   sh examples/build.sh            # all demos and the launcher
#   CC=clang sh examples/build.sh
set -e
here=$(cd "$(dirname "$0")" && pwd)
cc=${CC:-cc}
flags="-std=c99 -D_POSIX_C_SOURCE=200809L -O2 -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-function"
libs="$(pkg-config --cflags --libs sdl3) -lm -lpthread -ldl"
assets="-DAPP_ASSETS=\"$here/assets\""
mkdir -p "$here/build"
[ -f "$here/third_party/stb_image.h" ] || { echo "run examples/fetch_assets.py first" >&2; exit 1; }
$cc $flags -o "$here/build/hello_cube" "$here/hello_cube.c" $libs
$cc $flags -o "$here/build/shaders" "$here/shaders.c" $libs
for d in stilllife plant viewer showroom alley stress plot launcher; do
    echo "  $d"
    $cc $flags $assets -o "$here/build/$d" "$here/$d.c" $libs
done
echo "built: $here/build/ (the launcher is build/launcher)"
