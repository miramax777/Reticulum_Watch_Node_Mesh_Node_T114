# Test plan: voice messages in chats — firmware of 22 Dec + Reticulim Watch 0.12.0

What we test (your decisions of 22 Dec):
1. **Recording by holding "Reply".** A short tap works as before: the keyboard. A hold records while you keep your finger down (up to 10 s).
2. **Review screen:** "Listen", "Send", "Record again", "Cancel".
3. **Sending.** The watch hands the recording to the node; the node transcodes it itself and sends it to the contact. After the handover the watch can be switched off; the node finishes without it.
4. **Voice message bubble** in the conversation: a tap plays your recording; below it, the state: "uploading N %", "sent", "delivered".
5. **Not delivered within 10 minutes**: "not delivered" and a "Retry voice message" button.
6. **Speed without "Test Bluetooth".** After reinstalling, the watch by itself sends the recording in 244-byte writes without response.

Needed: the node, the watch, A7BB and Sideband on the Mac.

Windows:
- **window 1** — the node console (the whole test);
- **window 2** — `rnsd` with A7BB;
- **window 3** — build, installation, checks.

Working directory: the project root. Stop programs only with **Ctrl+C**; leave the node console with **Ctrl+]**.

The addresses are the real ones:
- **Sideband (Mac):** `bb295188792e7180ab77f94e95d56a60`;
- **node:** `6f447b7c1e8c27fd259e5ed03a848add`.

## A. Preparation

**A1. Window 3:**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer|voice_capture" | grep -v grep
```
Expected: empty. If anything is left: `kill` and the process number from the second column.

## B. Firmware

**B1.** Only the node is connected over USB. **Window 3:**
```
bash firmware/build-t114.sh
```
Expected: no `warning` at all; at the end `OK: … app range [0x26000, …)`. In the sandbox it was 0xB7C00; on the Mac it is usually smaller.

**B2. Window 1:**
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
Expected: the line `BOOT ready ble=1 …`. Leave the console open until the end of the test.

## C. Watch

**C1.** If the app is open in the scheduled-check mode, leave it with "Exit".
- **Phone:** Bluetooth on.
- **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install.
- **Phone:** Bluetooth off.
- **Window 3:** `cd ..`.

**C2. Watch:** restart (bottom button 5 s → "Restart"). If the installation erased the selected node ("No node" on the main screen): gear → "Device pairing" → "Search" → "RNode Reticulim"; there will be no comparison code, the bond is still on the watch. Wait for "Online".

## D. Sideband

**D1.** Connect A7BB with a second cable. **Window 3:**
```
ls /dev/cu.usbmodem*
```
Expected: two ports. The node's port is the one from the first line of window 1 (`--- Miniterm on /dev/cu.usbmodem…`, last time 11401); the other one is A7BB (last time 11101).

**D2. Window 2** (a space between `--port` and the port; if A7BB is on another port now, put that one in):
```
.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodem11101
```
Wait for `Started rnsd`, then start Sideband.

**D3. Sideband:** open the conversation with the node `6f447b7c1e8c27fd259e5ed03a848add` and send it the text "Hello".
Expected:
- **window 1:** a line about a received LXMF message;
- **watch:** a conversation with this sender and the text "Hello" appears on the main screen.

This gives the watch a conversation with Sideband: after reinstalling, there are no chats on the watch.

## E. Voice message

**E1. Watch:** open this conversation. Press "Reply" and **hold**. After half a second the bar at the bottom turns red: first "● Starting the microphone…", then a short vibration and "● Recording 0 s — let go". After the vibration say a phrase of about five seconds and lift your finger.

Expected: the "Voice message" screen with the text `Voice for …: 5.… s, … KB` and the buttons "Listen", "Send", "Record again", "Cancel".

**E2.** "Listen": your phrase plays, the button is called "Stop". Press "Stop".

**E3.** "Record again": a new recording starts at once: `… recording N s of 10` and the "Stop" button. Say a different phrase, press "Stop". Expected: the review screen again, with the new length.

**E4.** "Send". Expected:
- **watch:** the conversation again; at the bottom the bubble `▶ Voice N s`, below it the time and `uploading N %`, after 10–15 s `sent`, later `delivered`;
- **window 1**, in order:
  - `# VOICE BEGIN …`, `# VOICE KEPT …`;
  - a line that begins with `# BLE REPLY ACK VOICE END`;
  - the line `# VOICE BLE …`, ending in `write requests 0` and `commands` with a number. This means the watch took writes without response by itself, without "Test Bluetooth";
  - `# VOICE TO id=…: complete, transcoding, then it goes`;
  - `# VOICE READY …`;
  - `# VOICE TO id=…: on its way`;
  - lines `# LXMF LINK …` and at the end `delivered id=…`;
  - `# BLE EVENT !DLV …` with the same id.
- **Sideband:** a new voice message in the conversation. Listen to it: it is the phrase from E3 and sounds as before ("robotic, but intelligible").

**E5. Watch:** tap the bubble `▶ Voice …`. Expected: your recording plays, the bubble shows `■`. Tap again: the sound stops, `▶` again.

**E6. Finishing with the watch disconnected.** Record and send one more voice message (E1, then "Send"). As soon as `sent` appears below the bubble, leave the app: swipe right on the main screen → "Exit". Wait a minute and open the app again.
Expected:
- **window 1:** while the app is closed, the node gets to `delivered id=…` by itself;
- **watch:** after "Online", `delivered` below this bubble. The watch found this out by itself with the `VOICESTATE` command, which shows in window 1 as `# BLE COMMAND VOICESTATE …`.

## F. Not delivered and "Retry"

**F1. Sideband:** quit the program completely. Leave `rnsd` in window 2 alone.

**F2. Watch:** record and send a voice message (E1, then "Send"). Expected: `sent` below the bubble.

**F3.** Wait 10–15 minutes; the watch screen may go off.
Expected:
- **window 1:** `# LXMF LINK …` attempts, then a `# LXMF LINK id=…` line containing `given up`. If the watch is connected at that moment, also `# BLE EVENT !NDLV …` with the same id;
- **watch** (after waking up, if the screen went off): `not delivered` below the bubble, and under it the "Retry voice message" button. If the event came while the watch was away, it learns this on connecting, through `VOICESTATE`.

**F4.** Start Sideband again and wait a minute. **Watch:** "Retry voice message".
Expected: again `uploading N %` → `sent` → `delivered`; this voice message appears in Sideband.

## G. Small things

**G1. Too short.** Hold "Reply" and let go right after the vibration. Expected: "Too short — hold longer" on the bar for a couple of seconds; no voice message in the conversation.

**G2. Short tap.** Tap "Reply" and let go at once. Expected: the text keyboard, as before. Leave it with a swipe right.

## Wrap-up

1. **Sideband:** quit.
2. **Window 2:** Ctrl+C.
3. **Window 1:** Ctrl+].
4. **Only after that, window 3:**
   ```
   ps aux | grep -E "rnsd|[Ss]ideband|lora_peer|voice_capture" | grep -v grep
   ```
   Expected: empty.

## What to send back

- E1–E3: whether recording by holding worked; how the bar behaved; whether the start of the phrase got lost.
- E4: the window 1 lines from `# VOICE BEGIN` to `!DLV`; how the voice message sounds in Sideband.
- E6: whether the watch showed `delivered` after you opened the app again.
- F3: how many minutes passed until `not delivered`, the lines with `given up` and `!NDLV`; F4: whether it arrived after "Retry".
- G1, G2: whether it works as written.
- What is awkward: the hold duration, the labels, the buttons on the review screen.
