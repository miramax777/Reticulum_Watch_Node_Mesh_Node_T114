#!/bin/sh
set -eu
cd "$(dirname "$0")"
# An Arduino CLI on PATH also works with an installed development BSP.
cli=${ARDUINO_CLI:-arduino-cli}
if [ -z "${ARDUINO_CLI:-}" ] && [ -x .build/bin/arduino-cli ]; then cli=.build/bin/arduino-cli; fi
sketch=t114
output=t114
case "${1:-}" in
    --ble-compare) sketch=ble_compare; output=ble_compare; shift ;;
    --ble-compare-copy) sketch=ble_compare; output=ble_compare_copy; shift ;;
    --ble-security-request) sketch=ble_compare; output=ble_security_request; shift ;;
    --ble-accessory) sketch=ble_compare; output=ble_accessory; shift ;;
    --ble-accessory-passive) sketch=ble_compare; output=ble_accessory_passive; shift ;;
    --ble-accessory-input) sketch=ble_compare; output=ble_accessory_input; shift ;;
    --ble-accessory-keyboard-display) sketch=ble_compare; output=ble_accessory_keyboard_display; shift ;;
    --ble-compare-session) sketch=ble_compare; output=ble_compare_session; shift ;;
    --ble-compare-input) sketch=ble_compare; output=ble_compare_input; shift ;;
    --ble-just-works) sketch=ble_compare; output=ble_just_works; shift ;;
    # Storage eraser for nodes coming from other firmware (eraser/eraser.ino): plain build.
    --eraser) sketch=eraser; output=eraser; shift ;;
esac
# ARDUINO_CONFIG and BUILD_OUT let another machine (the agent's Linux sandbox) build with
# its own toolchain without touching the Mac's .build outputs.
config=${ARDUINO_CONFIG:-.build/arduino-cli.yaml}
out=${BUILD_OUT:-$PWD/.build}
if [ -f "$config" ]; then set -- --config-file "$config" "$@"; fi
fqbn=heltec:nrf52:HT-n5262:softdevice=s140v6
if [ "$sketch" = ble_compare ]; then
    properties=$("$cli" compile "$@" --fqbn "$fqbn" --show-properties "$sketch")
    platform=$(printf '%s\n' "$properties" | sed -n 's/^runtime.platform.path=//p')
    if [ "$output" = ble_compare_session ]; then
        lib="$PWD/.build/compare-session-libs/Bluefruit52Lib"
    elif [ "$output" = ble_compare_copy ]; then
        lib="$PWD/.build/compare-copy-libs/Bluefruit52Lib"
        set -- --build-property 'compiler.cpp.extra_flags={build.defines} -DCMP_KEY_COPY' "$@"
    elif [ "$output" = ble_security_request ]; then
        lib="$PWD/.build/security-request-libs/Bluefruit52Lib"
        set -- --build-property 'compiler.cpp.extra_flags={build.defines} -DCMP_KEY_COPY -DCMP_SECURITY_REQUEST' "$@"
    elif [ "$output" = ble_accessory ]; then
        lib="$PWD/.build/accessory-libs/Bluefruit52Lib"
        set -- --build-property 'compiler.cpp.extra_flags={build.defines} -DCMP_KEY_COPY -DCMP_SECURITY_REQUEST -DCMP_ACCESSORY' "$@"
    elif [ "$output" = ble_accessory_passive ]; then
        lib="$PWD/.build/accessory-passive-libs/Bluefruit52Lib"
        set -- --build-property 'compiler.cpp.extra_flags={build.defines} -DCMP_KEY_COPY -DCMP_ACCESSORY' "$@"
    elif [ "$output" = ble_accessory_input ]; then
        lib="$PWD/.build/accessory-input-libs/Bluefruit52Lib"
        set -- --build-property 'compiler.cpp.extra_flags={build.defines} -DCMP_KEY_COPY -DCMP_ACCESSORY -DCMP_PASSKEY_INPUT' "$@"
    elif [ "$output" = ble_accessory_keyboard_display ]; then
        lib="$PWD/.build/accessory-keyboard-display-libs/Bluefruit52Lib"
        set -- --build-property 'compiler.cpp.extra_flags={build.defines} -DCMP_KEY_COPY -DCMP_ACCESSORY -DCMP_PASSKEY_INPUT -DCMP_KEYBOARD_DISPLAY' "$@"
    elif [ "$output" = ble_compare_input ]; then
        lib="$PWD/.build/compare-input-libs/Bluefruit52Lib"
        set -- --build-property 'compiler.cpp.extra_flags={build.defines} -DCMP_PASSKEY_INPUT' "$@"
    elif [ "$output" = ble_just_works ]; then
        lib="$PWD/.build/just-works-libs/Bluefruit52Lib"
        set -- --build-property 'compiler.cpp.extra_flags={build.defines} -DCMP_JUST_WORKS' "$@"
    else
        lib="$PWD/.build/compare-libs/Bluefruit52Lib"
    fi
    trace_patch="$PWD/ble_compare/bluefruit-trace.patch"
    mkdir -p "$lib"
    cp -R "$platform/libraries/Bluefruit52Lib/src" "$platform/libraries/Bluefruit52Lib/library.properties" "$lib/"
    (cd "$lib" && patch -s -p0 < "$trace_patch")
    case "$output" in
      ble_compare_copy|ble_security_request|ble_accessory|ble_accessory_passive|ble_accessory_input|ble_accessory_keyboard_display)
        copy_patch="$PWD/ble_compare/peer-key-copy.patch"
        (cd "$lib" && patch -s -p0 < "$copy_patch")
        ;;
    esac
    if [ "$output" = ble_compare_session ] || [ "$output" = ble_just_works ]; then
        session_patch="$PWD/ble_compare/session-only.patch"
        (cd "$lib" && patch -s -p0 < "$session_patch")
    fi
    set -- --library "$lib" "$@"
fi
if [ "$sketch" = t114 ]; then
    if ! grep -q _withhold_proof .build/sketchbook/libraries/microReticulum/src/microReticulum/ResourceData.h 2>/dev/null; then
        echo "microReticulum without patches/microReticulum-withhold-proof.patch: run sh firmware/fetch-deps.sh" >&2
        exit 1
    fi
    # Voice, step 1b: Opus and Codec2 as a precompiled library (build-codecs.sh), made with
    # the platform's own compiler; nothing is rebuilt while its stamp is unchanged.
    if [ ! -f .build/codecs-src/VERSION ]; then
        echo "no Opus and Codec2 sources (voice, 21 Dec 2026): run sh firmware/fetch-deps.sh" >&2
        exit 1
    fi
    properties=$("$cli" compile "$@" --fqbn "$fqbn" --show-properties "$sketch")
    gcc_dir=$(printf '%s\n' "$properties" | sed -n 's/^compiler.path=//p')
    cmsis=$(printf '%s\n' "$properties" | sed -n 's/^compiler.arm.cmsis.c.flags=//p')
    sh build-codecs.sh arm "${gcc_dir%/}" "$cmsis"
    # microReticulum (step 3) needs C++17 and exceptions, and the full newlib and
    # libstdc++ for exception support. The Heltec platform defaults are gnu++11 without
    # exceptions and nano.specs, and it links with gcc; linking with g++ pulls in
    # libstdc++. RTTI stays off: neither microReticulum nor its dependencies use
    # dynamic_cast or typeid (exception type_info is emitted anyway), and with -frtti the
    # core does not link (HardwareSerial declares virtual begin/end that are never
    # defined, so its typeinfo is missing).
    # Allocators: the system heap (thread-safe through FreeRTOS). microReticulum's TLSF
    # pool replaces global new/delete without locking, and Bluefruit allocates from
    # other tasks. Libraries: sh fetch-deps.sh.
    # Library noise, silenced without changing the code (same .text, checked): GCC 7.1 ABI
    # notes (-Wno-psabi; everything is built by one compiler), DebugLog's "defaulting to
    # TRACE" #warning and ArduinoJson 7 deprecations in MsgPack's JSON adapter (unused by
    # microReticulum). DebugLog: only MsgPack uses it. DEBUGLOG_DISABLE_LOG keeps it off
    # outside MsgPack; Link.cpp and Provisioning/Codec.h `#define MSGPACK_DEBUGLOG_ENABLE 0`,
    # which MsgPack tests with #ifdef, so MsgPack errors there still go to Serial. INFO is
    # DebugLog's default runtime level, and MsgPack has only LOG_ERROR and LOG_WARN calls.
    # --wrap=flash_nrf5x_event_cb: flash events of the ring log's own SoftDevice writes go to
    # t114/ring_flash.cpp instead of the InternalFS driver (see ring_flash.h).
    # 14 Dec 2026, after a review of the image:
    # --wrap=_ZN9__gnu_cxx27__verbose_terminate_handlerEv: std::terminate records the fault and
    #   resets (node.cpp) instead of hanging in _exit; libstdc++'s demangler (~30 KB) drops out.
    # --wrap=_sbrk: the heap stops below the fault record at 0x2003C000 (core_debug.cpp).
    # -DSERIAL_BUFFER_SIZE=512: UART receive and transmit buffers of the core (64 bytes before),
    #   so the GPS's ~250 bytes per second survive about 2 s of a busy loop task (BLE
    #   replies, ring writes, screen); for every C++ unit, so the RingBuffer layout is the same.
    # Optimisation (13 Dec 2026): -Os instead of the platform's -Ofast. With -Ofast the image
    # had reached 0xDC900, 6 KB short of the ring log at 0xDE000; -Os ends at about 0x95000
    # (some 290 KB less) and also drops -ffast-math. T114_OPT=-Ofast builds as before.
    set -- --build-property "compiler.optimization_flag=${T114_OPT:--Os}" "$@"
    set -- \
        --build-property 'compiler.cpp.flags=-mcpu={build.mcu} -mthumb -c -g {compiler.warning_flags} -Wno-psabi {build.float_flags} -std=gnu++17 -ffunction-sections -fdata-sections -fno-threadsafe-statics -nostdlib --param max-inline-insns-single=500 -fno-rtti -fexceptions -MMD' \
        --build-property 'compiler.c.elf.cmd=arm-none-eabi-g++' \
        --build-property 'compiler.ldflags=-mcpu={build.mcu} -mthumb {build.float_flags} -Wl,--cref -Wl,--check-sections -Wl,--gc-sections -Wl,--unresolved-symbols=report-all -Wl,--warn-common -Wl,--warn-section-align -Wl,--wrap=malloc -Wl,--wrap=free -Wl,--wrap=realloc -Wl,--wrap=calloc -Wl,--wrap=flash_nrf5x_event_cb -Wl,--wrap=_ZN9__gnu_cxx27__verbose_terminate_handlerEv -Wl,--wrap=_sbrk --specs=nosys.specs' \
        --build-property 'compiler.cpp.extra_flags={build.defines} -DRNS_DEFAULT_ALLOCATOR=RNS_HEAP_ALLOCATOR -DRNS_CONTAINER_ALLOCATOR=RNS_HEAP_ALLOCATOR -DRNS_LOG_LEVEL=RNS_LOG_LEVEL_VERBOSE -DMSGPACK_USE_BOOST=OFF -DUSTORE_USE_NOOPFS -DDEBUGLOG_DISABLE_LOG -DDEBUGLOG_DEFAULT_LOG_LEVEL_INFO -DSERIAL_BUFFER_SIZE=512 -DARDUINOJSON_DEPRECATED(msg)=' \
        "$@"
fi
"$cli" compile "$@" --fqbn "$fqbn" \
    --build-property "build.ldscript=$PWD/t114.ld" \
    --build-property 'tools.uf2conv.cmd.macosx={runtime.platform.path}/tools/uf2conv/uf2conv.py' \
    --build-property 'recipe.objcopy.zip.pattern=' \
    --build-path "$out/$output" "$sketch"
python3 host/verify_uf2.py "$out/$output/$sketch.ino.uf2"
