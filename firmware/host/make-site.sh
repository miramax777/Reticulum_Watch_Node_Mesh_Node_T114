#!/bin/sh
# Assembles the web installer site: the page from web/ plus the freshly built firmware and eraser
# (firmware/.build/t114 and firmware/.build/eraser), a manifest.json the page reads, checksums
# and a notice with the source of this exact build. Used by .github/workflows/firmware.yml;
# also works locally after both builds:
#
#   sh firmware/host/make-site.sh _site
#   python3 -m http.server -d _site 8000        # then open http://localhost:8000
#
# Output: <site>/index.html, flasher.js, style.css and <site>/firmware/{reticulim-t114.uf2,
# reticulim-t114-eraser.uf2, reticulim-t114.hex, manifest.json, SHA256SUMS, NOTICE.txt}.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
site=${1:?usage: make-site.sh <output folder>}
build=${BUILD_OUT:-$root/firmware/.build}
firmware_uf2="$build/t114/t114.ino.uf2"
firmware_hex="$build/t114/t114.ino.hex"
eraser_uf2="$build/eraser/eraser.ino.uf2"
for f in "$firmware_uf2" "$firmware_hex" "$eraser_uf2"; do
    [ -f "$f" ] || { echo "missing $f: run bash firmware/build-t114.sh and bash firmware/build-t114.sh --eraser" >&2; exit 1; }
done
python3 "$root/firmware/host/verify_uf2.py" "$firmware_uf2" >/dev/null
python3 "$root/firmware/host/verify_uf2.py" "$eraser_uf2" >/dev/null

rm -rf "$site"
mkdir -p "$site/firmware"
cp "$root/web/index.html" "$root/web/flasher.js" "$root/web/style.css" "$site/"
touch "$site/.nojekyll"
cp "$firmware_uf2" "$site/firmware/reticulim-t114.uf2"
cp "$firmware_hex" "$site/firmware/reticulim-t114.hex"
cp "$eraser_uf2" "$site/firmware/reticulim-t114-eraser.uf2"

# Version: tag if the commit has one, else date + short commit (GITHUB_* when run in Actions).
commit=${GITHUB_SHA:-$(git -C "$root" rev-parse HEAD 2>/dev/null || echo unknown)}
short=$(printf '%.7s' "$commit")
date=$(git -C "$root" show -s --format=%cs "$commit" 2>/dev/null || date -u +%Y-%m-%d)
tag=$(git -C "$root" describe --tags --exact-match "$commit" 2>/dev/null || true)
version=${tag:-$date-$short}
repository=${GITHUB_REPOSITORY:-miramax777/Reticulum_Watch_Node_Mesh_Node_T114}

(cd "$site/firmware" && sha256sum reticulim-t114.uf2 reticulim-t114-eraser.uf2 reticulim-t114.hex > SHA256SUMS 2>/dev/null ||
    shasum -a 256 reticulim-t114.uf2 reticulim-t114-eraser.uf2 reticulim-t114.hex > SHA256SUMS)

python3 -I - "$site/firmware" "$version" "$commit" "$date" "$repository" "${tag:+release}" <<'EOF'
import hashlib, json, os, sys
folder, version, commit, date, repository, kind = sys.argv[1:7]
def entry(name, title):
    path = os.path.join(folder, name)
    data = open(path, "rb").read()
    return {"file": name, "title": title, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
manifest = {
    "version": version,
    "kind": kind or "latest build of main",
    "commit": commit,
    "date": date,
    "source": "https://github.com/%s/tree/%s" % (repository, commit),
    "repository": "https://github.com/%s" % repository,
    "board": {"name": "Heltec Mesh Node T114 V2", "uf2_board_id": "HT-n5262", "softdevice": "S140 6.1.1"},
    "firmware": entry("reticulim-t114.uf2", "Reticulim node firmware"),
    "eraser": entry("reticulim-t114-eraser.uf2", "Storage eraser"),
    "hex": entry("reticulim-t114.hex", "Reticulim node firmware (Intel HEX)"),
}
json.dump(manifest, open(os.path.join(folder, "manifest.json"), "w"), indent=2)
open(os.path.join(folder, "NOTICE.txt"), "w").write(
    "Reticulim node firmware %s for the Heltec Mesh Node T114 V2\n"
    "Built from %s\n\n"
    "The UF2 files contain only the application (from 0x26000); the SoftDevice and the bootloader\n"
    "already on the board are not part of them.\n\n"
    "Project code: MIT licence (LICENSE in the repository).\n"
    "Included third-party code, each under its own licence (see the repository and its pinned sources):\n"
    "  microReticulum (attermann), Crypto (attermann fork of rweather Crypto), microStore, ArduinoJson,\n"
    "  MsgPack, ArxContainer, ArxTypeTraits, DebugLog, RadioLib, Opus 1.5.2 (BSD), Codec2 1.2.0 (LGPL 2.1),\n"
    "  the Heltec nRF52 Arduino core, FreeRTOS, Adafruit TinyUSB, Bluefruit, GFX and ST7789 libraries.\n"
    "Codec2 is linked statically; the complete source of this build and the scripts to rebuild it\n"
    "(firmware/fetch-deps.sh, firmware/build-codecs.sh, firmware/build-t114.sh) are at the address above.\n"
    % (version, manifest["source"]))
print("OK: site in %s, firmware %s (%s)" % (os.path.dirname(folder), version, manifest["kind"]))
EOF
