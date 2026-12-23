#!/bin/sh
# Linux (aarch64) build environment for the agent's sandbox: the same arduino-cli 1.3.1
# and Arm GNU Toolchain 9-2019-q4 as on the Mac, so the T114 firmware can be compiled and
# linked there. Everything goes to /tmp (not kept between sessions); the project's
# .build outputs are not touched.
#
#   sh firmware/host/sandbox-arm-setup.sh          # once per session (~2 min download)
#   ARDUINO_CLI=/tmp/armtc/arduino-cli ARDUINO_CONFIG=/tmp/ard/cli.yaml \
#     BUILD_OUT=/tmp/ard/build bash firmware/build-t114.sh
set -eu
firmware=$(cd "$(dirname "$0")/.." && pwd)
tc=/tmp/armtc
ard=/tmp/ard
mkdir -p "$tc"
cd "$tc"
if [ ! -x arduino-cli ]; then
    curl -sSL -o cli.tgz https://github.com/arduino/arduino-cli/releases/download/v1.3.1/arduino-cli_1.3.1_Linux_ARM64.tar.gz
    tar xzf cli.tgz arduino-cli
fi
gcc=gcc-arm-none-eabi-9-2019-q4-major
if [ ! -x "$gcc/bin/arm-none-eabi-g++" ]; then
    curl -sSL -o gcc.tar.bz2 "https://developer.arm.com/-/media/Files/downloads/gnu-rm/9-2019q4/$gcc-aarch64-linux.tar.bz2"
    tar xjf gcc.tar.bz2
fi

# Heltec BSP from the project, with the two Mac-only tool links replaced.
rm -rf "$ard"
platform="$ard/sketchbook/hardware/heltec/nrf52"
mkdir -p "$platform/tools" "$ard/data" "$ard/downloads" "$ard/build"
for entry in "$firmware"/.build/heltec-sdk/*; do
    name=$(basename "$entry")
    [ "$name" = tools ] || ln -s "$entry" "$platform/$name"
done
for entry in "$firmware"/.build/heltec-sdk/tools/*; do
    name=$(basename "$entry")
    case "$name" in gcc-arm-none-eabi|CMSIS) ;; *) ln -s "$entry" "$platform/tools/$name" ;; esac
done
ln -s "$tc/$gcc" "$platform/tools/gcc-arm-none-eabi"
ln -s "$firmware/.build/arduino-data/packages/Heltec_nRF52/tools/CMSIS/5.7.0" "$platform/tools/CMSIS"
ln -s "$firmware/.build/sketchbook/libraries" "$ard/sketchbook/libraries"
cat > "$ard/cli.yaml" <<EOF
directories:
  data: "$ard/data"
  downloads: "$ard/downloads"
  user: "$ard/sketchbook"
build_cache:
  path: "$ard/cache"
EOF
"$tc/arduino-cli" --config-file "$ard/cli.yaml" board listall heltec | grep -q 'heltec:nrf52:HT-n5262$'
echo "OK: sandbox ARM build ready (arduino-cli $("$tc/arduino-cli" version | awk '{print $3}'), $("$tc/$gcc/bin/arm-none-eabi-g++" --version | head -1))"
