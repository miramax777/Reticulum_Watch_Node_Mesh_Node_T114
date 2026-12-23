# Test plan: Reticulim Watch 0.8.5 / 0.8.6

Only the watch changes; we do not touch the firmware. Two places are tested: the scheduled check and the click.

**20 Dec:** 0.8.6 is installed straight away — the same 0.8.5 plus a fix for the `mstBuildProfile -> false` error. In step B1, after installing, **fully restart the watch** and only then open the app. The restart clears the Bluetooth profile left over from the previous run.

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

**A2.** Only the node is connected to the Mac. **Window 1:** `bash firmware/t114-console.sh`.

**A3.** Connect A7BB. **Window 3:** `ls /dev/cu.usbmodem*` — the new port is A7BB. **Window 2:**
```
.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodem<A7BB port>
```
Wait for `Started rnsd`, start Sideband.

## B. Installation

**B1. Phone:** Bluetooth on. **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install, **phone:** Bluetooth off, **window 3:** `cd ..`.

**B2. Watch:** fully restart the watch. After the restart open Reticulim Watch → "Pair" → "Search" → "RNode Reticulim". Expected in **window 1**: `# BLE SEC_UPDATE level=4`, then `# BLE COMMAND INFO`. The watch journal must not contain the line `mstBuildProfile -> false`.

The pairing goes through without a code; set the alias `Mac` again.

**B3.** If after the restart you still get `mstBuildProfile -> false`: in "Settings", after two attempts a red hint appears and the attempts stop. Send the watch journal and the window 1 log.

## C. The click

**C1. Watch:** Settings → "Battery mode" → "Sound on a message: click" → "Test the click". After half a second a click should be audible. The line under the button: "Click: played, volume N".

**C2.** Tap "Test the click" 2–3 more times. Expected: the same each time, no "not played".

Report whether the click is audible and what the number N is.

## D. Scheduled check

**D1. Watch:** "Battery mode":
- "Scheduled check";
- "Check every: 1 min";
- "Popup style: full screen";
- "Sound on a message": "click" if it was audible in C1, otherwise "watch sound".

Go back to the app's main screen.

**D2.** Let the screen go off by itself (or cover it with your palm). Expected: after 4 s the app closes by itself. You can see it in **window 1**: `# BLE DISCONNECTED`.

**D3. Sideband:** send `test 7`. Expected within 1–2 min:
- the watch wakes up;
- the app's main screen;
- a card with vibration and sound;
- after 10 s, the main screen again;
- the screen goes off, after 4 s `# BLE DISCONNECTED`.

**D4.** Wait another 2–3 minutes without messages. Every minute: the watch wakes up on the main screen, fetches the inbox (in window 1 `LIST 0 0`), the screen goes off, after 4 s a disconnect.

**D5. "System" popup.** "Popup style: system", main screen, let the screen go off. **Sideband:** `test 8`. Expected: at the check, instead of our card, a watch notification with sound and vibration. Switch back to "full screen".

**D6. Exit.** In the app: swipe right on the main screen (or the watch button) → "Exit". Wait 2–3 minutes: the watch does **not** wake up.

**D7.** Open the app and switch back to "Always online".

## E. Regression

**E1. Window 1.**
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
- Whether the click is audible, and the number N (C1).
- What happened in D2–D6: whether the app closed after 4 s, whether the watch woke up every minute, whether it stayed asleep after "Exit".
