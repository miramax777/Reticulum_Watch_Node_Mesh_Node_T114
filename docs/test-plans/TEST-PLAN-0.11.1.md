# Test plan: firmware of 22 Dec (evening) + Reticulim Watch 0.11.1

What we test:
1. **Watch:** the old file is deleted before a new recording. Before, a recording shorter than the previous one ended with the tail of the old one.
2. **Node:** after a voice transfer it logs the intervals at which the writes arrived. This shows where the time is lost: on the watch or on the node.

Needed: the node and the watch. A7BB, `rnsd` and Sideband are not needed.

Windows:
- **window 1** — the node console, then the file receiving program;
- **window 3** — build and installation.

Working directory: the project root. Stop programs only with **Ctrl+C**; leave the node console with **Ctrl+]**.

## A. Firmware

**A1.** Only the node is connected over USB. **Window 3:**
```
bash firmware/build-t114.sh
```
Expected: no `warning` at all; at the end `OK: … app range [0x26000, …)`. In the sandbox it was 0xB6E00; on the Mac it is usually smaller.

**A2. Window 1.**
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
Expected: the line `BOOT ready ble=1 …`. Note the port from the first line `--- Miniterm on /dev/cu.usbmodem…`.

## B. Watch: installation

**B1.** If the app is open on the watch in the scheduled-check mode, leave it with "Exit". **Phone:** Bluetooth on. **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install. **Phone:** Bluetooth off, **window 3:** `cd ..`.

**B2. Watch:** fully restart the watch: hold the bottom button for 5 s → "Restart". Open Reticulim Watch and wait for "Online".

**B3. Watch:** gear → "Journal". Find the line `Bluetooth: MTU 247, interval 40 ms; 20 ok … ms, 60 ok … ms, …` from the previous test and write down the ms numbers. If the line is not there: "Voice: test" → "Test Bluetooth" and "Journal" again.

## C. Recording and transfer

**C1. Window 1:** Ctrl+], then (a space between `--port` and the port):
```
.venv-rnode/bin/python firmware/host/voice_capture.py --port /dev/cu.usbmodem<node port>
```
Expected: `listening on …`.

**C2. Watch:** "Voice: test" → "Record (up to 10 s)". Speak for **about 5 seconds** and press "Stop". Expected: `Recorded: … bytes, 5.… s`. The size must be **noticeably smaller than 27912**; before, it stayed at that value for any length.

**C3. Watch:** "Send to the node". Expected:
- **watch:** `Sent … bytes in … s: … KB/s, CRC … · binary, 244 bytes per write`;
- **window 1:** `OK: saved …`, no `framing:` line in the file analysis, then `# VOICE KEPT …`, `# VOICE BLE … one every … ms …` and `# VOICE READY …`. There must be no `# VOICE FRAMING` line.

**C4.** Repeat C2–C3 with a 10-second recording.

**C5. Window 1:** Ctrl+C.

## Wrap-up

1. **Window 1:** Ctrl+] (leave the node console).
2. **Only after that, window 3:**
   ```
   ps aux | grep -E "rnsd|[Ss]ideband|lora_peer|voice_capture" | grep -v grep
   ```
   Expected: empty.

## What to send back

- B3: the journal line `Bluetooth: MTU …` with the ms values.
- C2: the size of the 5-second recording.
- C3 and C4: the watch line with the speed, the `# VOICE BLE …` and `# VOICE READY` lines.

No need to send the `.bin` files from `firmware/.build/voice/`; I will read them myself.
