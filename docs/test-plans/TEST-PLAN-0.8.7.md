# Test plan: Reticulim Watch 0.8.7

Only the watch changes; the firmware is not touched. What is tested is the scheduled check: "the screen went off, so the work with the app is over".

Windows:
- **window 1** — node console;
- **window 2** — `rnsd` with A7BB;
- **window 3** — helper commands.

You also need Sideband on the Mac and the watch. Working directory: the project root. Stop programs only with **Ctrl+C**.

## A. Preparation

**A1. Window 3.**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
```
Expected: empty.

**A2.** Only the node is connected to the Mac. **Window 1:** `bash firmware/t114-console.sh`.

**A3.** Connect A7BB. **Window 3:** `ls /dev/cu.usbmodem*` — the new port is A7BB. **Window 2:**
```
.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodem<A7BB port>
```
Wait for `Started rnsd`, start Sideband.

## B. Installation

**B1.** If the app is open on the watch in scheduled-check mode, leave it with "Exit". **Phone:** Bluetooth on. **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install, **phone:** Bluetooth off, **window 3:** `cd ..`.

**B2. Watch:** fully restart the watch: hold the lower button for 5 s → "Restart". Open Reticulim Watch → "Pair" → "Search" → "RNode Reticulim". Set the alias `Mac` again.

## C. The screen goes off — the session is over

**C1. Watch:** "Battery mode":
- "Scheduled check";
- "Check every: 1 min";
- "Popup style: full screen", "Sound: click".

Go back to the main screen.

**C2.** Note the time and cover the watch with your palm (or let the screen go off). Expected:
- **window 1:** `# BLE DISCONNECTED` at once, without a 4 s pause;
- **the watch** goes to the watch face: if you raise your hand at once, you see the watch face, not the app.

**C3.** Right after C2, send `after the screen` from **Sideband**. Expected:
- **window 1:** `# LXMF IN … stored`, but **no** `# BLE COMMAND`;
- **watch:** no click, no sound, the screen is dark.

**C4.** Exactly 1 min after C2 the watch wakes up: main screen, connecting, the card "after the screen" with a click and vibration. Report how many seconds passed from C2 to the wake-up.

**C5.** Do not touch the watch. The card goes away after 10 s, the screen goes off by itself. Expected: `# BLE DISCONNECTED` at once, and 1 min **after the screen went off**, a new check.

**C6.** During a check, tap "Open" on the card and stay in the chat for 2–3 minutes without letting the screen go off (keep touching it). Expected: all this time the watch does **not** restart the app. Then let the screen go off: a check after 1 min.

## D. System popup

**D1.** "Popup style: system", "Sound: watch sound". Main screen, cover the watch with your palm, at once send `system` from **Sideband**. Expected: nothing sounds while the screen is dark. After 1 min, a check: a watch notification with sound and vibration. After that, checks again every minute after the screen goes off — the watch does not get stuck in the app.

## E. Exit and Economy mode

**E1.** In the app: swipe right on the main screen → "Exit". Wait 2–3 minutes: the watch does not wake up.

**E2.** Open the app, "Battery mode" → "Economy". Main screen, let the screen go off. Expected: `# BLE DISCONNECTED` at once. Raise your hand and open the app: it connects and fetches the messages.

**E3.** Set "Always online" back.

## F. Regression

**F1. Window 1.**
```
RNS
RADIO
RING
```
Expected: `RUNNING`, `tx_fail=0`, `flash_errors=0`.

## Wrap-up

1. **Sideband:** close.
2. **Window 2:** Ctrl+C.
3. **Window 1:** Ctrl+] (leave the node console).
4. **Only after that, window 3:**
   ```
   ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
   ```
   Expected: empty.

## What to send back

- The log of window 1.
- The time from the screen going off to the wake-up (C4, C5).
- Whether anything was audible while the screen was dark (C3, D1).
- Whether the watch woke up while you were working in the app (C6) and after "Exit" (E1).
