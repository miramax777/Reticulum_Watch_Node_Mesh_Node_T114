# Reticulim · context handoff (22 Nov 2026)

A document for a new agent session. The detailed journal of all experiments is in `firmware/README.md` and `watch/README.md` (in Russian). This file holds what is needed to continue, without retelling every experiment. Communicate with the user in Russian.

## Goal

A Reticulum client on the **Amazfit Bip 6** watch itself (Zepp OS, firmware 4.6.0.3) exchanges data with a **Heltec Mesh Node T114 V2** (nRF52840 + SX1262, 868 MHz) directly over BLE, through the Nordic UART Service (NUS `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`). The phone and Sideband take no part in the working setup; the phone is needed only to install the app.

The user's requirement: standard BLE pairing with MITM protection (LE Secure Connections, level 4, 16-byte key), then stable exchange in both directions and restoring the secure link from the stored bond. Just Works and home-made application-level cryptography (PAKE) do **not** count as a solution. The target node firmware is **our own** on the T114; compatibility of the secure bond with the stock RNode 1.86 is not required.

## Main result (confirmed on hardware)

The Zephyr **r3** test bench (`RNode Z`, Numeric Comparison, L4, rotating RPA address, local identity 1) on the spare T114:

1. A fresh pairing with numeric comparison with the Bip 6 completed: `SMP RX op=0x0d DHKEY_CHECK` from the watch, `SEC_UPDATE level=4 key_bytes=16 security_err=0`, `PAIR_COMPLETE bonded=1`.
2. The bond with the IRK is stored: L4 is restored in ~200 ms without a repeated comparison after reconnecting, after a board Reset and after reflashing the same configuration.
3. With the phone's Bluetooth **off**, a full cycle over L4 went through: the watch writes KISS DETECT `C0 08 73 C0` to RX → the node answers DETECT_RESP `C0 08 46 C0` over TX (after 9 ms) → the TX counter on the watch is 1, the watch shows "RX write confirmed".

**What unlocked the pairing.** Earlier (13 Nov) the r3 image gave the same failure as all the others: after the comparison the watch did not send DHKey Check, and after 30 s came disconnect 0x05. The firmware was not changed. Before the success two conditions changed at once: **the watch was fully powered off and on** and **the phone's Bluetooth was on, the watch connected to Zepp** (in all failed experiments with the T114 the phone was off). Which of the conditions is necessary is **not established**; the fresh pairing succeeded once.

**Condition established (22–24 Nov, the `NEWID` command).** The Bip 6 completes a fresh pairing with numeric comparison **only as the first one per watch boot**: 4 of 4 first attempts after a full reboot succeeded, 4 of 4 attempts after a pairing already done in the same boot failed the same way (code shown, ✓ accepted, DHKey Check not sent). The phone is not needed and does not help; restarting the app does not help. An address cache on the watch is ruled out: the watch sees the new RPA after `NEWID` and still refuses. **Recipe: fully reboot the watch, then do the pairing first thing.** The bond survives a watch reboot (verified 24 Nov). Table of experiments: `firmware/README.md`, section "Zephyr r3 · the NEWID command and the condition for a fresh pairing".

## Why the old experiments should not be repeated

Before the success about 15 variants on the node side were tried; all gave the same failure on the watch side, so the cause was not in them. The user explicitly asked not to go in circles (see `feedback`). The negative variants:

- SoftDevice/Bluefruit (Arduino, `firmware/build-t114.sh --ble-*`): numeric comparison, pairing for the session only (bond=0), passkey entry on the node, a copy of the public key, Security Request from the node, "sports accessory" (Heart Rate in the advertisement) with and without a request, KeyboardDisplay.
- Zephyr (`firmware/build-zephyr.sh`): r2 (fixed address), r3 (RPA), L3 Legacy Passkey, P4 SC Passkey (the watch shows, the node enters), S4 (P4 with a fixed address), K4 (echo of the EncKey bit).
- Ways of starting on the watch: modes A (the subscription starts pairing), B, C (`mstPair`), the system accessory menu. The order and speed of the taps make no difference.
- The Mac (CoreBluetooth) succeeds with all these nodes — the node is correct. The same watch failure was reproduced with the Mac acting as the node too (PacketLogger).

Nature of the failure: the watch passes all steps that need no user response (SC Just Works works fully), but after ✓ in numeric comparison it does not send DHKey Check, and with PIN entry it does not show the code and does not send the first Pairing Confirm. ✗ on the watch gave the same 30-second timeout as ✓ — the user's response did not reach SMP. ATT on the watch kept answering meanwhile.

Important: **all** SoftDevice experiments were done before the success condition was found. **Confirmed 24 Nov:** on a rebooted watch the `--ble-compare` test bench (SoftDevice/Bluefruit, no code changes) completed the numeric comparison — `SEC_UPDATE mode=1 level=4 key_bytes=16`, `AUTH_STATUS=0x00 bonded=1 lesc=1`. The earlier SoftDevice failures are explained by the same condition; for pairing both platforms are fine.

The stock RNode 1.86 (node A7BB): Legacy Pairing, static PIN, DisplayOnly + MITM. The watch has no keyboard (IO = DisplayYesNo); by the Bluetooth method table this is Just Works → the MITM requirement cannot be met. A secure bond between the watch and the stock RNode is, by all appearances, impossible without changing the node firmware.

## Hardware and current state

| Device | State |
| --- | --- |
| Bip 6 | Zepp OS 4.6.0.3, A2435, Zepp developer mode. IO cap DisplayYesNo (`io=1 auth=0x0d`, key distribution 0x0b/0x0b). Dual-role device: its own GATT server (DIS, HID consumer control, Battery). In use: Reticulum Client GATT 0.3.4 (appId 1198684); also built: Reticulum Client 0.2.3 (appId 1198683, scanning and connecting without a GATT profile). Holds several bonds with former addresses of r3 identity 1 that were deleted on the board through `NEWID`; the working one is with identity `DB:62:A8:74:E7:3C`; connects from the public address `D8:80:3C:F7:D0:22`. |
| T114 A7BB | Stock RNode 1.86, LoRa 868.300 MHz / BW 125 kHz / SF7 / CR 4/5. **Do not reflash.** |
| Spare T114 | UF2 bootloader 0.9.0-2, Board-ID HT-n5262, S140 6.1.1, application from 0x26000. Currently (24 Nov, SoftDevice experiment): **`ble_compare` (RNode CMP, SoftDevice/Bluefruit)**, bond with the watch in InternalFS. To go back: `firmware/.build/zephyr-t114-r3/zephyr/zephyr.uf2`: **r3 + DETECT reply + NEWID** (banner `RNode Z / Zephyr 4.1.0 / r3 privacy / Numeric Comparison / L4 / DETECT reply / NEWID`, `LINK` prints `local=`/`remote=`). Identity 1 = `DB:62:A8:74:E7:3C`, **the bond with the watch is stored in NVS** (created 24 Nov after a watch reboot, verified after one more watch reboot). Backup copy of r3 before DETECT was added: `firmware/.build/zephyr-r3-pair-ok.uf2`. |
| Mac | All build tools in `firmware/.build/` (darwin-arm64), Python environments `.venv-rnode` (miniterm, rnodeconf) and `.venv-reticulum` (RNS). PacketLogger from Additional Tools for Xcode, Apple's Bluetooth diagnostic profile installed. |
| Phone | Android, Zepp. Holds an old bond with the spare T114's address from the RNode/SoftDevice era and can connect to it on its own (see "Pitfalls"). |

## Roles and limits of the agent's environment

- The agent works with the files of the project folder and in an isolated Linux sandbox (aarch64, no sudo). The toolchain in `firmware/.build` is macOS binaries and does not run in the sandbox. **Since 25 Nov the T114 firmware can also be built in the sandbox:** `sh firmware/host/sandbox-arm-setup.sh` installs arduino-cli 1.3.1 and Arm GCC 9-2019-q4 for Linux aarch64 (the same as on the Mac) into `/tmp` and builds an environment with links to the project's BSP; build with `ARDUINO_CLI=/tmp/armtc/arduino-cli ARDUINO_CONFIG=/tmp/ard/cli.yaml BUILD_OUT=/tmp/ard/build bash firmware/build-t114.sh` (the Mac outputs in `firmware/.build` are not touched). `/tmp` does not survive the session. The sandbox has network access; deleting files in the project folder needs `allow_cowork_file_delete`; git does not work in the mounted folder (lock files) — clone into `/tmp` (`DEPS_DIR=/tmp/deps sh firmware/fetch-deps.sh`).
- **Flashing the board, miniterm, PacketLogger, the Swift utilities and installing on the watch are done by the user on the Mac.** The agent edits the code, builds in the sandbox for checking and gives exact commands from the project root.
- The T114 sketch (Arduino), before handing it over for a build: `python3 firmware/host/arduino_syntax_check.py` and `sh firmware/test-host.sh`.
- Before handing Zephyr code over for a build, check the syntax: `python3 firmware/host/zephyr_syntax_check.py` (host gcc with the flags from `compile_commands.json` of the r3 build; the `#error` from `cmsis_core_m.h` is expected and ignored). This does not replace the ARM build.
- Git: the repository has **not a single commit**. From the sandbox do not run a plain `git status` — once it left `.git/index.lock` and could not delete it. Use `git --no-optional-locks …`. It is worth suggesting a first commit to the user.
- The user's `~/.codex/AGENTS.md` (restricting web access through Agent Reach) applies to Codex; the user allowed direct download of official sources and dependencies.

## Code and builds

**Zephyr test bench** — `firmware/zephyr/` (Zephyr v4.1.0 in `firmware/.build/zephyr-work/zephyr`, commit `7823374e`). `build-zephyr.sh` applies patches to this tree in place; currently applied: `smp-trace`, `smp-features`, `smp-legacy-pin`, `smp-sc-enckey` (the last two take effect only with their own Kconfig flags). Board `boards/heltec/t114_probe`: application [0x26000, 0xE7000), Zephyr NVS [0xE7000, 0xEB000). The UF2 writes only the application; the bond in NVS survives reflashing.

`firmware/zephyr/src/main.c` (one program for all variants, chosen through Kconfig): event log over USB CDC with timestamps; the USER button (P1.10) confirms numeric comparison; PIN entry over USB for the PIN variants; NUS RX/TX and Heart Rate with CCC at L4; test byte 0x54 on subscription or CCC restore; **DETECT_RESP reply to KISS DETECT** (added 22 Nov); for the NC variants (r2/r3) a line-based USB console with the commands **`NEWID`** (new address and IRK for identity 1, its bonds are deleted, the RPA is reissued immediately; not available in r2) and `ID` (identity address); in r3 the `LINK` line prints `local=` (the RPA on air) and `remote=`. SMP trace from the patch: `SMP RX/TX op=0x..`, `FEATURES RX/TX`, `PAIRING_FAILED reason`.

| Command (from the root) | Output in `firmware/.build/` | Name on air | Identity |
| --- | --- | --- | --- |
| `bash firmware/build-zephyr.sh` | `zephyr-t114-r2` | RNode Z (NC, fixed address) | 0 |
| `bash firmware/build-zephyr.sh --privacy` | `zephyr-t114-r3` | RNode Z (NC, RPA) — **working** | 1 |
| `--legacy-pin` | `zephyr-t114-legacy-pin` | RNode L3 (diagnostics only) | 2 |
| `--sc-pin` | `zephyr-t114-sc-pin` | RNode P4 | 3 |
| `--sc-pin-static` | `zephyr-t114-sc-pin-static` | RNode S4 | 4 |
| `--sc-enckey` | `zephyr-t114-sc-enckey` | RNode K4 | 5 |

Reflashing the old variants over newer ones is safe: Zephyr trims the identity list from NVS to its own `CONFIG_BT_ID_MAX`.

**Main Reticulim firmware** — `firmware/t114/` (Arduino + Heltec BSP, S140): standalone RNS identity, a non-volatile queue for 16 entries (`store.cpp`, writes through the SoftDevice), the command protocol `INFO/PUT/NEXT/GET/CANCEL/FORGET` (`console.cpp`) over USB and over NUS L4 (`nus_link.cpp`), Reticulum in its own task (`rns_node.cpp`, the `RNS` command, since 3a), LoRa since 3b (`radio.cpp` — the SX1262 task on RadioLib; `rnode_frame.cpp` — RNode frames and the 1% airtime budget; `rns_lora.cpp` — the Reticulum interface; `lxmf_data.cpp` — LXMF announce data; commands `RADIO`, `ANNOUNCE`), boot and fault diagnostics (`node.cpp`, `core_debug.cpp`). GPS is off. Dependencies: `sh firmware/fetch-deps.sh` (pinned commits), build with `bash firmware/build-t114.sh` (C++17, exceptions, full newlib), tests `sh firmware/test-host.sh [--rns]`, flashing and console: `bash firmware/t114-console.sh [uf2]`.

**Watch** — `watch/` (Zeus 1.10.0, API 3.0). `watch/gatt` is a diagnostic GATT client; shared logic in `watch/lib/probe.mjs` and `watch/lib/probe-page.js`; tests `npm test`. Installation: `cd watch && npm run preview:gatt`, then the QR code through Zepp developer mode. The "Checks" screen: the title shows the subscription state ("TX subscribed" does not change). **The result of the RX write is the first line under the title.** "Report → Journal" keeps the 64 latest events of an attempt. Zepp's public BLE API: `mstPair(connectId)` without passing a PIN; the SMP result is not available to the app.

**Mac utilities** — `watch/tools/`: `check-macos-nus.sh '<name>'` (the Mac as the central device subscribes to NUS TX), `--scan-only '<name>'`, `--tx-control [--encrypted]` (the Mac acting as the node "RNode T"); `summarize-pairing.py <file.pklg>` — SMP summary from PacketLogger. Watch ↔ Mac captures: `firmware/.build/ble-captures/`.

## Test procedure (working)

1. Rebuild r3: `bash firmware/build-zephyr.sh --privacy`.
2. Flashing: close miniterm (Ctrl+]), double-press Reset on the spare T114, `cp -X firmware/.build/zephyr-t114-r3/zephyr/zephyr.uf2 /Volumes/HT-n5262/`.
3. Log: `.venv-rnode/bin/python -m serial.tools.miniterm - 115200`, choose the port "T114 Zephyr SMP probe"; wait for the banner, `SELFTEST f4 rc=0`, `ADVERTISING rc=0`.
4. On the watch: **Reticulum Client GATT → Start search → Devices → RNode Z → Connect → Checks →** C · Pair first (fresh pairing) or D · Check RX → TX subscription → Write to RX (exchange).
5. Criteria: fresh bond — `SMP RX op=0x0d`, `SEC_UPDATE level=4 key_bytes=16 security_err=0`, `PAIR_COMPLETE bonded=1`; restore — `SEC_UPDATE level=4` without COMPARE; exchange — `NUS RX bytes=4 KISS DETECT`, `NUS TX DETECT_RESP rc=0`, TX counter on the watch +1, "RX write confirmed".

**Main T114 firmware (`firmware/t114`):** `bash firmware/build-t114.sh`, then `bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2` and a double Reset when prompted. The script copies the image, waits for the reboot and opens the console itself. Console only: `bash firmware/t114-console.sh`. Do not use an `until ls /dev/cu.usbmodem*` loop: it catches the bootloader's USB port.

**LoRa (3b) from A7BB on the Mac:** `.venv-rnode/bin/python firmware/host/lora_peer.py --port <A7BB port> --node 6f447b7c1e8c27fd259e5ed03a848add`. A7BB is not reflashed; RNS only sets its radio parameters. Close other programs using this port (rnsd, NomadNet, MeshChat) for the duration of the test. When both boards are connected, open the node console with `PORT=/dev/cu.usbmodem… bash firmware/t114-console.sh`: run without `PORT`, the script stops when there are two ports. Identify the ports like this: connect one board first, `ls /dev/cu.usbmodem*`, then the second.

**Sideband on the Mac through A7BB (plan from 30 Nov).**
- Run `.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port <A7BB port>`. This is a shared `rnsd` instance with A7BB on the node's parameters and with Sideband's `rpc_key` (without the key — errors `digest received was wrong`). `~/.reticulum` is not touched.
- Then start Sideband: it connects to `rnsd` as a client. Check: `.venv-rnode/bin/rnstatus --config firmware/.build/rnsd-a7bb`.
- After every Sideband start it needs to hear the node again: type `ANNOUNCE` in the node console or press "Query Network For Keys" in Sideband. Otherwise Sideband writes "The cryptographic keys for the destination address are unknown" (7 Dec).
  - Cause: a client of the shared RNS instance does not keep known keys between runs. It cannot get them from `rnsd` 1.6.0 either: there is no such RPC call there.
  - The node's announces after boot and after `TIME` go out before Sideband is started, so it does not hear them.
  - On 7 Dec neither the request nor `ANNOUNCE` helped. Looking for the cause.
    - The theory of a stale path in `rnsd` was not confirmed: I got the record field wrong, and `rnpath -d` answered that there is no path.
    - The node had the time, and yet `heard=0`: the node had not heard a single announce. It looks like there is no radio exchange between A7BB and the node at all — next check `rnstatus` and `RADIO`.
    - Main theory (11 Dec): Sideband was started before `rnsd`. Then Sideband itself becomes the shared instance with its own `~/.reticulum`, `rnsd` connects to it as a client and does not open A7BB. Sign: in the `rnsd` log the line `Started rnsd version 1.6.0 connected to another shared local instance, this is probably NOT what you want!` and no `Opening serial port`.
    - Plan from 11 Dec: first the radio without Sideband (`lora_peer.py`), then the strict order `sideband_rnsd.py` → wait for `Started rnsd` → Sideband → `ANNOUNCE` on the node.
    - **On 11 Dec everything worked following this plan.**
      - Radio both ways with `lora_peer.py`: announces and `m test`.
      - Sideband → node: `test` and `test2` over a link, signature verified.
      - The ring on the board: the first erase through the SoftDevice went through (`flash_erases=1 flash_errors=0`); 3 entries, `live_bytes=184` matches the calculation.
      - `ps` showed an `rnsd` running since 7 Dec; it was stopped.
      - Long text from Sideband (2939 bytes): the node stored it in full, but Sideband did not get the proof and sent the resource again.
        - Cause: `airtime_limit_short = 10` in our A7BB config: the RNode held the parts in its queue, and Python did not wait long enough for the proof.
        - Reproduced in `host/lora_channel.py`: 319 s versus 6.6 s.
        - The limit was removed from `sideband_rnsd.py` and `lora_peer.py`, a check `host/check_air.py` was added. Details in `firmware/README.md`.
      - If A7BB was unplugged (for example while flashing the node) or its port changed number, `rnsd` will not come back to it. Restart `sideband_rnsd.py` with the current port, then Sideband. Sign: the node's path requests (`path requested, again in …`) stay unanswered.
      - The other steps passed: Reset, power off, `DONE`, the watch, the 4 KB boundary. Details in `firmware/README.md`, "Rest of the board test".
      - `SEND` after a reboot waited for the second path request (2 min): the first retry is now after 30 s.
      - `PART` first answered `ERR INVALID` because of line editing with Backspace; without editing it works on the board (186 bytes, character boundary).
      - The console accepts Backspace and the arrow keys; new `LIST`, `PART <id>` without an offset. A build with this has not been flashed to the board yet.
      - Sideband on the Mac: Cmd+V pastes text only with the English keyboard layout. This is how Kivy works: the shortcut is recognised by the letter (in the Russian layout you get `м` instead of `v`). The language of the text itself does not matter.
      - Note: `rnsd -v` does not print received announces. Check like this: `rnpath --config firmware/.build/rnsd-a7bb <hash>` or `sideband_rnsd.py --trace` (lines `Destination … is now 1 hops away`).
  - `sideband_rnsd.py` now deletes the path table of the previous run itself. Otherwise `rnsd` would consider the node's announces without `TIME` old and drop them.
- The node needs the time: connect the watch or type `TIME <date +%s>` in the console. Without it `SEND` waits in the queue.
- Do not run `lora_peer.py` at the same time: there is only one A7BB port.
- Details and how to reproduce the setup (`host/check_shared.py`): `firmware/README.md`, "Sideband on the Mac".

## Pitfalls

- **microReticulum on nRF52** (details in `firmware/README.md`, "Step 3a"): clamp the X25519 key before `load_private_key` (`reticulumPrivateKey`); its TLSF pool replaces `new`/`delete` without locking — we use the system heap (`RNS_*_ALLOCATOR=RNS_HEAP_ALLOCATOR`); `Transport::start` without a registered FS aborts silently (in the log) — an FS is needed, currently `NoopFileSystem`; `-frtti` breaks linking of the core (`HardwareSerial`); the `dbgHeap*` functions from `debug.cpp` are replaced in `core_debug.cpp` so as not to pull in its `HardFault_Handler`.

- **The Arduino `loop` task stack is 4 KB** (`LOOP_STACK_SZ` in the Heltec core). `setup()` also runs in it. Initialisation with Bluefruit, Curve25519 and Ed25519 takes 5.6 KB. An overflow silently corrupts the heap, and the crash (`_malloc_r`, BusFault) happens much later. Do heavy work in your own tasks; on a fault look at `BOOT last_fault` and decode the addresses with the script `firmware/host/elf_addr.py`.

- **LoRa and Python RNS** (details in `firmware/README.md`, "Step 3b"):
  - the `LoRaInterface` example from microReticulum splits packets differently from RNode (flag in bit 3), so our own frames `rnode_frame.cpp` following RNode_Firmware are used;
  - Python RNS 1.6.1 appends to the announce data an 18-byte stamp extension (marker 0xC1), and microReticulum does not strip it — `announceAppDataSize()` does that;
  - our announces without a stamp are accepted as long as `STAMPS_ENFORCED = False`;
  - the node has no clock, so after its reboot a receiver with a stored path table drops new announces as "old" until the path expires. The time has to be obtained from the watch (plan 3c).
- **rnsd stopped with Ctrl+Z (14 Dec).** Ctrl+Z in zsh only suspends the program (state `T` in `ps`). Such an rnsd holds the A7BB port and the shared instance port 37428 but does nothing. All later rnsd, Sideband and `rnstatus` connect to it and stay silent: "Query Network For Keys" hangs, messages from the node get no proof, `rnstatus` writes `Local shared instance appears to be running, but it could not be connected … timed out`. Stop only with Ctrl+C; a hung one with `kill -9 <PID>`. Since 14 Dec `sideband_rnsd.py` and `lora_peer.py` refuse to start when 37428 is taken or the A7BB port is open by someone, and print the PID.
- **`fetch-deps.sh` before the 25 Nov fix**, when run again, moved the Crypto fork over the backup copy of rweather 0.4.0. Fixed; the original was restored from the Arduino index.
- **Arduino Crypto 0.4.0 (rweather) on nRF52 without a noise source** (warning `RNG.cpp:63`). Solved in 3a: `fetch-deps.sh` installs the attermann/Crypto fork with TRNG through `sd_rand`, and moves 0.4.0 to `.build/disabled-libraries`. If the `RNG.cpp:63` warning has come back, 0.4.0 was picked up again.
- **Library build noise** (`DebugLog … TRACE`, the deprecated `StaticJsonDocument` in MsgPack, GCC 7.1 notes about parameter passing) is suppressed by flags in `build-t114.sh`; the image does not change because of it (in the sandbox the sha256 matched). A clean build prints only the size lines and `OK: … UF2 blocks`, so any new warning is relevant.

- **One connection** (`CONFIG_BT_MAX_CONN=1`). The phone, Mac scripts or the watch's accessory auto-connect occupy the board. Sign of capture by the phone: CONNECTED and `SEC_UPDATE level=3` with no action on the watch — the phone has an old bond with the FICR address of the spare T114. The RPA in r3 avoids this; r2 (fixed address) with the phone on is risky.
- **One fresh pairing per watch boot.** Before every new pairing fully power the watch off and on. Without that the failure is guaranteed and says nothing about the node firmware.
- **`NEWID` leaves a "dead" bond on the watch** with the board's old identity. The bond limit on the Bip 6 is unknown — call `NEWID` only for fresh-pairing experiments.
- **The 30-second SMP timer.** Press USER in the first seconds after COMPARE.
- The test byte 0x54 goes out immediately when the subscription is restored from the bond, before "TX subscription" is pressed in the app, and **does not count**. Writing the CCCD again with the same value does not call the Zephyr handler. To check TX use the DETECT cycle.
- `cp -X` — without it macOS complains about extended attributes when copying the UF2.
- Entries for test nodes in the watch's system accessories cause auto-connect loops — delete them before a new experiment.
- Bonds created by the app through `mstPair` are stored somewhere on the watch. Where to delete them in the Bip 6 interface and whether there is a limit on the number of bonds is unknown.

## Next step (proposed to the user on 24 Nov)

The item on the repeatability of a fresh pairing was **closed on 24 Nov**: the recipe "reboot the watch → pairing" worked 5 times out of 5; the bond survives a watch reboot (L4 in 168 ms without comparison, DETECT → DETECT_RESP in 13 ms). Details: the end of the section "the NEWID command" in `firmware/README.md`. Not checked and not needed for now: whether a failed pairing or an encryption restore uses up the "single attempt"; in the instructions for the user, "if it fails, reboot the watch and repeat" is enough. An observation for robustness: in one connection encryption came on 18 s after CONNECTED (probably because of an action in the app), not after ~0.2 s.

**Chosen by the user on 24 Nov: one attempt at numeric comparison on SoftDevice/Bluefruit** on a freshly rebooted watch; it decides the platform of the main firmware (item 3 below). An image without code changes: `bash firmware/build-t114.sh --ble-compare` → `firmware/.build/ble_compare/ble_compare.ino.uf2` (the old file from 11 Nov is older than the sketch: rebuild). Layout checked from the UF2: the SoftDevice image occupies [0x26000, 0x44F00), Zephyr r3 [0x26000, 0x52200); Zephyr NVS [0xE7000, 0xEB000) and Bluefruit InternalFS [0xED000, 0xF4000) do not overlap, so the r3 bond will survive flashing there and back. Conditions: the phone's Bluetooth is off (the phone has an old bond with the FICR address on which SoftDevice advertises), the Mac scripts are stopped, there are no RNode CMP entries in the watch's accessories. Success: `AUTH_STATUS=0x00 bonded=1 lesc=1` and `SEC_UPDATE mode=1 level=4 key_bytes=16`; the earlier refusal: `AUTH_KEY_REPLY rc=0x0`, then `DISCONNECTED reason=0x05` without AUTH_STATUS. On refusal, one more attempt after a new watch reboot, then a conclusion. Going back: `cp -X firmware/.build/zephyr-t114-r3/zephyr/zephyr.uf2` without a rebuild. If the pairing succeeds, the watch will have a bond with the FICR address; r2 (identity 0) uses the same address, so after that do not flash r2 without taking this bond into account.

**Result on 24 Nov: success on the first attempt** (see `firmware/README.md`, section "SoftDevice/Bluefruit · numeric comparison on a rebooted watch"). **SoftDevice checks closed:** reconnection and a board Reset restore L4 without comparison (security comes on at the first access to a protected characteristic), the TX subscription and the RX write go through. On the BLE channel SoftDevice is equivalent to Zephyr r3. The board stays on `ble_compare` for now; going back to r3 is not required (r3 is a diagnostic bench: SMP tracing, `NEWID`, RPA).

**Decision (the agent's recommendation, accepted by the user on 24 Nov): the main firmware stays on Arduino + Heltec BSP + SoftDevice/Bluefruit.** Reasons: identity, queue and tests are already there; microReticulum builds with PlatformIO for ESP32/nRF52, depends on rweather/Crypto, ArduinoJson, MsgPack and has a storage adapter for the Adafruit nRF52 InternalFS (`USTORE_USE_INTERNALFS`); microReticulum_Firmware (an RNode fork, GPL-3.0) builds for `wiscore_rak4631`, the same nRF52840 + SX1262; the stock RNode runs on the T114 on this same stack. Under Zephyr, microReticulum and the LoRa driver would have to be ported. The main known rework: the `InternalFlash` queue driver in `firmware/t114/node.cpp` writes to NVMC directly, which is not allowed with SoftDevice enabled. The BSP has `flash_nrf5x_erase/write/flush` (`libraries/InternalFileSytem/src/flash/flash_nrf5x.c`: `sd_flash_*` with a semaphore and a SoC event from Bluefruit; writes go through a page cache shared with InternalFS, `flush` is needed before verifying). Proposed first step: move the queue to this path, add NUS with NC L4 to `firmware/t114` modelled on the basic `ble_compare`, test on the board pairing, restore, exchange and the queue with BLE active.

**Step 1 done in code on 24 Nov, awaiting an ARM build and a board test.** On flush the BSP's cached path erases and programs the whole page, so the `Flash` interface was moved from `erase` + `write` to `program(bank, image)`. `Store` assembles the page image with a seal in the last word. The driver in `node.cpp` calls `flash_nrf5x_write` and `flash_nrf5x_flush` under `InternalFS._lockFS()`. Key generation fails with SoftDevice enabled, so in step 2 the queue is opened before `Bluefruit.begin()`. Host tests pass: 2176 and 1088 interruption points, restart from a file. The new script `firmware/host/arduino_syntax_check.py` gives 0 diagnostics for `node.cpp`, `store.cpp` and `address.cpp`; it does catch an error in `node.cpp`, this was checked. The RTQ1 format did not change, the identity on the board will be kept. Step 2: NUS with numeric comparison in `firmware/t114`.

**First run on the board (24 Nov):** the ARM build passed (115004 bytes), but after flashing the USB port did not appear and the LED blinks. The main firmware was running on the board for the first time. Boot diagnostics added (`firmware/README.md`, section "Main T114 firmware · first run on the board"): a 10 s wait for the terminal, `BOOT stage …` stages, the stage in `GPREGRET2`, safe mode after an unfinished boot. With the diagnostics the boot reached `BOOT ready store=1 address=1` without a flash write: the snapshot already existed. The probable cause is a synchronous write at the first start while USB is connecting. In step 2, postpone the flash start until USB is connected, for no longer than ~2 s. Next: the queue test on the board: `INFO`/`PUT`/`NEXT`, power off, repeat. **Result:** `INFO` answered (IDENTITY `9877cd99…`, DELIVERY `6f447b7c…`), the first `PUT` and the following `NEXT` got no reply, the port did not disappear: the first flash write with USB connected breaks operation. A "diag 2" build was prepared with stage marks inside the write and in the commands, its own `HardFault_Handler` (mark + reset) and LED blinking in the loop. **diag 2:** a fault and a reboot inside `flash_nrf5x_flush` (`sd_flash_*` with SoftDevice disabled); the write was not saved. **diag 3** (awaiting a test): `Bluefruit.begin()` before the queue is opened, the key via `sd_rand`, marks via `sd_power_gpregret_*`, ACL output. If writing with SoftDevice enabled works, step 2 is built on this order: SoftDevice first, then the queue. **diag 3:** the same fault at `flash-flush` with SoftDevice enabled, the ACL is empty. It is a HardFault: in diag 1 the port stayed, in diag 2/3 the handler with a reset removes the port. **diag 4** (awaiting a test): PC/LR/xPSR/task PC/CFSR/HFSR/BFAR/MMFAR written to RAM at 0x2003C000 and printed at the next boot; addresses decoded with `firmware/host/elf_addr.py` from the ELF of the same build. **diag 4:** a fault in `_malloc_r` (precise bus error, BFAR 0x98735a03), so the heap was corrupted before the write. Probably the stack of the `loop` task overflowed (4 KB, and it runs `setup()` with Bluefruit, Curve25519, Ed25519 and printf). **diag 5** (awaiting a test): initialisation in an `init` task with an 8 KB stack, stack usage printed. For step 2: do not run heavy operations in the `loop` task. **diag 5: cause confirmed:** `init_used=5600 of 8192`, `loop_free=3312 of 4096`. `PUT 00…05` → `ACK STORED`, `NEXT` returns the record. The test after a power cut passed (the same addresses, the `00…05` record in place, a repeated `PUT` → `ACK ALREADY_STORED`): **step 1 closed**. **Step 2 closed (24 Nov, verified on the board):** the bond with the watch was restored without comparison (L4), DETECT both ways, `PUT` with an active connection → `ACK STORED`, after Reset L4 without comparison. **Reticulim watch app 0.4.0** (appId 1198683, `npm run preview:app`): a console main screen, gear → settings (language ru/uk/en/de, device pairing, green/red/yellow skins), auto-connect to the saved node; description at the start of `watch/README.md`; 31 tests pass, not yet tested on the watch. **Protocol v0 (25 Nov, verified on hardware together with app 0.4.0):** the USB console commands also work over NUS. Node: `firmware/t114/console.cpp` (shared parsing and execution, host test `host/console_test.cpp`), an RX ring buffer in `nus_link.cpp`, execution in the `loop` task, replies as 20-byte notifications. Watch: `NodeLink.request()`, DETECT and `INFO` after connecting, the node's LXMF address in the console and on the pairing screen. The next big step is microReticulum and LoRa on the node. **Reconnaissance 25 Nov** (`firmware/README.md`, "Step 3 · microReticulum reconnaissance"): needs C++17, exceptions and full newlib; a TLSF pool of the order of 100–200 KB; the attermann/Crypto fork gives the nRF52 TRNG through SoftDevice; **clamp the X25519 key before `Identity::load_private_key`**, otherwise the identity diverges from Python RNS; write LXMF ourselves; LoRa: the `LoRaInterface` example on RadioLib with RNode frames, T114 pins from RNode_Firmware. **Proposed plan for step 3:** 3a: build with dependencies (pinned commits), Crypto → fork, flags, an RNS task with its own stack, identity from our key, memory measurement, no radio; 3b: LoRa and the `lxmf.delivery` announce, reception on the Mac through A7BB; 3c: LXMF (sending and receiving, queue → messages); 3d: contacts and chats on the watch. The user confirmed the plan on 25 Nov. **3a in code** (dependencies, flags, RNS task, `RNS` command, host comparison with Python RNS, ARM build in the sandbox 509252 bytes). **3a closed (25 Nov, verified on the board):** `RNS RUNNING match=1` with the addresses from `INFO`; `heap_used=52608` of 205296 and stable; `stack_free=18420` of 24576; `loops` grows; watch L4 + `INFO`, the queue survived reflashing. The boot summary was lost when the console was opened: pyserial's input buffer reset eats it. In 3b the output is delayed by 300 ms. **3b in code (25 Nov, awaiting a board test):**
- RadioLib 7.8.1, a `radio` task, RNode frames, a 1% airtime budget;
- the `LoRa` interface, the `lxmf.delivery` announce ("Reticulim T114") 30 s after start and on `ANNOUNCE`, others' announces as `# RNS ANNOUNCE heard …` lines, the `RADIO` command;
- host comparison of announces with Python RNS 1.6.0 and 1.6.1 both ways;
- ARM build 632584 bytes (77%);
- on the Mac, `firmware/host/lora_peer.py` through A7BB.

**3b verified on the board (25 Nov): `lxmf.delivery` announces go through both ways.**
- The node hears "Mac A7BB": hops=1, rssi −36, snr 12.5.
- The Mac through A7BB hears "Reticulim T114": hops=1, rssi −34, snr 13.5.
- `RADIO`: `last_tx_ms=321/319`, `air_ms=638`, no errors.
- Fixed along the way:
  - airtime accounting: RadioLib's `getTimeOnAir()` gave 0 in the first build, now the time is computed by `loraAirtimeUs()`;
  - `t114-console.sh` carries on when `cp` fails: the bootloader reboots before macOS finishes writing the file;
  - `lora_peer.py` checks that the port has an RNode on it, not the node.
- Not tested: `PUT` with the radio running and the watch with the new firmware. Next: 3c (LXMF).

**3c, parts 1–2 in code (25 Nov, awaiting a board test; details in `firmware/README.md`, "Step 3c"):**
- **Time.** The `TIME <Unix>` command (app 0.5.0 sends it after `INFO`) sets the microReticulum clock. After the first setting the node repeats the announce.
- **Receiving LXMF as a single packet (OPPORTUNISTIC).** `lxmf_message.cpp` parses the message, `lxmf_receive.cpp` checks the signature against the sender's announce, writes the message to the inbox and only after that sends the proof of delivery.
- **Inbox storage.** A second `Store` in flash [0xE9000, 0xEB000); the application must end before 0xE9000. Commands `INBOX`, `READ [<id>]`, `DONE <id>`. Since 30 Nov the ring log replaces it, see below.
- **Watch.** After connecting, the app shows the number of messages and the oldest of them.
- **Mac.** `lora_peer.py m <text>` sends a message (packing in `lxmf_tools.py`, the bytes match LXMF 1.3.1).
- **Checks and size.** Host: 6 reception cases against Python RNS 1.6.0/1.6.1, proofs checked. ARM: 645328 bytes, RAM 39.4 KB.
- **Not done.** Delivery over a link (DIRECT, which Sideband and NomadNet use by default) and sending from the node: the next part of 3c.
- **Verified on the board on 25 Nov.** Time from watch 0.5.0, the announce repeated after the time was set, the message "Привет с Mac" ("Hello from Mac") through A7BB: verified, stored, proof on the Mac after 1.4 s. `INBOX`/`READ` work, the watch showed the message.
  - Found and fixed: a BLE reply was lost with a long connection interval (`# BLE REPLY not sent`); now `bleWrite` retries a chunk for up to 3 s. The fix has not been tested on the board yet.
  - `heap_used` 60.3 KB of 196 KB, peak stack of `rns` about 7.1 KB.

**3c, part 3 in code (25 Nov, awaiting a board test; details in `firmware/README.md`, "Step 3c · sending"):**
- **Sending from the node.** `lxmf_send.cpp`: queue records go out as single LXMF messages to recipients known from an announce. Retries with a pause from 30 s to 15 min; the timestamp is constant, so the message hash stays the same. After the proof the record gets the "delivered" state (the former reserved byte of `Message`); for an unknown recipient the node requests a path.
- **Console and queue.** The `SEND <recipient> <text>` command. The queue is under `queueLock`.
- **Mac.** `lora_peer.py` receives the node's messages and sends proofs for them.
- **Host.** `check_send.py`: a Python recipient decrypts the message and checks the signature; a retry with the same hash; the proof sets "delivered"; LXMF 1.3.1 `unpack_from_bytes` accepts the message.
- **Next.** Delivery over a link (Sideband, NomadNet), recipient memory in flash, a sending interface on the watch (3d).
- **Verified on the board on 27 Nov.** `SEND` and `PUT` with Cyrillic delivered in ~1.1 s. A retry without proof after 30 s with the same hash, then delivered. Follow-up changes (firmware built, not tested on the board):
  - the path is requested with a growing pause of up to 30 min;
  - `set_default_app_data`: the path response carries the name;
  - `lora_peer.py` requests a path to the node at start, so its messages are marked as verified right away.
- The queue on the board holds an old record `00…05` for `1111…11`: `CANCEL` + `FORGET`.

**3c, part 4 in code (27 Nov, awaiting a board test; details in `firmware/README.md`, "delivery over a link"):**
- **DIRECT reception.** `lxmf_service.cpp` (`lxmfServe`) accepts single packets, link packets (proof over the link) and uncompressed link resources up to 4 KB. Compressed and large resources are rejected by an exception from the advertisement callback, and the link is closed.
- **Name in the path response.** `set_default_app_data` moved into the service.
- **Mac.** `lora_peer.py`: the `l <text>` command sends DIRECT.
- **Host.** `rns_pipe_node.cpp` + `check_link.py`: the node's code behind a Python `PipeInterface`, real RNS traffic; with LXMF 1.3.1 a real `LXMRouter` delivers DIRECT and receives the node's messages. 29 checks.
- **Next.** A board test with `l` and with Sideband on the Mac through A7BB.
- **DIRECT verified on the board on 27 Nov** with the script: a link packet, a 288-byte text in one link packet, a 569-byte resource. The inbox keeps only the first 187 bytes of text, a limit of the current format.
  - Fixed: the console line buffer enlarged from 320 to 448 bytes (long text was being truncated a second time).
  - Fixed: `isnan()` does not work because of the Heltec platform's `-Ofast` (`-ffast-math`); NaN is checked by bits (`notANumber`).
  - **Sideband verified on the board on 30 Nov: works both ways.**
    - Sideband → node: a link packet and a 442-byte resource.
    - Node → Sideband: `SEND` proved in ~1.1 s.
    - Launch: `host/sideband_rnsd.py` (`rpc_key`, no `digest` errors). The setup is reproduced in the sandbox by `host/check_shared.py`.
    - In the first try (without the key) `SEND` got through only on the third attempt, after a new Sideband announce. Probable cause (from the RNS code, not proven): the shared instance deletes the path to a client whose connection was renewed.
    - A fix in code, not yet tested on the board: from the second unproved attempt on, `LxmfSender` requests the path again, like LXMRouter.
    - Next step: the ring log.

**Ring log, steps 1–3 in code (30 Nov, awaiting a board test; details in `firmware/README.md`, "Ring log"):**
- **Area.** 52 KB = 13 sectors, 0xDE000–0xEB000 (`t114.ld` `__ring_start`). The application must end below 0xDE000; it now ends at 0xD0F00. The queue and the identity at 0xEB000 are untouched.
- **Code.**
  - `t114/ring.h/.cpp`: a log of records, `RLG1` format, protection against power loss, compaction.
  - `t114/inbox.h/.cpp`: inbox messages in full, up to 4024 bytes.
  - `t114/ring_flash.cpp`: writes through SoftDevice, the event intercepted with `-Wl,--wrap=flash_nrf5x_event_cb`.
- **Commands.** New `PART`, `SHOW` (USB only) and `RING`. `INBOX`, `READ`, `DONE` as before, `MSG` compatible with watch 0.5.0.
- **Host.** `host/ring_test.cpp` (about 40 s with sanitizers); 43 checks in total.
- **The user's decisions.**
  - 52 KB.
  - When it is full, read messages go first; when the whole ring is live, the messages of the oldest sector.
  - Contacts: up to 64, only with a verified exchange.
  - Outgoing messages stay in the old queue for now; the old 4 test inbox messages are not carried over.
- **Next.** A board test (writing through SoftDevice is the main risk), then step 4, contacts: saving, restoring into Reticulum at boot, `CONTACTS`, a flash file for `rns_pipe_node` to check after a restart.
- **The user's priorities (27 Nov).** First finish and polish the text version: link, contacts and chats on the watch, storage in flash. Media (pictures, Codec2 voice) later, starting with research into the Bip 6 and Sideband formats. The user is going to solder an external 16 MB SPI NOR W25Q128 to the node for a permanent ring log. The current limits (resource up to 4 KB, inbox record 187 bytes, 16 records) are temporary; design the storage with it in mind. Earlier, on step 2: diagnostics simplified (boot summary when a terminal connects, no waiting and no `TRACE`), the `firmware/t114/nus_link.cpp` channel: NUS L4, numeric comparison with the USER button, Bluefruit bonds, the `RNode Reticulim` advertisement, a reply to KISS DETECT, events to the console as `# BLE …` lines. Details: `firmware/README.md`, section "step 2". Planned earlier: a clean-up of the diagnostics (remove `TRACE` from the commands and the 10-second terminal wait; keep the `init` task, the fault record and safe mode) and step 2.

**Contacts, radio settings, screen (11–12 Dec, in the code, awaiting a board test; details in `firmware/README.md`, section "Contacts, radio settings, screen and the USER button"):**
- **Contacts in the ring.** Up to 64, only after a verified exchange. Restored into Reticulum at boot. Commands `CONTACTS`, `CONTACT`, `DROP`.
- **Node name.** `NAME`, `NAME <ASCII>`, `NAME hex:<UTF-8>` (12 Dec): in announces at once, stored in the ring.
- **Unknown sender.** The node requests its path after 3, 20 and 60 s until it gets the key.
- **13 Dec, awaiting a board test.**
  - Battery in `CONFIG` and a bar on the screen.
  - Blocklist `BLOCK`/`UNBLOCK`/`BLOCKED`. Full silence: a blocked sender gets no proofs (packet, packet over a link, resource), the link is closed. For a resource: `patches/microReticulum-withhold-proof.patch` (applied by `fetch-deps.sh`). Link establishment and the reply to a path request cannot be hidden.
  - The LED blinks only while there are messages in the inbox; `SET led=0..100 silent=0|1`; `DONE ALL`.
  - Build with **-Os**: the application goes up to 0x95000 instead of 0xDC900; `T114_OPT=-Ofast` builds the old way.
  - **GPS (L76K, `Serial2` RX 37 / TX 39, VEXT P0.21).** `SET gps=0|1` (default 1), `GPS` (state and fix), `SENDLOC <address> [text]`: the position goes out as Sideband telemetry in `FIELD_TELEMETRY`, and the map button in the Sideband conversation shows it. The first fix sets the Reticulum clock. The format was checked on the host by Sideband's own `Telemeter.from_packed()` (`SIDEBAND_SRC`). ARM: up to 0x96500; host: 53 checks.
  - **Board, 13–14 Dec:** GPS works (first fix ~11 min by the window, clock from GPS). The LED on the T114 lights at a low level — fixed (`LedActiveLow`). Added: `view=`/`snr=` in `GPS`, up arrow + Enter repeats the command, battery ADC sampling 40 µs. GPS adds ~30 mA (Heltec: 20 → 51 mA). The external MX25R1635F on the T114 is an optional footprint U9, most likely not populated. ARM: up to 0x96800.
  - **14 Dec: SENDLOC → Sideband verified** (delivery in 2 s, a point on the map). A full outgoing queue now evicts the oldest delivered/cancelled entry (before, `ERR FULL` forever after 16 console `SEND`s). ARM: up to 0x96900; host: 54.
  - **14 Dec, board: everything verified** — the queue (8 SENDLOC in a row without `ERR FULL`), `GPS ` with a space, the blocklist (two Sideband attempts: `dropped, no proof, link closed`, after `UNBLOCK` the retry was delivered), watch L4 + `INBOX`/`READ`, `SET gps=0` → `ERR GPS_OFF`, `SET gps=1`. After a reboot GPS got a fix in 21 s.
  - **Watch 0.5.1 (verified 14 Dec):** shows the newest message (`LIST <N−1>` → `READ <id>`), 0.5.0 showed the oldest. Reinstalling via `preview:app` erased the settings file (the saved node), the L4 bond stayed — a repeated "Pairing" went through without a code, this is normal.
  - **Firmware 14–15 Dec (from another agent's review, awaiting the board; details in `firmware/README.md`, last section):** own `std::terminate` (a fault record + reboot instead of an eternal `_exit`; −30 KiB without the name demangler), the heap ends before the fault record at 0x2003C000 (`--wrap=_sbrk`), UART buffers 512 bytes, GPS off by default, a GPS icon on the screen. Board test: `FAULT HARD` / `FAULT THROW` (USB only). ARM: up to 0x8F000.
  - **Watch 0.6.0 (14 Dec, not installed yet; details in `watch/README.md`):** scrollable settings; "Remote node" (name, frequency/bandwidth/SF/CR as lists, power/airtime/LED as sliders, silent mode and GPS, "Apply" → a single `SET` + `NAME hex:`); "Contacts" (node contacts + aliases on the watch, adding by address); its own multi-tap keyboard РУС/ENG/123 and HEX. The user's decisions: aliases on the watch, its own large keyboard, "Apply" instead of instant sending, all four groups of settings. The Zepp system keyboard on the Bip 6 is Latin-only; voice input covers the Zepp Flow languages, without Russian, and goes through the phone. `npm test` 44/44.
  - **Firmware 15 Dec (awaiting the board; `firmware/README.md`, last section):** `HEARD` (the last 24 lxmf.delivery announces in RAM), `EVENTS ON|OFF` (lines `!MSG`, `!HEARD`, `!DLV`, `!GPS` to the connection that asked for them), `TEL` (what `SENDLOC` puts into the telemetry: precision 0/~100 m/~1 km, altitude, speed, course, battery + charging, die temperature, signal and status in the info line, RAM/NVM; stored in the ring). `SENDLOC` assembles the telemetry on the node, queue entry type 2. Host 56 (`check_telemetry.py` via Sideband's `Telemeter`), ARM up to 0x90B00.
  - **Watch 0.7.0 (15 Dec, not installed; `watch/README.md`):** chats on the watch (`reticulim-chats.json` + `chat-<address>.json`, lost on reinstall; later: the node's external flash and export to the phone via Side Service), the node is a buffer: `LIST`→`READ`/`PART`→`DONE`. Main screen: the "Nearby" feed (unread messages with dots: orange = trusted = has an alias, grey = unknown; then announces), a contacts icon, an orange dot in the title. Chat: bubbles, "Reply" (`PUT`), delivery states, "Contact card". GPS icon in a trusted contact's chat (grey/blue/green) → warning → menu → "Send position" (`SENDLOC`). Settings: "Telemetry" (`TEL`), "Journal" (formerly the console). `npm test` 52/52. **The plan for the big firmware and watch test is `TEST-PLAN-0.7.0.md` in the root** (blocks A–K, windows 1–3). **Verified 15 Dec** (D–K; C1–C2: no `FAULT` in the log).
  - **16 Dec, following the user's remarks (awaiting the board and the watch; plan: `TEST-PLAN-0.8.0.md`):**
    - **Firmware:** GPS beacon on the node (`BEACON ADD/DEL/OFF/SET/NOW`): one pulse for all recipients, one after another with a pause for the proof, no text, no retries, in RAM, not in flash; half of the airtime limit, up to 8 recipients; "do not send while I am standing still": 50 m. `SENDLOC … hex:`. `!GPS search` only after 3 s without a fix. Host 57, ARM up to 0x93A00.
    - **Watch 0.8.0 "Reticulim Watch":** rows in a `VIEW_CONTAINER` under a fixed header; main screen: trusted contacts and unknown senders who wrote, the connection in the settings, R red/yellow, everything green when connected; "Nearby" in the contacts; collapsing long messages; one-off telemetry with the text "📍 Position"; the beacon in the GPS menu and in the settings; interface size ×1/1.25/1.5; autonomy: always online / economy (+ reopen after sleep) / scheduled check via `@zos/alarm` (experiment); vibration and a popup. Background BLE is impossible in Zepp OS: App Service has no `mst*`. `npm test` 52/52.
    - **The GATT app** (`watch/gatt`) is no longer needed on the watch; the code stays in the project.
  - **16 Dec: 0.8.0 verified on the board and the watch.** Then 0.8.1 (awaiting a test; plan: `TEST-PLAN-0.8.1.md`):
    - **firmware:** `share=` and `tel=` in `BEACON`; when airtime is short the recipients are served in turn; airtime estimate without a fix; ARM up to 0x93D00;
    - **watch:** a "Reply" strip at the bottom of the chat with a slide-out panel; the name in the header is not tappable; a green corner on long messages; no beacon settings button in the chat; airtime share colours and a warning on "Apply"; a large card or a system notification, a click sound on a message; marquee labels at the large size; scheduled check: black screen, watch face, notification via a one-shot App Service.
    - **Not decided:** a short window for waiting for the beacon's proof instead of 10 s; the user did not answer.
  - **19 Dec: 0.8.1 verified.** Then 0.8.2 (awaiting a test; plan: `TEST-PLAN-0.8.2.md`):
    - **watch:** speed (no double redraw, widgets updated in place, one TEXT per message, wrap cache, 20 messages); a strip without dots; a fast slide-out panel, closed by a swipe down; a tap does not fire during a drag; a filled corner; a full-screen message card; an "Open" button in notifications; a new icon; click MPEG-1 44.1 kHz; connection auto-retry and `manualOffline`; a chain of one-shot alarms;
    - **firmware:** the time of announces heard before the clock was set; the `tel` estimate; the order of the pulse checks.
  - **20 Dec: 0.8.2 verified** (speed excellent, auto-connect works). Then watch 0.8.3, same firmware (plan: `TEST-PLAN-0.8.3.md`): the corner collapses; strict taps (press and release on the same widget, `MOVE_OUT`, release distance, blocked while the panel slides out, `GESTURE_DOWN` closes); the scheduled check shows the main screen and the card with vibration and a click, after 10 s it goes to the watch face.
  - **21 Dec: 0.8.3 verified** ("almost perfect"). Then watch 0.8.4, same firmware (plan: `TEST-PLAN-0.8.4.md`): a 76 px corner with a 160×120 zone; no taps while scrolling; sound "off / click / watch sound" with a click test on the screen; the scheduled check stays on the main screen; leaving by one's own choice (the question "Exit / Keep in background", closing while the screen is on) stops the checks, being closed by the system after the screen went off continues them.
  - **22 Dec: 0.8.4 verified, except the scheduled check** (with the screen off the app stayed alive, and the check was not set) **and the click** (the watch has one player). Watch 0.8.5 (plan: `TEST-PLAN-0.8.5.md`):
    - 4 s after the screen goes off, the app sets the check itself and goes to the watch face;
    - the check follows "Popup style", and with the screen dark it gives a watch notification;
    - one player; 0.4 s of silence before the click.
  - **20 Dec: after installing 0.8.5, `mstBuildProfile -> false`, the watch does not connect** (probably the BLE profile of the killed background instance of 0.8.4). Cured by restarting the watch.
    - Watch 0.8.6: the profile handle in the settings and its removal at the next start; after two `false` no auto-retries, a hint "Restart the watch" in the settings; exit and sleep first disconnect from the node.
    - **Pitfall:** when debugging the app in the scheduled-check mode, before installing a new version leave the app with the "Exit" button, or restart the watch after installing.
  - **0.8.6 verified** (after restarting the watch the connection works, the click is audible). Watch 0.8.7 (plan: `TEST-PLAN-0.8.7.md`):
    - screen off: disconnect from the node at once, the next check after the chosen time from that moment, watch face;
    - while the app is running there is no alarm at all;
    - in Economy mode it also disconnects when the screen goes off.
  - **0.8.7 verified.** Watch 0.8.8 (plan: `TEST-PLAN-0.8.8.md`), same firmware:
    - the title is the connection state: "Connecting to node…" / "Reading data…" with running dots, "Online", "Offline", "No node";
    - every chat has a badge with the number of unread messages (orange for trusted, grey for a stranger, "99+");
    - a short vibration when "Vibrate on a message" is switched on;
    - the click test is removed from the settings.
  - **0.8.8 verified.** Watch 0.8.9 (plan: `TEST-PLAN-0.8.9.md`): the exit question in all modes (in "Economy" and "Always online": "Exit" / "Cancel", without "Keep in background"), so that a swipe or the top button does not throw you out of the app.
  - **0.8.9 verified.** Watch 0.8.10 (plan: `TEST-PLAN-0.8.10.md`): a message arriving while the screen is on keeps the screen on for 15 s (with `!MSG` and from the card; `setPageBrightTime` maximum → `resetPageBrightTime`), in "Economy" and in the scheduled-check mode; a palm turns it off as before.
  - **20 Dec: 0.8.10 verified with remarks.** Watch 0.9.0 and firmware (plan: `TEST-PLAN-0.9.0.md`):
    - **watch:** screen off = pause, not leaving to the watch face: when the screen comes on, the same place; after being closed by the watch, the same chat or "Where" (`setWakeUpRelaunch` always in "Economy" and "Scheduled check"); the end is only "Exit";
    - **watch:** positions of chat partners: main screen, a button in the chat, a "Where" screen with an arrow (compass, north up without calibration), "Radar", "Ask for the position", "My position" (the node's GPS only with a fresh fix, the watch GPS with a warning);
    - **firmware:** receiving telemetry, `LOC`, `!LOC`, `ASKLOC`, messages with only fields do not go to the inbox.
  - Watch 0.9.1 (addition: `TEST-PLAN-0.9.1.md`): a "Switch off / Switch on the watch GPS" button on "Where" and "Radar" (the app itself switches the watch GPS on, no system setting needed); a long press on a chat on the main screen → "Clear the chat history".
  - **21 Dec: firmware with `LOC`/`ASKLOC`, watch 0.9.0 and 0.9.1 verified** ("all fine overall").
  - **21 Dec: voice messages, step 0** (plan: `TEST-PLAN-0.10.0.md`):
    - the user's decisions: a voice message is no longer than 10 s; file ceiling 2 MB; all three operating modes are kept;
    - **firmware:** `VOICE BEGIN/…/END`: a file from the watch in base64 chunks, the node checks order, size and CRC and shows it on USB;
    - **Mac:** `firmware/host/voice_capture.py` assembles the file in `firmware/.build/voice/` and parses the format;
    - **watch 0.10.0:** "Voice: test": recording up to 10 s, playback, sending to the node with a speed readout, a probe of playback formats (MP3 8–32 kHz, Ogg Opus, Codec2 1200/700C/2400).
    - **Next:** based on the recording format, choose the transcoding on the node (Opus → Codec2) and the format for playback on the watch (Codec2 → MP3).
  - **21 Dec, step D verified:** MP3 8–32 kHz, also from the data directory, plays, Ogg Opus is silent; Codec2 2400 is the best, 1200 is of medium quality, 700C is poorly intelligible.
    - Recording: "no recorder". The cause: the undocumented permission `device:os.mic` is needed.
    - Recording format: `opus_demo` (length BE32, final range BE32, packet; 16 kHz mono).
    - Watch 0.10.1 with the permission; `voice_capture.py` makes `.ogg`, `.wav` and Codec2 versions from the recording (plan: `TEST-PLAN-0.10.1.md`).
  - **21 Dec, 0.10.1 verified:** recording 19,597 bytes, CRC matched. 7.3 s of sound with a 10 s timer. Codec2 2400 with gain was chosen.
    - Firmware: a position request makes at most 3 tries.
    - Watch 0.10.2: counting from START, length by packets, journal (plan: `TEST-PLAN-0.10.2.md`).
    - Codec assessment for the node: an Opus decoder and Codec2 2400 take 115 KB of flash, ~50 KB of RAM during transcoding, 1–2 s per message.
    - **0.10.2 verified:** the position request stopped after 3 tries, recording 10.16 s. The green LED was lit all the time: the InternalFS library turns it on when writing the queue (wrong polarity in the variant). Fixed: `ledPoll` restores the level once a second.
    - **LED verified on the board** ("the fix is right").
    - **Step 1a (plan: `TEST-PLAN-voice-1a.md`):** the node sends a voice message over a link as a resource (`lxmf_link_send.h`). `VOICETEST <address>` sends a Codec2 2400 test recording (1050 bytes). Checked against LXMRouter in the sandbox.
      - **Verified on the node 21.12:** it reached Sideband (Python) and played, delivery 4.1 s.
      - Fixed after the test: the link is opened only when the path is known; a new path during the pause starts an attempt at once; after "no link" the path is reset; no path for 10 min means refusal.
      - The test recording became quieter: −5 dB instead of +3 dB; before, it was rasping.
      - Retest: section D of the plan.
      - The user asked about filters: "clearer, even if it sounds like a robot". Variants A–E are in `firmware/.build/voice/compare/`. He chose **E**: clarity matters more than naturalness.
    - **Step 1b (plan: `TEST-PLAN-voice-1b.md`):** the node transcodes the watch's recording itself into Codec2 2400 with filter chain E.
      - Opus v1.5.2 and Codec2 1.2.0 are pinned in `fetch-deps.sh`. `build-codecs.sh` builds them into the precompiled library `ReticulimCodecs`; `build-t114.sh` calls it by itself.
      - Modules: `voice_dsp.h` (processing), `voice_transcode.h` (two passes, 16 kHz → 8 kHz), `voice_node.h` (file in the heap, work in the RNS task).
      - Commands `VOICESEND <address>` and `VOICEDUMP` (USB only). `voice_capture.py` saves `-node.c2` by itself.
      - Host: `voice_test`, the spectrum matches ffmpeg E within ~1 dB. ARM: 0xB2700.
      - Not verified on the board: transcoding time, stack and heap.
      - First run on the board (21.12, evening): `VOICE FAILED`. In the watch's recording one packet had no 8-byte header, the other packets were intact (checked by `final range`). Parsing now looks for the next header, the packet without a header is decoded, `final range` is checked. A retest is needed: plan 1b, starting at A4.
      - **Second run: VERIFIED 21.12:** transcoding of 10.24 s in 13.7 s, `VOICESEND` reached Sideband. The user: "just superb… intelligibility is top-notch, let's keep it"; filter chain E is locked in.
      - After the run: Codec2 with `-O2` and CMSIS FFT (`codecs/codec2_fft_cmsis.c`, 512 points only), Codec2 heap 31.5 → 12 KB, time breakdown in READY, `VOICETEST` through the same processing, `VOICEDUMP` fixed in `voice_capture.py` (+`--dump`). Retest: section E of plan 1b.
      - **Section E: VERIFIED 22.12:** transcoding of 10.16 s in 10.7 s (Opus 2.5 s, Codec2 4.3 s, filters 2.8 s, Reticulum 1.1 s), at its minimum the heap has 40 KB free, the stack 11.6 KB. `VOICESEND` delivered in 8.1 s, "speech quality very intelligible".
      - 35 bytes were missing in the recording: now the node writes a `# VOICE FRAMING …` line with the position and the bytes.
    - **Bluetooth speed watch → node (22.12, plan: `TEST-PLAN-0.11.0.md`).**
      - Node: `BANDWIDTH_MAX` (MTU 247), asks for the MTU and long packets itself, 15 ms interval during the transfer, commands `BLE` and `BLETEST`, `VOICE BIN` with a reply every 4096 bytes.
      - Watch 0.11.0: "Test Bluetooth" (sizes 20…244, the best one is saved), binary voice sending, other commands wait while a file is being sent.
      - **0.11.0 VERIFIED:** MTU 247, packets 251, all sizes up to 244 pass; 27 KB in 25.7 s. The watch accepts the 15 ms interval and immediately returns to 40 ms.
      - **0.11.1 VERIFIED** (`TEST-PLAN-0.11.1.md`): the old file is deleted before writing, no tail. Writes every 182–186 ms, ~1.3 KB/s: it is the watch that waits.
      - **0.11.2 (plan: `TEST-PLAN-0.11.2.md`), written, not tested on the watch.** The user's wish: no acknowledgements along the way, only a CRC at the end. Node: `VOICE BIN <size> <crc> [TEST]` → `ACK VOICE BIN 0`, the reply comes by itself after the last byte; counts of write requests/commands in `# VOICE BLE`. Watch: `sendFileStream`, a queue of up to `depth` writes in flight for the file bytes, a queue probe 1/2/4/8 in "Test Bluetooth" (`settings.bleDepth`).
      - **Queue probe 22.12:** depth 1: OK; depth 2: the node got 19 of 20 writes (`ERR VOICE TIMEOUT 4636`), the pace unchanged at 191 ms. Zepp silently drops a write handed over before the previous one is confirmed; `mstWriteCharacteristic` is always a Write Request (`write requests 20, commands 0`).
      - **Finding:** the `@silver-zepp/easy-ble` library (in `watch/node_modules`) calls the undocumented `mstWriteCharacteristicWithoutResponse(profile, uuid, buffer, length)`, a write without response (Write Command). Whether it exists on the Bip 6 is unknown. This is the next speed candidate (proposed to the user).
      - Watch 0.11.3: the whole journal (one entry = one wrapped text).
      - **0.11.4 (plan: `TEST-PLAN-0.11.4.md`), written, not tested on the watch.** The user agreed to test the write without response. Watch: `link.fast` (`''` / `c<n>` / `b<k>`), a `probeFast` probe in "Test Bluetooth", `settings.bleFast`. Node: no request for the 15 ms interval, RX ring buffer 8 KB, `ring max` in `# VOICE BLE`. After this test: voice in chats.
    - The user's question 22.12: after restarting Sideband the node does not see its Announce and "Query Network For Keys". First suspicion: `rnsd` is not running, or Sideband started its own instance without A7BB; we are waiting for the check (`ps`, `rnstatus`, `RADIO rx`, `ANNOUNCE`).
      - **0.11.4 VERIFIED 22.12:** the write without response exists, only one at a time; voice 26 KB in 15.2 s (140 ms per write). The speed topic is closed.
    - **Voice messages in chats (22.12, plan: `TEST-PLAN-0.12.0.md`), written, not tested on the board or the watch.** The user's decisions: hold "Reply", a review screen, 10 minutes → "Retry". Node: `VOICE BIN … TO <address> <id>`: transcodes and sends by itself; `!NDLV`, `VOICESTATE`. Watch 0.12.0: `chat-voice.js` (recording, review screen, playback), `voicemsg.mjs` (send queue), automatic Bluetooth settings before the test.
    - **0.12.0 VERIFIED 22.12** ("all works overall"). Remarks → watch 0.12.1 (`TEST-PLAN-0.12.1.md`): a short hold gave "Error: empty file" (now "Too short…" in the app's language, threshold 1 s); playback on the watch is quiet. The cause: the watch plays the raw recording, speech at −32 dBFS, while the node sends the processed one, −20.8 dBFS. Zepp has no gain, the system volume is already at 100 %.
    - Next: the return path node → watch (Codec2 → MP3 on the node, transfer to the watch). It is needed both for incoming voice messages from Sideband (currently the node does not store messages without text) and so that one's own voice message on the watch sounds as it does for the recipient. After that: transcoding during reception.
    - The next big step (voice → Sideband): an outgoing link and Resource from the node (microReticulum can do it), storing outgoing voice messages in the ring (they do not fit into the 192-byte entries of the outgoing queue), a transcoding task, a record button in the chat.
- **Cyrillic (13 Dec).** The console accepts UTF-8 (Backspace deletes the whole character). The screen uses its own font `t114/font_cyr.cpp` (source `host/font_glyphs.py`).
- **Verified on the board 12 Dec:** contacts, radio settings, 869.525 MHz, the screen during pairing with the Mac.
- **Radio settings.** Frequency, bandwidth, SF, CR, power, airtime limit: `CONFIG`, `SET key=value …`, `SET defaults`. Applied at once, stored in the ring, they warn about going outside the EU sub-band rules.
- **T114 screen (ST7789) and the USER button.** During pairing a press shows the code, a 2 s hold confirms. Outside pairing a press shows the settings for 10 s.
- **Mac.** `sideband_rnsd.py` and `lora_peer.py` accept `--frequency --bandwidth --sf --cr --txpower --airtime`.
- **Testing the screen during pairing without risk to the bond with the watch.** From the Mac: `bash watch/tools/check-macos-nus.sh "RNode Reticulim"`, with the app on the watch closed.
- **Next.** Menu on the watch: settings (`CONFIG`/`SET`) and contacts (`CONTACTS`/`CONTACT`).

**Watch app (decided 24 Nov):** leave the diagnostic Reticulum Client GATT (appId 1198684, `watch/gatt`) as it is: it is needed for testing step 3 and stability. Build the user app separately on appId 1198683 (currently the outdated Reticulum Client 0.2.3, `watch/page`) with shared logic in `watch/lib`. The user will send a list of the features he wants. Features with data (messages, contacts, delivery status) depend on the watch ↔ node protocol over NUS, which is defined in step 2. Then back to r3 and a decision on the platform for the main firmware. In the watch app, after mode C there is no way to go to D on the same connection (only "NUS profile" without an RX write): the workaround is reconnecting; fixing the interface is postponed to item 4 of "Later".

### Done 22–24 Nov (the former next step)

**Find out what is needed for a fresh pairing: a watch reboot or a connection to the phone.** Implemented and verified on the board: see `firmware/README.md`, section "the NEWID command".

Original plan: in `main.c`, add line-by-line reading of the USB console for the NC variant (currently the console is not read in NC) and a command, for example `NEWID`. It stops advertising, drops the connection, calls `bt_id_reset(1, NULL, NULL)` (a new address and IRK for identity 1; the bonds of this identity are deleted) and starts advertising again. The watch will not be able to resolve the new RPA and will see an unknown device, so every pairing will be fresh without deleting the bond on the watch. From the Zephyr 4.1 sources (`subsys/bluetooth/host/id.c`): for `BT_ID_DEFAULT` (0) the call is forbidden, so r3 with identity 1 fits, not r2; while this identity is advertising it returns −EBUSY (first `bt_le_adv_stop()`); inside, it runs `bt_unpair(id, NULL)`, and the new address and IRK are saved in settings. The identity number in `main.c` does not change. Then experiments one at a time: (1) watch rebooted, phone off; (2) watch not rebooted, phone on; if needed, (3) a repeat of the original successful condition. Each experiment is one attempt of C · Pair first with a full log.

## Later (approved by the user, in order after the step above)

1. (Postponed: the condition has been found, the recipe with a reboot is acceptable.) If the recipe turns out to be inconvenient: Zepp OS system logs via Android (the Zepp app or adb), searching for SMP/pairing entries, then obtaining firmware 4.6.0.3 and reverse engineering the pairing confirmation path.
2. Stability: long exchange, many reconnections, distance, the watch falling asleep.
3. Functionality: move the secure BLE channel into the main T114 firmware and move towards Reticulum/LXMF. First decide whether to move the main firmware to Zephyr or to repeat numeric comparison on SoftDevice/Bluefruit under the conditions found.
4. Watch interface: show the result of the last operation more visibly than "TX subscribed" in the title.

## Sources

- Codex chat: https://chatgpt.com/s/cx_6b0348eb21d0819182a9a91b87c013ee (ends with the agent's question about the phone type; after that the work continued in this session)
- `firmware/README.md`: sections "Zephyr r3 · first completed Bip 6 pairing with numeric comparison", "Zephyr r3 · the NEWID command and the condition for a fresh pairing" and all earlier experiments. **Warning:** on 22 Nov the agent accidentally overwrote this file. Lines 1–319 were restored from an old snapshot in `.git/objects` (they may lag behind the lost version); the section about the first r3 pairing was restored verbatim from the session context. If a full copy turns up (Time Machine, Codex sessions), compare against it. `firmware/README.recovered-from-git.md` is a copy of the snapshot; delete it after the comparison.
- `watch/README.md`: the watch app and experiments with the Mac

## Starting prompt for a new session

> We continue the Reticulim project. Read `HANDOFF.md` in the project root, then, if needed, `firmware/README.md` (sections from the end). The condition for a fresh Bip 6 pairing has been found (a watch reboot, one pairing per boot); the next step is in the section "Next step". I do the builds and flashing on the Mac; you edit the code and check the syntax with the script `firmware/host/zephyr_syntax_check.py`.
