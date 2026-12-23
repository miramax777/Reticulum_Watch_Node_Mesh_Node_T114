#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p .build/host
cxx=${CXX:-c++}
"$cxx" -std=c++11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    t114/store.cpp host/store_test.cpp -o .build/host/store_test
.build/host/store_test
.build/host/store_test save .build/host/test-flash.bin
.build/host/store_test restore .build/host/test-flash.bin
echo "OK: reboot from saved flash in a second process"
"$cxx" -std=c++11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    t114/store.cpp t114/console.cpp t114/ring.cpp t114/inbox.cpp t114/contacts.cpp t114/blocklist.cpp t114/heard.cpp t114/voice.cpp host/console_test.cpp \
    -o .build/host/console_test
.build/host/console_test
"$cxx" -std=c++11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    t114/rnode_frame.cpp t114/lxmf_data.cpp t114/radio_settings.cpp t114/ui_settings.cpp host/radio_test.cpp -o .build/host/radio_test
.build/host/radio_test
"$cxx" -std=c++11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    t114/lxmf_message.cpp host/lxmf_test.cpp -o .build/host/lxmf_test
.build/host/lxmf_test
"$cxx" -std=c++11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    t114/ui_logic.cpp t114/font_cyr.cpp host/ui_test.cpp -o .build/host/ui_test
.build/host/ui_test
"$cxx" -std=c++11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    t114/nmea.cpp t114/telemetry.cpp t114/telemetry_settings.cpp t114/lxmf_data.cpp t114/beacon.cpp \
    t114/radio_settings.cpp t114/rnode_frame.cpp t114/lxmf_message.cpp t114/positions.cpp host/gps_test.cpp -o .build/host/gps_test
.build/host/gps_test
# Voice, step 1b: the speech chain and the Opus -> Codec2 transcoder, with the Opus and
# Codec2 releases of fetch-deps.sh (built for the host once, build-codecs.sh).
if [ -f .build/codecs-src/VERSION ]; then
    sh build-codecs.sh host
    codecs=.build/host/codecs-$(uname -s)-$(uname -m)
    "$cxx" -std=c++11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$codecs/include" \
        t114/voice_dsp.cpp t114/voice_transcode.cpp host/voice_test.cpp "$codecs/libreticulimcodecs.a" -lm \
        -o .build/host/voice_test
    .build/host/voice_test
    # the firmware's FFT path (Codec2's ARM variant with CMSIS-DSP), from the platform's CMSIS
    cmsis_dir=.build/arduino-data/packages/Heltec_nRF52/tools/CMSIS/5.7.0/CMSIS
    if [ -d "$cmsis_dir/DSP/Source" ]; then
        sh build-codecs.sh host-cmsis "$cmsis_dir"
        codecs=.build/host/codecs-cmsis-$(uname -s)-$(uname -m)
        "$cxx" -std=c++11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$codecs/include" \
            t114/voice_dsp.cpp t114/voice_transcode.cpp host/voice_test.cpp "$codecs/libreticulimcodecs.a" -lm \
            -o .build/host/voice_test_cmsis
        echo "with Codec2's ARM variant (CMSIS-DSP FFTs, as on the node):"
        .build/host/voice_test_cmsis
    else
        echo "SKIP: voice transcoding with CMSIS-DSP (no $cmsis_dir)"
    fi
else
    echo "SKIP: voice transcoding (no codec sources yet: sh firmware/fetch-deps.sh)"
fi
# Ring log: long random runs and ~8000 power cuts, about 40 s with the sanitizers.
"$cxx" -std=c++17 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    t114/ring.cpp host/ring_test.cpp -o .build/host/ring_test
.build/host/ring_test
if [ "${1:-}" = "--rns" ]; then
    # attermann/Crypto (fetch-deps.sh) keeps its sources at the top level; rweather has src/.
    src=${CRYPTO_SRC:-.build/sketchbook/libraries/Crypto}
    if [ -d "$src/src" ]; then src=$src/src; fi
    set -- "$src"/BigNumberUtil.cpp "$src"/Crypto.cpp "$src"/Curve25519.cpp \
        "$src"/Ed25519.cpp "$src"/Hash.cpp "$src"/SHA256.cpp "$src"/SHA512.cpp
    case "$(uname -s)" in
        Darwin) linker=-Wl,-dead_strip ;;
        *) linker=-Wl,--gc-sections ;;
    esac
    "$cxx" -std=c++11 -O2 -ffunction-sections -fdata-sections "$linker" -I"$src" \
        t114/address.cpp host/address_vector.cpp "$@" -o .build/host/address_vector
    programs=.build/host/address_vector
    # microReticulum built natively (no CMake) from the pinned libraries of fetch-deps.sh,
    # with the firmware's key preparation; about a minute of compiling.
    libs=.build/sketchbook/libraries
    if [ -f "$libs/microReticulum/src/microReticulum.h" ]; then
        mr=$libs/microReticulum/src
        cc=${CC:-cc}
        objects=.build/host/rns_obj
        rm -rf "$objects" .build/host/rns_c
        mkdir -p "$objects"
        # One object per source, named after its path (no leading dot: the *.o glob below
        # would skip it).
        object() { echo "$objects/$(echo "$1" | sed 's#^[./]*##; s#/#_#g').o"; }
        for c in $(find "$mr/microReticulum" -name '*.c'); do
            "$cc" -O1 -w -c "$c" -o "$(object "$c")"
        done
        rnscxx() {
            "$cxx" -std=gnu++17 -O1 -w -DNATIVE -DNDEBUG -DUSTORE_USE_NOOPFS \
                -DRNS_LOG_LEVEL=RNS_LOG_LEVEL_WARNING \
                -I"$mr" -I"$libs/Crypto" -I"$libs/ArduinoJson/src" -I"$libs/MsgPack" \
                -I"$libs/ArxContainer" -I"$libs/ArxTypeTraits" -I"$libs/DebugLog" "$@"
        }
        for s in $(find "$mr/microReticulum" -name '*.cpp') "$libs"/Crypto/*.cpp \
                 t114/address.cpp t114/lxmf_data.cpp t114/lxmf_message.cpp t114/lxmf_receive.cpp \
                 t114/lxmf_send.cpp t114/lxmf_service.cpp t114/store.cpp t114/ring.cpp t114/inbox.cpp \
                 t114/contacts.cpp t114/lxmf_contacts.cpp t114/blocklist.cpp t114/nmea.cpp t114/telemetry.cpp t114/positions.cpp \
                 t114/lxmf_link_send.cpp t114/voice.cpp; do
            rnscxx -c "$s" -o "$(object "$s")"
        done
        rnscxx host/rns_vector.cpp "$objects"/*.o -o .build/host/rns_vector
        rnscxx host/rns_announce.cpp "$objects"/*.o -o .build/host/rns_announce
        rnscxx host/rns_lxmf.cpp "$objects"/*.o -o .build/host/rns_lxmf
        rnscxx host/rns_send.cpp "$objects"/*.o -o .build/host/rns_send
        rnscxx host/rns_pipe_node.cpp "$objects"/*.o -o .build/host/rns_pipe_node
        programs="$programs .build/host/rns_vector"
    else
        echo "SKIP: microReticulum not fetched (sh fetch-deps.sh)"
    fi
    PYTHONDONTWRITEBYTECODE=1 "${RNS_PYTHON:-python3}" host/check_rns.py $programs
    if [ -x .build/host/rns_announce ]; then
        PYTHONDONTWRITEBYTECODE=1 "${RNS_PYTHON:-python3}" host/check_announce.py .build/host/rns_announce
        PYTHONDONTWRITEBYTECODE=1 "${RNS_PYTHON:-python3}" host/check_lxmf.py .build/host/rns_lxmf
        # SIDEBAND_SRC (optional): Sideband's sbapp directory, to read the position with
        # Sideband's own Telemeter.
        PYTHONDONTWRITEBYTECODE=1 "${RNS_PYTHON:-python3}" host/check_send.py .build/host/rns_send
        PYTHONDONTWRITEBYTECODE=1 "${RNS_PYTHON:-python3}" host/check_telemetry.py .build/host/gps_test
        PYTHONDONTWRITEBYTECODE=1 "${RNS_PYTHON:-python3}" host/check_receive.py .build/host/gps_test
        PYTHONDONTWRITEBYTECODE=1 "${RNS_PYTHON:-python3}" host/check_link.py .build/host/rns_pipe_node
        PYTHONDONTWRITEBYTECODE=1 "${RNS_PYTHON:-python3}" host/check_shared.py .build/host/rns_pipe_node
        PYTHONDONTWRITEBYTECODE=1 "${RNS_PYTHON:-python3}" host/check_air.py .build/host/rns_pipe_node
        PYTHONDONTWRITEBYTECODE=1 "${RNS_PYTHON:-python3}" host/check_contacts.py .build/host/rns_pipe_node
    fi
fi
