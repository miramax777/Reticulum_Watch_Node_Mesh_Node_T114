# Test plan: firmware of 16 Dec (evening) + Reticulim Watch 0.8.1

Same windows: **window 1** — the node console, **window 2** — `rnsd` with A7BB, **window 3** — helper commands. You also need Sideband on the Mac and the watch. Directory: the project root. Stop things only with **Ctrl+C**; leave the node console with **Ctrl+]**.

The addresses in the commands are the real ones, from your log of 16 Dec:
- **Sideband (Mac):** `bb295188792e7180ab77f94e95d56a60`;
- **node:** `6f447b7c1e8c27fd259e5ed03a848add`.

You can paste them as they are.

## A. Preparation

**A1. Window 3.**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
```
Expected: empty.

**A2.** Only the node is connected over USB.

## B. Firmware

**B1. Window 3.**
```
bash firmware/build-t114.sh
```
Expected: `OK: … app range [0x26000, 0x93…)`. In the sandbox it was 0x93D00, 1757 blocks.

**B2. Window 1.**
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
Press Reset twice. Expected: a normal boot.

**B3. The skipped check. Window 1:**
```
FAULT HARD
```
The node reboots, the console closes. **Window 1:**
```
PORT=/dev/cu.usbmodem11101 bash firmware/t114-console.sh
```
Expected: `(HardFault)` and `BOOT SAFE MODE`. Then one Reset and the console with the same command: a normal boot.

## C. Radio and Sideband

**C1.** Connect A7BB. **Window 2:**
```
.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodem<A7BB port>
```
The A7BB port is the one that appears in `ls /dev/cu.usbmodem*` after you connect it. Wait for `Started rnsd`, start Sideband and press Announce in it. Put the node by the window: **window 1** `GPS` → `fix=1`.

## D. Beacon in the console

**D1. Window 1.**
```
BEACON
```
Expected: the line now has `tel=…` (about 53) and `share=0`.

**D2. Window 1.**
```
BEACON ADD bb295188792e7180ab77f94e95d56a60
```
Expected: `n=1 … share=3 …` (with your 3 % and a 10 min interval), a pulse, `beacon sent`, `beacon proved`.

**D3. Airtime shortage. Window 1**, one after the other:
```
BEACON SET interval=60
SET sf=12
```
Expected: `BEACON … interval=60 …`, then the line `CONFIG … sf=12 …`. During this step the link to Sideband is lost: A7BB stays on SF7.

Within a minute, expected in window 1: `# BEACON pulse skipped: the airtime allows no recipient at this interval`. Check:
```
BEACON
```
Expected: `max=0`, `share=` above 50. Put it back as it was:
```
SET sf=7
BEACON SET interval=600
```

**D4. Estimate without a fix. Node:** Reset. **Window 1:** `PORT=/dev/cu.usbmodem11101 bash firmware/t114-console.sh`, then **right away, before the fix**:
```
BEACON
```
Expected: `msg_ms` about 469, as with a fix. Before the correction it was 401 without a fix.

**D5. Window 1.**
```
BEACON DEL bb295188792e7180ab77f94e95d56a60
```
Expected: `n=0`.

## E. Watch 0.8.1

**E1. Phone:** Bluetooth on. **Window 3:**
```
cd watch && npm run preview:app
```
QR in Zepp, install, **phone:** Bluetooth off, **window 3:** `cd ..`. Installing again wipes the settings and chats: set up the pairing (no code) and the alias `Mac` for Sideband as in E3 and F2 of the previous plan.

## F. Chat

**F1. Watch:** open the chat "Mac". Expected:
- at the bottom, a full-width bar in the skin colour, "Reply", with a short line at the top and three dots on the right;
- no more buttons at the end of the conversation.

Tap "Reply": the reply keyboard opens at once. Swipe right: back to the chat.

**F2. Watch:** tap the three dots. Expected: the panel "Reply / Contact card / Back" slides up from the bottom. Swipe right: the panel closes, you are in the chat. Now drag your finger up the bar from the bottom: the panel opens this way too. "Contact card" → the card. Swipe → chat, three dots → "Back" → main screen.

**F3. Watch:** in the chat, tap the name "Mac" in the header. Expected: nothing happens. The GPS icon on the right works.

**F4. Sideband:** send a long text (as in F7 of the previous plan). **Watch:** the message has a green corner at the bottom right, the last visible line ends with "…". Tap the corner: the whole text. Again: collapsed. The "Reply" bar stays in place at the bottom all the time.

**F5. Watch:** the GPS icon (with a fix). In the menu: "Send telemetry once", "Start GPS beacon", "Switch GPS off", "Back". There is **no** item "GPS beacon · Settings".

## G. New message notifications

**G1. Watch on the main screen. Sideband:** send `card`. Expected: vibration and a large dark card in the middle of the screen (the name in large type, the text, "Tap to open"), 6 s. Tapping it opens the chat. Send another one and swipe the card right: it closes, and the main screen stays.

**G2. Watch:** Settings → "Battery mode" → "Sound on a message: off". Expected: a click right away, as a test, and the line reads "on". **Sideband:** a message → a click and vibration. If there is no click (sound off on the watch or volume at zero), check the volume in the watch settings.

**G3. Watch:** "Popup style: large" → tap it, it becomes "system". The watch may ask for permission to show notifications: allow it. Main screen. **Sideband:** a message. Expected: a system notification of the watch instead of our card. Report whether it appeared on top of the open app. Then switch back to the style you liked better.

## H. Beacon on the watch

**H1. Watch:** chat "Mac" → GPS → "Start GPS beacon". Then swipe to the main screen → gear → "GPS beacon". Expected: "Recipients: 1 (up to 8)", "The beacon takes 3 % of the airtime limit" (in green). "Interval: 10 min" → in the list "1 min · up to 1", nothing in red.

**H2. Warning on "Apply".** Settings → "Remote node" → "SF: 7" → "SF 12" → "Apply (1)". Expected: a red line "Beacon: the airtime suffices for 0 of 1 recipients…". Tap **"Cancel"** (not "Send"), then "Discard changes".

**H3.** "GPS beacon" → "Stop the beacon for all".

## I. Large size

**I1. Watch:** Settings → "Interface size" → "Extra large". Expected: long labels ("Battery mode: Always online", "Reopen after sleep: …") are not cut off but scroll slowly. Set a comfortable size again.

## J. Scheduled check

**J1. Watch:** "Battery mode" → "Scheduled check" → "Check every: 1 min". Go to the watch face.

**J2. Sideband:** send `test 2`. Expected within 1–2 min:
- **window 1:** `# BLE CONNECTED` … `LIST 1 …` … `DONE` … `# BLE DISCONNECTED`;
- **watch:** the screen stays dark or lights up black for a moment; the watch goes back to the **watch face**; about a second later a system notification "New message" pops up with the text "Mac: test 2".

Report whether the screen lit up, what was visible, whether the notification came and whether it is in the notification centre.

**J3.** Switch back to "Always online": this stops the alarm. Otherwise the watch will open the app every minute.

## K. Regression

**K1. Window 1.**
```
RNS
RADIO
RING
```
Expected: `RUNNING`, `tx_fail=0`, `flash_errors=0`.

## Wrap-up

Close Sideband, **window 2** Ctrl+C, **window 1** Ctrl+], **window 3:**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
```
Expected: empty.

## What to send back

The window 1 log and answers on G3 and J2: where the notification appeared and whether the screen lit up. For F1–F4 and G1, photos if something looks wrong. Nobody has seen these parts on the watch yet.
