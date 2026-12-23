# Test plan: Reticulim Watch 0.8.8

Only the watch changes; the firmware is not touched. What is tested:
- the title with the connection state and running dots;
- unread counters on the chats;
- vibration when it is switched on;
- the click test is gone.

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

**B2. Watch:** fully restart the watch: hold the lower button for 5 s → "Restart".

## C. Title

**C1. Watch:** open Reticulim Watch. Expected: at the top, instead of "Reticulim Watch", the red text **"No node"** without dots. The person icon and the gear are in place.

**C2. Watch:** "Pair" → "Search" → "RNode Reticulim". If the watch shows a code, confirm as usual: on the watch and with the USER button on the node. Go back to the main screen. Expected:
- while connecting — the yellow text **"Connecting to node"**, the dots appear one by one: `.` → `..` → `...` → no dots, in a loop;
- then, for a second — the green **"Reading data"** with the same dots;
- then the green **"Online"** without dots.

If C2 went too fast and you could not see the texts, C4 will check this.

**C3. Watch:** gear → "Disconnect", go back to the main screen. Expected: the red **"Offline"** without dots. **Window 1:** `# BLE DISCONNECTED`.

**C4. Watch:** gear → "Connect", go back to the main screen at once. Expected: the same sequence as in C2: "Connecting to node" (yellow, dots) → "Reading data" (green, dots) → "Online".

**C5.** Check whether "Connecting to node..." with three dots fits entirely and whether the text runs into the person icon.

## D. Unread counters

Sideband has no alias now: the installation erased the watch settings, so Sideband is a stranger for now.

**D1.** The watch is on the main screen. From **Sideband**, send two messages to the node (`6f447b7c1e8c27fd259e5ed03a848add`), one after the other: `count 1`, `count 2`. Expected:
- **window 1:** for each, `# LXMF IN … stored`, then `# BLE COMMAND`;
- **watch:** for each, "Reading data..." for a moment, a message card;
- **watch** after the cards: the Sideband row (`bb295188…` or the name from the announce) has a **grey** oval badge **"2"** instead of a dot.

The person icon has **no** orange dot: the messages are from a stranger.

**D2. Watch:** open this chat and set the alias `Mac`. Go back to the main screen (swipe right). Expected: the `Mac` row has no badge: everything is read.

**D3.** From **Sideband**, send three messages: `one`, `two`, `three`. Expected on the main screen:
- the `Mac` row has an **orange** badge with a number: "1" → "2" → "3";
- the person icon has an orange dot, as before.

**D4. Watch:** person icon → "Contacts". Expected: `Mac` has the same orange badge "3". Go back.

**D5. Watch:** open the `Mac` chat, go back to the main screen. Expected: `Mac` has no badge, the person icon has no orange dot.

The badge "99+" (more than 99 unread) is checked by a test on the computer; we do not check it on the watch.

## E. Notification settings

**E1. Watch:** gear → "Battery mode". Tap "Vibrate on a message: on". Expected: it became "off", **no** vibration.

**E2.** Tap it again. Expected: it became "on", the watch **vibrates briefly**.

**E3.** Scroll down. Expected: the "Test the click" button and the line with its result are **gone**. "Sound on a message", "Popup" and "Popup style" are in place.

**E4.** "Sound on a message: click". Go back to the main screen, send `click` from **Sideband**. Expected: a card, vibration and a click, `Mac` has the badge "1".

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
- Whether the running dots are visible in C2 and C4 and whether the text fits (C5).
- The numbers in the badges (D1, D3, D4) and whether the badge disappears after reading (D2, D5).
- Whether there was vibration only when switching it on (E1, E2).
- A photo of the main screen with a badge, if something looks wrong.
