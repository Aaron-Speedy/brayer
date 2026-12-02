#!/bin/sh
# Renders the gallery offscreen (no window): stills at 1920x1080 as JPEG
# into docs/gallery/ (in git), the hero at 3840x2160, and fly-through
# videos into docs/gallery/full/ (not in git; large). Needs the examples
# built (examples/build.sh) and ffmpeg.
set -e
renice -n 19 $$ >/dev/null 2>&1 || true   # a background job: renders and encodes niced, one at a time
root=$(cd "$(dirname "$0")/.." && pwd)
l="$root/examples/build/launcher"
g="$root/docs/gallery"
full="$g/full"
mkdir -p "$full"
shot() {   # name demo time [extra args]
    name=$1; demo=$2; at=$3; shift 3
    "$l" --demo "$demo" --shot "$full/$name.png" --size 1920x1080 --at "$at" "$@"
    ffmpeg -loglevel error -y -i "$full/$name.png" -q:v 2 "$g/$name.jpg"
}
shot stilllife stilllife 7
shot plant plant 6
shot viewer viewer 1 --do "section on" --do "section forward"
shot viewer-picked viewer 1 --pick 0.5,0.45
shot showroom showroom 3
shot alley alley 12
shot stress stress 5
shot plot plot 4
shot palette plant 6 --palette "turn"
"$l" --demo stilllife --shot "$full/stilllife-4k.png" --size 3840x2160 --at 7
ffmpeg -loglevel error -y -i "$full/stilllife-4k.png" -q:v 2 "$g/stilllife-4k.jpg"
"$l" --demo stilllife --video "$full/stilllife.mp4" --size 1920x1080 --at 0 --seconds 24 --fps 30
"$l" --demo alley --video "$full/alley.mp4" --size 1920x1080 --at 0 --seconds 32 --fps 30
"$l" --demo plant --video "$full/plant.mp4" --size 1920x1080 --at 0 --seconds 12 --fps 30
"$l" --demo stress --video "$full/stress.mp4" --size 1920x1080 --at 0 --seconds 20 --fps 30
ls -la "$g" "$full"
