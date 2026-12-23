# Test plan: Reticulim Watch 0.8.10

Only the watch changes; the firmware is not touched. What is tested: a message that arrives a moment before the watch turns the screen off can be read. The screen stays on for 15 s more instead of going off right after the card.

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

**B2. Watch:** fully restart the watch: hold the lower button for 5 s → "Restart". Open Reticulim Watch → "Pair" → "Search" → "RNode Reticulim". Wait for "Online".

**B3.** From **Sideband**, send `hello` to the node (`6f447b7c1e8c27fd259e5ed03a848add`). **Watch:** open this chat and set the alias `Mac`.

## C. Scheduled-check mode

**C1. Watch:** gear → "Battery mode":
- "Scheduled check";
- "Check every: 1 min";
- "Sound on a message: click";
- "Popup style: full screen".

Go back to the main screen.

**C2. Find out the watch screen timeout.** Touch the screen one last time and, without moving your hand, count the seconds until the screen goes off by itself. Write this number down — from here on it is **T**. After this the app will go to the watch face: that is how it should be.

**C3. Watch:** open Reticulim Watch, wait for "Online". **Sideband:** type `before sleep`, but do not send it.

**C4.** Touch the watch screen one last time. After **T − 3** seconds, press "Send" in **Sideband**. Do not move the hand with the watch. Expected:
- **window 1:** `# LXMF IN … stored`, then `# BLE COMMAND`;
- **watch:** the card `before sleep`, a click, vibration — and the screen does **not go off**;
- the card stays for 10 s, then the main screen with the badge "1" at `Mac`;
- the screen goes off by itself no earlier than 15 s after the card appeared;
- then **window 1:** `# BLE DISCONNECTED`, the watch is on the watch face.

Time it and report how many seconds the screen stayed on after the card appeared.

**C5. Palm.** Open the app, wait for "Online". Send `palm` from **Sideband**. As soon as the card appears, cover the watch with your palm. Expected:
- the screen goes off at once;
- **window 1:** `# BLE DISCONNECTED`;
- raise your hand: the watch face, not the app.

**C6. Touches.** Open the app, send `touches` from **Sideband**. After the card, open the `Mac` chat and scroll it for 30–40 s. Expected: while you touch the screen, it does not go off. Stop touching: the screen goes off after about **T**, but no earlier than 15 s after the card.

## D. Economy mode

**D1. Watch:** "Battery mode" → "Economy". Main screen.

**D2.** Repeat C4 with the text `economy`. Expected: the same. A card, a click, the screen stays on for at least 15 s after the card. When the screen goes off, **window 1:** `# BLE DISCONNECTED`.

## E. "Always online"

**E1. Watch:** open the app, "Battery mode" → "Always online". Send `always` from **Sideband**. Expected: as before — a card, the screen does not go off at all, the connection stays.

## F. Regression

**F1. Window 1.**
```
RNS
RADIO
RING
```
Expected: `RUNNING`, `tx_fail=0`, `flash_errors=0`.

## Wrap-up

1. **Watch:** in "Battery mode", choose the mode you will use the app in.
2. **Sideband:** close.
3. **Window 2:** Ctrl+C.
4. **Window 1:** Ctrl+] (leave the node console).
5. **Only after that, window 3:**
   ```
   ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
   ```
   Expected: empty.

## What to send back

- The log of window 1.
- **T** from C2 and how many seconds the screen stayed on after the card in C4 and D2.
- Whether the screen went off at once from the palm (C5).
- Whether the screen went off while you were scrolling the chat (C6).
