# Test plan: Reticulim Watch 0.8.4

Only the watch changes; no need to reflash the node firmware.

Windows:
- **window 1** — the node console;
- **window 2** — `rnsd` with A7BB;
- **window 3** — helper commands.

You also need Sideband on the Mac and the watch. Directory: the project root. Stop programs only with **Ctrl+C**.

## A. Preparation

**A1. Window 3.**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
```
Expected: empty.

**A2.** Only the node is connected to the Mac. **Window 1:**
```
bash firmware/t114-console.sh
```

**A3.** Connect A7BB. **Window 3:** `ls /dev/cu.usbmodem*` — the new port is A7BB. **Window 2:**
```
.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodem<A7BB port>
```
Wait for `Started rnsd`, start Sideband and press Announce in it.

## B. Installation

**B1. Phone:** Bluetooth on. **Window 3:**
```
cd watch && npm run preview:app
```
QR in Zepp, install, **phone:** Bluetooth off, **window 3:** `cd ..`.

The pairing goes through without a code; set the alias `Mac` for Sideband again.

## C. Chat

**C1. Sideband:** send a long text (from F7 of plan 0.7.0) and 8–10 short messages. **Watch:** chat "Mac".

**C2. The corner** is bigger now. Collapse and expand the text, tapping different spots of the bubble's bottom right corner.

**C3. Scrolling.** Scroll the chat up and down several times, starting and ending the movement on the "Reply" bar and next to it. Expected: the keyboard does not open. Dragging the bar up still slides out the panel. A calm tap on "Reply" (without scrolling) opens the keyboard.

## D. Sound

**D1. Watch:** Settings → "Battery mode" → "Sound on a message". Taps cycle through "off → click → watch sound → off". Set "click". Below it is the button "Test the click": tap it. The line under the button shows what happened:
- "playing, volume N" and the click is audible: the sound works;
- "playing, volume N" but silence: the player thinks it is playing; report the number N;
- "not played: …": report what follows the colon.

**D2.** Set "watch sound". Main screen. **Sideband:** a message. Expected: our full-screen card, the sound and vibration of a watch notification, a notification icon at the bottom for a second.

Keep whichever sound is more convenient.

## E. Scheduled check and exit

**E1. Watch:** "Battery mode" → "Scheduled check" → "Check every: 1 min". Go back to the app's main screen and **do not exit**: let the screen go off by itself or cover the watch with your palm.

**E2. Sideband:** send `test 6`. Expected within 1–2 min:
- the watch wakes up;
- the app's main screen;
- a card with vibration and sound;
- after 10 s the card goes away, **the main screen stays** until the screen goes off by itself;
- after that, checks once a minute again.

**E3.** One minute without messages: the watch wakes up on the app's main screen and stays on it until the screen goes off. No dropping out to the watch face.

**E4. Exit.** In the app, on the main screen, swipe right or press the watch button. Expected: the question "Leave Reticulim Watch?":
- "Cancel": back to the main screen;
- "Exit": the app closes, and there are **no more** checks. Wait 2–3 minutes: the watch does not wake up by itself.

**E5. Keep in background.** Open the app, exit → "Keep in background". Expected: the watch face, and a minute later the watch wakes up again with a check.

**E6.** Open the app, exit → "Exit". If the question did not appear (the watch button exited at once), wait 2–3 minutes: the watch must not wake up. Report which button it was and what happened.

**E7.** Switch back to "Always online".

## F. Regression

**F1. Window 1.**
```
RNS
RADIO
RING
```
Expected: `RUNNING`, `tx_fail=0`, `flash_errors=0`.

## Wrap-up

1. **Sideband:** close it.
2. **Window 2:** Ctrl+C.
3. **Window 1:** Ctrl+] (leaves the node console).
4. **Only after that, window 3:**
   ```
   ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
   ```
   Expected: empty.

## What to send back

- The window 1 log.
- The click status line from D1.
- What happened in E2–E6: whether the watch woke up after "Exit", whether the question appeared when you pressed the button.
