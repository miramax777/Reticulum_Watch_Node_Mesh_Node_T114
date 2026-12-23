# Test plan: Reticulim Watch 0.8.9

Only the watch changes; the firmware is not touched. What is tested is the exit question in all modes: a swipe right on the main screen and the upper button no longer throw you out of the app at once.

Windows:
- **window 1** — node console;
- **window 3** — helper commands.

`rnsd` and Sideband are not needed for this test. Working directory: the project root. Stop programs only with **Ctrl+C**.

## A. Preparation

**A1.** The node is connected to the Mac. **Window 1:** `bash firmware/t114-console.sh`.

## B. Installation

**B1.** If the app is open on the watch in scheduled-check mode, leave it with "Exit". **Phone:** Bluetooth on. **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install, **phone:** Bluetooth off, **window 3:** `cd ..`.

**B2. Watch:** fully restart the watch: hold the lower button for 5 s → "Restart". Open Reticulim Watch → "Pair" → "Search" → "RNode Reticulim". Wait for "Online" in the title.

The installation erased the settings, so the mode is now "Always online". Check: gear → "Battery mode", "• Always online" is marked. Go back to the main screen with a swipe right.

## C. "Always online"

**C1. Watch:** on the main screen, swipe right. Expected:
- the question "Leave Reticulim Watch? Messages wait on the node: the watch fetches them next time you open the app.";
- the buttons "Exit" and "Cancel", **no** "Keep in background" button;
- **window 1:** no `# BLE DISCONNECTED`.

**C2.** Tap "Cancel". Expected: the main screen, "Online".

**C3.** Swipe right again → the question. On the question, swipe right once more. Expected: the main screen, the app did not close.

**C4.** Gear → "Settings". Press the upper button of the watch. Expected: the same question. Press the upper button once more. Expected: the question stays on the screen. Tap "Cancel". Expected: "Settings" again, not the main screen.

**C5.** In "Settings", open "Language: Русский" (Russian) and swipe right. Expected: the usual step back to "Settings", without the question. Another swipe right — the main screen, also without the question.

**C6.** Swipe right → "Exit". Expected:
- **window 1:** `# BLE DISCONNECTED`;
- **watch:** the watch face.

Open the app again. Expected: "Connecting to node..." → "Online".

## D. "Economy"

**D1. Watch:** gear → "Battery mode" → "Economy". Go back to the main screen, swipe right. Expected: the same question with "Exit" / "Cancel", without "Keep in background". Tap "Cancel".

**D2.** Press the upper button → the question → "Exit". Expected: **window 1:** `# BLE DISCONNECTED`, **watch:** the watch face.

## E. "Scheduled check"

**E1. Watch:** open the app, "Battery mode" → "Scheduled check". Main screen, swipe right. Expected: as in 0.8.8 — "Scheduled checks will stop…", three buttons "Exit", "Keep in background", "Cancel". Tap "Cancel".

**E2.** Set "Battery mode" → "Always online" back.

## Wrap-up

1. **Window 1:** Ctrl+] (leave the node console).

## What to send back

- Whether the app was ever left without the question (C1–C5, D1).
- Whether "Cancel" returns to where the question was asked (C4).
- The log of window 1 for C6 and D2.
