# Test plan: Reticulim Watch 0.9.1 (addition to 0.9.0)

Only the watch changes; the firmware is the same as in `TEST-PLAN-0.9.0.md`.
- **If 0.9.0 has not been tested yet:** install 0.9.1 right away (step A1), go through `TEST-PLAN-0.9.0.md` from step C2, then this plan from step B.
- **If 0.9.0 is already tested:** this plan is enough.

What must be running:
- **window 1** — node console (`bash firmware/t114-console.sh`);
- **window 2** — `rnsd` with A7BB;
- Sideband on the Mac with "Fixed Location", as in D1 of the 0.9.0 plan;
- **window 3** — for installation.

## A. Installation

**A1.** If the app is open on the watch in scheduled-check mode, leave it with "Exit". **Phone:** Bluetooth on. **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install. **Phone:** Bluetooth off, **window 3:** `cd ..`.

**A2. Watch:** fully restart the watch: hold the bottom button for 5 s → "Restart". Reticulim Watch → "Pair" → "Search" → "RNode Reticulim". Wait for "Online".

**A3.** From **Sideband**, send `hello`. **Watch:** open the chat, set the alias `Mac`. **Sideband:** "Telemetry" → "Send Now": `Mac` gets a position.

## B. The watch GPS switch

**B1. Watch:** gear → "My position" → "Watch GPS". Expected: the warning says that the app switches the watch GPS on by itself only on "Where" and "Radar".

**B2. Watch:** the `Mac` chat → the position button (`◎ …`). Expected:
- `No own position: the watch GPS is looking for satellites` (or already the distance, if there is a fix);
- the button "Switch off the watch GPS".

**B3.** Press "Switch off the watch GPS". Expected:
- `No own position: the watch GPS is off`;
- the button "Switch on the watch GPS".

**B4.** "Radar", swipe back, leave the chat and enter "Where" again. Expected: the watch GPS is still off, the button "Switch on the watch GPS".

**B5.** Press "Switch on the watch GPS". Expected: the satellite search again, then the distance and the arrow.

**B6.** Restore the source: "My position" → "Node GPS" (when the node has a fix).

## C. Long press on a chat

**C1. Watch:** on the main screen, press the `Mac` row and keep your finger still for about a second. Expected:
- the question `Clear the chat history with Mac?` opened;
- below it, `Messages on the watch: N. They are deleted from the watch only; …`;
- the buttons "Clear" and "Cancel".

**C2.** Press "Cancel". Expected: the main screen, the `Mac` chat with its messages as before.

**C3.** Drag your finger over the `Mac` row, scrolling the list. Expected: the question does not appear, the chat does not open.

**C4.** An ordinary short press on `Mac`. Expected: the chat opened, as before. Go back.

**C5.** Long press on `Mac` again → "Clear". Expected:
- the main screen, `Mac` is in place, without the last message;
- in the chat, `No messages yet`;
- the position button in the chat is still there.

**C6.** From **Sideband**, send `after clearing`. Expected: the message arrived in the empty `Mac` chat with a card, as usual.

## Wrap-up

1. **Sideband:** close it.
2. **Window 2:** Ctrl+C.
3. **Window 1:** Ctrl+] (leave the node console).
4. **Only after that, window 3:**
   ```
   ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
   ```
   Expected: nothing.

## What to send back

- Whether the long-press duration (about 0.6 s) is comfortable and whether there was a light vibration with it.
- Whether the question appeared while scrolling (C3).
- B3–B5: whether the watch GPS switches off and stays off.
