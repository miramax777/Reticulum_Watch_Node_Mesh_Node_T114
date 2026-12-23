#!/bin/sh
# After firmware/.build was moved here from another place (23 Dec 2026: from
# ~/Documents/ChatGPT/Reticulim/firmware/.build): the absolute paths in it still point to the
# old place - arduino-cli.yaml (data, downloads, user, build cache) and the links of the
# Heltec BSP (sketchbook/hardware/heltec/nrf52 -> heltec-sdk, heltec-sdk/tools/CMSIS and
# gcc-arm-none-eabi -> arduino-data). This rewrites them to the new place.
#
#   sh firmware/host/relocate-build.sh        # from the repository root, on the Mac
#
# The old place is read from .build/arduino-cli.yaml. Running it again does nothing.
# The Zephyr bench builds (zephyr-*, zephyr-work, zephyr-venv) are not fixed: they are
# from November and are made again by build-zephyr.sh if ever needed.
set -eu
firmware=$(cd "$(dirname "$0")/.." && pwd)
build="$firmware/.build"
config="$build/arduino-cli.yaml"
if [ ! -f "$config" ]; then
    echo "no $config: move the old firmware/.build here first" >&2
    exit 1
fi
old=$(sed -n 's/^  data: "\(.*\)\/arduino-data"$/\1/p' "$config")
if [ -z "$old" ]; then
    echo "cannot read the old place from $config" >&2
    exit 1
fi
if [ "$old" = "$build" ]; then
    echo "OK: $build is already where its paths point"
    exit 0
fi
echo "old place: $old"
echo "new place: $build"
OLD="$old" NEW="$build" perl -pi -e 's/\Q$ENV{OLD}\E/$ENV{NEW}/g' "$config"
fixed=0
for link in $(find "$build" \( -path "$build/zephyr*" -o -path "$build/arduino-cache" -o -path "$build/downloads" \
        -o -path "$build/go-mod" -o -path "$build/go-cache" \) -prune -o -type l -print); do
    target=$(readlink "$link")
    case "$target" in
        "$old"/*)
            ln -sfn "$build${target#"$old"}" "$link"
            fixed=$((fixed + 1))
            ;;
    esac
done
echo "OK: arduino-cli.yaml and $fixed links now point into $build"
for link in "$build/sketchbook/hardware/heltec/nrf52" "$build/heltec-sdk/tools/CMSIS" "$build/heltec-sdk/tools/gcc-arm-none-eabi"; do
    if [ -L "$link" ] && [ ! -e "$link" ]; then
        echo "warning: $link points nowhere ($(readlink "$link"))" >&2
    fi
done
