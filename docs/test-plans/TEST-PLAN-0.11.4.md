# Test plan: firmware of 22 Dec (late) + Reticulim Watch 0.11.4

What we test:
1. **Write without response (Write Command).** Whether the Bip 6 has the undocumented call `mstWriteCharacteristicWithoutResponse`, whether such a write reaches the node and whether the watch confirms it.
2. **Which way is faster.** "Test Bluetooth" compares the normal write (with response) with writes without response in several variants and remembers the best one. Voice is then sent that way.
3. **Node:** no longer asks for a 15 ms interval (because of it the first writes were slower). The receive ring is 8 KB; the `# VOICE BLE` line shows how full it got.
4. **Watch journal** (from 0.11.3): long entries are visible in full.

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
Expected: no `warning` at all; at the end `OK: … app range [0x26000, …)`. In the sandbox it was 0xB7200; on the Mac it is usually smaller.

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

## C. Probe of writes without response

**C1. Watch:** gear → "Voice: test" → "Test Bluetooth". The probe takes 15 to 40 seconds; keep the screen on.

Expected **on the watch**, one after another:
- "Testing Bluetooth…";
- the line `MTU 247, interval 40 ms; 20 ✓ · 60 ✓ · 100 ✓ · 180 ✓ · 244 ✓; from now on 244 bytes` and "Testing writes without response…";
- at the end two paragraphs:
  - either `Without response: one write arrived, watch confirmation: …, the call returned: …`, or `This watch has no write without response`;
  - `KB/s: with response … ✓ · …; from now on …`. After "from now on" comes the way the watch will send voice.

Expected **in window 1**:
- for each probe stream, a line that begins with `# VOICE BLE TEST 4880 bytes in 20 writes`. At its end are the words `write requests`, `commands` and `ring max` with numbers. The first such line is the normal write: it has `commands 0`;
- between the first and the second such lines: `# BLE COMMAND BLETEST xxx…` and `# BLE REPLY ACK BLETEST 243`, if the write without response arrived;
- there must be no `# BLE LINK asked: interval_x1.25ms=12` lines.

What can happen:
- **"This watch has no write without response".** The Bip 6 does not have the call. Voice goes as before, one write with response at a time.
- **"one write did not arrive".** The call exists, but the write gets lost. The normal write stays in this case too.
- **It arrived, and the "KB/s" line has variants with ✓ faster than the normal one.** This is what we are looking for: voice will be sent this way from now on.
- **✗ at some variant.** The watch loses writes at that pace; the probe stops there and keeps the best of those that passed. Window 1 then has the line `# BLE REPLY ERR VOICE …`.
- **The connection dropped** ("Disconnected"). The watch reconnects by itself. Note at which point this happened.

**C2. Watch:** gear → "Journal". Find the entry `Bluetooth: without response, 4880 bytes: …` and write it down in full. It must be visible completely, without "…", over several lines.

## D. Voice

**D1. Window 1:** Ctrl+], then (a space between `--port` and the port):
```
.venv-rnode/bin/python firmware/host/voice_capture.py --port /dev/cu.usbmodem11401
```
Expected: `listening on …`.

**D2. Watch:** "Voice: test" → "Record (up to 10 s)". Keep speaking until the recording stops by itself at 10 seconds. Expected: `Recorded: … bytes, 10.… s`.

**D3. Watch:** "Send to the node". Expected:
- **watch:** `Sent … bytes in … s: … KB/s, CRC … · stream, 244 bytes per write, …`, ending with the same way as after "from now on" in C1;
- **window 1:** in order
  - `# VOICE BEGIN …`;
  - `OK: saved …`, no `framing:` line in the file analysis;
  - `# VOICE KEPT …`;
  - a line that begins with `# BLE REPLY ACK VOICE END`, with the same CRC as on the watch;
  - the line `# VOICE BLE … bytes/s …`, ending in `write requests`, `commands` and `ring max`;
  - `# VOICE READY …`.

For comparison: in 0.11.1 a recording of 26956 bytes took 20.5 s.

**D4. Watch:** "Send to the node" once more (the same recording). Expected: the same as in D3.

**D5. Window 1:** Ctrl+C.

## Wrap-up

**Window 3:**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer|voice_capture" | grep -v grep
```
Expected: empty.

## What to send back

- C1: both paragraphs from the watch and all `# VOICE BLE TEST …` lines from window 1; the `BLETEST` and `# BLE REPLY ERR VOICE …` lines, if there were any; whether "Disconnected" appeared.
- C2: the journal entry `Bluetooth: without response, …`.
- D3 and D4: the watch line with the speed, the `# VOICE BLE …` and `# VOICE READY …` lines.

No need to send the `.bin` files from `firmware/.build/voice/`; I will read them myself.
