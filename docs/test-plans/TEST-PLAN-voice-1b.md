# Test plan: voice, step 1b — the node transcodes the watch's recording itself

What we test:
1. The node receives the recording from the watch, turns it into Codec2 2400 with filter chain E ("robotic but clear") by itself and sends it to Sideband with the `VOICESEND` command.
2. Also the fixes from step 1a:
   - the first try after a reboot goes without `no link`;
   - the `VOICETEST` test recording is quieter and without rasp.

The watch is not reinstalled: you need the same version 0.10.2 with "Voice: test". Phone: Bluetooth off.

**Rerun after the fix (21.12, evening).** In the first run the node printed `# VOICE FAILED: a packet length outside the file or above 1275`. The cause is in the watch's recording: one packet (42 bytes at offset 26853) has no 8-byte header. The other 505 packets are intact; this was checked against the Opus check value that the watch writes next to each packet. Now the node and `voice_capture.py` find the next header, and the packet without a header is decoded as an ordinary one. Your recording `voice-20261221-192751.bin` was transcoded in full on the Mac: 506 packets, 10.12 s.

No need to repeat `fetch-deps.sh`. Start with A4: build, then flash, then sections B–D.

Windows:
- **window 1** — node console; during the recording, the file receiving program;
- **window 2** — `rnsd` with A7BB;
- **window 3** — build and helper commands.

You also need Sideband on the Mac, as in step 1a.

Working directory: the project root. Stop programs only with **Ctrl+C**; leave the node console with **Ctrl+]**.

The addresses are real; you can paste them as they are:
- **Sideband (Mac):** `bb295188792e7180ab77f94e95d56a60`;
- **node:** `6f447b7c1e8c27fd259e5ed03a848add`.

## A. Preparation

**A1. Window 3.**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer|voice_capture" | grep -v grep
```
Expected: nothing. If something is left, close it: `kill` and the process number from the second column.

**A2. Window 3** — new libraries (Opus and Codec2):
```
sh firmware/fetch-deps.sh
```
Expected: at the end the line `OK: Reticulum dependencies at pinned commits in .build/sketchbook/libraries`. The first time about 45 MB is downloaded; this takes a minute or two.

**A3. Window 3** (optional, about 2 minutes) — checks on the Mac:
```
sh firmware/test-host.sh
```
Expected:
- among the lines there is `OK: voice transcoding, all checks`;
- no lines with `FAIL`;
- the script ends without an error.

**A4.** Only the node is connected over USB. **Window 3:**
```
bash firmware/build-t114.sh
```
Expected:
- the lines `building the codec library (arm): Opus v1.5.2, Codec2 1.2.0` and `OK: 143 codec sources …` (the library is rebuilt once, because the build script changed);
- the line `Library ReticulimCodecs has been declared precompiled` — this is normal;
- no `warning`;
- at the end `OK: … app range [0x26000, 0xb29…)`. In the sandbox it was 0xB2900, 2249 blocks.

**A5. Window 1.**
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
Expected: a normal boot. Then:
```
RNS
```
Expected: the reply to `RNS` contains the word RUNNING. Save this reply in full; it is needed to compare memory.

**A6. Watch:** open Reticulim Watch. Expected: "Online".

## B. Recording and transcoding on the node

**B1. Window 1:** note the node's port from the first line of the console: `--- Miniterm on /dev/cu.usbmodem…`. Press Ctrl+], then:
```
.venv-rnode/bin/python firmware/host/voice_capture.py
```
Expected: `listening on …`.

If A7BB is connected too, the script answers `give the node's one with --port`. Then give the node's port; a space is needed between `--port` and the port:
```
.venv-rnode/bin/python firmware/host/voice_capture.py --port /dev/cu.usbmodem<node port>
```

**B2. Watch:** gear → "Voice: test" → "Record (up to 10 s)". Speak in a normal voice for 8–10 seconds, for example "Radio check, one, two, three, how do you read me?".

**B3. Watch:** "Send to the node". Expected in **window 1**, in order:
1. `# VOICE BEGIN …`, then `OK: saved …/voice-….bin` and the file breakdown: `Zepp recording … packets`. If the watch lost a header again, before that there is the line `framing: a packet without its header at offset … : taken as a packet`. There must be no `format not recognised` line.
2. `# VOICE KEPT … bytes: transcoding to Codec2 2400`.
3. A few seconds later — `# VOICE READY … s, … frames, … bytes of Codec2 2400 in … ms; packets … (no header …, bad 0, wrong range 0), …`.
4. Then `OK: the node's Codec2 2400 saved …-node.c2 (… frames, … s)`.

Send the whole `# VOICE READY` line. If instead of it there is `# VOICE NOT KEPT …` or `# VOICE FAILED …`, send that line.

**B4. Window 1:** Ctrl+C.

## C. Sending to Sideband

**C1.** Connect A7BB. **Window 3:** `ls /dev/cu.usbmodem*` — the new port is A7BB. **Window 2:**
```
.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodem<A7BB port>
```
Wait for `Started rnsd` and start Sideband. **Do not press Announce in Sideband yet:** this is how the first-try fix is tested.

**C2. Window 1.**
```
bash firmware/t114-console.sh
```
Then:
```
VOICESEND bb295188792e7180ab77f94e95d56a60
```
Expected:
- at once `ACK VOICESEND` and the message number;
- then one of two variants:
  - the node already knows the path: at once `# LXMF LINK opening a link to=bb295188… (try 1)`;
  - no path: `# LXMF LINK no path for to=bb295188… yet: path requested, again in 30 s`, then `opening a link … (try 1)`. If `opening` has not appeared within a minute, press Announce in Sideband.
- `link up: … as a resource` and `delivered id=… over the link after … ms, try 1`;
- there must be no `no link` line.

**C3. Sideband:** open the conversation with the node and play the new voice message. Expected: your phrase from B2. The voice sounds "robotic", like variant E; the words are intelligible, no rasp.

Write how it sounds compared with the E files and whether there are unintelligible parts.

**C4. Window 1.**
```
VOICETEST bb295188792e7180ab77f94e95d56a60
```
Expected: `ACK VOICETEST …`, then `delivered …`. In Sideband, the phrase "Reticulim voice test. One, two, three, four.", quieter than before and without rasp from start to end.

## D. Check

**D1. Window 1.**
```
RNS
RADIO
RING
```
Expected:
- the reply to `RNS` contains the word RUNNING;
- the reply to `RADIO` has `tx_fail=0`;
- the reply to `RING` has `flash_errors=0`.

## E. Rerun: speed and a new test phrase (21.12, late evening)

Sections A–D are passed, and you approved how `VOICESEND` sounds. The audio processing is unchanged. This is what changed:
- **speed:** Codec2 is built with `-O2` and the fast FFTs from CMSIS-DSP, the audio processing also with `-O2`. In the first run 10 s of recording took 13.7 s to transcode. The READY line now shows how much time went to Opus, Codec2, the filters and to Reticulum itself between chunks;
- **memory:** Codec2 takes 12 KB from the heap instead of 31.5 KB, and about 10 KB of stack instead of 14;
- **`VOICETEST`:** a new phrase "Reticulim voice test. One, two, three, four. The quick brown fox jumps over the lazy dog." It now went through the same processing as your voice on the node;
- **`voice_capture.py`:** the `VOICEDUMP` request now reaches the node. Before, it got stuck in the node's input line, and the next command answered `ERR INVALID`, like your first `VOICESEND`.

What must be running: `rnsd` with A7BB (window 2) and Sideband, as in C1.

**E1. Window 3:**
```
bash firmware/build-t114.sh
```
Expected:
- the lines `building the codec library (arm): Opus v1.5.2, Codec2 1.2.0` and `OK: 143 codec sources …`;
- no `warning`;
- at the end `OK: … app range [0x26000, …)`. On the Mac it was 0xB2600 (2246 blocks), in the sandbox 0xB6200: the builds differ in housekeeping data, the code is the same — I compared the image with the Mac one.

**E2. Window 1.** If the console is open, Ctrl+]. Then:
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
Expected: a normal boot. Note the port from the first line `--- Miniterm on /dev/cu.usbmodem…`.

**E3. Window 1:** Ctrl+], then (the port is from E2, with a space between `--port` and the port):
```
.venv-rnode/bin/python firmware/host/voice_capture.py --port /dev/cu.usbmodem<node port>
```
**Watch:** "Voice: test" → "Record (up to 10 s)", 8–10 seconds of speech → "Send to the node".

Expected:
- `# VOICE READY … in … ms (Opus …, Codec2 …, filters …, Reticulum between …); …`;
- then `OK: the node's Codec2 2400 saved …-node.c2 (… frames, … s)`.

Send the whole `# VOICE READY` line. Then Ctrl+C.

**E4. Window 1:**
```
bash firmware/t114-console.sh
```
Then:
```
VOICESEND bb295188792e7180ab77f94e95d56a60
```
Expected: `ACK VOICESEND …`, then `delivered …`. In Sideband it sounds the same as in C3.

**E5. Window 1:**
```
VOICETEST bb295188792e7180ab77f94e95d56a60
```
Expected: `ACK VOICETEST …`, then `delivered …`. In Sideband, the new long phrase. It should now be as intelligible as `VOICESEND`.

**E6. Window 1:**
```
RNS
```
Expected: the reply to `RNS` contains the word RUNNING. Send the whole reply: it has `stack_free` after transcoding.

## Wrap-up

1. **Sideband:** close it.
2. **Window 2:** Ctrl+C.
3. **Window 1:** Ctrl+] (leave the node console).
4. **Only after that, window 3:**
   ```
   ps aux | grep -E "rnsd|[Ss]ideband|lora_peer|voice_capture" | grep -v grep
   ```
   Expected: nothing.

## What to send back

- The `RNS` reply from A5 and from D1.
- The `# VOICE READY` line from B3, or the `NOT KEPT` / `FAILED` line.
- The window 1 log from C2 and C4.
- How the voice message sounds in Sideband (C3).

You do not need to send the files themselves (`.bin` and `-node.c2` in `firmware/.build/voice/`): I will read them and compare the node's result with a transcoding of the same file on the Mac.
