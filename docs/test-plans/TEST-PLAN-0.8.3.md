# Test plan: Reticulim Watch 0.8.3

Only the watch changes; the node firmware stays the one of 19 Dec (no need to reflash).

Windows:
- **window 1** — the node console;
- **window 2** — `rnsd` with A7BB;
- **window 3** — helper commands.

You also need Sideband on the Mac and the watch. Directory: the project root. Stop programs only with **Ctrl+C**.

Sideband address: `bb295188792e7180ab77f94e95d56a60`.

## A. Preparation

**A1. Window 3.**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
```
Expected: empty.

**A2.** Only the node is connected to the Mac. **Window 1** (console only, no flashing):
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

## C. The corner

**C1. Sideband:** send a long text (from F7 of plan 0.7.0). **Watch:** chat "Mac".

**C2.** Tap the triangle: the text expanded, the arrow points up. Tap again: **the text collapsed**, the arrow points down. Repeat 3–4 times.

## D. The panel

**D1.** Pull the panel up from the bottom. If you tap a button immediately, less than half a second after the panel has settled, the tap does not work. This is on purpose, so that the finger that pulled the panel does not trigger anything.

**D2.** Close the panel with a swipe down, starting **on each button in turn**: "Reply", "Contact card", "Back", each 2–3 times. Expected: the panel slides away, you stay in the chat, nothing opens.

**D3.** Open the panel and calmly tap each button. Expected:
- "Reply": the keyboard;
- "Contact card": the card;
- "Back": the main screen.

Report if some tap does not work the first time.

**D4.** Scroll a long chat and drag your finger across the "Earlier (N)" buttons and across the corner. Expected: nothing gets tapped.

## E. Scheduled check

**E1. Watch:** Settings → "Battery mode" → "Scheduled check" → "Check every: 1 min". Check that it shows "Sound on a message: on" and "Vibrate on a message: on". Go to the watch face.

**E2. Sideband:** send `test 4`. Expected within 1–2 min:
- **watch:**
  - the grey system start screen;
  - then the app's main screen;
  - a few seconds later a full-screen card with "Mac" and the text, vibration and a click;
  - after 10 s, if you do not touch it, the watch face;
- **window 1:** connect, `LIST 1`, `DONE`, disconnect.

**E3.** Wait for the next check without messages (another minute). Expected: the main screen for 2–4 s, then straight to the watch face, no card.

**E4. Sideband:** send `test 5`. When the card appears, tap "Open". Expected: the chat "Mac" opens, the app **stays** open and does not go to the watch face after 10 s.

**E5. Watch** (in the open app): "Battery mode" → "Always online". This stops the checks.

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
- On D2: how many of all the swipes opened something.
- On D3: whether the buttons work the first time.
- On E2–E4: what was on the screen and for how many seconds.
