# Test plan: firmware of 16 Dec (beacon) + Reticulim Watch 0.8.0

The windows are the same as in `TEST-PLAN-0.7.0.md`:

| Window | What is there |
|---|---|
| **Window 1** | Node console |
| **Window 2** | `rnsd` with A7BB |
| **Window 3** | Auxiliary commands |

You will also need Sideband on the Mac and the watch. The directory in all terminals is the project root. Stop programs only with **Ctrl+C** (not Ctrl+Z); to exit the node console, use **Ctrl+]**.

Where the Sideband address is needed, the plan says **SB**. This is not an example: put in your own address, which step C3 will show.

---

## A. Preparation

**A1. Window 3.**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
```
Expected: empty. If something is left: Ctrl+C in its window or `kill -9 <PID>`.

**A2.** Only the node is connected over USB; A7BB is not connected yet.

## B. Flashing

**B1. Window 3.**
```
bash firmware/build-t114.sh
```
Expected at the end: `OK: … UF2 blocks, app range [0x26000, 0x93…)`. In the sandbox it was 1754 blocks, up to 0x93A00.

**B2. Window 1.**
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
When prompted, press Reset twice. Expected: a normal boot without `BOOT SAFE MODE`.

**B3. The fault checks skipped on 15 Dec. Window 1.**
```
FAULT THROW
```
The node reboots. **Window 1:** `bash firmware/t114-console.sh`. Expected in the report: `(uncaught exception)`, `BOOT last_fault task=loop type=St13runtime_error what=FAULT THROW test`, `BOOT SAFE MODE`. Then **node:** Reset once, **window 1:** the console again — a normal boot. The same with `FAULT HARD`: expected `(HardFault)`.

## C. Radio and Sideband

**C1.** Connect A7BB. **Window 3:** `ls /dev/cu.usbmodem*` — the new port is A7BB. **Window 2:**
```
.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodem<A7BB port>
```
Wait for `Started rnsd`.

**C2.** Start Sideband. Put the node by a window and wait for a fix: in **window 1** `GPS` must show `GPS on fix=1 …`. The fix sets the node clock by itself; there is no need to enter `TIME`.

**C3. Sideband:** Announce. **Window 1:**
```
HEARD 0
```
Expected: `HEARD 0 1 <address> …`. This address is **SB**.

## D. Beacon from the console

**D1. Window 1.**
```
BEACON
```
Expected: `BEACON n=0 interval=600 still=1 max=… caps=…,…,… msg_ms=… next=- gps=fix pulses=0 sent=0 proved=0 last=0/0`. Write down `caps` (how many recipients the airtime allows at 1, 2, 5, 10, 15, 30, 60 min) and `msg_ms` (the airtime of one message, expected 450–650).

**D2. Window 1.**
```
BEACON ADD SB
```
Expected:
- the reply `BEACON n=1 … SB`;
- `# BEACON pulse (new recipient): 1 recipient(s), telemetry … bytes`;
- `# LXMF OUT beacon sent to SB (1 of 1), … bytes`;
- after 1–3 s `# LXMF OUT beacon proved by SB after … ms`.

**Sideband:** no new message and no notification, but the node's point on the map has been updated. Check: the "route with a marker" icon in the chat with the node shows a fresh time.

**D3. "Pause while not moving". Window 1.**
```
BEACON SET interval=60
```
If the first number in `caps` is 0, expected `ERR AIRTIME 0`: then take `interval=120` or `300`. Otherwise, `BEACON … interval=60`. The node is standing still, so from then on every interval prints `# BEACON pulse skipped: not moving`. The sixth time, `# BEACON pulse (interval)` goes out: this is the "I am online" sign.

**D4. Window 1.**
```
BEACON SET still=0
```
From the next interval on, every pulse goes out (`# BEACON pulse (interval)`, `beacon sent`, `beacon proved`). Then return to the calm mode:
```
BEACON SET interval=600 still=1
```

**D5. Persistence. Node:** Reset, **window 1:** the console again.
```
BEACON
```
Expected: `n=1 interval=600 still=1 … SB`; the list was kept.

**D6. Window 1.**
```
BEACON DEL SB
BEACON
```
Expected: `n=0`.

## E. Installing watch 0.8.0

**E1. Phone:** switch Bluetooth on. **Window 3:**
```
cd watch && npm run preview:app
```
QR code in Zepp, wait for the installation, then **phone:** switch Bluetooth off, **window 3:** `cd ..`. The app list on the watch now shows "Reticulim Watch". Installing wipes the settings, aliases and chats. The "Reticulum Client GATT" app can be removed from the watch.

**E2. Watch:** open the app. Expected: the title "Reticulim Watch" with a **red R**, below it "No node paired…" and the "Pair" button.

**E3. Watch:** "Pair" → "Search" → "RNode Reticulim". There will be no code. Expected: "Paired: …", **a "Back" button at the bottom left** (not "Main screen"). "Back" leads to the settings. The first line there is "RNode Reticulim · secured", under it "Disconnect". Swipe right: on the main screen **the whole label is green**.

## F. Main screen, contacts, chat

**F1. Watch on the main screen. Sideband:** send the node `test 5`. Expected:
- the **watch** vibrates;
- at the top, for 5 s, a popup with the name from the Sideband announce and the text "test 5";
- in the list, a line with this name, with a **grey** dot and "wrote: 1 · just now".

Tap the popup (or the line): the chat opens.

**F2. Watch:** "Contact card" → "Set alias" → `Mac` → "Done" → swipe (chat) → swipe (main). Expected: "Mac" in the list, under it "… ago · test 5", no dot.

**F3. Watch:** the "person" icon. Expected: "Mac" in the list, at the bottom the "Nearby" section with announces (Sideband with "… · hops: 1"). Swipe right — back to the main screen.

**F4. The header does not scroll away. Sideband:** send 6–8 short messages in a row. **Watch:** open "Mac". Expected:
- the chat opens **at the bottom**, the last message is visible;
- when scrolling up, **"Mac" and the GPS icon stay in place**.

If the chat opened at the top or well below the end, report it: the scroll direction of the container on the watch has not been verified.

**F5. Sideband:** the long text from step F7 of the previous plan. **Watch** (chat open): the new message appeared at the bottom, no popup over it. Tap "Show all…" — the whole text, with "Collapse" at the end. Tap "Collapse" — 11 lines again.

**F6. Careless swipe.** In the chat, swipe right several times quickly and sloppily, including diagonally. Expected: the main screen is fine, nothing has shifted up. In 0.7.0 this caused a hang.

## G. GPS menu and the beacon from the watch

**G1. Watch:** the "Mac" chat → GPS icon. If the GPS is off, a warning appears → "Switch GPS on" → wait for "GPS: position found". Then "Send telemetry once" → "Send". Expected:
- **window 1:** `# BLE COMMAND SENDLOC SB hex:f09f938d20d09fd0bed0b7d0b8d186d0b8d18f`, then `ACK STORED`, `!DLV`;
- **Sideband:** **a visible message "📍 Позиция" ("📍 Position")** with a notification, a point on the map;
- **watch:** "◎ Position sent · delivered".

**G2. Watch:** GPS icon → "Start GPS beacon". Expected:
- **window 1:** `# BLE COMMAND BEACON ADD SB`, `# BEACON pulse (new recipient)`, `beacon sent`, `beacon proved`;
- **watch:** "Beacon on: every 10 min" and "Stop beacon";
- **Sideband:** no new message.

**G3. Watch:** "GPS beacon · Settings". Expected:
- "Recipients: 1 (up to N)", the line "Mac" ("tap to remove");
- "Interval: 10 min", "Pause while not moving: on", "Next in …", "One message ≈ … ms of airtime", "Send now", "Stop the beacon for all".

Tap "Interval: 10 min": a list "1 min · up to …" … "60 min · up to …"; the numbers match `caps` from D1. Pick an interval that shows "up to 0", if there is one: expected "The airtime allows only 0 …". Then pick "10 min".

**G4. Watch:** "Send now". **Window 1:** `# BEACON pulse (now)`, `beacon sent`, `beacon proved`. **Watch:** the beacon screen updates every 5 s; after 5–10 s, expected "Last pulse: 1 of 1 arrived".

**G5. Beacon without the watch. Watch:** leave the app (swipe right on the main screen). Wait 10–12 min. **Window 1:** `# BEACON pulse (interval)` or `# BEACON pulse skipped: not moving`. The node works on its own; the watch app is closed.

**G6. Watch:** open the app → settings → "GPS beacon" → "Stop the beacon for all". Expected: "Recipients: 0". **Window 1:** `BEACON` → `n=0`.

## H. Interface size and labels

**H1. Watch:** Settings → "Interface size: Normal" → "Large". Look at the settings, the main screen, the chat and the keyboard ("Reply"): everything is larger, the keys are taller, the keyboard scrolls. Then the same with "Extra large". Long button labels are cut off with an ellipsis — this is expected. Set back whichever size is more comfortable.

**H2. Watch:** Settings → "Telemetry". Expected: the line "Node temperature: …".

## I. Battery mode

**I1. Economy.** Watch: Settings → "Battery mode" → "Economy". Lower your arm and wait for the screen to go off. After 10 s, **window 1:** `# BLE DISCONNECTED`. **Sideband:** send `while the watch sleeps`. **Window 1:** `INBOX` → `INBOX 1`. Open the app by hand. Expected: it connects, the message is in the "Mac" chat, `INBOX` → `INBOX 0`.

**I2.** "Reopen after sleep: on". Let the screen go off, wait 15 s, raise your arm. Expected: Reticulim Watch opens, not the watch face.

**I3. Scheduled check (experiment).** "Scheduled check" → "Check every: 5 min" → tap until it shows "1 min". Leave the app to the watch face. **Sideband:** send `schedule check`. Within 1–2 min:
- **window 1:** `# BLE CONNECTED` … `LIST` … `DONE` … `# BLE DISCONNECTED`;
- **watch:** a system notification "New message" with the text "Mac: schedule check" and a vibration.

Write down whether the screen lit up during the check and whether another app that was open at that time was interrupted. After that, set "Always online" back: this stops the alarm.

**I4.** "Vibrate on a message: off", "Popup: off". **Sideband:** a message. Expected: no vibration and no popup, only the orange dot. Then switch them back on.

## J. Regression

**J1. Watch:** Settings → "Remote node". Drag the power slider with a finger. Expected: the slider moves, and the list does not scroll at the same time. If the list moves, report it: the container scrolling cannot be locked, so the sliders will have to change. Then "Discard changes".

**J2. Window 1.**
```
RNS
RADIO
RING
```
Expected: `RUNNING`, `tx_fail=0`, `flash_errors=0`.

## Finishing up

1. **Sideband:** close.
2. **Window 2:** Ctrl+C.
3. **Window 1:** Ctrl+].
4. **Window 3:**
   ```
   ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
   ```
   Expected: empty.

## What to send back

- The whole window 1 log (as last time).
- For F4, G3, H1, I3: photos of the watch if something looks wrong. Nobody has seen these parts on the watch yet: container scrolling, large sizes, launch by alarm.
- Answers to the questions from I3: whether the screen lit up, whether the other app was interrupted, whether the notification arrived.
