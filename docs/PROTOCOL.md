# Watch ↔ node protocol (Reticulim, protocol v0)

The shared contract of two projects:
- **watch app** — `~/IdeaProjects/Reticulum_Watch_ZephOS` (`lib/link.mjs`, `lib/probe.mjs`, `lib/sync.mjs`, `lib/voice.mjs`, `lib/voicemsg.mjs`);
- **node firmware** — `~/IdeaProjects/Reticulum_Watch_Node_Mesh_Node_T114/firmware` (`t114/nus_link.cpp`, `t114/console.h/.cpp`, `t114/node.cpp`, `t114/voice.h/.cpp`).

The file is kept identical in both repositories: `docs/PROTOCOL.md`. Development runs in two separate chats. **When the protocol changes, there is one rule:**
1. anything new must be compatible (the old side answers `ERR INVALID`, the new side understands that and falls back), or the user updates both sides together;
2. this file is edited in its own repository, and the user gets a short note "what changed in the protocol" for the other chat, so that it carries the change over into its copy.

State on 23 Dec 2026: firmware with voice messages in chats (`VOICE BIN … TO`), watch 0.12.1.

## 1. Transport: BLE

- **Service** Nordic UART (NUS) `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`. RX (the watch writes) `6E400002-…`, TX (the node sends notifications) `6E400003-…`. The node advertises as "RNode Reticulim" (the watch looks for names starting with "RNode").
- **Security:** LE Secure Connections + MITM, level 4, 16-byte key. Pairing is numeric comparison: the watch shows the code, the node shows it on its screen after a press of USER, and the node confirms with a 2 s hold of USER. Both RX and the TX CCCD require level 4: a successful TX subscription means the bond exists.
- **The Bip 6 completes a fresh pairing only as the first one after a full watch reboot.** Restoring a saved bond always works, without a code. A second pairing in the same watch boot fails — this is the watch's side; do not change the node for it.
- **Link parameters** (verified 22.12): ATT MTU 247 (the node asks for it itself after level 4), link-layer data length 251, interval 40 ms (chosen by the watch; it accepts 15 ms and immediately returns to 40, and the link stalls meanwhile — the node no longer asks).
- **Watch writes to RX:** up to 244 bytes at a time (MTU − 3). Two kinds:
  - Write Request (`mstWriteCharacteristic`) — with a response;
  - Write Command (`mstWriteCharacteristicWithoutResponse`, not in the Zepp documentation) — without a response, but the watch still calls `mstOnCharaWriteComplete`.
  **Only one write of any kind can be in flight:** Zepp silently drops a second one issued before the first is confirmed. Fastest is Write Command, one at a time: 140 ms per write, ~1.7 KB/s.
- **TX notifications from the node come in 20-byte pieces** (`TxChunk`, `nus_link.cpp`; the Bluefruit TX characteristic has max_len 20). One notification write waits up to 3 s for a buffer, then the line counts as lost. The node → watch path is slow: it must be widened to send files to the watch (see "Next" in both HANDOFF files).

## 2. Framing

- **Link check:** one 4-byte write, KISS DETECT `C0 08 73 C0` → the node answers `C0 08 46 C0` (from the BLE handler, bypassing the line parser).
- **Commands:** ASCII, one command per line, terminated by `\n` (a `\r` before it is dropped). A line is ≤ 480 bytes including the terminator (`LineMax`). User text (UTF-8) is sent as hex.
- **Every command gets exactly one reply line, in order.** The watch matches replies by order (`NodeLink.request`, `waiting`). Exception: if the node's receive ring overflows outside a binary transfer, the node sends an extra `ERR INVALID` by itself (`pollBle`), and the reply queue can shift.
- **Events** are lines starting with `!`; they are not replies. The node sends them only to a connection that sent `EVENTS ON`; a new connection starts without events.
- **Binary transfer** (`VOICE BIN`): after the reply to the `BIN` line, the file bytes follow as they are; the node does not parse them as lines. While the file is in transit the watch sends no other commands (`beginRaw`/`endRaw`; other commands wait in `held`).

## 3. Connect sequence (watch)

1. `DETECT` (4 bytes), `INFO`, `TIME <Unix seconds>` (the node has no clock of its own: Reticulum/LXMF time comes from the watch or GPS), `EVENTS ON` (`link.mjs`).
2. `BLE` — learn the MTU and choose the write size (`bleOnline` in `app-page.js`, function `bleChoice` in `settings.mjs`). Not sent if the saved write size is 20 bytes.
3. Sync (`sync.mjs`, `online()`), in order: `LIST` → `READ`/`PART` → `DONE` for each inbox message; `HEARD`; `GPS`; `GET <id>` for every undelivered outgoing message except voice (texts and positions); `BEACON`; `LOC`.
4. Voice (`voicemsg.mjs`, `online()`): `VOICESTATE <id>` for sent ones, then upload of pending recordings with `VOICE BIN … TO`.

## 4. Commands

Generic errors: `ERR INVALID` (wrong form), `ERR STORAGE` (storage or Reticulum not ready), `ERR BUSY`, `ERR FULL`, `ERR UNKNOWN_ID <id>`. Ids and addresses are 32 hex characters (16 bytes).

**Node and time**
- `INFO` → `IDENTITY <identity> DELIVERY <lxmf.delivery>`
- `TIME <s>` → `TIME OK <s>`
- `EVENTS ON` / `EVENTS OFF` → `EVENTS ON` / `EVENTS OFF`
- `NAME` → `NAME <hex> "<text>"`; `NAME hex:<UTF-8 hex>` — a new name for the announce
- `CONFIG` → `CONFIG freq=… bw=… sf=… cr=… txp=… air=… rule=… warn=… led=… silent=… gps=… battery=<%>%/<mV>mV`
- `SET key=value …` (radio, `led=0..100`, `silent=0|1`, `gps=0|1`, `defaults`) → a `CONFIG …` line, applied at once; `ERR INVALID <field>`, `ERR RADIO <code>`; a trailing ` unsaved` means it was not written to flash
- `RNS`, `RADIO`, `RING`, `ANNOUNCE` — state and debugging (the `RNS` reply contains the word RUNNING while it runs)

**Outgoing texts (the node's queue, 16 records, body ≤ 192 bytes)**
- `PUT <id> <address> <UTF-8 hex>` → `ACK STORED <id>`; the watch chooses the id. Also `ACK ALREADY_STORED <id>` (the same message again), `ERR ID_CONFLICT <id>`, `ERR FULL <id>`; PUT errors carry the id
- `GET <id>` → `QUEUED|DELIVERED|CANCELLED <id> <address> <hex>` | `ERR UNKNOWN_ID`
- `NEXT`, `CANCEL <id>`, `FORGET <id>` (`ERR STILL_QUEUED` — not sent yet); `SEND <address> <text>` — console variant of PUT (UTF-8 up to 192 bytes, the node chooses the id)

**Inbox (the node's ring log; the node is only a buffer, the history lives on the watch)**
- `INBOX` → `INBOX <count>`
- `LIST [<skip>]` → `LIST <count> <skip> <id> …` (up to 13 ids)
- `READ [<id>]` → `MSG <id> <sender> <Unix time> <flags 2 hex> <first 187 bytes of text hex>` | `EMPTY` | `ERR UNKNOWN_ID <id>`; flag `02` — the text continues
- `PART <id> [<offset>]` → `PART <id> <offset> <text size> <hex up to 187 bytes>`; an offset past the end gives `ERR INVALID`
- `DONE <id>` → `ACK DONE <id>`; `DONE ALL` → `ACK DONE ALL <n>`
- Messages **without text** (fields only: telemetry, commands, voice) are proved by the node but not put into the inbox. That is why voice messages from Sideband do not reach the watch yet.

**Contacts and blocking**
- `CONTACTS [<skip>]` → `CONTACTS <count> <skip> <hash> …`; `CONTACT <hash>` → `CONTACT <hash> <Unix time> <name hex>`; `DROP <hash>`
- `BLOCK <hash>` / `UNBLOCK <hash>` / `BLOCKED [<skip>]` — the node answers a blocked sender with nothing at all, not even a proof

**Announces, GPS, positions, beacon, telemetry**
- `HEARD` → `HEARD <count>`; `HEARD <i>` → `HEARD <i> <count> <hash> <time> <hops> <rssi> <snr×4> <name hex>` (−128 — unknown)
- `GPS` → `GPS off` | `GPS on nodata` | `GPS on fix=0 sats=… [view=… snr=…] hdop=… [last=<s>s] nmea=<good>/<bad>` | `GPS on fix=1 lat=… lon=… alt=…m sats=… [view=… snr=…] hdop=… speed=…km/h course=… age=…s nmea=<good>/<bad>`; `view`/`snr` only after the first GSV; ` pins=swapped` may follow at the end (`nmea.cpp gpsFixText`). The watch parses the fields by name; their order does not matter to it
- `LOC` → `LOC <count>`; `LOC <i>|<hash>` → `LOC <i> <count> <hash> <lat×1e6> <lon×1e6> <alt cm> <accuracy cm> <speed km/h×100> <course×100> <fix> <time> <received> <battery|-1> <verified 0|1>`
- `ASKLOC <hash>` → `ACK STORED <id>`: a telemetry request to a contact (Sideband answers only if it allows requests); the answer arrives as `!LOC`
- `SENDLOC <hash> [<text> | hex:<UTF-8 hex>]` → `ACK STORED <id>` | `ERR GPS_OFF` | `ERR NOFIX` (fix older than 30 s) | `ERR TOOLONG` | `ERR INVALID` | `ERR STORAGE`: the position as Sideband telemetry (visible on its map)
- `TEL` / `TEL key=value …` → `TEL prec=… alt=… spd=… crs=… bat=… temp=… sig=… status=… node=… text=<hex>`
- `BEACON`, `BEACON ADD|DEL <hash>`, `BEACON OFF`, `BEACON SET interval=<s> still=<0|1>`, `BEACON NOW` → `BEACON n=… interval=… still=… max=… caps=… msg_ms=… tel=… share=… next=… gps=… pulses=… sent=… proved=… last=…/… [<hash> …] [unsaved]`; `ERR AIRTIME <max>`, `ERR FULL`, `ERR INVALID [<field>]`; `BEACON NOW` can also give `ERR GPS_OFF`, `ERR NOFIX`, `ERR INVALID` (no recipients)

**Bluetooth**
- `BLE` → `BLE connected=1 mtu=247 interval_ms=40.00 data_length=251 phy=1`
- `BLETEST <anything>` → `ACK BLETEST <line length>` — write-size probe

**Voice** (the watch's recording: Opus in opus_demo framing — `[length BE32][final range BE32][Opus packet]`, 16 kHz, SILK WB 20 ms; ≤ 10 s, ~26 KB; file ceiling 2 MB)
- `VOICE BIN <size> <crc32 hex> TO <address> <id>` (address and id in **lower-case** hex, CRC exactly 8 characters) → `ACK VOICE BIN 0`, then all bytes back to back → after the last byte the node answers by itself `ACK VOICE END <size> <crc>` | `ERR VOICE CRC <crc>`. **Voice message in a chat:** the node keeps the recording, transcodes it to Codec2 2400 (filter chain E) and sends it to the contact over LXMF by itself, under the watch's id. After `ACK VOICE END` the watch may sleep. Before the data: `ERR VOICE BUSY` (the previous one is still being transcoded or waits in the queue; the watch retries after 15 s), `ERR VOICE MEMORY` (does not fit).
- `VOICE BIN <size> <crc> TEST` — the same, but the node only checks the bytes (speed probe in the watch's lab).
- `VOICE BIN <size> <crc>` — a recording for `VOICESEND` (lab).
- Broken stream: `ERR VOICE TIMEOUT <received>` (3 s without bytes), `ERR VOICE LOST <received>` (the 8 KB receive ring overflowed; the reply comes after 1 s of silence). Size 0 or above 2 MB — `ERR VOICE SIZE`. `VOICE BIN` over USB — `ERR INVALID` (the bytes can only arrive over BLE).
- Old forms the node still understands: `VOICE BEGIN <size>` / `VOICE <offset> <base64>` / `VOICE END <crc>` (0.10), `VOICE BIN <size>` with a reply every 4096 bytes (0.11.0–0.11.1).
- `VOICESTATE <id>` → `VOICESTATE <id> WAITING|SENDING|DELIVERED|FAILED|UNKNOWN` (the last 8 voice messages, in RAM; after a node reboot — `UNKNOWN`).
- `VOICESEND <address>`, `VOICETEST <address>` — test sends of the last recording and of the built-in clip.

**USB console only:** `SHOW`, `VOICEDUMP`, `FAULT HARD|THROW`; Up arrow + Enter repeats the last command.

## 5. Events (after `EVENTS ON`)

- `!MSG <id> <sender>` — a message arrived (the watch fetches the inbox)
- `!HEARD <hash>` — a new lxmf.delivery announce
- `!DLV <id>` — delivered (text, position, voice message)
- `!NDLV <id>` — a voice message was not delivered: 10 minutes without a path, 4 failed link attempts (`lxmf_link_send.h`), transcoding failed, or Reticulum did not accept it
- `!GPS off|search|fix`
- `!LOC <hash>` — a position arrived from a contact

The event queue on the node (16) only carries events from the RNS task to the loop task. An event that has nobody to go to (no `EVENTS ON`, or BLE disconnected) is dropped at once; on overflow the new ones are lost. The watch catches up on missed events by syncing at connect: `LIST`, `GET`, `VOICESTATE`.
