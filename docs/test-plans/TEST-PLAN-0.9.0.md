# Test plan: firmware of 20 Dec + Reticulim Watch 0.9.0

What we test:
1. Screen off is a pause, not an exit: when the screen comes on, the app is still there.
2. The node receives positions from Sideband (`LOC`, `!LOC`, `ASKLOC`).
3. Positions are visible on the watch: the main screen, the chat, the "Where" screen with the arrow and compass, "Radar".
4. The settings have the "My position" choice.

Windows:
- **window 1** — node console;
- **window 2** — `rnsd` with A7BB;
- **window 3** — helper commands.

You also need Sideband on the Mac and the watch. Working directory: the project root. Stop programs only with **Ctrl+C**; leave the node console with **Ctrl+]**.

The addresses are real; you can paste them as they are:
- **Sideband (Mac):** `bb295188792e7180ab77f94e95d56a60`;
- **node:** `6f447b7c1e8c27fd259e5ed03a848add`.

## A. Preparation

**A1. Window 3.**
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
```
Expected: nothing.

**A2.** Only the node is connected over USB. Put it by a window (a GPS fix is needed).

## B. Firmware

**B1. Window 3.**
```
bash firmware/build-t114.sh
```
Expected: `OK: … app range [0x26000, 0x951…)`. In the sandbox it was 0x95100, 1777 blocks.

**B2. Window 1.**
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
Expected: a normal boot.

**B3. Window 1.**
```
LOC
GPS
```
Expected:
- `LOC 0` — no positions from others yet;
- `GPS on …` — wait for `fix=1` (repeat `GPS`). The line with `fix=1` contains `lat=…` and `lon=…`: this is the node's position; you will need it in D1.

**B4.** Connect A7BB. **Window 3:** `ls /dev/cu.usbmodem*` — the new port is A7BB. **Window 2:**
```
.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodem<A7BB port>
```
Wait for `Started rnsd`, start Sideband.

## C. Watch: installation

**C1.** If the app is open on the watch in scheduled-check mode, leave it with "Exit". **Phone:** Bluetooth on. **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install. If Zepp or the watch asks for access to location or the compass, allow it. **Phone:** Bluetooth off, **window 3:** `cd ..`.

**C2. Watch:** fully restart the watch: hold the bottom button for 5 s → "Restart". Open Reticulim Watch → "Pair" → "Search" → "RNode Reticulim". Wait for "Online".

**C3.** From **Sideband**, send `hello` to the node. **Watch:** open this chat, set the alias `Mac`, go back to the main screen.

## D. Position from Sideband

**D1. Sideband → Telemetry** (left menu):
- "Enable telemetry" — on;
- among the sensors, "Location" — on;
- "Fixed Location" — on;
- "Latitude, longitude" — the node's latitude from B3 **plus 0.009** and the same longitude, separated by a comma: this is a point about 1 km north of the node;
- "Telemetry Collector LXMF Address" — `6f447b7c1e8c27fd259e5ed03a848add`.

**D2. Sideband:** in the same section press "Send Now". Expected:
- **window 1:**
  - `# LXMF IN from=bb295188… … telemetry only, no inbox record, proof sent position lat=… lon=…`;
  - then `# BLE EVENT !LOC bb295188792e7180ab77f94e95d56a60`;
- **watch:** no vibration, no card. The `Mac` row on the main screen shows `… · ◎ 1 km N`;
- **window 1:** `LOC` → `LOC 1`; `LOC 0` → a line with `bb295188…` and the coordinates.

The distance may drift a little along with the node's fix: `990 m N` or `1 km N` is normal; further on, the plan says "1 km".

If Sideband answers that nothing new was sent (the telemetry has not changed), change the latitude slightly and press "Send Now" again.

**D3. Watch:** open the `Mac` chat. Expected: at the bottom, the button `◎ 1 km N · …`. There is **no** telemetry-only message in the chat.

## E. The "Where" screen

**E1. Watch:** press the button `◎ 1 km N · …`. Expected:
- the title `Mac`;
- in large type, `1 km N`;
- an arrow in the circle, the letter "N" next to the circle;
- below, the precision and the time of the position;
- the line `My position: Node GPS, … ago`;
- if the compass is not calibrated, `Compass not calibrated: north is up`, and the arrow points up.

**E2. Compass.** Calibrate the watch compass (the system "Compass" app, figure-eight movements). Go back to Reticulim Watch on "Where". Slowly turn around with the watch in front of you. Expected:
- the arrow always points to true north: the point is set north of the node;
- the letter "N" moves around the circle together with the arrow;
- there is no compass hint.

Report how smoothly the arrow turns and whether there is a noticeable lag.

**E3. "Radar".** On "Where", press "Radar". Expected:
- three circles, a dot in the centre (you), the orange dot `Mac` on the north side;
- below the circle, `Outer ring: 2 km` (or `1 km` if the distance is slightly under 1 km);
- below that, the row `Mac` with `1 km N · …`.

Turn around: the `Mac` dot should stay on the side of true north. Tap the dot or the row and "Where" opens. Swipe right goes back.

## F. Position request

**F1. Sideband:** open the conversation with the node (`6f447b7c…`), and in the conversation menu switch on "Allow Requests". In "Telemetry", change the latitude in "Fixed Location" to the node's latitude **plus 0.018** (about 2 km north).

**F2. Watch:** "Where" for `Mac` → "Ask for the position". Expected:
- **watch:** `Request sent. It is answered if their Sideband…`;
- **window 1:** `# LXMF OUT … a telemetry request`, then Sideband's reply: `# LXMF IN from=bb295188… … telemetry only, no inbox record …` and `!LOC`;
- **watch:** on "Where", `2 km N`.

Report how many seconds passed from the press to `2 km N`.

## G. My position

**G1. Watch:** gear → "My position: Node GPS". Expected:
- an explanation;
- the button `• Node GPS` — the node has a fresh fix;
- the button `Watch GPS` and an orange warning about the battery.

**G2. Window 1:** `SET gps=0`. **Watch:** leave "My position" and enter it again. Expected: the "Node GPS" button is gone; instead there is `The node GPS is not available now: the node GPS is off.`

**G3. Watch:** press "Watch GPS". Open the `Mac` chat → the position button. Expected:
- first `No own position: the watch GPS is looking for satellites`;
- by a window or outdoors, after a while, the distance and the arrow, `My position: Watch GPS, …`.

Report how long you waited for the fix.

**G4.** Restore: **window 1:** `SET gps=1`; **watch:** "My position" → wait for "Node GPS" → select it.

## H. Screen off — pause

**H1. Watch:** "Battery mode" → "Scheduled check", "Check every: 1 min". Go back to the main screen.

**H2.** Cover the watch with your palm. Expected: **window 1:** `# BLE DISCONNECTED`. After 5 s raise your wrist or touch the screen. Expected:
- the Reticulim Watch main screen **stays**, no watch face;
- the title `Connecting to node…` → `Online`.

**H3.** Open the `Mac` chat, cover the watch with your palm and wait 30 s (the watch has time to close the app). Turn the screen on. Expected: Reticulim Watch opened, and directly in the `Mac` chat, not on the watch face.

**H4.** On the main screen, let the screen go off by itself. After 1 min the watch wakes up for a check, then the screen goes off again. Turn the screen on. Expected: Reticulim Watch on the main screen, `Online`. There must never be "Offline" without attempts to connect.

**H5. "Economy".** "Battery mode" → "Economy". Repeat H2 and H3. Expected: the same.

**H6. Exit.** Swipe right on the main screen → "Exit". Wait 2 min, turn the screen on. Expected: the watch face; no checks.

**H7.** Open the app, set "Battery mode" back to "Always online".

## I. Regression

**I1. Window 1.**
```
RNS
RADIO
RING
```
Expected: `RUNNING`, `tx_fail=0`, `flash_errors=0`.

**I2.** From **Sideband**, send an ordinary message `test`. Expected: it is in the `Mac` chat with a card, as before.

## Wrap-up

1. **Sideband:** in "Telemetry" you can switch off "Fixed Location" and "Enable telemetry"; close Sideband.
2. **Window 2:** Ctrl+C.
3. **Window 1:** Ctrl+] (leave the node console).
4. **Only after that, window 3:**
   ```
   ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
   ```
   Expected: nothing.

## What to send back

- The window 1 log.
- What the watch showed in D2, E1, E3, F2: the distance and the compass point.
- Whether the arrow turns with the compass and points north (E2).
- The reply time for the position request (F2) and the watch GPS fix time (G3).
- H2–H5: whether there was even once a watch face instead of the app, or "Offline" without attempts to connect.
- Photos of "Where" and "Radar", if something looks wrong.
