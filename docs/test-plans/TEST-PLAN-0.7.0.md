# Big test plan: firmware of 15 Dec + watch 0.7.0

The test runs in blocks A–K. Each block builds on the previous one, so it is better not to change the order. If a step fails, write down the step number, copy the relevant part of window 1 and take a photo of the watch. After that you can move on to the next block if it does not depend on the broken one.

## Windows and devices

| Where | What is there |
|---|---|
| **Window 1** | Terminal on the Mac: node console (spare T114, `t114-console.sh`). All node commands are entered here. |
| **Window 2** | Terminal on the Mac: `rnsd` with A7BB (`sideband_rnsd.py`). No commands are entered here. |
| **Window 3** | Terminal on the Mac for auxiliary commands (`ps`, `ls`, `date`, build, installing on the watch). |
| **Sideband** | App on the Mac, a client of `rnsd` from window 2. |
| **Watch** | Bip 6, the Reticulim app. |
| **Phone** | Bluetooth **off** the whole time, except while installing the app on the watch (step E1). |

In all three terminals the current directory is the project root: `cd ~/Documents/ChatGPT/Reticulim`.

Programs are stopped only with **Ctrl+C**, never Ctrl+Z (Ctrl+Z only suspends the program, and it keeps holding the ports). To exit the node console (miniterm), use **Ctrl+]**.

---

## A. Preparation

**A1. Window 3.** Check that no old programs are left:
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
```
Expected: empty output. If there is something, stop the program with Ctrl+C in its window. If the window is gone or the STAT column shows `T`, run `kill -9 <PID>`.

**A2.** **Only the spare T114 (the node)** is connected to the Mac over USB. A7BB stays disconnected for now: with two boards `t114-console.sh` does not know which port to pick.

---

## B. Building and flashing the node

**B1. Window 3.**
```
bash firmware/build-t114.sh
```
Expected at the end: `OK: … UF2 blocks, app range [0x26000, 0x90…)`. In the sandbox it was 1707 blocks, ending at 0x90b00. On the Mac the image is sometimes about 1 KB larger because of file paths; this is normal.

**B2. Window 1.**
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
When the script asks, quickly press Reset on the node twice. If `cp: … Input/output error` appears, it is harmless. Expected: the console opened by itself, and the first boot line contains
`RETICULIM T114 / queue + BLE NUS L4 + RNS LoRa + LXMF + ring log + contacts + screen + GPS + events`.
There must be no `BOOT SAFE MODE` line. Below it comes `# RNS RUNNING identity=…`.

---

## C. The node alone (USB console only; radio and watch not needed)

### C1. Uncaught exception

**Window 1.**
```
FAULT THROW
```
Expected: the line `FAULT THROW: an exception nobody catches, the terminate handler resets`, then the node reboots and miniterm closes with a port error.

**Window 1** (console again):
```
bash firmware/t114-console.sh
```
Expected:
```
… previous_stage=… (uncaught exception)
BOOT last_fault terminate: an exception nobody caught, lr=0x… stage=0x…
BOOT last_fault task=loop type=St13runtime_error what=FAULT THROW test
BOOT SAFE MODE: previous boot stopped at … by uncaught exception. …
```
**Node:** press Reset once. **Window 1:** `bash firmware/t114-console.sh` again. Expected: a normal boot without `SAFE MODE`.

### C2. HardFault

The same with the command `FAULT HARD`. Expected: the line `FAULT HARD: an undefined instruction, the HardFault handler resets`. After the reboot the report must show `(HardFault)` instead of `(uncaught exception)`, and also `BOOT SAFE MODE`. Then Reset and the console again: a normal boot.

### C3. GPS and the icon on the screen

**Window 1.**
```
GPS
```
Expected: `GPS on …`: your node has had `gps=1` saved since 14 Dec, and the new default (off) only applies to a clean node.

**Window 1.**
```
SET gps=0
GPS
```
Expected: the line `CONFIG … gps=0 …`, then `GPS off`.

**Node:** briefly press USER. Expected: the settings screen for 10 s, **no GPS icon at the top right**.

**Window 1.**
```
SET gps=1
```
**Node:** briefly press USER. Expected: the label "GPS" at the top right and a yellow mark (searching for satellites).

Put the node by a window. After a fix the mark turns green: after ~20 s if there was a fix recently, or up to ~10 min on a cold start. `GPS` in window 1 shows `GPS on fix=1 lat=… lon=…`. **Do not switch the GPS off from here on**: the fix is needed in blocks G and H.

### C4. Telemetry settings `TEL`

**Window 1**, one command at a time:
```
TEL
```
Expected: `TEL prec=0 alt=1 spd=1 crs=1 bat=1 temp=0 sig=0 status=0 node=0 text=`
```
TEL prec=1 temp=1 sig=1 status=1 node=1 text=d09dd0b020d181d0b2d18fd0b7d0b8
```
Expected: `TEL prec=1 alt=1 spd=1 crs=1 bat=1 temp=1 sig=1 status=1 node=1 text=d09dd0b020d181d0b2d18fd0b7d0b8`. This is the hex of the text "На связи" ("Online").
```
TEL foo=1
```
Expected: `ERR INVALID foo=1`
```
TEL prec=3
```
Expected: `ERR INVALID prec=3`

**Node:** press Reset once. **Window 1:** `bash firmware/t114-console.sh`, then `TEL`. Expected: the same line as after the second command: the settings are kept in the ring.

### C5. Announce feed before the radio

**Window 1.**
```
HEARD
```
Expected: `HEARD 0`. After a reboot the list is empty; it lives in RAM.

### C6. Events in the USB console

**Window 1.**
```
EVENTS ON
```
Expected: `EVENTS ON`.
```
SET gps=0
```
Expected: `CONFIG …`, and half a second later the line `!GPS off`.
```
SET gps=1
```
Expected: `CONFIG …`, then `!GPS search`, and after the fix `!GPS fix`.

Leave `EVENTS` on. After a Reset they have to be switched on again.

---

## D. Radio and Sideband

**D1. Window 3.**
```
ls /dev/cu.usbmodem*
```
Note the port (this is the node). Connect A7BB over USB and run `ls /dev/cu.usbmodem*` again. The new port is A7BB. Do not touch window 1: the node console is already open on its port. If you need to open it again, use `PORT=/dev/cu.usbmodem<node port> bash firmware/t114-console.sh`.

**D2. Window 2.**
```
.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodem<A7BB port>
```
Wait for the line `Started rnsd`. If the script refused to start and printed a PID, go back to A1.

**D3. Sideband:** start it the same way as on 14 Dec (only after `Started rnsd`).

**D4.** If the GPS has already got a fix (window 1 showed the line `# GPS time set the clock`), skip this step: the node clock is already accurate. Otherwise, **window 3:**
```
echo "TIME $(date +%s)"
```
Copy the printed line in full and paste it into **window 1**. Expected: `TIME OK …`, then `# RNS ANNOUNCE sent (…)`.

**D5. Sideband:** press Announce. **Window 1**, expected:
```
# RNS ANNOUNCE heard dest=<Sideband address> aspect=lxmf.delivery hops=1 rssi=… snr=… name="<Sideband name>"
!HEARD <Sideband address>
```
From here on this address is called **SB**. Copy it into a note; it is needed in SEND and SENDLOC.

**D6. Window 1.**
```
HEARD
HEARD 0
```
Expected: `HEARD 1`, then `HEARD 0 1 <SB> <Unix time> 1 <RSSI> <SNR×4> <name hex>`. The time is not 0, RSSI about −30…−60.

**D7. Window 1.** Clear the inbox so that the watch does not pick up old messages:
```
DONE ALL
INBOX
```
Expected: `ACK DONE ALL <N>`, then `INBOX 0`.

**D8. Window 1.** Checking the delivery event `!DLV`:
```
SEND <SB> events test
```
Expected: `ACK STORED <id>`. A few seconds later `# LXMF OUT …` and `!DLV <id>` appear in window 1, and the message arrives in Sideband.

**D9. Sideband → node:** send the node ("Reticulim T114") two messages, `test 1` and `test 2`. **Window 1**, expected for each: `# LXMF IN …` and `!MSG <id> <SB>`. Then:
```
INBOX
```
Expected: `INBOX 2`. **Do not delete them**: the watch will pick them up.

---

## E. Installing watch 0.7.0 and connecting

**E1. Phone:** switch Bluetooth on. **Window 3:**
```
cd watch && npm run preview:app
```
Scan the QR code in the Zepp app (developer mode) and wait until it is installed on the watch. **Phone:** switch Bluetooth off. **Window 3:** `cd ..`.

Installing wipes the app's files: the saved node, aliases and chats. The Bluetooth bond stays.

**E2. Watch:** open Reticulim. Expected: at the top "Reticulim", the "person" icon and the gear. Below, "No node paired" and the "Pair" button.

**E3. Watch:** "Pair" → "Search" → "RNode Reticulim". Expected: no code (the bond was kept), straight away "Paired: RNode Reticulim". If a code does appear, compare it with the `# BLE COMPARE` line in window 1, confirm on the watch, hold USER for 2 s and tap "Done".

**Window 1**, expected roughly this sequence:
```
# BLE SEC_UPDATE level=4 …
# BLE COMMAND INFO
# BLE COMMAND TIME …
# BLE COMMAND EVENTS ON
# BLE REPLY EVENTS ON
# BLE COMMAND LIST
# BLE REPLY LIST 2 0 <id1> <id2>
# BLE COMMAND HEARD
# BLE COMMAND GPS
# BLE COMMAND READ <id1>
# BLE COMMAND DONE <id1>
# BLE REPLY ACK DONE <id1>
… the same for id2 …
# BLE REPLY LIST 0 0
```

**E4. Window 1.**
```
INBOX
```
Expected: `INBOX 0`. The watch picked up both messages, and the node deleted them.

**E5. Watch:** "Main screen". Expected:
- the line "RNode Reticulim · secured";
- the heading "Nearby";
- the line "<Sideband name>" with the caption "wrote: 2 · N min ago" and a **grey** dot on the right (unknown contact);
- **no orange dot** in the title.

At the bottom (scroll down), the "Disconnect" button.

---

## F. Chats

**F1. Watch:** tap "<Sideband name>". Expected:
- a chat with the bubbles "test 1" and "test 2" on the left, each with the time under it;
- **no** GPS icon at the top right;
- the buttons "Reply", "Contact card", "Back".

**F2. Watch:** "Contact card". Expected: "Announced name: …", the address on two lines (matches SB), "Set alias". Tap "Set alias", erase the name with the ← arrow and type, for example, `Mac` (the mode key switches РУС/ENG/123). Then "Done". Expected: "Alias: Mac" in the card.

**F3. Watch:** swipe right → chat. Expected: the title "Mac", a round GPS icon at the top right. Colour: blue if the GPS is searching; green if there is a fix; grey if it is off. Swipe right → main screen: "Mac" without a dot.

**F4. Watch on the main screen. Sideband:** send `test 3`. Expected within ~5 s:
- **Window 1:** `# LXMF IN …`, `# BLE EVENT !MSG <id> <SB>`, then `# BLE COMMAND LIST` … `READ` … `DONE`;
- **Watch:** an orange dot in the title and an orange dot by "Mac", the caption "wrote: 1".

**F5. Watch:** tap "Mac". Expected: "test 3" at the bottom, the page opened at the end. Swipe right: no more dots.

**F6. Reply.** **Watch:** "Mac" → "Reply". The keyboard is on РУС. Type `Да` ("Yes"): "абв" (capital letter), "3 ДЕЁЖЗ" once, pause, "2 абвг" once. Then "Done". Expected: a "Да" bubble on the right and under it "hh:mm · queued".
- **Window 1:** `# BLE COMMAND PUT <id> <SB> d094d0b0`, `# BLE REPLY ACK STORED <id>`, then `# LXMF OUT …` and `# BLE EVENT !DLV <id>`.
- **Watch:** "· delivered".
- **Sideband:** "Да" arrived.

**F7. Long message.** **Sideband:** send the text below (pasting with Cmd+V works only with the English keyboard layout). **Watch** (the Mac chat open): a bubble of 11 lines and the line "Show all…". Tap it: the whole text up to the word "конец" ("end"). **Window 1:** several `# BLE COMMAND PART <id> <offset>`.
```
Строка 01: проверка длинного сообщения на часах. Строка 02: проверка длинного сообщения на часах. Строка 03: проверка длинного сообщения на часах. Строка 04: проверка длинного сообщения на часах. Строка 05: проверка длинного сообщения на часах. Строка 06: проверка длинного сообщения на часах. Строка 07: проверка длинного сообщения на часах. Строка 08: проверка длинного сообщения на часах. Строка 09: проверка длинного сообщения на часах. Строка 10: проверка длинного сообщения на часах. конец
```

**F8. No link.** **Watch:** main screen → "Disconnect". Open "Mac". Expected: instead of "Reply", the line "Node not connected: no reply possible".

**F9. A message while the watch is disconnected. Sideband:** send `test 4`. **Window 1:** `# LXMF IN …`, and no `# BLE EVENT`. Check:
```
INBOX
```
Expected: `INBOX 1`. **Watch:** main screen → "Connect". After ~10 s an orange dot by "Mac" and "wrote: 1". **Window 1:** `INBOX` → `INBOX 0`.

**F10. Restarting the app.** **Watch:** swipe right on the main screen (exit), then open Reticulim again. Expected: "connecting…" → "secured". In the "Mac" chat all messages are in place, "Да · delivered", the alias Mac is kept.

**F11. Contacts.** **Watch:** the "person" icon on the main screen. Expected: "Contacts", the first line "Mac" with the caption "… · on the node". Tap "Mac": the chat opens. Two swipes right return to the **main screen** (not to the settings).

**F12. Feed.** **Watch** on the main screen. **Sideband:** Announce. Expected: **window 1** `# BLE EVENT !HEARD <SB>`; on the **watch**, the time by "Mac" is "just now".

---

## G. GPS from the watch

**G1. Window 1.**
```
SET gps=0
```
**Watch** (the Mac chat open): the GPS icon turns **grey** within ~1 s (event `!GPS off`). **Node:** USER — no GPS icon.

**G2. Watch:** tap the GPS icon. Expected: the warning "Switch the GPS on? The node will draw about 30 mA more…" and the buttons "Switch GPS on" and "Cancel". Tap "Cancel": back to the chat. **Window 1:** only `# BLE COMMAND GPS`, no `SET` command.

**G3. Watch:** the icon again → warning → **swipe right**. Expected: the chat; nothing was switched on.

**G4. Watch:** icon → "Switch GPS on". Expected:
- **Watch:** the menu "GPS is looking for satellites…" (in blue), after 5–10 s the line "Satellites seen: N (S dB-Hz)", updated every 5 s; the buttons "Switch GPS off" and "Back".
- **Window 1:** `# BLE COMMAND SET gps=1`, `# BLE REPLY CONFIG … gps=1 …`, `# BLE EVENT !GPS search`, then `# BLE COMMAND GPS` every 5 s.
- **Node:** USER — yellow GPS mark.

**G5.** Wait for a fix, with the node by a window. Expected:
- **Watch:** "GPS: position found" (in green), "Satellites in use: N", the "Send position" button;
- **Window 1:** `# BLE EVENT !GPS fix`;
- **Node:** green mark.

Swipe right: the icon in the chat is **green**.

**G6. Sending the position. Watch:** icon → "Send position". Expected: the question "Send your position to Mac?" with a warning. Tap "Send". Expected:
- **Watch:** a bubble on the right "◎ Position sent · queued", then "delivered".
- **Window 1:** `# BLE COMMAND SENDLOC <SB>`, `# BLE REPLY ACK STORED <id>`, `# BLE EVENT !DLV <id>`.
- **Sideband:** a message with the location and a point on the map. Precision about 100 m: `prec=1` from step C4.

**G7. Watch:** icon → "Switch GPS off". Expected: "GPS is off" and the "Switch GPS on" button; the icon in the chat is grey; on the node (USER) no icon. Then switch the GPS on again from this menu (via the warning) and wait for a fix: it is needed in block H.

---

## H. Telemetry in Sideband

Needed: GPS with a fix (G7) and the `TEL` settings from C4.

**H1. Window 1.**
```
TEL
SENDLOC <SB> I am here
```
Expected: the line from C4, then `ACK STORED <id>` and `!DLV <id>`. Compare with `GPS` in window 1.

**Sideband:** the message "I am here" arrived, with a point on the map. Open it (the details or the telemetry of "Reticulim T114"). Item names in Sideband may differ slightly. Expected:
- coordinates with three decimal places (window 1 `GPS`: `lat=39.477873` → about 39.478);
- battery in percent with the **charging** flag (USB connected);
- temperature: this is the temperature of the nRF52 die; it is usually a few degrees above room temperature;
- text (information): "На связи · RSSI −xx dBm SNR yy.y dB";
- memory: RAM (the node heap) and NVM (the ring).

**H2. Window 1.**
```
TEL prec=2
SENDLOC <SB> Precision 1 km
```
**Sideband:** the new point has coordinates with two decimal places, precision about 650 m.

**H3. Window 1.**
```
TEL defaults
SENDLOC <SB> As before
```
Expected: `TEL prec=0 alt=1 spd=1 crs=1 bat=1 temp=0 sig=0 status=0 node=0 text=`. **Sideband:** exact coordinates, battery present, but no temperature, status text or memory.

**H4. Telemetry from the watch. Watch:** gear → "Telemetry". Expected: "Precision: exact", "Altitude: on", "Speed: on", "Course: on", "Battery: on", "Board temperature: off", "Signal: off", "Status: off", "Node state: off", "Status text: —".

Tap in turn:
1. "Precision: exact" → "Precision: ~100 m". **Window 1:** `# BLE COMMAND TEL prec=1`, `# BLE REPLY TEL prec=1 …`.
2. "Board temperature: off" → "on".
3. "Status: off" → "on".
4. "Status text: —" → keyboard → `Ок` (Cyrillic "OK": "абв", "5 МНОП" three times, pause, "4 ийкл" three times) → "Done" → "Status text: Ок". **Window 1:** `TEL text=d09ed0ba`.

**Window 1:**
```
TEL
```
Expected: `TEL prec=1 alt=1 spd=1 crs=1 bat=1 temp=1 sig=0 status=1 node=0 text=d09ed0ba`.

**H5. Watch:** the Mac chat → GPS icon (green) → "Send position" → "Send". **Sideband:** the new point is about 100 m, with temperature and the text "Ок".

---

## I. GPS in the node settings on the watch

**I1. Watch:** the Mac chat → icon → "Switch GPS off". Gear → "Remote node". Expected after loading: "GPS: off".

**I2. Watch:** tap "GPS: off". Expected: the same warning. Tap "Cancel": "GPS: off" again, without "•".

**I3. Watch:** "GPS: off" → "Switch GPS on". Expected: "• GPS: on" and "Apply (1)". **Window 1:** no commands; only the draft changes.

**I4. Watch:** "Apply (1)" → "GPS: off → on" → "Send". Expected: "Settings applied". **Window 1:** `# BLE COMMAND SET gps=1`. In the Mac chat the icon is blue.

**I5. Watch:** in "Remote node", tap "GPS: on". Expected: immediately "• GPS: off" (no warning), then "Discard changes".

---

## J. Journal

**J1. Watch:** gear → "Journal". Expected: a list with times: "App started", "Link secured, TX subscribed", "Node answered: link works", "Node clock set" and so on. Swipe right: settings.

---

## K. Checking that nothing old broke

**K1. Window 1.**
```
RNS
RADIO
RING
```
Expected:
- `RNS`: `RUNNING`, `heap_used` of the same order as at the start;
- `RADIO`: `tx_fail=0`;
- `RING`: `flash_errors=0`.

**K2. Node:** USER. Expected: the settings screen, the node name and the GPS icon in the correct state.

**K3. Watch:** gear → "Remote node" → "Reload". Expected: frequency, SF, power and battery as before.

---

## Finishing up

1. **Sideband:** close.
2. **Window 2:** Ctrl+C. Expected: `rnsd` has exited.
3. **Window 1:** Ctrl+] (exit miniterm).
4. **Window 3:**
   ```
   ps aux | grep -E "rnsd|[Ss]ideband|lora_peer" | grep -v grep
   ```
   Expected: empty.

## What to send back

- The numbers of the steps that failed, the part of window 1 around them and photos of the watch.
- The output of `RNS`, `RADIO`, `RING` from K1.
- How Sideband showed the telemetry in H1. If it does not show all items, a screenshot is better.
- Anything on the watch that looks awkward (cut-off text, small buttons, long waits), even if the step formally passed.
