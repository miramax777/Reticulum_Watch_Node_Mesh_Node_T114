# Test plan: voice, step 1a — the node sends a voice message to Sideband over a link

What we test: the node sends a ready-made test voice recording (Codec2 2400, 1050 bytes, 3.5 s) to Sideband the same way Sideband itself does: over a link, as a resource. The watch is not needed for this test; it may stay connected.

Windows:
- **window 1** — node console;
- **window 2** — `rnsd` with A7BB;
- **window 3** — helper commands.

You also need Sideband on the Mac. Working directory: the project root. Stop programs only with **Ctrl+C**; leave the node console with **Ctrl+]**.

The addresses are real; you can paste them as they are:
- **Sideband (Mac):** `bb295188792e7180ab77f94e95d56a60`;
- **node:** `6f447b7c1e8c27fd259e5ed03a848add`.

## A. Preparation

**A1. Window 3.**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer|voice_capture" | grep -v grep
```
Expected: nothing. If `voice_capture.py` is left, close it: `kill` and the process number from the second column.

**A2.** Only the node is connected over USB. **Window 3:**
```
bash firmware/build-t114.sh
```
Expected:
- no `warning`;
- the line `OK: … app range [0x26000, 0x972…)`.

In the sandbox it was 0x97200, 1810 blocks. This is the build with the first-try fix, see section D.

**A3. Window 1.**
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
Expected: a normal boot.

**A4.** Connect A7BB. **Window 3:** `ls /dev/cu.usbmodem*` — the new port is A7BB. **Window 2:**
```
.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodem<A7BB port>
```
Wait for `Started rnsd`, start Sideband and press **Announce** in it.

## B. A voice message from the node

**B1. Window 1.**
```
VOICETEST bb295188792e7180ab77f94e95d56a60
```
Expected:
- at once `ACK VOICETEST` and the message number;
- `# LXMF LINK opening a link to=bb295188… (try 1)`;
- a few seconds later `# LXMF LINK link up: id=… try 1, message …, … bytes as a resource`;
- then `# LXMF LINK delivered id=… over the link after … ms, try 1`.

If instead there is `no identity for to=bb295188… yet: path requested`, press Announce in Sideband once more and wait up to a minute: the node retries by itself.

Report the time from the line `delivered … after … ms`.

**B2. Sideband:** open the conversation with the node. Expected: a new message without text, with a voice attachment. Tap it to play it. The phrase "Reticulim voice test. One, two, three, four." should play.

If Sideband shows an error like "Could not load Codec2", write down its text. It means that Sideband on the Mac has no Codec2 library. Then tell me how you start Sideband (the app from the .dmg or from Python), and I will tell you how to install it. The message itself has arrived anyway.

**B3. Window 1** — while a send is in progress, a second one is not accepted. Enter these in a row, one right after the other:
```
VOICETEST bb295188792e7180ab77f94e95d56a60
VOICETEST bb295188792e7180ab77f94e95d56a60
```
Expected: to the first, `ACK VOICETEST …`; to the second, `ERR BUSY`. The first one arrives, as in B1.

## C. Check

**C1. Window 1.**
```
RNS
RADIO
RING
```
Expected:
- the reply to `RNS` contains the word RUNNING;
- the reply to `RADIO` has `tx_fail=0`;
- the reply to `RING` has `flash_errors=0`.

## D. Rerun after the fix (21.12, evening)

In the first run the first try ended with `no link`, and the recording rasped. Here we check that this is gone.

What must be running: windows 1–3 as in section A. The new firmware is installed with steps A2–A3, and the node is fresh after a reboot: it has no path to Sideband yet. `rnsd` (A4) and Sideband are running. **Do not press Announce in Sideband yet.**

**D1. Window 1.**
```
VOICETEST bb295188792e7180ab77f94e95d56a60
```
Expected:
- at once `ACK VOICETEST` and the message number;
- then one of two variants:
  - the node already knows the path: at once `# LXMF LINK opening a link to=bb295188… (try 1)`;
  - no path: `# LXMF LINK no path for to=bb295188… yet: path requested, again in 30 s`, then `opening a link … (try 1)`. If `opening` has not appeared within a minute, press Announce in Sideband; it appears at once.
- `link up: … as a resource` and `delivered id=… over the link after … ms, try 1`;
- there must be no `no link` line.

Report which variant it was and the time from the `delivered` line.

**D2. Sideband:** play the new message. Expected: the same phrase, quieter than before and without rasp from start to end.

**D3 (optional, about 10 minutes). Window 1** — sending to where nobody is:
```
VOICETEST 00000000000000000000000000000001
```
Expected:
- `ACK VOICETEST …`;
- every 30 s: `no identity for to=00000000… yet: path requested, again in 30 s`;
- `opening a link` does not appear.

While it is waiting, `VOICETEST bb295188792e7180ab77f94e95d56a60` answers `ERR BUSY`.

After 10 minutes `# LXMF LINK id=…: no path to=00000000… for 600 s, given up` appears. After that `VOICETEST bb295188792e7180ab77f94e95d56a60` again answers `ACK VOICETEST` and reaches Sideband.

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

- The window 1 log.
- Whether the voice message arrived in Sideband and whether it played; on an error, its text.
- How you start Sideband on the Mac, if Codec2 was not found.
