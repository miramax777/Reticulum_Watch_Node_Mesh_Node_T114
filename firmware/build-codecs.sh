#!/bin/sh
# Voice, step 1b (21 Dec 2026): the Opus decoder (fixed point) and Codec2 (mode 2400) as one
# static library, from the releases fetch-deps.sh pins (sources in .build/codecs-src).
#
#   sh firmware/build-codecs.sh arm <directory of arm-none-eabi-gcc> [<CMSIS include flags>]
#                                                                      # build-t114.sh calls it
#   sh firmware/build-codecs.sh host                                   # test-host.sh calls it
#   sh firmware/build-codecs.sh host-cmsis <CMSIS directory>           # test-host.sh too
#
# arm: an arduino-cli library with the archive precompiled (as Adafruit_nRFCrypto ships its
#   CryptoCell library), .build/sketchbook/libraries/ReticulimCodecs. Built here with our
#   own flags because arduino-cli has no per-library defines: Opus needs FIXED_POINT and
#   its include directories (celt, silk) for every file, and those must not reach the rest
#   of the firmware.
# host: .build/host/codecs-<system>-<machine> (libreticulimcodecs.a and include/) for the host
#   tests; per system, because the Mac and the agent's Linux sandbox share the folder.
# host-cmsis: the same with Codec2's ARM variant and CMSIS-DSP's portable C sources (the
#   platform's CMSIS 5.7.0), so the FFT path of the firmware runs on the host too
#   (.build/host/codecs-cmsis-<system>-<machine>).
# Nothing is rebuilt while the stamp (sources, flags, compiler) is unchanged.
#
# Opus: FIXED_POINT (no FPU work for SILK), DISABLE_FLOAT_API, VAR_ARRAYS (scratch on the
# caller's stack, not a 120 KB pseudo-stack). Every Opus source is compiled; the firmware
# links with --gc-sections, so only the decoder stays.
# Codec2: __EMBEDDED__ keeps its tables const (flash) and allocates through
# codecs/codec2_alloc.c; only mode 2400 is enabled (CODEC2_MODE_EN_DEFAULT=0). On the
# Cortex-M4F -fsingle-precision-constant, as Codec2's own STM32 builds: its double literals
# would otherwise pull the float code onto software doubles; and -O2 (the last -O wins).
set -eu
cd "$(dirname "$0")"
src=.build/codecs-src
if [ ! -f "$src/VERSION" ]; then
    echo "no codec sources in $src: run sh firmware/fetch-deps.sh" >&2
    exit 1
fi
case "${1:-}" in
    arm)
        bin=${2:?the directory of arm-none-eabi-gcc}
        cc="$bin/arm-none-eabi-gcc"
        ar="$bin/arm-none-eabi-ar"
        flags="-mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -Os -g -ffunction-sections -fdata-sections"
        # -O2 for Codec2 (21 Dec 2026: 10.24 s took 13.7 s on the node; +3 KB of code). With the
        # platform's CMSIS-DSP (its -I flags as the third argument), Codec2's own ARM build
        # (FDV_ARM_MATH, as on the SM1000): CMSIS FFTs in place of kiss_fft - faster, the
        # twiddle tables in flash instead of the heap, and no 4 KB stack copy per FFT.
        # Its codec2_fft.c is replaced by codecs/codec2_fft_cmsis.c: the original's
        # arm_rfft_fast_init_f32() links the tables of every FFT size (+128 KB of flash).
        c2flags="-fsingle-precision-constant -O2"
        cmsis=
        if [ -n "${3:-}" ]; then
            cmsis=yes
            c2flags="$c2flags -DFDV_ARM_MATH -DARM_MATH_CM4 -D__FPU_PRESENT=1 $(echo "$3" | tr -d '"')"
        fi
        lib=.build/sketchbook/libraries/ReticulimCodecs
        archive_dir=$lib/src/cortex-m4/fpv4-sp-d16-hard
        include_dir=$lib/src
        objects=.build/codecs-arm-obj
        ;;
    host)
        cc=${CC:-cc}
        ar=${AR:-ar}
        flags="-O2 -g"
        c2flags=
        cmsis=
        lib=.build/host/codecs-$(uname -s)-$(uname -m)
        archive_dir=$lib
        include_dir=$lib/include
        objects=$lib-obj
        ;;
    host-cmsis)
        cmsis_dir=${2:?the CMSIS directory}
        cc=${CC:-cc}
        ar=${AR:-ar}
        flags="-O2 -g"
        cmsis=yes
        # __GNUC_PYTHON__: CMSIS-DSP's own switch for builds off the Cortex-M (its Python wrapper)
        cmsis_includes="-I$cmsis_dir/DSP/Include -I$cmsis_dir/Core/Include -I$cmsis_dir/DSP/PrivateInclude"
        c2flags="-DFDV_ARM_MATH -D__GNUC_PYTHON__ $cmsis_includes"
        lib=.build/host/codecs-cmsis-$(uname -s)-$(uname -m)
        archive_dir=$lib
        include_dir=$lib/include
        objects=$lib-obj
        ;;
    *)
        echo "usage: sh firmware/build-codecs.sh arm <directory of arm-none-eabi-gcc> | host | host-cmsis <CMSIS directory>" >&2
        exit 2
        ;;
esac

opus_defines="-DFIXED_POINT -DDISABLE_FLOAT_API -DOPUS_BUILD -DVAR_ARRAYS -DHAVE_LRINTF -DHAVE_LRINT"
opus_includes="-I$src/opus/include -I$src/opus/celt -I$src/opus/silk -I$src/opus/silk/fixed"
c2_defines="-D__EMBEDDED__ -DCODEC2_MODE_EN_DEFAULT=0 -DCODEC2_MODE_2400_EN=1"
c2_includes="-I$src/codec2/src"
# silk/debug.c is empty without its debug switches (ranlib warns about it on the Mac)
opus_sources=$(cd "$src/opus" && ls celt/*.c silk/*.c silk/fixed/*.c | grep -v -e '_demo\.c$' -e '^silk/debug\.c$')
opus_sources="$opus_sources src/opus.c src/opus_decoder.c src/extensions.c"
c2_sources="lpc.c nlp.c postfilter.c sine.c codec2.c codec2_fft.c kiss_fft.c kiss_fftr.c interp.c lsp.c
    mbest.c newamp1.c phase.c quantise.c pack.c"

stamp=$(
    cat "$src/VERSION"
    echo "$1 $flags $c2flags $opus_defines $c2_defines"
    "$cc" --version | head -1
    cksum < codecs/codec2_alloc.c
    cksum < codecs/codec2_fft_cmsis.c
    cksum < build-codecs.sh
    echo "${cmsis_dir:-}"
)
if [ -f "$archive_dir/libreticulimcodecs.a" ] && [ -f "$lib/stamp" ] && [ "$(cat "$lib/stamp")" = "$stamp" ]; then
    exit 0
fi

echo "building the codec library ($1): Opus $(cut -d, -f1 "$src/VERSION" | cut -d' ' -f2), Codec2 1.2.0"
rm -rf "$objects" "$lib"
mkdir -p "$objects" "$archive_dir" "$include_dir/codec2"
n=0
for f in $opus_sources; do
    n=$((n + 1))
    # -w: Opus's own warnings are not ours to fix (the firmware is built with -Wall)
    "$cc" $flags -w $opus_defines $opus_includes -c "$src/opus/$f" -o "$objects/opus_$(echo "$f" | tr / _ | sed 's/\.c$//').o"
done
for f in $c2_sources; do
    n=$((n + 1))
    file=$src/codec2/src/$f
    if [ "$f" = codec2_fft.c ] && [ -n "$cmsis" ]; then file=codecs/codec2_fft_cmsis.c; fi
    "$cc" $flags $c2flags -w $c2_defines $c2_includes -c "$file" -o "$objects/codec2_${f%.c}.o"
done
for f in "$src"/codec2/generated/*.c; do
    n=$((n + 1))
    "$cc" $flags $c2flags -w $c2_defines $c2_includes -c "$f" -o "$objects/codec2_$(basename "${f%.c}").o"
done
"$cc" $flags -Wall -Wextra -Werror -c codecs/codec2_alloc.c -o "$objects/codec2_alloc.o"
if [ "$1" = host-cmsis ]; then # the CMSIS-DSP parts Codec2's FFTs use (on the node: the platform's library)
    for f in TransformFunctions/arm_cfft_f32.c TransformFunctions/arm_cfft_radix8_f32.c \
             TransformFunctions/arm_bitreversal2.c TransformFunctions/arm_rfft_fast_f32.c \
             CommonTables/arm_common_tables.c CommonTables/arm_const_structs.c BasicMathFunctions/arm_scale_f32.c; do
        n=$((n + 1))
        "$cc" $flags -w -D__GNUC_PYTHON__ $cmsis_includes -c "$cmsis_dir/DSP/Source/$f" -o "$objects/cmsis_$(basename "${f%.c}").o"
    done
fi
"$ar" rcs "$archive_dir/libreticulimcodecs.a" "$objects"/*.o

cp "$src/opus/include/opus.h" "$src/opus/include/opus_defines.h" "$src/opus/include/opus_types.h" "$include_dir/"
cp "$src/codec2/src/codec2.h" "$include_dir/"
cp "$src/codec2/src/codec2/version.h" "$include_dir/codec2/"
cp "$src/opus/COPYING" "$lib/COPYING-opus"
cp "$src/codec2/COPYING" "$lib/COPYING-codec2"
if [ "$1" = arm ]; then
    cat > "$lib/library.properties" <<'EOF'
name=ReticulimCodecs
version=1.0.0
author=Xiph.Org Foundation and contributors (Opus 1.5.2); David Rowe and contributors (Codec2 1.2.0)
maintainer=Reticulim (firmware/build-codecs.sh)
sentence=Opus decoder (fixed point) and Codec2 2400, precompiled for the T114
paragraph=Built by firmware/build-codecs.sh from the releases pinned in fetch-deps.sh. Opus: BSD (COPYING-opus). Codec2: LGPL 2.1 (COPYING-codec2); the archive is rebuilt from source by the script.
category=Signal Input/Output
url=https://opus-codec.org
architectures=*
includes=opus.h,codec2.h
precompiled=true
ldflags=-lreticulimcodecs
EOF
fi
echo "$stamp" > "$lib/stamp"
echo "OK: $n codec sources in $archive_dir/libreticulimcodecs.a ($(wc -c < "$archive_dir/libreticulimcodecs.a" | tr -d ' ') bytes)"
