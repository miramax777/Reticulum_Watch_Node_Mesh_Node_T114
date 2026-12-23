#!/bin/bash
# Flash a UF2 onto the spare T114 and open the application's USB console right after reboot.
#
#   bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2   # flash, then console
#   bash firmware/t114-console.sh                                      # console only
#
# Run from the project root on the Mac. With a UF2 argument: start the script, then
# double-press Reset (or start it while the bootloader drive is already mounted).
# The UF2 bootloader exposes its own drive *and* its own USB serial port, so waiting for
# "any usbmodem port" would catch the bootloader. The script waits for the drive, copies
# the image, waits until the bootloader has left (drive and port gone), then for the
# application's port, and opens miniterm on that path directly (no port list), so the
# firmware's 10 s wait for a terminal is not missed.
# Keep only the spare T114 on USB (not A7BB): several usbmodem ports stop the script.
# PORT=/dev/cu.usbmodemXXXX overrides the port choice.
set -eu
volume=${VOLUME:-/Volumes/HT-n5262}
python=${PYTHON:-.venv-rnode/bin/python}
baud=${BAUD:-115200}

ports() { ls /dev/cu.usbmodem* 2>/dev/null || true; }
volume_present() { [ -d "$volume" ]; }
volume_gone() { [ ! -d "$volume" ]; }
port_present() { [ -n "$(ports)" ]; }
port_gone() { [ -z "$(ports)" ]; }

# wait_for SECONDS TEST...: poll every 0.2 s; returns 1 on timeout.
wait_for() {
    local tries=$(($1 * 5))
    shift
    while ! "$@"; do
        tries=$((tries - 1))
        if [ "$tries" -le 0 ]; then return 1; fi
        sleep 0.2
    done
}
fail() { echo "Timeout: $1" >&2; exit 1; }

if [ $# -ge 1 ]; then
    uf2=$1
    [ -f "$uf2" ] || { echo "No such UF2: $uf2" >&2; exit 1; }
    ls -l "$uf2"
    if ! volume_present; then
        echo "Double-press Reset on the T114 (waiting up to 120 s for $volume) ..."
        wait_for 120 volume_present || fail "bootloader drive $volume"
    fi
    sleep 1 # let macOS finish mounting
    # The bootloader reboots as soon as it has the last UF2 block. If macOS still has file
    # metadata to write at that moment, cp can fail with "Input/output error" although the
    # image arrived (the 1.3 MB image of step 3b gave this error on every try). Decisive is
    # whether the drive goes away, since the bootloader leaves only after all blocks. The
    # banner in the console then shows which image runs.
    if ! cp -X "$uf2" "$volume/"; then
        echo "Note: cp reported an error; checking whether the bootloader took the whole image ..."
    fi
    echo "Copied. Waiting for the bootloader to reboot into the application ..."
    wait_for 30 volume_gone || fail "bootloader drive to disappear: the image was not taken, copy again"
    # The bootloader's serial port can outlive its drive for a moment.
    wait_for 5 port_gone || echo "Note: a usbmodem port stayed present during the reboot."
elif volume_present; then
    echo "Bootloader drive is mounted; waiting until it disappears ..."
    wait_for 120 volume_gone || fail "bootloader drive to disappear"
fi

if [ -n "${PORT:-}" ]; then
    port=$PORT
    echo "Waiting for $port ..."
    wait_for 30 test -e "$port" || fail "$port"
else
    echo "Waiting for the application's USB port ..."
    wait_for 30 port_present || fail "application USB port"
    sleep 0.3
    found=$(ports)
    if [ "$(printf '%s\n' "$found" | wc -l)" -gt 1 ]; then
        echo "Several USB serial ports:" >&2
        printf '  %s\n' $found >&2
        echo "Disconnect the other board or set PORT=/dev/cu.usbmodemXXXX" >&2
        exit 1
    fi
    port=$found
fi
echo "Opening $port"
exec "$python" -m serial.tools.miniterm -e "$port" "$baud"
