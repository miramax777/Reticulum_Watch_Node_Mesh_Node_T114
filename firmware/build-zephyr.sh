#!/usr/bin/env bash
set -euo pipefail

firmware="$(cd "$(dirname "$0")" && pwd)"
build="$firmware/.build"
output="$build/zephyr-t114-r2"
extra_conf=""
case "${1:-}" in
  "") ;;
  --privacy) output="$build/zephyr-t114-r3"; extra_conf="$firmware/zephyr/privacy.conf" ;;
  --legacy-pin) output="$build/zephyr-t114-legacy-pin"; extra_conf="$firmware/zephyr/legacy-pin.conf" ;;
  --sc-pin) output="$build/zephyr-t114-sc-pin"; extra_conf="$firmware/zephyr/sc-pin.conf" ;;
  --sc-pin-static) output="$build/zephyr-t114-sc-pin-static"; extra_conf="$firmware/zephyr/sc-pin-static.conf" ;;
  --sc-enckey) output="$build/zephyr-t114-sc-enckey"; extra_conf="$firmware/zephyr/sc-enckey.conf" ;;
  *) echo "Usage: $0 [--privacy|--legacy-pin|--sc-pin|--sc-pin-static|--sc-enckey]" >&2; exit 2 ;;
esac
export PATH="$build/zephyr-venv/bin:$PATH"
export ZEPHYR_BASE="$build/zephyr-work/zephyr"
export ZEPHYR_TOOLCHAIN_VARIANT=cross-compile
export CROSS_COMPILE="${CROSS_COMPILE:-$build/arm-gnu-toolchain-13.3.rel1-darwin-arm64-arm-none-eabi/bin/arm-none-eabi-}"

if [[ "$(git -C "$ZEPHYR_BASE" rev-parse HEAD)" != 7823374e872145b5bd018bfe447839eb36042611 ]]; then
  echo "Expected Zephyr v4.1.0 in $ZEPHYR_BASE" >&2
  exit 1
fi
patches=("$firmware/zephyr/smp-trace.patch")
if [[ -n "$extra_conf" ]]; then patches+=("$firmware/zephyr/smp-features.patch"); fi
if [[ "${1:-}" == --legacy-pin ]]; then patches+=("$firmware/zephyr/smp-legacy-pin.patch"); fi
if [[ "${1:-}" == --sc-enckey ]]; then patches+=("$firmware/zephyr/smp-sc-enckey.patch"); fi
for patch in "${patches[@]}"; do
  if ! git -C "$ZEPHYR_BASE" apply --reverse --check "$patch" 2>/dev/null; then
    git -C "$ZEPHYR_BASE" apply --check "$patch"
    git -C "$ZEPHYR_BASE" apply "$patch"
  fi
done
cmake -GNinja -S "$firmware/zephyr" -B "$output" \
  -DBOARD=t114_probe -DUSER_CACHE_DIR="$build/zephyr-cache" -DEXTRA_CONF_FILE="$extra_conf"
cmake --build "$output"
python3 "$firmware/host/verify_uf2.py" "$output/zephyr/zephyr.uf2"
