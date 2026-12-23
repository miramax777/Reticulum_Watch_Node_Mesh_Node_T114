# Test plan: Reticulim Watch 0.12.1 (fixes after 0.12.0)

What we test:
1. **Too short a hold.** Instead of the red "Error: empty file": "Too short — hold longer" on the conversation bar, in the app's language. A voice message shorter than 1 s is not sent.
2. **Watch volume in the journal.** When a recording is played back, the journal records the volume the watch itself reports.

No firmware change is needed; the node keeps the firmware from `TEST-PLAN-0.12.0.md`. Needed: the node and the watch. A7BB, `rnsd` and Sideband are not needed.

## A. Installation

**A1.** If the app is open in the scheduled-check mode, leave it with "Exit".
- **Phone:** Bluetooth on.
- **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install.
- **Phone:** Bluetooth off.
- **Window 3:** `cd ..`.

**A2. Watch:** restart (bottom button 5 s → "Restart"), open Reticulim Watch, wait for "Online". If the installation erased the node, the main screen shows "No node": gear → "Device pairing" → "Search" → "RNode Reticulim".

If there are no conversations on the watch after the installation, open any one through "Contacts" or send the node a text from Sideband, as in D3 of plan 0.12.0.

## B. Too short

**B1. Watch:** in a conversation hold "Reply" for about a second and let go right after the vibration.
Expected: "Too short — hold longer" on the bottom bar for a couple of seconds, then "Reply" again. No red error screen, no voice message in the conversation.

**B2.** Repeat, holding for about one and a half seconds. Expected: the same.

**B3.** Hold and speak for 3–4 seconds. Expected: the review screen, as in 0.12.0.

## C. Volume

**C1. Watch:** on the review screen press "Listen" and listen to the end.

**C2. Watch:** gear → "Journal". Find the entry `Voice: watch volume N %` and write down the number.

**C3. Watch:** go back to the conversation and press "Cancel" on the review screen (or send it, if you like).

## What to send back

- B1–B3: what was on the bar and whether the review screen appeared.
- C2: the number from `Voice: watch volume N %`.
