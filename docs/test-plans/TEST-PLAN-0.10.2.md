# Test plan: firmware of 21 Dec (evening) + Reticulim Watch 0.10.2

What we test:
1. Firmware: a position request makes at most three tries. The old request from test 0.9.0 that is still in the queue will be removed by itself.
2. Watch: the recording lasts 10 s of sound, not 7.3. The screen shows after how long the recording started. The recording and the sending speed are kept in the journal.

Only the node and the watch are needed: A7BB, `rnsd` and Sideband are **not needed**.

Windows:
- **window 1** — node console, later the file receiving program;
- **window 3** — build and installation.

Working directory: the project root. Stop programs only with **Ctrl+C**, leave the node console with **Ctrl+]**.

## A. Firmware

**A1.** Only the node is connected over USB. **Window 3:**
```
bash firmware/build-t114.sh
```
Expected: `OK: … app range [0x26000, 0x957…)`. In the sandbox it was 0x95700, 1783 blocks.

**A2. Window 1.**
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
Expected: a normal boot.

## B. Watch: installation

**B1.** If the app is open on the watch in scheduled-check mode, leave it with "Exit". **Phone:** Bluetooth on. **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install. **Phone:** Bluetooth off, **window 3:** `cd ..`.

**B2. Watch:** fully restart the watch: hold the lower button for 5 s → "Restart". Reticulim Watch → "Pair" → "Search" → "RNode Reticulim". Wait for "Online".

## C. The old position request

**C1. Window 1:** the watch has connected and passed the time. Watch the console for a few minutes. Expected:
- if the old request `07d3090e…` is still in the queue, there will be up to three lines `# LXMF OUT sent id=07d3090e… … a telemetry request`;
- then the line `# LXMF OUT no proof for id=07d3090e… (try 3): a telemetry request, given up, cancelled in the queue`.

Between tries the node waits 30 s, 60 s, 120 s, so the whole thing takes about 4 minutes. Meanwhile, go on.

**C2. Window 1** (after the line `given up`):
```
GET 07d3090e29100c32414d453d59109688
```
Expected: `CANCELLED 07d3090e…`. If the request was no longer in the queue — `ERR UNKNOWN_ID`, that is fine too.

## D. Recording on the watch

**D1. Watch:** gear → "Voice: test" → "Record (up to 10 s)". Start speaking right after the tap and keep speaking until the recording stops by itself. Expected: at the end, `Recorded: … bytes, 10.0 s of sound; recording began after … s`. Write down this number of seconds.

**D2.** "Play the recording". Expected: everything is audible, including the very beginning of the phrase.

## E. Sending to the node

**E1. Window 1:** Ctrl+], then:
```
.venv-rnode/bin/python firmware/host/voice_capture.py
```
Expected: `listening on …`.

**E2. Watch:** "Send to the node". Expected:
- **watch:** `Sent … bytes in … s: … KB/s, CRC …`;
- **window 1:** `OK: saved …`, `Zepp recording …`, `duration` about **10 s**, `Ogg Opus to listen to: …`, `WAV: …`. The line about Codec2 is `(this ffmpeg has no Codec2: …)`, without ffmpeg errors.

**E3. Window 1:** Ctrl+C.

**E4. Watch:** gear → "Journal". Expected: the lines `Voice: recorded …` and `Voice: sent … bytes in … s, … KB/s, CRC …`.

## F. Wrap-up

**F1. Window 1:** `bash firmware/t114-console.sh`, then `RNS` and `RING`. Expected: `RUNNING`, `flash_errors=0`. Ctrl+] to leave.

## What to send back

- C1–C2: the `given up` line and the `GET` answer.
- D1: after how many seconds the recording started.
- E2 or E4: the time and speed of sending.
- The output of window 1 from E2 (from `listening on`).
