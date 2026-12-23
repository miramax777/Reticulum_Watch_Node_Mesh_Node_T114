#!/bin/sh
# Reticulum and LoRa dependencies of the T114 firmware at pinned commits (step 3, 25 Nov 2026).
# Clones into .build/deps and lays the code out as arduino-cli libraries in
# .build/sketchbook/libraries. Safe to run again: it only re-checks out the pinned commits.
#
#   sh firmware/fetch-deps.sh
#
# Layout notes:
# - Crypto is the attermann fork (nRF52 TRNG via the SoftDevice). It replaces rweather
#   Crypto 0.4.0, which is moved to .build/disabled-libraries (arduino-cli would see both).
# - microStore is header-only and keeps its headers in include/, which arduino-cli does
#   not add to the include path; they are copied into microReticulum/src/microStore.
set -eu
cd "$(dirname "$0")"
# DEPS_DIR: where the git checkouts live (the agent's sandbox uses /tmp because git cannot
# manage its lock files on the mounted project folder).
deps=${DEPS_DIR:-.build/deps}
libs=.build/sketchbook/libraries
mkdir -p "$deps" "$libs"

fetch() { # name url commit
    dir="$deps/$1"
    if [ ! -d "$dir/.git" ]; then
        git clone --quiet "$2" "$dir"
    fi
    if ! git -C "$dir" cat-file -e "$3^{commit}" 2>/dev/null; then
        git -C "$dir" fetch --quiet origin
    fi
    git -C "$dir" -c advice.detachedHead=false checkout --quiet --detach "$3"
    [ "$(git -C "$dir" rev-parse HEAD)" = "$3" ] || { echo "pinned commit not checked out: $1" >&2; exit 1; }
}

fetch microReticulum https://github.com/attermann/microReticulum.git 5dd9af9c0559271c0efba97ed24cf4d8600c90a6
fetch Crypto         https://github.com/attermann/Crypto.git         984dc891330986c302a86c4e312d4f5abcc28359
fetch microStore     https://github.com/attermann/microStore.git     d5282e6d8849dfd3a2ba9999a5ef403310ed292d
fetch ArduinoJson    https://github.com/bblanchon/ArduinoJson.git    733bc4ee82630c88c0a619a883cd3a206efae977
fetch MsgPack        https://github.com/hideakitai/MsgPack.git       1f552c31b940d6e9063ee17a4b3fa10c47b27169
fetch ArxContainer   https://github.com/hideakitai/ArxContainer.git  d6affcd0bc83219b863c20abf7c269214db8db2a
fetch ArxTypeTraits  https://github.com/hideakitai/ArxTypeTraits.git 702de9cc59c7e047cdc169ae3547718b289d2c02
fetch DebugLog       https://github.com/hideakitai/DebugLog.git      b581f7dde6c276c5df684e2328f406d9754d2f46
# Step 3b: SX1262 driver, release 7.8.1 (the microReticulum LoRa example targets RadioLib 7).
fetch RadioLib       https://github.com/jgromes/RadioLib.git         2325a38a89dd0f0e402c19f67fe910111da1e246

# Voice, step 1b (21 Dec 2026): the watch records Opus, LXMF voice is Codec2. Releases,
# fetched shallow by their commit (the Codec2 repository with its history is large; a clone
# by an annotated tag made git warn "refs/tags/v1.5.2 ... is not a commit!").
fetch_tag() { # name url tag commit
    dir="$deps/$1"
    if [ ! -d "$dir/.git" ]; then
        git init --quiet "$dir"
        git -C "$dir" remote add origin "$2"
    fi
    if [ "$(git -C "$dir" rev-parse -q --verify HEAD 2>/dev/null)" != "$4" ]; then
        git -C "$dir" fetch --quiet --depth 1 origin "$4"
        git -C "$dir" -c advice.detachedHead=false checkout --quiet --detach FETCH_HEAD
    fi
    [ "$(git -C "$dir" rev-parse HEAD)" = "$4" ] || { echo "pinned commit not checked out: $1 ($3)" >&2; exit 1; }
}
fetch_tag opus   https://github.com/xiph/opus.git     v1.5.2 ddbe48383984d56acd9e1ab6a090c54ca6b735a6
fetch_tag codec2 https://github.com/drowe67/codec2.git 1.2.0 06d4c11e699b0351765f10398abb4f663a984f36

# rweather Crypto 0.4.0 (Library Manager) has no nRF52 TRNG; keep it aside, never delete.
# Our fork install below also says version 0.4.0 and names Rhys Weatherley, so it is told
# apart by its maintainer line (a first version of this script moved the fork over the
# backup on a second run). An existing backup is never replaced.
props="$libs/Crypto/library.properties"
if [ -f "$props" ] && grep -q '^version=0.4.0$' "$props" && grep -q 'Rhys Weatherley' "$props" &&
   ! grep -q '^maintainer=Reticulim' "$props"; then
    mkdir -p .build/disabled-libraries
    backup=.build/disabled-libraries/Crypto-rweather-0.4.0
    n=2
    while [ -e "$backup" ]; do backup=.build/disabled-libraries/Crypto-rweather-0.4.0-$n; n=$((n + 1)); done
    mv "$libs/Crypto" "$backup"
    echo "moved rweather Crypto 0.4.0 to $backup"
fi

install_copy() { # name: whole checkout without git metadata, examples and tests
    rm -rf "$libs/$1"
    mkdir -p "$libs/$1"
    (cd "$deps/$1" && tar cf - --exclude=.git --exclude=examples --exclude=test --exclude=tests \
        --exclude=test_interop --exclude=extras .) | (cd "$libs/$1" && tar xf -)
}

install_copy ArduinoJson
install_copy MsgPack
install_copy ArxContainer
install_copy ArxTypeTraits
install_copy DebugLog
install_copy RadioLib

# Crypto fork: flat layout without library.properties; give it one so arduino-cli does
# not treat it as an unnamed legacy library.
install_copy Crypto
cat > "$libs/Crypto/library.properties" <<'EOF'
name=Crypto
version=0.4.0
author=Rhys Weatherley; nRF52 TRNG fork by Chad Attermann
maintainer=Reticulim (pinned attermann/Crypto 984dc891)
sentence=Arduino Crypto library, attermann fork with nRF52 TRNG
paragraph=Pinned by firmware/fetch-deps.sh
category=Other
url=https://github.com/attermann/Crypto
architectures=*
EOF

# microReticulum: library.properties and src only, plus the header-only microStore.
rm -rf "$libs/microReticulum"
mkdir -p "$libs/microReticulum"
cp "$deps/microReticulum/library.properties" "$deps/microReticulum/LICENSE" "$libs/microReticulum/"
(cd "$deps/microReticulum" && tar cf - src) | (cd "$libs/microReticulum" && tar xf -)
(cd "$deps/microStore/include" && tar cf - microStore) | (cd "$libs/microReticulum/src" && tar xf -)
cp "$deps/microStore/LICENSE" "$libs/microReticulum/src/microStore/LICENSE"
# Our changes to microReticulum (patches/*.patch, applied to the fresh copy every run):
# - withhold-proof (13 Dec 2026): a received resource is proved after the concluded
#   callback, which may withhold the proof (messages of blocked senders get none).
for p in patches/microReticulum-*.patch; do
    patch -s -p1 -d "$libs/microReticulum" < "$p"
done

# Codec sources for build-codecs.sh (the firmware's library and the host tests): only the
# C sources and headers that are compiled, the licences, and Codec2's generated parts
# (its CMake makes them: the codebook tables and codec2/version.h).
codecs=.build/codecs-src
rm -rf "$codecs"
mkdir -p "$codecs/opus" "$codecs/codec2/src/codec2" "$codecs/codec2/generated"
(cd "$deps/opus" && tar cf - COPYING AUTHORS include/*.h celt/*.c celt/*.h silk/*.c silk/*.h \
    silk/fixed/*.c silk/fixed/*.h src/*.c src/*.h) | (cd "$codecs/opus" && tar xf -)
(cd "$deps/codec2" && tar cf - COPYING src/*.c src/*.h src/codebook) | (cd "$codecs/codec2" && tar xf -)
python3 -I host/codec2_codebooks.py "$codecs/codec2/src/codebook" "$codecs/codec2/generated" > /dev/null
# version.h as Codec2 1.2.0's CMake writes it from cmake/version.h.in (patch 0: undefined)
sed -e 's/@CODEC2_VERSION_MAJOR@/1/; s/@CODEC2_VERSION_MINOR@/2/; s/@CODEC2_VERSION@/1.2.0/' \
    -e 's|^#cmakedefine CODEC2_VERSION_PATCH.*|/* #undef CODEC2_VERSION_PATCH */|' \
    "$deps/codec2/cmake/version.h.in" > "$codecs/codec2/src/codec2/version.h"
echo "opus v1.5.2 ddbe4838, codec2 1.2.0 06d4c11e" > "$codecs/VERSION"

echo "OK: Reticulum dependencies at pinned commits in $libs"
