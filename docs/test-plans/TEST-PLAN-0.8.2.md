# Test plan: firmware of 19 Dec + Reticulim Watch 0.8.2

Shorter than the previous ones: only the fixes for your notes of 19 Dec are tested.

Windows:
- **window 1** — the node console;
- **window 2** — `rnsd` with A7BB;
- **window 3** — helper commands.

You also need Sideband on the Mac and the watch. Directory: the project root. Stop programs only with **Ctrl+C**.

Sideband address: `bb295188792e7180ab77f94e95d56a60`.

## A. Firmware and radio

**A1. Window 3.**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
```
Expected: empty.

**A2.** Only the node is connected to the Mac. **Window 3:**
```
ls /dev/cu.usbmodem*
```
Note the node's port. On 19 Dec it was `/dev/cu.usbmodem1101`.

**A3. Window 3:** `bash firmware/build-t114.sh`. Expected: `OK: … app range [0x26000, 0x93…)`.

**A4. Window 1:** `bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2`, then a double Reset. Expected: a normal boot.

**A5.** Connect A7BB. **Window 3:** `ls /dev/cu.usbmodem*` — the new port is A7BB. **Window 2:**
```
.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodem<A7BB port>
```
Wait for `Started rnsd`, start Sideband and press Announce in it.

**A6. Announce time.** While the watch is not connected and the GPS has no fix, **window 1** should show the line `# RNS ANNOUNCE heard dest=bb295188…`. Then connect the watch (section B) and after that enter in **window 1:**
```
HEARD 0
```
Expected: the fourth number is the real time (around `1797…`), not `0` as on 16 Dec.

## B. Watch 0.8.2

**B1. Phone:** Bluetooth on. **Window 3:**
```
cd watch && npm run preview:app
```
QR in Zepp, install, **phone:** Bluetooth off, **window 3:** `cd ..`.

Installing again wipes the settings and chats: set up the pairing (no code) and the alias `Mac` for Sideband again. In the app list the icon is now a white cloud with an "R" on green.

## C. Speed and chat

**C1. Sideband:** send 8–10 short messages and one long one (the text from F7 of plan 0.7.0). **Watch:** open the chat "Mac". Transitions and scrolling should be noticeably faster than in 0.8.1. Compare by eye: settings → chat → back.

**C2.** At the bottom, the "Reply" bar, the label centred, no three dots. Tap: the reply keyboard; swipe right: back.

**C3. Panel.**
1. Drag the bar up: the panel "Reply / Contact card / Back" slides up quickly from the bottom.
2. Drag it down, starting on the "Back" button: the panel closes, you **stay in the chat**.
3. Open the panel again and close it with a swipe right.

**C4. Long message.** At the bottom right, a filled green triangle with a down arrow. Tap it: the text expands quickly, the arrow points up. Another tap: the text collapses. The "Reply" bar stays in place all the time.

**C5.** Scroll the chat, starting the movement on the name in the header or on the buttons: nothing should open by itself.

## D. New message

**D1. Watch:** Settings → "Battery mode". Check that it shows "Popup style: full screen", "Sound on a message: on", "Vibrate on a message: on". If the sound was on, switch it off and on again: a click should sound.

Then Settings → "Journal". Expected: the last line "Sound: volume N". If it says "Sound not played: …" instead, write down the text after the colon.

**D2. Watch on the main screen. Sideband:** send `card 0.8.2`. Expected:
- vibration and a click;
- a card taking all the space under the time: "Reticulim Watch · just now", a large name, large text, the buttons "Open" and "Close".

Check three variants, each time sending a new message from Sideband:
1. "Open": the chat opens;
2. "Close": it closes, you are on the main screen;
3. swipe right: the same as "Close".

**D3. "Popup style: system".** Send a message while the main screen is open: an icon appears at the bottom, now with the "R" cloud. Tap the icon, then "Open" in the notification: the chat "Mac" should open. Switch back to "full screen".

## E. The link comes back by itself

**E1. Watch:** the app is open, the link is up. **Node:** press Reset. Expected: the R turns red. The node boots, and within 5–20 s the watch connects by itself, the whole label is green again. In **window 1**, reopen the console after the Reset: `PORT=/dev/cu.usbmodem<node port> bash firmware/t114-console.sh`.

**E2. Watch:** Settings → "Disconnect". Wait a minute: the link does **not** come back. Leave the app and open it again: the R is red, the app does not connect. Tap Settings → "Connect": it connected.

## F. Scheduled check

**F1. Watch:** "Battery mode" → "Scheduled check" → "Check every: 1 min". Go to the watch face. Only now is the alarm set: while the app is open, there are no checks.

**F2. Sideband:** send `test 3`. Expected within 1–2 min:
- **window 1:** connect, `LIST 1`, `DONE`, disconnect;
- **watch:** the screen lights up briefly (before it was about 3 s), then a notification on the watch face with vibration and sound.

Tap the notification: it has an **"Open"** button. It should open the chat "Mac" in the app. Report how many seconds the screen was lit.

**F3. Watch** (in the app opened through "Open"): Settings → "Battery mode" → "Always online".

## G. Regression

**G1. Window 1.**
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
- How much faster it got (C1), what happened with the click (D1, the journal line), whether "Open" opened the chat (D3, F2), how long the screen was lit during the check (F2).
- Photos if the card, the corner or the panel look wrong.
