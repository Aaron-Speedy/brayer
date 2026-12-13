#!/bin/sh
# Builds the web demo (web/demo.c: brayer, wasm32, WebGL 2) into
# web/build/demo.wasm, with avcc (anvil's C compiler) as Core3 builds its
# client module. AVCC= names the compiler (default: avcc on the PATH).
#   sh web/build.sh && python3 -m http.server -d web   # then /index.html
set -e
here=$(cd "$(dirname "$0")" && pwd)
avcc=${AVCC:-avcc}
mkdir -p "$here/build"
flags="-target wasm32-wasi -ffreestanding -nostdlib -O2 -I$here/free"
$avcc $flags -c -o "$here/build/libc.o" "$here/free/libc.c"
$avcc $flags -c -o "$here/build/demo.o" "$here/demo.c"
$avcc $flags -shared -o "$here/build/demo.wasm" "$here/build/demo.o" "$here/build/libc.o"
