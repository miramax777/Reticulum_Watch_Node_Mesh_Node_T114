# Reticulim — Reticulum on a Heltec T114 node, driven from an Amazfit Bip 6 watch

Custom firmware for the **Heltec Mesh Node T114** (nRF52840 + SX1262, 868 MHz) that turns the node into a
stand-alone **Reticulum / LXMF endpoint** with a **secure Bluetooth LE link to a smartwatch**.

The watch never runs a Reticulum stack. The node holds the identity, keeps messages while the watch sleeps,
retries delivery over LoRa, enforces an airtime budget, and transcodes voice. Messages, positions, telemetry
and voice interoperate with **Sideband** and other LXMF clients.

> **Made for the Reticulim Watch client.** This firmware is the node half of a two-part system. The other half is
> the Zepp OS app for the **Amazfit Bip 6**:
> **[miramax777/Reticulum_Watch_ZephOS](https://github.com/miramax777/Reticulum_Watch_ZephOS)**.
> The app is the screen, keyboard, microphone and compass; it drives the node through a command protocol over BLE
> ([`docs/PROTOCOL.md`](docs/PROTOCOL.md), kept identical in both repositories). Everything about the watch side —
> menus and screens, battery modes, installing the app, supported watch models — is documented there; this README
> covers the node. The firmware also works without the watch, from its USB console ([section 11](#11-console-command-reference)).

> **Status (23 Dec 2026).** Everything described as *verified* below was tested on real hardware (two T114 boards,
> a Bip 6 with the watch client, Sideband on a Mac). Where something is only coded, estimated or unmeasured, the text
> says so. The detailed experiment journal is `firmware/README.md`.

![System overview](docs/img/system-overview.svg)

## Contents

1. [Feature list](#1-feature-list)
2. [Supported hardware and compatibility](#2-supported-hardware-and-compatibility)
3. [Architecture](#3-architecture)
4. [Memory and flash budget](#4-memory-and-flash-budget)
5. [Working with the watch client](#5-working-with-the-watch-client)
6. [Node UI: TFT, USER button, LED](#6-node-ui-tft-user-button-led)
7. [How messages travel (Reticulum / LXMF)](#7-how-messages-travel-reticulum--lxmf)
8. [Bluetooth link and pairing](#8-bluetooth-link-and-pairing)
9. [Voice messages and transcoding](#9-voice-messages-and-transcoding)
10. [GPS, positions, telemetry and the beacon](#10-gps-positions-telemetry-and-the-beacon)
11. [Console command reference](#11-console-command-reference)
12. [Storage](#12-storage)
13. [Autonomy and power](#13-autonomy-and-power)
14. [Building and flashing](#14-building-and-flashing)
15. [Tests and tools](#15-tests-and-tools)
16. [Known limitations](#16-known-limitations)
17. [Repository layout, licences, regenerating the figures](#17-repository-layout-licences-regenerating-the-figures)

---

## 1. Feature list

**Messaging**

- Text messages both ways, compatible with Sideband (LXMF): opportunistic packets, DIRECT links, and uncompressed resources up to 4 KB.
- Delivery proofs, retries with back-off (30 s → 15 min, unlimited tries, same message hash), path requests for unknown recipients.
- Outgoing queue of 16 records in flash (≤192 bytes of text each); inbox in a power-cut-safe ring log (52 KB, ≤4024 bytes of text per message).
- Contacts (up to 64, restored into Reticulum at boot), announce feed ("heard" list, 24 entries), blocklist with **full silence** (no proof, no link answer for blocked senders).
- UTF-8 text throughout, including a Cyrillic font for names on the node's screen.

**Positions and telemetry**

- Node GPS (L76K) → `SENDLOC` position messages in Sideband's telemetry format (visible on the Sideband map).
- Receiving positions from contacts (`LOC`, `!LOC`) and asking a contact for its position (`ASKLOC`).
- **GPS beacon:** silent periodic telemetry to up to 8 recipients under an airtime budget; runs on the node, without the watch.

**Voice**

- Takes an Opus recording from the watch over BLE, **transcodes it to Codec2 2400 on the node** and delivers it to Sideband as `FIELD_AUDIO`.

**Node**

- Radio settings (frequency, bandwidth, SF, CR, power, airtime limit), name, LED, silent mode, telemetry and beacon settings — applied immediately, stored in flash, editable from the USB console or from the watch client.
- TFT status screen and pairing screen, USER button, battery level, fault record and safe mode.
- A secure BLE server for the watch client (level 4, numeric comparison), with an event stream so the watch learns about new messages and deliveries at once.

For what the user sees and does on the watch, see the client's feature list:
[Reticulum_Watch_ZephOS — What it does](https://github.com/miramax777/Reticulum_Watch_ZephOS#1-what-it-does).

**Not implemented (yet)** — see [section 16](#16-known-limitations): node→watch audio (Codec2→MP3), incoming Sideband voice on the watch, stamp validation, propagation nodes, transport mode, deep sleep.

---

## 2. Supported hardware and compatibility

### 2.1 What was actually tested

| Item | Tested configuration |
| --- | --- |
| Node | Heltec Mesh Node T114 **V2** (nRF52840, SX1262, ST7789 TFT, L76K GPS), bootloader UF2 0.9.0-2 (board ID `HT-n5262`), SoftDevice S140 6.1.1 |
| Second node | Stock RNode 1.86 on a second T114 ("A7BB"), used only as a LoRa peer for tests |
| Watch | Amazfit Bip 6 (A2435), Zepp OS 4.6.0.3, with the [Reticulim Watch](https://github.com/miramax777/Reticulum_Watch_ZephOS) client up to 0.12.0 |
| Host | macOS (Apple Silicon) with Sideband, Python RNS 1.6.0/1.6.1, LXMF 1.3.1 |
| Phone | Android + Zepp app (only to install the watch app) |

### 2.2 Compatibility table

"Verified" means built, flashed and run with the full feature set. All other rows are **engineering assessments from
the source code, not test results**. Please open an issue with your findings if you try one.

| Node / board | SoC + radio | Status | Notes |
| --- | --- | --- | --- |
| Heltec Mesh Node **T114 V2** | nRF52840 + SX1262 | **Verified** | Reference hardware. All features. |
| Heltec Mesh Node T114 V1 / V2.0 / V2.1 | nRF52840 + SX1262 | **Expected to work, untested** | Same Arduino board profile (`HT-n5262`) and pin map. Schematics differ in optional parts only (an optional MX25R1635F flash footprint and an RTC/supercap that this firmware does not use). Check that the stock bootloader is the UF2 variant with application start `0x26000`. |
| Heltec T114 with different GPS or without TFT | nRF52840 + SX1262 | **Partly expected** | Radio, BLE, LXMF, voice do not depend on TFT/GPS. TFT/GPS code assumes the T114 pins; a variant without them needs those modules guarded. |
| RAK4631 (WisBlock Core) | nRF52840 + SX1262 | **Port required, untested** | Same chip family and radio, same SoftDevice/bootloader flash layout is plausible, but radio pins (`PinCs/PinDio1/PinReset/PinBusy` in `t114/radio.cpp`), TCXO/RF-switch setup, board variant, battery ADC and LED polarity are T114-specific. No TFT/GPS on the bare core. |
| Seeed Wio Tracker L1 / XIAO nRF52840 + Wio-SX1262 | nRF52840 + SX1262 | **Port required, untested** | Different board package, pin map and bootloader. |
| LilyGo T-Echo | nRF52840 + SX1262 | **Port required, untested** | E-paper instead of TFT, different pins. |
| Boards with nRF52832 | nRF52832 | **Not supported** | The firmware needs the nRF52840 (RAM, flash, USB CDC console). |
| ESP32 / ESP32-S3 boards (Heltec V3, T-Beam, T-Deck …) | ESP32 | **Not supported** | Different SoC, BLE stack (NimBLE), flash API and storage. The code is Bluefruit/SoftDevice specific. |
| STM32WL / RP2040 LoRa boards | other | **Not supported** | — |

**Hard dependencies of the current code (what a port must replace):**

- Board profile `heltec:nrf52:HT-n5262:softdevice=s140v6` (Heltec nRF52 BSP) and linker script `firmware/t114.ld` (application `0x26000–0xDE000`, ring log `0xDE000–0xEB000`, queue `0xEB000–0xED000`).
- SX1262 pins in `firmware/t114/radio.cpp`: CS 24, DIO1 20, RESET 25, BUSY 17, TCXO 1.8 V, DIO2 as RF switch, LDO regulator.
- BLE through Bluefruit / SoftDevice S140 (numeric-comparison pairing, MTU 247) and flash writes through `sd_flash_*`.
- Optional hardware from the Heltec variant header: ST7789 TFT (SPI1), USER button, battery divider, green LED (active low), L76K GPS on Serial2 with `VEXT`.

**Watch compatibility** is a property of the client app (verified on the Amazfit Bip 6; candidates and requirements
for other Zepp OS models): see [Reticulum_Watch_ZephOS — Watch models](https://github.com/miramax777/Reticulum_Watch_ZephOS#121-watch-models).
Any watch the client supports works with this firmware; the node only needs a BLE central that completes a
level-4 numeric-comparison pairing.

---

## 3. Architecture

![Protocol stack](docs/img/protocol-layers.svg)

![Node architecture](docs/img/node-architecture.svg)

### 3.1 FreeRTOS tasks

| Task | Stack | Role |
| --- | --- | --- |
| Arduino `loop` | 4 KB (BSP default; **never run heavy work here**) | `nodePoll()` every ~1 ms: USB console and BLE command parser, event queue, LED, GPS poll, TFT + button, beacon schedule, voice delivery poll, BLE link poll |
| `init` | 8 KB (one-shot, measured use 5.6 KB) | Bluefruit begin, queue open/keygen, ring mount, settings, BLE start, screen, starts the `rns` task, then deletes itself |
| `rns` | 24 KB | `Reticulum::loop()` every ~5 ms; LXMF receive (packet/link/resource), `LxmfSender`, `BeaconSender`, `LxmfLinkSender`, announces, path requests, clock; `voiceNodePoll()` transcoding in 40 ms slices |
| `radio` | 3 KB, normal priority | SX1262 via RadioLib: continuous RX, TX requests, airtime budget, config changes |
| Bluefruit/SoftDevice | BSP | BLE callbacks (high priority) |

Lesson recorded in the project: boot work on the 4 KB loop stack silently corrupted the heap (needed 5.6 KB), hence the separate `init` task and static buffers in commands.

### 3.2 Source modules (`firmware/t114/`)

| Area | Files |
| --- | --- |
| Core | `node.cpp/h` (boot, command dispatch, events, LED, beacon, voice-to-contact, faults), `t114.ino`, `core_debug.cpp`, `fault_record.h` |
| Console / BLE | `console.*` (line reader, replies, queue/inbox/contacts/blocklist commands — Arduino-free, host tested), `nus_link.*` (BLE NUS, pairing, MTU, RX ring) |
| Radio | `radio.*` (SX1262 task), `radio_settings.*` (settings, EU sub-band rules), `rnode_frame.*` (RNode framing, airtime), `rns_lora.*` (Reticulum interface), `rns_node.*` (RNS task) |
| LXMF | `lxmf_message.*` (pack/parse), `lxmf_receive.*`, `lxmf_service.*` (packets, links, resources, path requests), `lxmf_send.*` (opportunistic sender, beacon), `lxmf_link_send.*` (DIRECT link sender for voice), `lxmf_contacts.*`, `lxmf_data.*` (announce data) |
| Storage | `store.*` (queue + identity), `ring.*`, `ring_flash.*` (ring log), `inbox.*`, `contacts.*`, `blocklist.*`, `address.*` |
| State | `heard.*`, `positions.*`, `ui_settings.*`, `telemetry_settings.*`, `beacon.*` |
| GPS / telemetry | `gps.*`, `nmea.*`, `telemetry.*` |
| Screen / power | `screen.*`, `ui_logic.*`, `font_cyr.*`, `battery.*` |
| Voice | `voice.*` (transfer protocol, CRC), `voice_node.*` (keep + transcode), `voice_transcode.*`, `voice_dsp.*`, `voice_clip.h` (test clip) |

### 3.3 Safety nets

- A **fault record** at RAM `0x2003C000` (≈108 bytes) survives resets; the heap is limited below it (`--wrap=_sbrk`).
- Boot stage in `GPREGRET2`: a boot that dies inside a stage causes the next boot to enter **safe mode** (init skipped, storage commands answer `ERR STORAGE`).
- A custom `std::terminate` handler writes a fault record and resets instead of hanging; `HardFault_Handler` does the same.
- All flash writes go through the SoftDevice flash API; the ring log and queue are verified against power cuts on the host (≈8000 and 2176 interruption points).

---

## 4. Memory and flash budget

All numbers come from the project's measurements in the journal (build `-Os`, 0.12.0 firmware) unless marked *estimate*.

### 4.1 Flash (nRF52840, 1 MB)

| Range | Content |
| --- | --- |
| `0x00000–0x26000` | MBR + SoftDevice S140 6.1.1 |
| `0x26000–0xDE000` | **Application** (hard limit, enforced by linker `ASSERT` and `verify_uf2.py`). Last recorded image end `0xB7C00` → about 150 KB headroom |
| `0xDE000–0xEB000` | **Ring log**, 13 × 4 KB sectors (52 KB) — inbox, contacts, blocklist, settings |
| `0xEB000–0xED000` | **Identity + outgoing queue**, two 4 KB banks (format `RTQ1`) |
| `0xED000–0xF4000` | Adafruit InternalFS (Bluefruit bonds) |
| `0xF4000–` | UF2 bootloader |

Only the application region is written by a UF2 update, so the **bond with the watch, the identity, contacts and queue survive reflashing**.

### 4.2 RAM

| Item | Size |
| --- | --- |
| Static RAM (`.data` + `.bss`) at the last build | ≈64 KB (grew with the 8 KB BLE RX ring and a 4 KB Codec2 result buffer) |
| Heap (system heap, thread-safe) | ≈174 KiB total (limited below the fault record) |
| Heap in use, node idle with Reticulum running | ≈52–67 KB (includes FreeRTOS task stacks) |
| `rns` task stack | 24 KB; peak ≈6 KB in normal operation, ≈10 KB inside the Codec2 chain |
| BLE RX ring | 8 KB (over a 1 KB BLEUart FIFO); UART buffers 512 B |
| Event queue / heard / positions / voice fates | 16 / 24 / 16 / 8 entries |
| Voice: recording kept in RAM | ≤ 48 KB (`VoiceKeepMax`), only if the heap also has `VoiceCodecHeap` = 48 KB free |
| Voice: Opus decoder / Codec2 / transcoder state | 18.5 KB / 12.1 KB (31.5 KB with kiss_fft) / ≈7 KB |
| Voice: minimum free heap seen while transcoding | 32.9–40.3 KB; minimum free `rns` stack 11.6 KB |

The `-Os` build replaced the BSP's `-Ofast` (which also enables `-ffast-math`, and had grown the image to `0xDC900`, 6 KB short of the ring log). `T114_OPT=-Ofast` restores the old behaviour.

---

## 5. Working with the watch client

The firmware is built for the **[Reticulim Watch](https://github.com/miramax777/Reticulum_Watch_ZephOS)** client on the
Amazfit Bip 6. The client's README documents the watch side in full: the
[menu and screen structure](https://github.com/miramax777/Reticulum_Watch_ZephOS#4-menu-and-screen-structure) with
animated walk-throughs, [messaging](https://github.com/miramax777/Reticulum_Watch_ZephOS#5-messaging),
[positions and radar](https://github.com/miramax777/Reticulum_Watch_ZephOS#6-positions-gps-beacon-radar),
[battery modes](https://github.com/miramax777/Reticulum_Watch_ZephOS#8-autonomy-and-power) and
[installation](https://github.com/miramax777/Reticulum_Watch_ZephOS#11-build-and-install-macos-linux-windows).
This section only states what the node provides to it.

### 5.1 The split of work

| The node (this repository) | The watch client |
| --- | --- |
| Reticulum identity, announces, encryption, signatures, path requests | No Reticulum stack; addresses are 32-hex strings it gets from the node |
| Outgoing queue in flash, retries for hours, delivery proofs → `!DLV` | Chat screens, keyboard, history (kept on the watch), bubble states |
| Inbox ring log: messages wait while the watch sleeps | Fetches the inbox at connect (`LIST` / `READ` / `PART` / `DONE`) and on `!MSG` |
| Announce feed, contacts, blocklist | Aliases ("trusted contacts"), *Nearby* list |
| GPS, telemetry, beacon (runs on its own) | *Where*, *Radar*, compass, watch GPS; edits telemetry and beacon settings |
| Radio settings with EU warnings, applied at once | *Remote node* screens, one `SET` per *Apply* |
| Voice: Opus → filter chain E → Codec2 2400 → LXMF over a link | Hold-to-record, review, upload, voice bubbles |
| Time from the watch (`TIME`) or GPS | Sends `TIME` at every connect |

The client's own table of the same split, with more detail, is in
[Reticulum_Watch_ZephOS — One system, two repositories](https://github.com/miramax777/Reticulum_Watch_ZephOS#24-one-system-two-repositories).

### 5.2 Getting the two together

1. Install this firmware: from the [browser installer](https://miramax777.github.io/Reticulum_Watch_Node_Mesh_Node_T114/) (no build needed), or build and flash it yourself ([section 14](#14-building-and-flashing)). Check it on the USB console ([section 14.5](#145-first-boot-checklist)).
2. Install the watch client as described in its README.
3. **Reboot the watch**, then pair: on the watch *Settings → Device pairing → Search → RNode Reticulim*; on the node press USER, compare the codes, hold USER for 2 s ([section 8](#8-bluetooth-link-and-pairing)).
4. The watch sends `TIME`, enables events and syncs; from then on reconnects need no code.

### 5.3 Versions

The firmware has no version numbers yet. Every watch release needs a firmware build that knows its commands; with an
older firmware new commands get `ERR INVALID` and the client says so on screen. Use the latest firmware with the latest
client. The client README keeps the version table
([One system, two repositories](https://github.com/miramax777/Reticulum_Watch_ZephOS#24-one-system-two-repositories));
the current pair is firmware of 22 Dec 2026 (`VOICE BIN … TO`, `!NDLV`, `VOICESTATE`) with watch 0.12.x.

### 5.4 The protocol

The watch and the node talk in text lines over Nordic UART (one reply per command, `!` events, a raw binary stream for
voice). The contract is [`docs/PROTOCOL.md`](docs/PROTOCOL.md); it is kept identical in both repositories and changes only
in a backward-compatible way (the old side answers `ERR INVALID`, the new side falls back). The node's side of every
command is listed in [section 11](#11-console-command-reference).

---

## 6. Node UI: TFT, USER button, LED

The ST7789 TFT (240×135, SPI1) is **off by default** to save power. The only input is the **USER** button.

| Situation | Behaviour |
| --- | --- |
| Short press (normal) | Config screen for 10 s: node name, frequency, BW/SF/CR, TX power and airtime limit, airtime used this hour, EU rule check (green *ok* / yellow warning), `watch on/- msg N ct N`, battery bar along the bottom (red < 3 %, yellow ≤ 50 %, green above) and a GPS icon at top right (yellow = searching, green = fix, hidden = off) |
| Silent mode | A press shows nothing, except during pairing |
| Pairing | Press → the 6-digit code ("PAIRING", `123 456`, "Same on the watch?", "Hold USER 2 s"); **hold 2 s** to confirm → *CONFIRMED* → *PAIRED* (3 s) or *NOT PAIRED* |
| Green LED | Blinks (2 s period, 120 ms on) **only while unread messages are in the inbox**; brightness (default 30 %) and *silent* mode are settable |

| Config screen | Pairing screen |
| --- | --- |
| ![TFT config screen](docs/img/node-tft-config.png) | ![TFT pairing screen](docs/img/node-tft-pairing.png) |

![Node TFT sequence](docs/img/node-tft.gif)

*(Mock-ups of the real screens, generated from the layout in `t114/screen.cpp`; fonts are the classic 6×8 GFX font plus a custom Cyrillic 5×8 font so names display in Russian and Ukrainian.)*

The green LED is **active low** on this board; the BSP's flash cache toggles it during writes, so the firmware re-asserts the "off" level every second while dark. The battery percentage uses an open-circuit-voltage table and is approximate under load.

---

## 7. How messages travel (Reticulum / LXMF)

### 7.1 Identity, announces and radio

- The node creates a **64-byte identity** once (X25519 + Ed25519 from the SoftDevice RNG), stored in the queue snapshot. The X25519 scalar is clamped (RFC 7748) before loading, otherwise the identity would differ from Python RNS.
- One `lxmf.delivery` destination. Transport mode is off (endpoint only).
- **Announces:** 30 s after start, on the `ANNOUNCE` command (≥60 s apart), once after the clock is first set, and once after a name change. There is no periodic announce. App data = msgpack `[name, nil, [], nil]` (no stamp cost, no compression support, so peers send uncompressed resources).
- **Radio defaults** (same as the stock RNode used as a peer): **868.3 MHz, BW 125 kHz, SF7, CR 4/5, 14 dBm**, sync word `0x12`, TCXO 1.8 V, airtime limit **1 % per hour** (36 s, sliding window of 60 bins). Framing is **RNode LoRa air framing** (header byte with sequence nibble and a *split* flag; packets above 254 bytes go in two frames, maximum packet 508 bytes). Listen-before-talk is simple, not CSMA.
- **Clock:** the node has no RTC. Time comes from the watch (`TIME`) or the first GPS fix. Nothing is sent before the clock is known (LXMF timestamps), and the node re-announces once after the first time set so receivers with stored path tables do not drop the announce as stale.

### 7.2 Sending a text

![Sending a text](docs/img/seq-send-text.svg)

- The watch queues `PUT`; the node stores the record in flash and the `rns` task polls the queue once a second.
- Unknown recipient → path request (first wait 30 s, doubling up to 30 min). Packet → proof wait 30 s → retry after 30 s, 1, 2 … up to 15 min, **no limit on tries**; retries keep the same timestamp and hash. A try every 15 min costs about 0.04 % of airtime.
- Telemetry requests (`ASKLOC`) are tried 3 times, then cancelled.

### 7.3 Receiving and syncing to the watch

![Receiving a message](docs/img/seq-receive.svg)

- Accepted: opportunistic packet, DIRECT link packet, or a single-segment, uncompressed, metadata-free **resource ≤ 4096 bytes** (larger ones are refused and the link is closed).
- Order: blocklist check → signature check (known key; forged = dropped, unknown source = stored as *unverified*, with path requests at 3 s, 20 s, 60 s) → store in the ring log → send the proof → `!MSG` event.
- **Blocked senders:** dropped before signature check, flash write, LED or screen, with **no proof** for packets, link packets or resources (resource proofs are withheld by `patches/microReticulum-withhold-proof.patch`) and the link is closed. Link establishment and path-request answers cannot be hidden.
- Fields-only messages (telemetry, commands, voice) are proved but **not** stored in the inbox; telemetry location goes to the positions book.

### 7.4 What Sideband interoperability covers (verified)

Opportunistic and DIRECT messages both ways, 288-byte link packets, 442- and 569-byte resources, telemetry/location shown on the Sideband map, `ASKLOC` requests, voice (`FIELD_AUDIO`, Codec2) played by Sideband.
RNS 1.6.x announces carry an 18-byte extension (marker `0xC1`) that the node strips; **stamp validation is not implemented** (it relies on stamps not being enforced).

---

## 8. Bluetooth link and pairing

![Pairing](docs/img/seq-pairing.svg)

| Item | Value |
| --- | --- |
| Role | BLE peripheral (Bluefruit / S140), advertises as **`RNode Reticulim`** (the watch app matches names starting with `RNode`) |
| Service | Nordic UART `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` (RX `…0002`, TX `…0003`) |
| Security | LE Secure Connections, **numeric comparison**, level 4 (MITM, 16-byte key); RX/TX require `SECMODE_ENC_WITH_LESC_MITM` |
| Pairing window | 25 s after the code appears (SMP timeout is 30 s) |
| Bond | Stored in InternalFS; reconnect, node reset, reflash and watch reboot restore level 4 in ≈170 ms **without a code** |
| Link parameters (measured) | MTU 247, data length 251, 1M PHY, 40 ms interval (chosen by the watch) |
| Watch → node writes | up to 244 bytes; **one write in flight** (Zepp silently drops a second pending write). Fastest: Write Command one at a time ≈140 ms per write ≈1.7 KB/s |
| Node → watch | 20-byte notifications (Bluefruit TX characteristic limit), each piece retried up to 3 s |
| Single connection | One central at a time |

**Bip 6 quirk:** the watch completes a *fresh* numeric-comparison pairing only as the **first pairing after a full watch reboot**. Always reboot the watch before the first pairing; restoring an existing bond always works. This is a watch-side limitation; about fifteen node-side variants were tried before it was found, so do not change the node for it. The watch's side of pairing and of the link is described in [Reticulum_Watch_ZephOS — Pairing](https://github.com/miramax777/Reticulum_Watch_ZephOS#31-pairing-once) and [Bluetooth link details](https://github.com/miramax777/Reticulum_Watch_ZephOS#9-bluetooth-link-details).

The 4-byte KISS probe `C0 08 73 C0` is answered with `C0 08 46 C0` straight from the BLE callback; it is the only KISS used (LoRa uses RNode air framing).

---

## 9. Voice messages and transcoding

![Voice pipeline](docs/img/voice-pipeline.svg)

### 9.1 Pipeline

1. **Input from the watch** — Opus in `opus_demo` framing (`[len BE32][final range BE32][packet]`), 16 kHz mono, SILK wideband, 20 ms packets, ≈20 kbit/s; 10 s ≈ 26 KB. How it is recorded and reviewed on the watch: [Reticulum_Watch_ZephOS — Voice messages](https://github.com/miramax777/Reticulum_Watch_ZephOS#7-voice-messages-and-transcoding).
2. **Upload** — `VOICE BIN <size> <crc32> TO <dest> <id>` then raw bytes in 244-byte Write Commands; a single CRC check at the end, no per-chunk acknowledgements (26 KB in ≈15 s, about 1.7 KB/s). Errors: `ERR VOICE BUSY / MEMORY / CRC / TIMEOUT <n> / LOST <n>`.
3. **Decode** — packet parser with resync (tolerates a missing 8-byte header, verifies the stored *final range* when present), libopus fixed-point decoder to 16 kHz PCM.
4. **Chain E** (speech-clarity chain chosen by listening, "clarity before naturalness"), run in float at 16 kHz and mirroring the ffmpeg chain it was designed with: band limiting 300–3000 Hz, +7 dB at 2.5 kHz, −3 dB at 500 Hz, noise gate, compressor (make-up 3.5), dynaudnorm-style normaliser (peak 0.5, gain ≤ ×16), 63-tap half-band decimation to 8 kHz, limiter −6 dBFS. Two passes: the first measures peaks, the second encodes. Band energies match the ffmpeg reference within ≈1 dB.
5. **Codec2 2400** — one Opus packet (20 ms) = 160 samples at 8 kHz = one 6-byte frame; 10 s ≈ 3 KB.
6. **Delivery** — LXMF with `FIELD_AUDIO = [0x08, frames]` over a DIRECT link: one link packet if it fits, otherwise an uncompressed resource (≤3600 bytes of audio = 12 s ceiling, user limit 10 s). Link request → ACTIVE within 30 s, delivery within 120 s, up to 4 tries with a 60 s pause, path requests every 30 s; **no path for 10 minutes → `!NDLV <id>`**.
7. **State back to the watch** — `!DLV <id>` / `!NDLV <id>` events, and `VOICESTATE <id>` (WAITING / SENDING / DELIVERED / FAILED / UNKNOWN, last 8, RAM only) after a reconnect. On a failure the watch client offers *Retry* and uploads its saved file again.

### 9.2 Measured cost on the node (10.16 s clip, 508 packets)

| Stage | Time |
| --- | --- |
| Opus decode | 2.5 s |
| Filter chain E | 2.8 s |
| Codec2 2400 | 4.3 s |
| Reticulum hand-over | 1.1 s |
| **Total** | **10.7 s** (≈ real time, in 40 ms slices so Reticulum keeps running) |
| Delivery of the 3165-byte resource to Sideband | ≈8.1 s on air |

Memory: Opus 18.5 KB + Codec2 12.1 KB + transcoder ≈7 KB heap, ≈10 KB stack of the 24 KB `rns` task, recording kept in heap up to 48 KB, minimum free heap 33–40 KB during the run. Build side: Opus and Codec2 are compiled by `build-codecs.sh` into the precompiled Arduino library `ReticulimCodecs` (Opus `FIXED_POINT`, `VAR_ARRAYS`, decoder only after gc; Codec2 `__EMBEDDED__`, mode 2400 only, `-O2`, CMSIS-DSP 512-point FFT via `codecs/codec2_fft_cmsis.c`) — about **+112 KB flash** for the whole voice feature.

### 9.3 Known voice limits

- Playback on the watch is quiet (the raw recording is about 11 dB lower than the node's chain-E output); the planned fix is a node→watch audio path (Codec2 → MP3) that also enables incoming Sideband voice. **Not implemented.**
- Console helpers: `VOICESEND <dest>` (send the last transcoded clip), `VOICETEST <dest>` (built-in clip), `VOICEDUMP` (USB only, dump the Codec2 result), `host/voice_capture.py` (capture from the node and compare with the host transcoder).

---

## 10. GPS, positions, telemetry and the beacon

### 10.1 GPS hardware and policy

- **L76K** on `Serial2` (RX P1.05 = pin 37, TX P1.07 = pin 39, **auto-swap** if wired the other way round), power from `VEXT` (P0.21), `STANDBY` P1.02 high = awake, `RESET` P1.06.
- NMEA is reduced with `PCAS03` to **RMC + GGA** (plus GSV every 5 s for satellite status); the UART RX buffer is 512 bytes so the loop task can be busy for ~2 s without losing sentences.
- **Default: off** (`gps=0`; switch with `SET gps=1` or from the watch, after a warning about ≈30 mA extra current). When off, `VEXT` is released and the pins float so the unpowered module is not back-fed.
- Measured: first cold fix ≈11 min near a window; hot fix 21 s after a reboot. **The first valid fix also sets the Reticulum clock** if the watch has not.
- `GPS` reply: `GPS off`, `GPS on nodata`, `GPS on fix=0 sats= hdop= nmea=good/bad`, or `GPS on fix=1 lat= lon= alt=m sats= hdop= speed=km/h course= age=s …`.

### 10.2 Sending a position

`SENDLOC <dest> [text|hex:<utf8>]` requires GPS on and a fix not older than 30 s (`ERR GPS_OFF`, `ERR NOFIX`). The message carries Sideband's telemetry (`FIELD_TELEMETRY = 0x02`): time, location `[lat×1e6, lon×1e6, alt cm, speed km/h×100, bearing°×100, accuracy cm, last_update]`, battery, and optional extras. Verified against Sideband's own `Telemeter` code and on the Sideband map (delivery proof in ≈2 s).

`TEL` controls what is included: precision (exact / ≈100 m / ≈1 km), altitude, speed, course, battery + charging, die temperature, signal + status text (placed in the *information* text because Sideband overwrites physical-link data), RAM/NVM use, node state. A telemetry-only message (no text) is silent in Sideband; the full sensor view is the *object details* icon in the conversation.

### 10.3 Receiving positions

Locations from Sideband (`FIELD_TELEMETRY`) go into a RAM book of 16 (`LOC`, `LOC <i|hash>`, event `!LOC <hash>`), flagged `verified=0` when the key is unknown. `ASKLOC <hash>` queues a command message `{9:[{1:[timebase,false]}]}`; Sideband answers only for contacts with *Allow Requests* / trusted settings.

### 10.4 Beacon

- One pulse = one GPS reading + one telemetry blob, then **one message per recipient, one after another**: the next recipient is sent after the previous proof + 1 s, or after a 10 s timeout (LoRa is half duplex; back-to-back sends would collide with proofs).
- Up to **8 recipients**; intervals 60 / 120 / 300 / 600 (default) / 900 / 1800 / 3600 s; the beacon may use at most **half of the airtime limit** (`caps=`/`max=` in the reply say how many recipients fit).
- *Still* mode: a pulse is skipped if the node moved < 50 m since the last sent pulse, but at least every 6th interval is sent as a sign of life. A pulse without a current fix is skipped (the beacon never switches GPS on). Over capacity, recipients take turns.
- Airtime examples: a 275-byte position message = 2 LoRa frames ≈0.49 s; with extras (355 B) ≈0.61 s; a proof ≈0.17 s.

---

## 11. Console command reference

The same parser serves **USB CDC** (115200 baud) and **BLE NUS**. One ASCII line per command, LF-terminated (≤480 bytes), **exactly one reply line per command, in order**. Text and non-ASCII data are hex; ids and hashes are 32 hex characters. USB lines starting with `# ` are diagnostics, not replies. Lines starting with `!` are asynchronous events.

### 11.1 Status and clock

| Command | Reply / effect |
| --- | --- |
| `INFO` | `IDENTITY <32hex> DELIVERY <32hex>` |
| `RNS` | `RNS OFF\|STARTING\|RUNNING\|FAILED …`; running: `match= identity= delivery= heap_used= heap_total= stack_free= loops= announced= heard= received= sent= delivered= contacts_restored= time=` |
| `RADIO` | `RADIO READY freq= bw= sf= cr= txp= rx= crc= rx_err= rx_drop= tx= tx_fail= duty_block= air_ms=<used>/<limit> … rssi= snr=` |
| `RING` | ring statistics (`sectors used free records messages contacts live_bytes lost erases flash_errors`) |
| `BLE` | `BLE connected=1 mtu=247 interval_ms=40.00 data_length=251 phy=1` |
| `BLETEST <x>` | `ACK BLETEST <length>` (write-size probe) |
| `TIME <unix>` | `TIME OK <unix>`; range 1 700 000 000 … 4 102 444 800 |
| `ANNOUNCE` | `ANNOUNCE QUEUED` or `ERR WAIT <s>` (min 60 s apart) |
| `NAME [<ascii>\|hex:<utf8>]` | show or set the display name (1–32 bytes UTF-8); saved and re-announced |
| `EVENTS ON\|OFF` | enable `!` events for this transport (a new BLE connection starts with events off) |

### 11.2 Settings

| Command | Reply / effect |
| --- | --- |
| `CONFIG` | `CONFIG freq=868300000 bw=125000 sf=7 cr=5 txp=14 air=1.0 rule=1.0/14 warn=- led=30 silent=0 gps=0 battery=<%>%/<mV>mV` |
| `SET key=value …` | applies immediately, saves to the ring, replies with `CONFIG`. Keys: `freq` (Hz or MHz), `bw` (7.8 … 500 kHz), `sf` 5–12, `cr` 5–8 or `4/5`–`4/8`, `txp` −9…22, `air` 0.1–100 (% per hour), `led` 0–100, `silent`, `gps`, `defaults` |
| `TEL [key=value …]` | `prec` 0/1/2, `alt`, `spd`, `crs`, `bat`, `temp`, `sig`, `status`, `node`, `text=<hex ≤32 B>`, `defaults` |
| `BEACON …` | `BEACON` (state), `ADD <hash>`, `DEL <hash>`, `OFF`, `NOW`, `SET interval=<s> still=0\|1`; errors `ERR AIRTIME <max>`, `ERR FULL`, `ERR GPS_OFF`, `ERR NOFIX` |

Out-of-rule radio settings (EU sub-band duty cycle / power) produce **warnings, not refusals** — this was the user's design choice.

### 11.3 Outgoing queue (16 records, ≤192-byte bodies)

| Command | Reply |
| --- | --- |
| `PUT <id> <dest> <body hex>` | `ACK STORED <id>` / `ACK ALREADY_STORED` / `ACK DELIVERED` / `ERR FULL` / `ERR ID_CONFLICT` |
| `SEND <dest> <ascii>` | console convenience, random id |
| `NEXT`, `GET <id>` | `QUEUED\|DELIVERED\|CANCELLED <id> <dest> <body hex>` or `EMPTY` / `ERR UNKNOWN_ID` |
| `CANCEL <id>`, `FORGET <id>` | `ACK CANCELLED` / `ACK FORGOTTEN` |
| `SENDLOC <dest> [text]`, `ASKLOC <dest>` | `ACK STORED <id>` (see section 10) |

A full queue evicts its oldest delivered/cancelled record; `ERR FULL` appears only when 16 records are still to be sent.

### 11.4 Inbox, contacts, blocklist, heard, positions

| Command | Reply |
| --- | --- |
| `INBOX` / `LIST [skip]` | `INBOX <n>` / `LIST <n> <skip> <id>…` (≤13 ids) |
| `READ [id]` / `PART <id> [offset]` | `MSG <id> <source> <time> <flags> <hex ≤187 B>` / `PART <id> <offset> <total> <hex>`; flags 01 verified, 02 truncated, 04 had a title, 08 unknown source |
| `DONE <id>` / `DONE ALL` | frees the message |
| `SHOW [id]` | USB only: full text |
| `CONTACTS [skip]`, `CONTACT <hash>`, `DROP <hash>` | contact list, details (`last time`, `name hex`), forget |
| `BLOCK <hash>`, `UNBLOCK <hash>`, `BLOCKED [skip]` | blocklist (≤64) |
| `HEARD`, `HEARD <i>` | announce feed: `hash time hops rssi snr×4 name hex` |
| `LOC`, `LOC <i\|hash>`, `GPS` | positions book; node GPS state |

### 11.5 Voice and diagnostics

| Command | Reply |
| --- | --- |
| `VOICE BIN <size> <crc> TO <dest> <id>` (BLE) | `ACK VOICE BIN 0`, raw bytes, then `ACK VOICE END <size> <crc>` / `ERR VOICE …` |
| `VOICE BIN <size> <crc> [TEST]`, `VOICE BEGIN/<off> <b64>/END` | older/test paths kept for compatibility |
| `VOICESTATE <id>` | `VOICESTATE <id> WAITING\|SENDING\|DELIVERED\|FAILED\|UNKNOWN` |
| `VOICESEND`, `VOICETEST`, `VOICEDUMP` | see section 9 |
| `FAULT HARD\|THROW` (USB only) | forces a fault to test the fault record and safe mode |

### 11.6 Events

| Event | Meaning |
| --- | --- |
| `!MSG <id> <source>` | a message was stored |
| `!HEARD <hash>` | an `lxmf.delivery` announce was heard |
| `!DLV <id>` | a queued text/voice was proved delivered |
| `!NDLV <id>` | a voice message was given up |
| `!GPS off\|search\|fix` | GPS state changed (`search` reported after 3 s without a fix) |
| `!LOC <hash>` | a position arrived |

Errors: `ERR INVALID`, `ERR STORAGE`, `ERR BUSY`, `ERR FULL`, `ERR UNKNOWN_ID`, `ERR WAIT <s>`, `ERR RNS`, `ERR RADIO`, `ERR GPS_OFF`, `ERR NOFIX`, `ERR TOOLONG`, `ERR AIRTIME <n>`.
The wire contract between node and watch is in [`docs/PROTOCOL.md`](docs/PROTOCOL.md).

---

## 12. Storage

- **Queue / identity** (`0xEB000`, two 4 KB banks, format `RTQ1`): generation, count, 64-byte private key, 16 records × 228 bytes. The whole page image is built in RAM, erased, programmed in ascending order and **committed last**; the newest valid generation wins at boot. The private key is stored **unencrypted** in flash.
- **Ring log** (`0xDE000`, 13 sectors, format `RLG1`): 16-byte sector header and 16-byte record header with CRC-32; record types Message, Contact, Part (reserved), Config, Block; keyed records so the newer wins. Config kinds: 1 radio, 2 name, 3 UI (LED, silent, GPS), 4 telemetry, 5 beacon. One sector is always kept free (usable ≈48,960 bytes). Compaction copies live records forward; when too little can be reclaimed the oldest sector's *messages* are dropped (contacts and config are always kept). Read messages (after `DONE`) are freed first.
- **Contacts:** ≤64, created only after a verified exchange; least recently seen is replaced; restored into Reticulum at boot.
- **RAM only:** heard list, positions book, voice fates, the last transcoded voice.

---

## 13. Autonomy and power

![Node power and the always-on buffer](docs/img/autonomy-modes.svg)

### 13.1 Core ideas

1. **The node is the always-on buffer; the watch is an occasional client.** Messages wait in the ring log; the watch fetches them when it connects. A watch that is asleep or away costs the node nothing.
2. **Heavy work lives on the node:** crypto, transcoding, retries (for hours), proofs. The watch writes once and may sleep.
3. **Events instead of polling:** while a watch is connected, the node pushes `!MSG`, `!DLV`, `!NDLV`, `!LOC`, `!GPS`, `!HEARD`; anything missed while disconnected is recovered by the sync at the next connect.
4. **Binary, single-CRC voice upload** instead of chatty acknowledgements; the node confirms with one line.
5. **Airtime accounting** protects the LoRa channel (1 %/h default, beacon ≤ half of it).

How the watch saves its own battery (screen off = pause, *Always online* / *Economy* / *Scheduled check*) is described in
[Reticulum_Watch_ZephOS — Autonomy and power](https://github.com/miramax777/Reticulum_Watch_ZephOS#8-autonomy-and-power).
From the node's point of view all three modes look the same: a central that connects, syncs and disconnects.

### 13.2 Node power

| Item | State |
| --- | --- |
| Radio | SX1262 in continuous RX (needed to hear packets); TX only within the airtime budget |
| Tasks | `loop` wakes every ~1 ms, `rns` every ~5 ms, `radio` every ~2 ms; no explicit tickless/deep-sleep configuration was found — **no sleep mode is implemented** |
| TFT | off unless asked (VDD/backlight switched, SPI pins floated or driven low) |
| LED | dark unless unread messages; PWM stopped when dark (a running PWM keeps the 16 MHz clock on) |
| GPS | off by default; ≈ +30 mA when on (datasheet-derived) |
| BLE | advertising at 100 ms; connection interval chosen by the watch (40 ms) |
| Currents | Datasheet-derived figures only: ≈9 mA idle without screen/GPS, ≈20 mA with TFT, ≈51 mA with TFT + GPS. **The project has no measured current logs yet.** |

---

## 14. Building and flashing

### 14.0 Install without building: the browser installer

**[miramax777.github.io/Reticulum_Watch_Node_Mesh_Node_T114](https://miramax777.github.io/Reticulum_Watch_Node_Mesh_Node_T114/)**
always carries the latest build of `main`, made by GitHub Actions from this repository. The page leads through the
install step by step and does not offer the firmware before you answer what is on the node now:

| What is on the node | What the page does |
| --- | --- |
| Reticulim firmware (an update) | Installs the firmware directly. Identity, the bond with the watch, inbox, contacts and settings stay. |
| Anything else (Meshtastic, MeshCore, RNode, the factory firmware of a new board, unknown) | First runs the **storage eraser**, then installs the firmware. |

Two ways to put a file on the node, offered side by side:

- **Write to the node** (Chrome or Edge on a computer): you choose the `HT-n5262` drive; the page checks its
  `INFO_UF2.TXT` (board `HT-n5262`, SoftDevice S140 6.1.1), checks the file's SHA-256 and writes it (File System Access API).
- **Download and copy** (any browser): download the `.uf2` and drag it onto the `HT-n5262` drive.

A third way, one click over USB serial without the drive (the 1200-baud touch into the bootloader's serial DFU), is
planned after it has been tested on the board. After the install the page can open the node's USB console (Web Serial,
115200 baud) to check `INFO`, `RNS` and `CONFIG`.

**The storage eraser** (`firmware/eraser/eraser.ino`, `reticulim-t114-eraser.uf2`) is a small application that erases
every flash page between the application area and the bootloader — the Reticulim ring log, identity and queue
(0xDE000–0xED000) and the InternalFS of the Adafruit core (0xED000–0xF4000, where other firmwares and Bluefruit keep
their settings and bonds). The bootloader address is read from UICR; the MBR, SoftDevice, bootloader, its settings and
UICR are never touched. It also clears `GPREGRET2` (a value left there by another firmware could start Reticulim's
first boot in safe mode), shows its progress on the TFT and the LED, and then restarts into the UF2 bootloader by
itself, so the drive is ready for the firmware. Without it, data left by another firmware in the queue banks makes
Reticulim answer `ERR STORAGE`.

Releases: a tag `v*` also creates a GitHub release with the firmware, the eraser, the HEX, `SHA256SUMS` and a licence
notice. The workflow is `.github/workflows/firmware.yml`; the site is assembled by `firmware/host/make-site.sh` from `web/`.

### 14.1 What you need

| Requirement | Version used by the project | Notes |
| --- | --- | --- |
| Arduino CLI | **1.3.1** | Single binary, no IDE needed |
| Heltec nRF52 BSP | git commit `b69d5fb6cc497555047467a36e7a256aa1b6bd56` (platform.txt 1.6.0) | Clone from `HelTecAutomation/Heltec_nRF52`. The Boards Manager 1.7.0 archive failed its checksum for the author. Board profile `heltec:nrf52:HT-n5262:softdevice=s140v6`. |
| Arm GNU Toolchain | **9-2019-q4-major** (`arm-none-eabi-gcc/g++`) | Newer GCC versions were not tried. The BSP's `tools/get.py` can fetch it. |
| CMSIS | 5.7.0 (BSP-provided) | Needed for Codec2's CMSIS-DSP FFT |
| Python | Python 3 (`pyserial` for the console helper) | `host/verify_uf2.py` and the BSP's `uf2conv.py` use plain Python 3; the exact minimum version was not determined |
| Git, `sh`/`bash`, `curl`, `tar`, `patch` | any recent | `fetch-deps.sh` clones pinned commits and applies patches |
| C++ compiler for host tests | clang/gcc with C++17 and `-fsanitize=address,undefined` | optional |
| Optional | Python RNS 1.6.0/1.6.1, LXMF 1.3.1, Sideband sources | only for `test-host.sh --rns` checks |

**Pinned library dependencies** (fetched by `firmware/fetch-deps.sh` into `.build/`, nothing to install by hand):

| Library | Commit / version |
| --- | --- |
| microReticulum (attermann) + `patches/microReticulum-withhold-proof.patch` | `5dd9af9c0559271c0efba97ed24cf4d8600c90a6` |
| Crypto (attermann fork, nRF52 TRNG via SoftDevice) | `984dc891330986c302a86c4e312d4f5abcc28359` |
| microStore | `d5282e6d8849dfd3a2ba9999a5ef403310ed292d` |
| ArduinoJson | `733bc4ee82630c88c0a619a883cd3a206efae977` |
| MsgPack / ArxContainer / ArxTypeTraits / DebugLog (hideakitai) | `1f552c31…` / `d6affcd0…` / `702de9cc…` / `b581f7dd…` |
| RadioLib | 7.8.1 (`2325a38a89dd0f0e402c19f67fe910111da1e246`) |
| Opus | v1.5.2 (`ddbe48383984d56acd9e1ab6a090c54ca6b735a6`, BSD) |
| Codec2 | 1.2.0 (`06d4c11e699b0351765f10398abb4f663a984f36`, LGPL 2.1, linked statically) |
| Adafruit GFX / ST7789 / Bluefruit / TinyUSB | bundled with the Heltec BSP (version not pinned) |

The stock rweather *Crypto 0.4.0* has no nRF52 entropy source; `fetch-deps.sh` moves it aside to `.build/disabled-libraries`.

### 14.2 macOS (verified — the maintainer's platform)

```sh
# Prerequisites: Xcode command line tools (git, clang), python3, curl. From the repository root:

# 1. Build environment from scratch: arduino-cli 1.3.1, Heltec BSP at the pinned commit,
#    Arm GCC 9-2019q4 and CMSIS 5.7.0 (from the BSP's own package index, checksums verified)
sh firmware/host/bootstrap-build.sh

# 2. Pinned libraries (clones, patches, copies Opus/Codec2 sources)
sh firmware/fetch-deps.sh

# 3. Host tests (optional but recommended)
sh firmware/test-host.sh

# 4. Build the firmware (also builds the codec library, checks the UF2), and the storage eraser
bash firmware/build-t114.sh
bash firmware/build-t114.sh --eraser
# results: firmware/.build/t114/t114.ino.uf2 (+ .hex, .elf), firmware/.build/eraser/eraser.ino.uf2
```

`bootstrap-build.sh` creates `firmware/.build` in the layout the other scripts expect and does nothing on a second run.
It is what the GitHub Actions runner uses; on macOS it is written for the same layout as the maintainer's hand-made
`.build` but has not been run there yet (the maintainer's Mac environment predates it; a `.build` moved from another
folder is fixed with `firmware/host/relocate-build.sh`).

`build-t114.sh` ends with `host/verify_uf2.py` (UF2 family `0xADA52840`, vectors, block addresses, application below the ring log). If you set `ARDUINO_*` in a new shell, repeat the exports.

**Flash:** connect the T114 by USB, **double-press Reset** to enter the UF2 bootloader (a drive named `HT-n5262` appears), copy `t114.ino.uf2` onto it. The board reboots by itself. (A harmless `Input/output error` from `cp` on the 1.3 MB image is normal: the bootloader resets as soon as it has the last block.) Or use the helper that also opens the console:

```sh
bash t114-console.sh .build/t114/t114.ino.uf2     # macOS only: waits for /Volumes/HT-n5262, flashes, opens miniterm
```

Keep only the node under test on USB; the UF2 bootloader exposes its own serial port, which the script handles.

### 14.3 Linux

| Architecture | Status |
| --- | --- |
| Linux **aarch64** | **Verified** — `bootstrap-build.sh` from an empty folder, then `fetch-deps.sh`, all 44 host tests and both builds without warnings (23 Dec 2026) |
| Linux **x86_64** | The GitHub Actions runner (Ubuntu 24.04); same script with the x86_64 Arduino CLI and Arm GCC. Verified once the first workflow run is green. |

```sh
sudo apt install git python3 curl tar bzip2 patch build-essential   # Debian/Ubuntu
# then the same four steps as on macOS (section 14.2)
```

Differences from macOS:

- `build-t114.sh` overrides `tools.uf2conv.cmd.macosx` only. On Linux the BSP's default `tools.uf2conv.cmd` (`tools/uf2conv/uf2conv.py`, run directly) is used — this is the path the aarch64 sandbox build takes.
- The bootloader drive mounts as `/media/$USER/HT-n5262` (or similar); copy the UF2 there. Add yourself to the `dialout` group for `/dev/ttyACM*` serial access.
- `t114-console.sh` is macOS-specific (`/Volumes`, `/dev/cu.usbmodem*`); on Linux use `python3 -m serial.tools.miniterm /dev/ttyACM0 115200` (or `screen`, `picocom`).
- `host/sandbox-arm-setup.sh` is the older agent-sandbox setup that borrows the BSP from an existing Mac `.build`; `bootstrap-build.sh` replaces it for a clean machine.

### 14.4 Windows

**Not tested.** The build scripts are POSIX `sh`/`bash` and use symlinks and `patch`, so the supported route is **WSL2 (Ubuntu)** with the Linux instructions above, working inside the WSL file system (not `/mnt/c`).

- Flashing: the simplest way is the [browser installer](#140-install-without-building-the-browser-installer) in Chrome or Edge. Or copy `t114.ino.uf2` onto the bootloader drive in Windows Explorer (WSL cannot see the USB mass-storage drive directly).
- Console: use any serial terminal on the node's `COMx` port at 115200 (PuTTY, Tera Term, `py -m serial.tools.miniterm COMx 115200`).
- Native Windows (MSYS2/Git-Bash) builds were not attempted; `t114-console.sh` will not work there. The BSP itself knows Windows (its `get.py` downloads a Windows toolchain and `platform.txt` points at `uf2conv.exe`), but this project's scripts have only been run on macOS and Linux.

### 14.5 First boot checklist

1. After flashing, open the USB console (115200). The boot summary is printed ~300 ms after the terminal attaches. `INFO`, `RNS` (expect `RUNNING … match=1`), `RADIO` (expect `READY`).
2. Set the clock (the watch does it automatically): `TIME <unix>`.
3. Install the [watch client](https://github.com/miramax777/Reticulum_Watch_ZephOS#11-build-and-install-macos-linux-windows) and pair it as in [section 5.2](#52-getting-the-two-together): **reboot the watch first**, then Settings → Device pairing → Search → `RNode Reticulim`; press USER on the node, compare codes, hold USER 2 s.
4. `ANNOUNCE`; Sideband should list the node as *Reticulim T114* (or your `NAME`).
5. Use `SET …` or the watch client's *Remote node* screen to match the radio parameters of your network.

---

## 15. Tests and tools

`firmware/test-host.sh [--rns]` builds and runs everything on the host with ASan/UBSan:

- **C++ unit tests:** queue (`store_test`, simulated NOR, 2176/1088 power-cut points), console (`console_test`), radio/airtime/settings (`radio_test`), LXMF parser (`lxmf_test`), TFT/button logic (`ui_test`), GPS/NMEA/telemetry/beacon (`gps_test`), voice DSP and transcoder (`voice_test`, also with the CMSIS-FFT variant), ring log (`ring_test`, random runs + ≈8000 power cuts).
- **`--rns`:** native microReticulum programs and Python checks against **real Python RNS / LXMF / Sideband** code (`check_link.py` with a real `LXMRouter`, `check_send.py`, `check_receive.py`, `check_telemetry.py`, `check_shared.py` …).
- **Tools:** `lora_peer.py` (Mac LoRa peer through an RNode), `sideband_rnsd.py` (shared Reticulum instance for Sideband), `voice_capture.py`, `verify_uf2.py`, `elf_addr.py` (fault address → symbol), `arduino_syntax_check.py`.
- Per-version hardware test plans: [`docs/test-plans/`](docs/test-plans/). The experiment journal is [`firmware/README.md`](firmware/README.md); the current handoff for developers is [`HANDOFF-NODE.md`](HANDOFF-NODE.md), the older combined one [`HANDOFF.md`](HANDOFF.md).

---

## 16. Known limitations

- **No node→watch audio path:** incoming voice from Sideband is acknowledged but neither stored nor delivered to the watch; playback of the watch's own recording is quiet (≈11 dB below the processed signal). Planned next: Codec2 → MP3 on the node and a faster node → watch transfer (the TX path is 20-byte notifications today).
- No sleep/low-power mode on the node; no measured current figures.
- Stamp validation, LXMF compression, propagation nodes and transport mode are not implemented.
- The private key is stored unencrypted in flash (no readback protection configured).
- Inbox: 52 KB ring (≈48 KB usable); a node outage or a very long watch absence can cost the oldest messages (`lost=` counter in `RING`).
- Outgoing text is limited to 192 bytes (queue record body); fresh pairing needs a freshly rebooted Bip 6 ([section 8](#8-bluetooth-link-and-pairing)).
- The LoRa side is only as legal as your settings: out-of-rule radio parameters are allowed with a warning. Check your local regulations (EU 863–870 MHz sub-band duty cycles).

Limitations of the watch client itself are listed in [Reticulum_Watch_ZephOS — Known limitations and roadmap](https://github.com/miramax777/Reticulum_Watch_ZephOS#16-known-limitations-and-roadmap).

---

## 17. Repository layout, licences, regenerating the figures

```
README.md                 this document
CLAUDE.md                 instructions for AI coding agents working in this repository
HANDOFF-NODE.md           current developer handoff (hardware, build, pitfalls, state, next steps)
HANDOFF.md                older combined handoff (watch + node, until 22 Dec 2026), kept as history
docs/PROTOCOL.md          watch ↔ node wire protocol (shared with the watch repository)
docs/test-plans/          per-version hardware test plans
docs/img/                 diagrams (SVG), node TFT mock-ups (PNG, GIF)
docs/tools/               make_diagrams.py, make_tft_images.py, svgkit.py (regenerate docs/img)
web/                      the browser installer page (index.html, flasher.js, style.css)
.github/workflows/        firmware.yml: build, host tests, Pages deploy, releases
firmware/                 node firmware, build scripts, host tests, project journal
  t114/                   the firmware sources
  eraser/                 the storage eraser for nodes coming from other firmware
  host/                   host tests and tools (bootstrap-build.sh, make-site.sh, ...)
  codecs/, patches/       Codec2 glue and the microReticulum patch
  zephyr/, ble_compare/   pairing experiments (diagnostic, not part of the product)
```

Regenerate the figures (Python 3; Pillow and DejaVu fonts for the TFT images):

```sh
python3 docs/tools/make_diagrams.py
python3 docs/tools/make_tft_images.py
```

**Related repositories.**

| Repository | What it is |
| --- | --- |
| [miramax777/Reticulum_Watch_Node_Mesh_Node_T114](https://github.com/miramax777/Reticulum_Watch_Node_Mesh_Node_T114) (this one) | Node firmware for the Heltec Mesh Node T114 V2 (C/C++, Arduino + SoftDevice S140, microReticulum, RadioLib, Opus, Codec2) |
| [miramax777/Reticulum_Watch_ZephOS](https://github.com/miramax777/Reticulum_Watch_ZephOS) | The Reticulim Watch client for the Amazfit Bip 6 (Zepp OS mini app, JavaScript) — required on the watch side |
| [attermann/microReticulum](https://github.com/attermann/microReticulum) | The C++ Reticulum implementation this firmware builds on |
| [markqvist/Reticulum](https://github.com/markqvist/Reticulum), [LXMF](https://github.com/markqvist/LXMF), [Sideband](https://github.com/markqvist/Sideband) | The reference Reticulum stack, LXMF and the client used for interoperability tests |

**Licences.** Project code: MIT (see `LICENSE`). Third-party components keep their own licences: Opus (BSD), **Codec2 (LGPL 2.1, statically linked — the build scripts let you rebuild the library)**, microReticulum, RadioLib (MIT), Adafruit/Heltec libraries and BSP. Licences of all dependencies were not audited exhaustively.
