#!/bin/sh
# Builds the web programs with avcc (anvil's C compiler), as Core3 builds
# its client module: web/demo.c (the test scenes, web/test.html) into
# web/build/demo.wasm and web/gallery.c (the gallery, web/index.html) into
# web/build/gallery.wasm. AVCC= names the compiler (default: avcc on the
# PATH).
#   sh web/build.sh && python3 -m http.server -d web   # then /index.html
set -e
here=$(cd "$(dirname "$0")" && pwd)
avcc=${AVCC:-avcc}
mkdir -p "$here/build"
flags="-target wasm32-wasi -ffreestanding -nostdlib -O2 -I$here/free"
$avcc $flags -c -o "$here/build/libc.o" "$here/free/libc.c"
for p in demo gallery; do
    $avcc $flags -c -o "$here/build/$p.o" "$here/$p.c"
    $avcc $flags -shared -o "$here/build/$p.wasm" "$here/build/$p.o" "$here/build/libc.o"
done
