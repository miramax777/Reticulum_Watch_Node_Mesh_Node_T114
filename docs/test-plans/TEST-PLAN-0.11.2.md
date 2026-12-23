# Test plan: firmware of 22 Dec (night) + Reticulim Watch 0.11.2

What we test:
1. **Voice in a single stream.** The watch sends the whole recording in one go, without acknowledgements along the way. At the end the node itself checks the CRC of the whole file and replies once.
2. **Write queue.** "Test Bluetooth" now also tries sending 2, 4 and 8 writes in a row without waiting for each one to be confirmed. This shows whether the watch accepts that and how much faster it is.
3. **How the watch writes.** The node counts writes with response (write requests) and without response (commands).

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
Expected: no `warning` at all; at the end `OK: … app range [0x26000, …)`. In the sandbox it was 0xB7100; on the Mac it is usually smaller.

**A2. Window 1:**
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
Expected: the line `BOOT ready ble=1 …`. Look at the port in the first line `--- Miniterm on /dev/cu.usbmodem…`. Last time it was `/dev/cu.usbmodem11401`; if it is different now, put it into step D1.

Leave the console open: in part C the probe lines will appear in it.

## B. Watch: installation

**B1.** If the app is open in the scheduled-check mode, leave it with "Exit".
- **Phone:** Bluetooth on.
- **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install.
- **Phone:** Bluetooth off.
- **Window 3:** `cd ..`.

**B2. Watch:** fully restart the watch: hold the bottom button for 5 s → "Restart". Open Reticulim Watch and wait for "Online".

## C. Queue probe

**C1. Watch:** gear → "Voice: test" → "Test Bluetooth". The probe takes about 10–15 seconds; keep the screen on.

Expected **on the watch**:
- first "Testing Bluetooth…";
- then the line `MTU 247, interval 40 ms; 20 ✓ · 60 ✓ · 100 ✓ · 180 ✓ · 244 ✓; from now on 244 bytes` and "Testing the write queue…";
- at the end the line `Queue, KB/s: 1: … ✓ · 2: … · 4: … · 8: …; from now on N`. The number N is how many writes in a row the watch will send from now on.

Expected **in window 1**: for each depth tried, a line that begins with `# VOICE BLE TEST 4880 bytes in 20 writes over`. At its end are the words `write requests` and `commands` with numbers. If all depths passed, there are four such lines.

What can happen:
- **The speed grows with the depth.** The queue works, N is greater than 1.
- **2, 4 or 8 shows ✗.** The watch does not accept that many writes at once. The probe stops there and keeps the last depth that passed. Window 1 then has the line `# BLE REPLY ERR VOICE …`. After such an error the watch may not answer commands for up to 10 seconds; this is expected: it is waiting for the confirmation of the lost write.
- **The connection dropped** ("Disconnected"). The watch reconnects by itself. Note at which depth this happened.

**C2. Watch:** gear → "Journal". Find the line `Bluetooth: queue, 4880 bytes: 1 ok … ms … KB/s, …; from now on N` and write it down in full.

## C′. Watch 0.11.3 (the full journal) — before part D

The node stays as it is; no flashing needed. 0.11.3 fixes only the watch journal.

**C′1. Window 1:** if the node console is open: Ctrl+].

**C′2.** Installation, as in B1:
- "Exit" in the app, if it is in the scheduled-check mode;
- **phone:** Bluetooth on;
- **window 3:** `cd watch && npm run preview:app`, QR in Zepp, install;
- **phone:** Bluetooth off;
- **window 3:** `cd ..`.

**C′3. Watch:** restart (bottom button 5 s → "Restart"), open Reticulim Watch, wait for "Online".

**C′4. Watch:** gear → "Voice: test" → "Test Bluetooth", wait for the line `Queue, KB/s: …`. Then gear → "Journal". Expected: the line `Bluetooth: queue, 4880 bytes: …; from now on 1` is visible in full, without "…", over several lines.

## D. Voice in a single stream

**D1. Window 1:** Ctrl+], then (a space between `--port` and the port):
```
.venv-rnode/bin/python firmware/host/voice_capture.py --port /dev/cu.usbmodem11401
```
Expected: `listening on …`.

**D2. Watch:** "Voice: test" → "Record (up to 10 s)". Keep speaking until the recording stops by itself at 10 seconds. Expected: `Recorded: … bytes, 10.… s`.

**D3. Watch:** "Send to the node". Expected:
- **watch:** `Sent … bytes in … s: … KB/s, CRC … · stream, 244 bytes per write, queue N` (N from C1);
- **window 1:** in order
  - `# VOICE BEGIN …`;
  - `OK: saved …`, no `framing:` line in the file analysis;
  - `# VOICE KEPT …`;
  - a line that begins with `# BLE REPLY ACK VOICE END`, with the same CRC as on the watch;
  - the line `# VOICE BLE … bytes/s …`, ending in `write requests` and `commands`;
  - `# VOICE READY …`.

For comparison: in 0.11.1 a recording of 26956 bytes took 20.5 s.

**D4. Watch:** "Send to the node" once more (the same recording). Expected: the same as in D3; the time may differ a little.

**D5. Window 1:** Ctrl+C.

## Wrap-up

**Window 3:**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer|voice_capture" | grep -v grep
```
Expected: empty.

## What to send back

- C1: both lines from the watch (`MTU …` and `Queue, KB/s: …`) and all `# VOICE BLE TEST …` lines from window 1; if there were any, the `# BLE REPLY ERR VOICE …` lines and "Disconnected".
- C2: the journal line `Bluetooth: queue, …`.
- D3 and D4: the watch line with the speed, the `# VOICE BLE …` and `# VOICE READY …` lines.

No need to send the `.bin` files from `firmware/.build/voice/`; I will read them myself.
