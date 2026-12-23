# Test plan: Reticulim Watch 0.10.1 — voice recording (continuation of step 0)

Step D of `TEST-PLAN-0.10.0.md` is passed. In 0.10.1 the recording is fixed: the microphone permission `device:os.mic` has been added, which Zepp does not document anywhere. A recording error is now shown in detail.

Only the node and the watch are needed: A7BB, `rnsd` and Sideband are **not needed**.

Windows:
- **window 1** — node console, later the file receiving program;
- **window 3** — build and installation.

Working directory: the project root. Stop programs only with **Ctrl+C**, leave the node console with **Ctrl+]**.

## A. Firmware

**A1.** If the firmware from `TEST-PLAN-0.10.0.md` has not been installed yet, do steps A1–B3 there: build, flashing, checking `VOICE` by hand. If it is already installed, skip this.

## B. Watch: installation

**B1.** If the app is open on the watch in scheduled-check mode, leave it with "Exit". **Phone:** Bluetooth on. **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install. If Zepp or the watch asks for microphone access, allow it. **Phone:** Bluetooth off, **window 3:** `cd ..`.

**B2. Watch:** fully restart the watch: hold the lower button for 5 s → "Restart". Reticulim Watch → "Pair" → "Search" → "RNode Reticulim". Wait for "Online".

## C. Recording

**C1. Watch:** gear → "Voice: test" → "Record (up to 10 s)". If the watch asks for microphone permission, allow it and tap "Record" again. Speak in a normal voice, for example count to ten in Russian. Expected:
- the line `Recording: N s of 10`, the seconds run;
- after 10 s the recording stops by itself: `Recorded: … bytes, 10.0 s`.

If instead there is `Error: …`, send the whole text; it is detailed now.

**C2.** "Play the recording". Expected: your voice is audible, `Recording: playing` → `Recording: played`.

## D. Sending to the node

**D1. Window 1:** leave the node console: **Ctrl+]**. Then, in the same window:
```
.venv-rnode/bin/python firmware/host/voice_capture.py
```
Expected: `listening on /dev/cu.usbmodem…; record and send on the watch (Ctrl+C ends)`.

**D2. Watch:** "Send to the node". Expected:
- **watch:** `Sending: … of … bytes`, at the end `Sent … bytes in … s: … KB/s, CRC …`;
- **window 1:**
  - `node: … ok; here: …` and `OK: saved …/firmware/.build/voice/voice-….bin`;
  - `Zepp recording (opus_demo framing …): N packets …`, the lines `frames: …` and `duration … s, … kbit/s`;
  - `Ogg Opus to listen to: ….ogg`.

  If the Mac has ffmpeg, also `WAV: …` and three lines `through Codec2 …`; otherwise a hint that I will make them.

**D3.** Repeat C1 and D2 once more, with a different phrase. **Window 1:** Ctrl+C.

**D4. Window 1:** `bash firmware/t114-console.sh`, then:
```
RNS
RING
```
Expected: `RUNNING`, `flash_errors=0`. Ctrl+] to leave.

## What to send back

- C1: the size of the recording or the error text.
- D2: the time and speed of sending, the whole output of window 1 starting with `listening on`.
- You do not need to send the files: from `firmware/.build/voice/` I will make a `.wav` and versions through Codec2 2400, 1200 and 700C, so that you can hear your voice the way Sideband will receive it.
