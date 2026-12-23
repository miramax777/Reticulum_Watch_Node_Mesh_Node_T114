# Test plan: voice messages, step 0 — firmware of 21 Dec + Reticulim Watch 0.10.0

What we find out:
1. Which sound formats the watch can play.
2. What file the watch voice recorder writes: its size and format.
3. How fast the file goes from the watch to the node.

Based on the results, I will choose how the node will transcode the voice into Codec2 for Sideband and back.

Only the node and the watch are needed: A7BB, `rnsd` and Sideband are **not needed**.

Windows:
- **window 1** — node console, later the file receiving program;
- **window 3** — build and installation.

Working directory: the project root. Stop programs only with **Ctrl+C**, leave the node console with **Ctrl+]**.

## A. Preparation

**A1. Window 3.**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
```
Expected: empty.

**A2.** **Only the node** is connected over USB (disconnect A7BB): then the receiving program finds its port by itself.

## B. Firmware

**B1. Window 3.**
```
bash firmware/build-t114.sh
```
Expected: `OK: … app range [0x26000, 0x956…)`. In the sandbox it was 0x95600, 1782 blocks.

**B2. Window 1.**
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
Expected: a normal boot.

**B3. Window 1** — checking the commands by hand, one line at a time:
```
VOICE BEGIN 3
VOICE 0 MTIz
VOICE END 884863d2
```
Expected:
- after the first: `# VOICE BEGIN 3` and `ACK VOICE BEGIN`;
- after the second: `# VOICE 0 MTIz` and `ACK VOICE 3`;
- after the third: `# VOICE END 3 884863d2 ok` and `ACK VOICE END 3 884863d2`.

## C. Watch: installation

**C1.** If the app is open on the watch in scheduled-check mode, leave it with "Exit". **Phone:** Bluetooth on. **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install. If Zepp or the watch asks for microphone access, allow it. **Phone:** Bluetooth off, **window 3:** `cd ..`.

**C2. Watch:** fully restart the watch: hold the lower button for 5 s → "Restart". Reticulim Watch → "Pair" → "Search" → "RNode Reticulim". Wait for "Online".

## D. What the watch can play

**D1. Watch:** gear → "Voice: test". Scroll to "What the watch plays". Press each button in turn and listen to the end:
- `MP3 8 kHz`, `MP3 16 kHz`, `MP3 24 kHz`, `MP3 32 kHz`;
- `Ogg Opus 16 kHz`;
- `Codec2 1200`, `Codec2 700C`, `Codec2 2400`;
- `MP3 16 kHz from memory`.

After a press, a line appears under the heading "What the watch plays": `…: playing`, `…: played` or `…: does not play (…)`.

For each button, write down:
- whether the phrase "Reticulim voice test. One, two, three, four." is audible;
- what the line says.

For the three Codec2 ones, also how intelligible the speech is.

## E. Recording on the watch

**E1. Watch:** at the top of "Voice: test", tap "Record (up to 10 s)" and speak in a normal voice, for example count to ten in Russian. Expected:
- the line `Recording: N s of 10`, the seconds run;
- after 10 s the recording stops by itself: `Recorded: … bytes, 10.0 s`.

If `Error: …` appears, report the text.

**E2.** Tap "Play the recording". Expected: your voice is audible, the line `Recording: playing` → `Recording: played`.

## F. Sending to the node

**F1. Window 1:** leave the node console: **Ctrl+]**. Then, in the same window:
```
.venv-rnode/bin/python firmware/host/voice_capture.py
```
Expected: `listening on /dev/cu.usbmodem…; record and send on the watch (Ctrl+C ends)`.

**F2. Watch:** tap "Send to the node". Expected:
- **watch:** `Sending: … of … bytes`, the numbers grow;
- at the end, `Sent … bytes in … s: … KB/s, CRC …`;
- **window 1:**
  - `# VOICE BEGIN …`, then the progress lines `… / … bytes`;
  - `node: … bytes crc … ok; here: … bytes crc …`;
  - `OK: saved …/firmware/.build/voice/voice-….bin`;
  - the format analysis: the lines `size …`, `first bytes …` and then whatever could be found out.

**F3.** Repeat E1 and F2 once more — window 1 will get a second file. **Window 1:** Ctrl+C.

**F4. Window 1:** `bash firmware/t114-console.sh`, then:
```
RNS
RING
```
Expected: `RUNNING`, `flash_errors=0`.

## Wrap-up

**Window 1:** Ctrl+] (leave the node console).

## What to send back

- D1: which buttons play and how the three Codec2 variants sound.
- E1: the size of the recording.
- F2: the time and speed of sending from the watch.
- The whole output of window 1 from F2 and F3 (starting with `listening on`).

You do not need to send the files themselves: they are in `firmware/.build/voice/`, and I will read them from there.
