#!/bin/sh
# Creates firmware/.build from nothing: a fresh Linux or macOS machine, or the GitHub Actions
# runner. Installs the same pinned tools the maintainer's Mac uses, in the same layout that
# build-t114.sh, fetch-deps.sh and test-host.sh expect:
#
#   .build/bin/arduino-cli                          arduino-cli 1.3.1 (checksum pinned here)
#   .build/heltec-sdk                               Heltec nRF52 BSP at the pinned commit
#   .build/sketchbook/hardware/heltec/nrf52         -> heltec-sdk
#   .build/arduino-data/packages/Heltec_nRF52/tools/arm-none-eabi-gcc/9-2019q4
#   .build/arduino-data/packages/Heltec_nRF52/tools/CMSIS/5.7.0
#   heltec-sdk/tools/gcc-arm-none-eabi, heltec-sdk/tools/CMSIS   -> the two above
#   .build/arduino-cli.yaml
#
# Arm GCC and CMSIS come from the URLs and checksums of the BSP's own package index
# (package/package_index.template.json at the pinned commit), as the BSP's tools/get.py does.
#
#   sh firmware/host/bootstrap-build.sh       # then: sh firmware/fetch-deps.sh
#                                             #       bash firmware/build-t114.sh
#
# Running it again does nothing once .build/.bootstrap matches. Downloads are kept in
# .build/downloads (the CI caches that folder). Needs git, curl, python3, tar, bzip2.
# A .build moved from another place is fixed with relocate-build.sh instead.
set -eu
firmware=$(cd "$(dirname "$0")/.." && pwd)
build="$firmware/.build"
bsp_commit=b69d5fb6cc497555047467a36e7a256aa1b6bd56
cli_version=1.3.1
stamp="bsp=$bsp_commit cli=$cli_version gcc=9-2019q4 cmsis=5.7.0"

if [ -f "$build/.bootstrap" ] && [ "$(cat "$build/.bootstrap")" = "$stamp" ]; then
    echo "OK: $build is already bootstrapped ($stamp)"
    exit 0
fi
if [ -e "$build/heltec-sdk" ] && [ ! -f "$build/.bootstrap" ]; then
    echo "$build/heltec-sdk exists but was not made by this script (a moved Mac .build?):" >&2
    echo "use firmware/host/relocate-build.sh for it, or remove $build to start clean" >&2
    exit 1
fi

case "$(uname -s)-$(uname -m)" in
    Linux-x86_64)  cli_asset=Linux_64bit;  cli_sha=376428d7d45be640c00812a71612e1742edc2f5f9ee3742a2d6da7870e079588; host=x86_64-pc-linux-gnu ;;
    Linux-aarch64) cli_asset=Linux_ARM64;  cli_sha=cf4f668b1add7a20310d79e83a1f3eb148031f95e5673d9171c65f5e9a126a94; host=aarch64-linux-gnu ;;
    Darwin-arm64)  cli_asset=macOS_ARM64;  cli_sha=723f8ddaf4875e87a20380c88c15ff9d55916c3c80cb432f1f980ea32cec2341; host=x86_64-apple-darwin ;;
    Darwin-x86_64) cli_asset=macOS_64bit;  cli_sha=a0ca73f7e599d33a532fb2b1f8af9260541d990a684988bf8208abb42be83ced; host=x86_64-apple-darwin ;;
    *) echo "unsupported build host: $(uname -s) $(uname -m)" >&2; exit 1 ;;
esac
# (Apple silicon runs the BSP's x86_64 Arm GCC through Rosetta, as tools/get.py chooses.)

downloads="$build/downloads"
tools="$build/arduino-data/packages/Heltec_nRF52/tools"
mkdir -p "$build/bin" "$downloads" "$tools" "$build/sketchbook/hardware/heltec" "$build/arduino-data"

sha256() {
    if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1; else shasum -a 256 "$1" | cut -d' ' -f1; fi
}
fetch() { # url file: download once into .build/downloads
    if [ ! -s "$downloads/$2" ]; then
        echo "downloading $1"
        curl -fsSL --retry 3 -o "$downloads/$2.part" "$1"
        mv "$downloads/$2.part" "$downloads/$2"
    fi
}

# 1. arduino-cli
cli_file="arduino-cli_${cli_version}_${cli_asset}.tar.gz"
fetch "https://github.com/arduino/arduino-cli/releases/download/v$cli_version/$cli_file" "$cli_file"
[ "$(sha256 "$downloads/$cli_file")" = "$cli_sha" ] || { echo "checksum mismatch: $cli_file" >&2; exit 1; }
tar -xzf "$downloads/$cli_file" -C "$build/bin" arduino-cli

# 2. Heltec BSP at the pinned commit (shallow fetch of exactly that commit)
sdk="$build/heltec-sdk"
rm -rf "$sdk"
git init --quiet "$sdk"
git -C "$sdk" remote add origin https://github.com/HelTecAutomation/Heltec_nRF52.git
git -C "$sdk" fetch --quiet --depth 1 origin "$bsp_commit"
git -C "$sdk" -c advice.detachedHead=false checkout --quiet --detach FETCH_HEAD
[ "$(git -C "$sdk" rev-parse HEAD)" = "$bsp_commit" ] || { echo "BSP commit not checked out" >&2; exit 1; }
# what tools/get.py does for a git install: the platform files that use tools inside the BSP
cp "$sdk/tools/platform_git.txt" "$sdk/platform.txt"
cp "$sdk/tools/programmers_git.txt" "$sdk/programmers.txt"

# 3. Arm GCC and CMSIS from the BSP's package index
index="$sdk/package/package_index.template.json"
tool_info() { # tool name -> "url archive checksum" for this host
    python3 -I - "$index" "$1" "$host" <<'EOF'
import json, sys
index, name, host = sys.argv[1:]
for tool in json.load(open(index))["packages"][0]["tools"]:
    if tool["name"] != name:
        continue
    for system in tool["systems"]:
        if system["host"] == host:
            print(system["url"], system["archiveFileName"], system["checksum"])
            sys.exit(0)
sys.exit("no %s for %s in %s" % (name, host, index))
EOF
}
check() { # file "MD5:..." | "SHA-256:..."
    algo=${2%%:*}
    want=${2#*:}
    case "$algo" in
        SHA-256) got=$(sha256 "$1") ;;
        MD5) got=$(python3 -I -c 'import hashlib,sys; print(hashlib.md5(open(sys.argv[1],"rb").read()).hexdigest())' "$1") ;;
        *) echo "unknown checksum type $algo" >&2; exit 1 ;;
    esac
    [ "$got" = "$want" ] || { echo "checksum mismatch: $1" >&2; exit 1; }
}
unpack_into() { # archive target: the archive's single top folder (or its files) become target
    tmp="$build/unpack.$$"
    rm -rf "$tmp" "$2"
    mkdir -p "$tmp"
    case "$1" in
        *.zip) python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$1" "$tmp" ;;
        *.tar.bz2) tar -xjf "$1" -C "$tmp" ;;
        *) tar -xf "$1" -C "$tmp" ;;
    esac
    set -- "$1" "$2" "$tmp"/*
    if [ $# -eq 3 ] && [ -d "$3" ]; then
        mkdir -p "$(dirname "$2")"
        mv "$3" "$2"
    else
        mkdir -p "$(dirname "$2")"
        mv "$tmp" "$2"
        tmp=
    fi
    [ -z "$tmp" ] || rm -rf "$tmp"
}

set -- $(tool_info arm-none-eabi-gcc)
fetch "$1" "$2"
check "$downloads/$2" "$3"
unpack_into "$downloads/$2" "$tools/arm-none-eabi-gcc/9-2019q4"
[ -x "$tools/arm-none-eabi-gcc/9-2019q4/bin/arm-none-eabi-g++" ] || { echo "Arm GCC not found after unpacking" >&2; exit 1; }

set -- $(tool_info CMSIS)
fetch "$1" "$2"
check "$downloads/$2" "$3"
unpack_into "$downloads/$2" "$tools/CMSIS/5.7.0"
[ -d "$tools/CMSIS/5.7.0/CMSIS/Core/Include" ] || { echo "CMSIS not found after unpacking" >&2; exit 1; }

for name in gcc-arm-none-eabi CMSIS; do
    if [ -e "$sdk/tools/$name" ] && [ ! -L "$sdk/tools/$name" ]; then
        echo "unexpected $sdk/tools/$name in the BSP checkout" >&2
        exit 1
    fi
done
ln -sfn "$tools/arm-none-eabi-gcc/9-2019q4" "$sdk/tools/gcc-arm-none-eabi"
ln -sfn "$tools/CMSIS/5.7.0" "$sdk/tools/CMSIS"
ln -sfn "$sdk" "$build/sketchbook/hardware/heltec/nrf52"

# 4. arduino-cli configuration (as on the Mac)
cat > "$build/arduino-cli.yaml" <<EOF
directories:
  data: "$build/arduino-data"
  downloads: "$build/downloads"
  user: "$build/sketchbook"
build_cache:
  path: "$build/arduino-cache"
EOF
"$build/bin/arduino-cli" --config-file "$build/arduino-cli.yaml" board listall heltec | grep -q 'heltec:nrf52:HT-n5262$' ||
    { echo "arduino-cli does not see heltec:nrf52:HT-n5262" >&2; exit 1; }

printf '%s\n' "$stamp" > "$build/.bootstrap"
echo "OK: $build bootstrapped ($stamp, host $host)"
echo "next: sh firmware/fetch-deps.sh && bash firmware/build-t114.sh"
