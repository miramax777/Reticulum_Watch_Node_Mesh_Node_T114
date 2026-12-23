# Reticulim on the Heltec Mesh Node T114 V2

The first increment is an autonomous identity and a non-volatile outgoing queue. On power-up the T114 creates or loads its keys and restores the queue without a client. USB CDC gives access to the local queue. SX1262, GPS and BLE are disabled at the application level in this version. There is no Reticulum/LXMF messaging over the air yet.

## Repeating the checks

From the project root on this Mac:

```sh
cd firmware
./test-host.sh
RNS_PYTHON=../.venv-reticulum/bin/python ./test-host.sh --rns
./build-t114.sh
```

The first command needs only C++11 and the ASan/UBSan sanitizers. The second additionally builds the same address computation code with Arduino Crypto 0.4.0, loads a public test vector into Python RNS 1.6.0 and compares both results. With a different directory layout you can set `CXX`, `CRYPTO_SRC`, `RNS_PYTHON` and `ARDUINO_CLI`. The key for the tests is set in the host code. The firmware gets 64 bytes from the nRF52840 hardware RNG with bias correction.

Without an ARM toolchain (for example, in the agent's sandbox), the syntax and types of the sketch sources are checked by `python3 firmware/host/arduino_syntax_check.py` from the project root: the host g++ with the flags from `compile_commands.json` of the last `t114` build and all BSP libraries in the search path. Errors in BSP headers on a 64-bit host are expected and are ignored. This is not a replacement for the build on the Mac.

The queue test carries an image of two flash pages between two processes and checks the identity, the destination address and the binary body. The NOR model repeats the write order on the board (erasing the page, then programming all words in ascending address order) and interrupts the first creation of the state at 2176 points and an update of a non-empty queue at 1088 points, and also reproduces the loss of the reply after a successful commit. Before the switch to writing through the SoftDevice (24 Nov 2026) there were 86 and 199 points: back then the snapshot and the commit word were written separately. FIFO, repeats and ID conflicts, a full queue, cancellation, freeing a record and CRC corruption are tested. Power loss and the bootloader's behaviour during an update are still to be tested on a physical board.

The build produces the application in `.build/t114/t114.ino.uf2`, Intel HEX and ELF. The script checks the UF2 family 0xADA52840, the vectors and the addresses of all blocks. The command only builds the image. The tested profile was `heltec:nrf52:HT-n5262:softdevice=s140v6` for the T114, S140 6.1.1, with the application starting at 0x26000. Whether the bootloader installed on a particular V2 is compatible with this layout still needs a hardware test.

## Tools for a clean environment

The following were used: Arduino CLI built from source v1.3.1, the official Heltec BSP at commit `b69d5fb6cc497555047467a36e7a256aa1b6bd56` (the platform version in `platform.txt` is 1.6.0), GNU Arm Embedded 9-2019q4, CMSIS 5.7.0 and Arduino Crypto 0.4.0. When installed through the Boards Manager, the Heltec 1.7.0 archive failed the checksum verification. For this build, the BSP sources from Git and verified GCC/CMSIS packages were used.

For a new installation on macOS with Arduino CLI in PATH, run from `firmware/` in a clean dependency directory. The environment variables apply to all commands in the block. In the working copy above, the tools are already prepared in `.build/`.

```sh
export ARDUINO_DIRECTORIES_USER="$PWD/.build/sketchbook"
export ARDUINO_DIRECTORIES_DATA="$PWD/.build/arduino-data"
export ARDUINO_DIRECTORIES_DOWNLOADS="$PWD/.build/downloads"
export ARDUINO_BUILD_CACHE_PATH="$PWD/.build/arduino-cache"
sdk="$ARDUINO_DIRECTORIES_USER/hardware/heltec/nrf52"
mkdir -p "$ARDUINO_DIRECTORIES_USER/hardware/heltec"
git clone https://github.com/HelTecAutomation/Heltec_nRF52.git "$sdk"
git -C "$sdk" checkout --detach b69d5fb6cc497555047467a36e7a256aa1b6bd56
(cd "$sdk/tools" && python3 get.py)
arduino-cli core update-index
sh fetch-deps.sh   # since step 3a, instead of arduino-cli lib install Crypto@0.4.0
./build-t114.sh
```

Instead of the SDK downloader `get.py`, you can point to already installed dependencies with the links `$sdk/tools/gcc-arm-none-eabi` to a directory with `bin/arm-none-eabi-g++` and `$sdk/tools/CMSIS` to a directory that contains `CMSIS/Core/Include`. The verified build used this option.

## Local acknowledgements

USB CDC, 115200, one ASCII command per line (LF or CRLF). The client chooses a stable 16-byte operation ID and repeats the same ID, address and body if the reply is lost. The destination address takes 16 bytes. The address, ID and body are hex-encoded. The body contains 1–192 arbitrary bytes. The operation ID applies only to the local queue.

| Command | Reply and action |
| --- | --- |
| `INFO` | `IDENTITY <hash> DELIVERY <hash>` — the public RNS hash and the `lxmf.delivery` destination address. |
| `PUT <id> <destination> <body>` | `ACK STORED <id>` after writing, verifying and committing to flash. A repeat gives `ACK ALREADY_STORED <id>` without a write. Different data under the same ID gives `ERR ID_CONFLICT <id>`. |
| `NEXT` | The first active record in order of arrival, `QUEUED <id> <destination> <body>`, or `EMPTY`. Reading keeps the record. |
| `GET <id>` | The record's data with the state `QUEUED` or `CANCELLED`, or `ERR UNKNOWN_ID`. |
| `CANCEL <id>` | After the cancellation is saved — `ACK CANCELLED <id>`. An exact repeat of `PUT` for a cancelled record returns the same state. |
| `FORGET <id>` | Explicitly frees the slot of a cancelled record. `ACK FORGOTTEN <id>` ends the repeat protection of this ID. For an active record — `ERR STILL_QUEUED`. |

The queue has 16 slots, including cancelled records. When it is full, a new operation gets `ERR FULL`; existing records remain accessible. After an indeterminate write result, the application replies `ERR STORAGE` until a restart. After recovery the client repeats `PUT` with the same ID. None of these replies confirms radio transmission or delivery to the recipient.

Example for a separate test board with this image:

```text
INFO
PUT 00000000000000000000000000000001 11111111111111111111111111111111 d09fd180d0b8d0b2d0b5d182
NEXT
```

Wait for `ACK STORED`, cut the power, then request `INFO` and `NEXT` again. Both addresses and the record must match the originals. Repeating the `PUT` line must return `ACK ALREADY_STORED`. This console does not apply to working RNode 1.86 devices.

## Storage format and recovery limits

Two banks of 4096 bytes are located in the range [0xEB000, 0xED000) immediately before the Heltec InternalFS. The linker and the UF2 check protect the application boundary. The little-endian RTQ1 format stores the generation, the number of records, 64 bytes of private key material (X25519, then the Ed25519 seed) and the occupied records. On the first start, a separate bit in the second bank lets an unfinished initialisation of the first one be resumed. Unknown content without a usable copy leads to a storage error.

On a change, the inactive bank is written as a whole: the firmware builds the page image in RAM (snapshot, 0xFF padding, commit word at the end), erases the page and programs it in ascending address order, so the commit word is written last. Then it compares the whole page and checks the CRC32. At startup the newest valid generation is selected. A power loss during an update leaves the previous commit available. With *subsequent* corruption of the medium, a rollback to an older copy is possible, including the loss of the last operation. Corruption of both copies blocks writing. The CRC detects accidental corruption. Keys and messages are stored in the clear in the internal flash; the private key is not given out through the console. A full chip erase will destroy the identity and the queue.

There is one writer here; each change needs one page erase. This is a budget for the rare messages of a prototype. Before active traffic, the flash endurance has to be estimated and the storage moved to a log with wear levelling. Since 24 Nov 2026 the driver does not access the NVMC directly: this is forbidden while the SoftDevice is running. Writes go through `flash_nrf5x_write` and `flash_nrf5x_flush` from the InternalFileSystem library of the Heltec package. Inside, `sd_flash_page_erase` and `sd_flash_write` are called: with the SoftDevice disabled they are synchronous; with it enabled, the BSP waits for a SoC event from Bluefruit. These functions share their page cache with InternalFS, where Bluefruit stores bonds, so the driver holds the `InternalFS._lockFS()` lock for the whole operation. When flushing the cache, the BSP always erases and reprograms the whole page, so the write format was switched to whole pages. The RTQ1 format and its data on the boards did not change. The driver does not receive BSP errors; they are caught by the page comparison and the CRC. The hardware RNG is also not directly accessible while the SoftDevice is running: the key is created only on the first start, so the queue must be opened before BLE starts. Otherwise the first initialisation will end with `ERR STORAGE`.

## Before exchange between clients

Python RNS 1.6.0 in the installed package names **microReticulum** by Chad Attermann as a C++ implementation of Reticulum for 32-bit MCUs. It is a candidate for the nRF52840. So far only the cryptographic primitives, the computation of the two addresses, the queue and USB are linked in. The microReticulum build for the T114, peak RAM under load and the compatibility of its transport with Python RNS are not yet confirmed. In this run, the public search through Agent Reach failed with the error `require_running: command not found`. [The microReticulum project](https://github.com/attermann/microReticulum)

1. Connect the board's key, clock, entropy and transport to microReticulum. First, on the bench, get the reference Python RNS to receive and verify a standard announce for `lxmf.delivery`. Separately measure the stack and heap headroom on the nRF52840.
2. Add building, signing and parsing of a real LXMessage. Save the message identifier and serialised bytes for retransmission after a restart. Test both sides on one short opportunistic message with the reference Python LXMF, including signature verification and duplicate suppression at the recipient. Get the time for LXMF independently of the USB client.
3. Connect the SX1262 through the stack's interface with the bench's current parameters 868.300 MHz, BW 125 kHz, SF7, CR 4/5 and an RNode-compatible frame format. On a separate T114, test the announce, two-way exchange with Python RNS/LXMF through the standard RNode, and keeping an incoming message until a client connects. For the remote delivery status, choose a verifiable proof with precisely defined semantics.

## Numeric Comparison test on the spare T114

In the trace 3 build, the board prints its state when a USB terminal is opened and when the BLE state changes. The `advertising` field shows whether the library considers advertising active; `connections` is the number of connected clients. If initialisation fails, the failing stage is printed. A free board retries a failed advertising start at intervals of at least five seconds. The full name RNode CMP is sent in the main packet. After `advertising=1 connections=0` appears, check visibility over the air with `bash watch/tools/check-macos-nus.sh --scan-only 'RNode CMP'` from the project root.

The diagnostic application `ble_compare` publishes Nordic UART under the name **RNode CMP**. It replaces the application on the selected board. LoRa and the RNode protocol are absent from this image. Build from the project root: `bash firmware/build-t114.sh --ble-compare`. Artifact: `firmware/.build/ble_compare/ble_compare.ino.uf2`.

- Before installing, identify the board and the SoftDevice version from `INFO_UF2.TXT` on the bootloader USB drive of the spare T114. The profile used is HT-n5262, S140 6.1.1, application start 0x26000. On the spare board with bootloader 0.9.0-2 and S140 6.1.1, the first image started, and the watch and the USB terminal showed the same numbers. The user reported a pairing timeout after an attempt at keyboard entry.
- On a compatible test board, after installing, open USB CDC in a terminal at 115200 (for example, `.venv-rnode/bin/python -m serial.tools.miniterm /dev/cu.usbmodemXXXX 115200` from the project root). Then on the Bip 6 select **RNode CMP → Connect → Tests → A · No pairing → TX subscription**.
- Compare the number on the Bip 6 and in the USB terminal. If they match, briefly press the **USER** button on the T114, wait for the line `Local confirmation: USER.` and confirm with the check mark on the watch. Press right away; the board's confirmation window is 25 seconds. The board also accepts `y` or `Y` over USB and replies `Local confirmation: USB.`. If only Enter or line feeds arrive, the board keeps waiting. A disconnect during the wait and a timeout are printed to the terminal. For the test, the LE Secure Connections and MITM requirements on the subscription are kept. The terminal prints the pairing status and the result of queueing the test byte. On the watch, "TX subscribed" and "TX notifications: 1" are expected. There is no need to send the confirmation code.

On the next run, the user confirmed that the numbers matched and got `Local confirmation: USER.`. The fragment sent has no pairing or subscription status after that. The Bip 6 still showed "TX subscription" with both confirmation orders.

In the diagnostic build, `RNode CMP trace 2: connected` appears in the USB terminal on connection. For this, open the terminal before connecting from the watch. After an attempt, save the lines `AUTH_KEY_REPLY`, `DHKEY`, `AUTH_STATUS`, `SEC_UPDATE`, `DISCONNECTED` and `TX subscribed` that actually appeared. For the two SoftDevice calls, `rc=0x0` means that the stack accepted the corresponding reply. The `AUTH_STATUS=0x00` event confirms that authentication completed. On error, `error_src` shows the source given by the stack (0 — local, 1 — remote). The security level arrives in a separate event. The presence of the subscription is confirmed by a CCCD write and checked with the TX counter on the watch. If the comparison was already saved, a reconnect may go straight to the security update.

The trace is built in a separate copy of Bluefruit52Lib only for the bench image. Statuses and sizes go into the log; cryptographic keys are not printed to it. For an independent check of the same board, you can disconnect the watch, leave the USB terminal open and from a second terminal run `bash watch/tools/check-macos-nus.sh 'RNode CMP'` from the project root.

In two Bip 6 attempts with the trace 2 build, the board got `rc=0x0` for DHKEY_REPLY and AUTH_KEY_REPLY. After the first attempt an HCI disconnect `0x05` (Authentication Failure) was logged. The fragment of the second ends at AUTH_KEY_REPLY. Both fragments lack AUTH_STATUS, SEC_UPDATE and the subscription confirmation. The macOS check must use the same spare board named RNode CMP. The previous successful macOS test with A7BB used the stock firmware and PIN entry.

The macOS check on the same RNode CMP gave four `NUS TX isNotifying=true` replies. On the first pairing, after manual comparison of the number, the board reported `SEC_UPDATE mode=1 level=4 key_bytes=16` and `AUTH_STATUS=0x00 bonded=1 lesc=1`. In the following visible sessions level 4 was restored without a new dialog. The disconnect code 0x13 is consistent with the test utility explicitly disconnecting right after confirming the subscription. In the first session, the TX handler reported a send error after the disconnect line; in two more, that the byte was queued. Reception of the byte on the Mac was not measured by this test.

On trace 3, the phone occupied the board's only BLE connection. After it was disconnected, the watch found RNode CMP again. In mode C, an explicit Pair before opening the profile led to a numeric comparison. In the first attempt, after successful local DHKEY_REPLY and AUTH_KEY_REPLY replies, the board logged a 0x05 disconnect and resumed advertising. The second fragment ends at AUTH_KEY_REPLY. Both fragments lack SEC_UPDATE and AUTH_STATUS.

### Pairing for the current session only

The variant for the spare T114 is built with `bash firmware/build-t114.sh --ble-compare-session`. The image is in `firmware/.build/ble_compare_session/ble_compare.ino.uf2`. The device name is RNode CMP. The bench keeps the LE Secure Connections requirements, numeric comparison and security level 4 for TX. The board offers `bond=0`, zeroes the key distribution masks for future sessions and does not use storage to load or save keys and the subscription. To return to the previous experiment, use the original image in `firmware/.build/ble_compare/ble_compare.ino.uf2`.

Turn off the phone's Bluetooth. In the watch app 0.3.1 select RNode CMP and **Tests → C · Pair first**. In the USB log, `SEC_PARAMS local_bond=0` marks a new parameter exchange; `peer_bond` reflects the watch's request. If `SEC_INFO: peer requested a saved key` appears instead of a new exchange, this is a separate attempt to use a previously saved bond. After the numbers match, confirm them on the board and the watch. Success of the new pairing is shown by `AUTH_STATUS=0x00 bonded=0 lesc=1` and `SEC_UPDATE mode=1 level=4 key_bytes=16`. Then on the same connection you can test the NUS profile, the subscription and the TX counter. On a disconnect, save the log, including SEC_PARAMS, SEC_PARAMS_REPLY and the last status line.

On the Bip 6, two C attempts were made with the phone's Bluetooth off. In both, the board declared `local_bond=0`. The watch requested `peer_bond=1 peer_lesc=1 peer_mitm=1 peer_io=1` (DisplayYesNo). The SoftDevice returned `0x0` for SEC_PARAMS_REPLY, DHKEY_REPLY and AUTH_KEY_REPLY. After the USER confirmation, the first attempt ended with HCI 0x05 (Authentication Failure), the second with 0x13 (Remote User Terminated Connection). Both logs lack SEC_UPDATE and AUTH_STATUS. Then advertising resumed. Changing the bond-saving mode did not give a working connection. The order of SMP messages between the watch and the T114 and the exact cause of the failure are unknown from these logs.

### Entering the watch's code over USB

For the spare HT-n5262, the command `bash firmware/build-t114.sh --ble-compare-input` builds `firmware/.build/ble_compare_input/ble_compare.ino.uf2`. In this build, the board declares KeyboardOnly, offers bonding and requires LE Secure Connections with MITM for NUS TX. The goal is to test Passkey Entry with the watch in the display role. The firmware is meant for the bench named RNode CMP.

After installing, open the USB terminal at 115200. The sign of this build is the line `RNode CMP INPUT`. Turn off the phone's Bluetooth and on the watch select **RNode CMP → Connect → Tests → C · Pair first**. When the board prints `INPUT requested`, type exactly six digits from the watch and press Enter in the terminal. Leading zeros count. To cancel, type `n`. After 25 seconds the board cancels a request left unanswered.

The line `INPUT_REPLY submitted=1 rc=0x0` means that the SoftDevice accepted the entered digits. On a fresh successful pairing, `AUTH_STATUS=0x00 bonded=1 lesc=1` and `SEC_UPDATE mode=1 level=4 key_bytes=16` are expected. When a previously saved bond is restored, SEC_UPDATE may come straight away. After level 4 is reached, select **NUS profile → TX subscription** and check the counter of received notifications on the watch.

In the first attempt with this build in mode C, the watch showed "Pair request". The six-digit code did not appear on the screen. The board received the input request, waited for the timeout and sent a cancellation (`INPUT_REPLY submitted=0 rc=0x0`). The SoftDevice reported a local timeout (`AUTH_STATUS=0x01 error_src=0`), then the connection closed (`reason=0x05`). For comparison, on the same image reconnect, select **Tests → A · No pairing**, wait for "Profile ready" and press **TX subscription**. In this variant, pairing may be triggered by access to the protected TX descriptor. Compare whether the code appeared on the watch after the input request on the board.

In mode A on the same INPUT build, the board again received the input request and returned `INPUT_REPLY submitted=0 rc=0x0` after 25 seconds of waiting. The system dialog with digits did not appear on the Bip 6. The board logged a 0x05 disconnect and resumed advertising. There is no AUTH_STATUS in this log. The user then saw a failed connection message on the watch.

### Encrypted subscription without a code on the spare board

For a separate bench experiment, `bash firmware/build-t114.sh --ble-just-works` builds `firmware/.build/ble_just_works/ble_compare.ino.uf2` for the HT-n5262. The USB banner is `RNode CMP JW`. The board declares NoInputNoOutput, offers Just Works pairing for one session and requires encryption for the TX subscription. Such pairing has no protection against active device impersonation (MITM). The bench sends one test byte 0x54 on subscription. The build does not save session keys and does not load old keys.

On the watch select **RNode CMP → Connect → Tests → A · No pairing**. Wait for "Profile ready" and press **TX subscription**. No input in the terminal is needed. For a fresh Just Works session with LE Secure Connections, `AUTH_STATUS=0x00 bonded=0 lesc=1` and `SEC_UPDATE mode=1 level=2` are expected. Delivery of the byte is confirmed by the TX counter on the watch going up. On failure, save the USB log from connection to disconnect, including the SEC_PARAMS lines and AUTH_STATUS events if they appeared.

On a Bip 6 with firmware 4.6.0.3 this experiment passed. The board logged `SEC_UPDATE mode=1 level=2 key_bytes=16`, `AUTH_STATUS=0x00 bonded=0 lesc=1` and `TX subscribed; sample queued.`. The TX counter on the watch went up by 1. The `RNode CMP JW` banner confirmed that the right image started after the macOS warning about copying the UF2's extended attributes.

In mode D with GATT 0.3.2, the watch also showed "RX write confirmed". A DETECT request write went through the GATT interface. The JW bench does not handle the DETECT command at the application level and does not print a separate USB line on receiving RX.

### Numeric comparison with a separate copy of the public key

For the spare HT-n5262, the command `bash firmware/build-t114.sh --ble-compare-copy` builds `firmware/.build/ble_compare_copy/ble_compare.ino.uf2`. The banner is `RNode CMP NC COPY`. In the previous variant, Bluefruit temporarily reversed the coordinates of the peer's public key right in the buffer it had passed to the SoftDevice. Here the data is taken from the DHKEY_REQUEST event, and the conversion for CryptoCell is done on a copy. The order of the replies to DHKEY_REQUEST and to the user's confirmation is kept. The link between the old behaviour and the disconnect on the Bip 6 remains a hypothesis.

After loading the image onto the spare board, open the USB terminal, turn off the phone's Bluetooth and connect from GATT 0.3.2 to RNode CMP. Select **Tests → D · Check RX → TX subscription**. If the numbers match, confirm on the watch and briefly press USER on the board. For a new bond, `SEC_UPDATE mode=1 level=4 key_bytes=16` and `AUTH_STATUS=0x00 bonded=1 lesc=1` are expected. Check the TX notification and the RX write. After success, close the app, reconnect and check that level 4 is restored without another numeric comparison. On failure, save the events up to DISCONNECTED, including timestamps. The number for comparison may be hidden.

On NC COPY, the watch and the board showed the same number, and the firmware logged the USER confirmation. From PASSKEY_DISPLAY to the successful local AUTH_KEY_REPLY 4.981 s passed, from AUTH_KEY_REPLY to the 0x05 disconnect 25.018 s. The whole interval from PASSKEY_DISPLAY to the disconnect was 29.999 s. SEC_UPDATE and AUTH_STATUS are absent from the log. The buffer change alone was not enough to complete the pairing. The exact source of the timeout and the protocol state on the watch are unknown from these events.

### Security request from the T114 before the profile is opened

The command `bash firmware/build-t114.sh --ble-security-request` builds a separate image `firmware/.build/ble_security_request/ble_compare.ino.uf2` for the spare HT-n5262. It uses numeric comparison, bonding and the level 4 requirements for NUS from NC COPY. On the peripheral-role connect event, the T114 calls `BLEConnection::requestPairing()` once. Per the S140 API, this is an SMP Security Request from the peripheral. The central decides whether to start pairing or restore the previous encryption.

Turn off the phone's Bluetooth, open the USB terminal and check for the banner `RNode CMP NC REQUEST`. On the Bip 6 with app 0.3.2, press only **RNode CMP → Connect**. `SEC_REQUEST accepted=1` shows that the call was accepted on the board. Do not open "Tests" until there is a result. When both devices show the same six digits, confirm on the watch and with the USER button on the T114. For a fresh bond, `SEC_UPDATE mode=1 level=4 key_bytes=16` and `AUTH_STATUS=0x00 bonded=1 lesc=1` are expected. At level 4, test D, the subscription and the RX write, then a reconnect. If there is no dialog and no security update 40 seconds after connecting, save the available log; separately note whether SEC_PARAMS or SEC_INFO appeared after SEC_REQUEST.

On NC REQUEST, the board's request was accepted, SEC_PARAMS arrived 77 ms later, and the watch showed a matching number before the NUS profile was opened. The user confirmed on both devices. From PASSKEY_DISPLAY to AUTH_KEY_REPLY 6.661 s passed, then to the 0x05 disconnect 23.331 s. In total 29.992 s from showing the number, against 29.999 s on NC COPY. SEC_UPDATE and AUTH_STATUS are absent from both logs. Changing the initiator did not remove the fault.

A check on the already installed image: when the same numbers appear, confirm USER on the T114, wait for AUTH_KEY_REPLY and immediately press the cross in the watch's system dialog. Compare the reaction time and the AUTH_STATUS and DISCONNECTED events with the experiment where the check mark was pressed on the watch. Confirming USER before the watch's rejection rules out the board's own 25-second input timer. A quick rejection will show that cancelling on the watch affects the exchange; by itself it will not explain the behaviour of the check mark.

In the NC REQUEST check attempt, the user confirmed the number on the board and pressed the cross on the watch. From PASSKEY_DISPLAY to DISCONNECTED 29.991 s passed, including 22.843 s after AUTH_KEY_REPLY. When the check mark was pressed on the same build, the interval was 29.992 s. Both logs have a 0x05 disconnect; SEC_UPDATE and AUTH_STATUS are absent. In the available events, the board did not distinguish the outcomes. The watch does not pass the time of the on-screen press into this log.

### Comparison through the system accessory search

Keep Reticulum Client closed and open the system search for sports accessories on the watch, if available. First check whether RNode CMP is offered with NC REQUEST installed. If the watch filters the list by sports services, the variant `bash firmware/build-t114.sh --ble-accessory` adds the Heart Rate service (0x180D) and the chest strap sensor type to the advertising. The image `firmware/.build/ble_accessory/ble_compare.ino.uf2` is meant for the spare HT-n5262. The name stays RNode CMP. The USB banner is RNode CMP ACCESSORY. The bench does not send heart rate measurements. NUS, the security request from the board, manual numeric comparison and the level 4 requirement are kept.

Select RNode CMP in the system list. If the numbers match, press USER on the board and the check mark on the watch. On a fresh successful pairing, SEC_UPDATE mode=1 level=4 and AUTH_STATUS=0x00 bonded=1 lesc=1 are expected. If the system menu holds the link, then to test the client first end the current connection while keeping the bond, and wait for advertising=1 connections=0. Then check that level 4 is restored and test mode D in Reticulum Client. The visibility of the accessory and the management of its connection through the system interface of Bip 6 4.6.0.3 need a test on the device.

In the Bip 6 system search, the board appeared after the Heart Rate service was added. After agreeing to add the accessory, the watch reported an error. The board got PASSKEY_DISPLAY and 611 ms later logged DISCONNECTED with reason 0x13 (the remote side terminated the connection). 5 ms later, the deferred handler returned AUTH_KEY_REPLY 0x3002 for the closed connection. There was no USER confirmation, SEC_UPDATE or AUTH_STATUS. Why the watch decided to end the connection is unknown.

### System search without a security request on connect

The command `bash firmware/build-t114.sh --ble-accessory-passive` builds the image `firmware/.build/ble_accessory_passive/ble_compare.ino.uf2` for the spare HT-n5262. The USB banner is RNode CMP ACCESSORY PASSIVE. The device still advertises Heart Rate and provides NUS. The measurement subscription and NUS TX descriptors require level 4. The board skips the security request in the connect handler. The start of pairing depends on what the watch does. A successful write of the measurement subscription is marked by HR notifications=1. The bench does not send heart rate readings.

Keep Reticulum Client closed, select RNode CMP in the system search and confirm adding it. If a separate screen with a number appears, compare it with the terminal and confirm on both devices. For a fresh secure bond, SEC_UPDATE mode=1 level=4 key_bytes=16 and AUTH_STATUS=0x00 bonded=1 lesc=1 are expected. On failure, save the log from connected, including SEC_PARAMS or SEC_INFO if they appeared. Adding to the system list does not by itself confirm pairing.

On ACCESSORY PASSIVE, the watch showed a six-digit number that matched the T114's number. The user confirmed on both devices and briefly saw "Connected" in the accessory list. The board logged AUTH_KEY_REPLY rc=0x0 5.411 s after PASSKEY_DISPLAY. 24.588 s after the local reply the link closed with 0x05. The whole interval from PASSKEY_DISPLAY to the disconnect was 29.999 s. SEC_UPDATE and AUTH_STATUS are absent from the log. The watch later showed a pairing error. Unlike ACCESSORY with the request from the board, the system menu got as far as the comparison, but the move to level 4 was not logged in this mode either.

If the RNode CMP entry stayed in the system list after the error, the next check is one reconnect to this entry without deleting or re-adding it. SEC_INFO marks a request for a saved key. Restoration is confirmed by SEC_UPDATE mode=1 level=4 without a new comparison. SEC_PARAMS with a new PASSKEY_DISPLAY means that a new pairing has started. If the entry is already gone, there is no need to create it again for this check.

The Bip 6 kept the accessory entry and started retries on its own. In sessions 4 and 5, SEC_PARAMS and PASSKEY_DISPLAY came again with different numbers. In session 4 the local confirmation time ran out (25.000 s); in session 5 USER was confirmed after 7.931 s. The line AUTH_KEY_REPLY rc=0x0 reports that the SoftDevice accepted the local reply, including a rejection by timeout. In both cases a 0x05 disconnect came 29.999 s after PASSKEY_DISPLAY. The sessions shown have no SEC_INFO, SEC_UPDATE or AUTH_STATUS. Bond restoration was not observed.

### Passkey entry when adding a system accessory

The variant `bash firmware/build-t114.sh --ble-accessory-input` creates `firmware/.build/ble_accessory_input/ble_compare.ino.uf2` for the spare HT-n5262. It combines system discovery of the sensor and the watch initiating pairing with code entry on the T114 over USB. The name is RNode CMP, the banner is RNode CMP ACCESSORY INPUT. The characteristics stay protected at level 4. The watch, in the display role, should show a six-digit code, and the board's console should show INPUT requested.

If the watch keeps looking for the old bench, delete the test RNode CMP entry from the accessory list. After flashing, open the USB terminal before selecting the accessory. On INPUT requested, type the code from the watch screen in full, with leading zeros, and press Enter. USER does not confirm input in this build. Success of a fresh bond is shown by AUTH_STATUS=0x00 bonded=1 lesc=1 and SEC_UPDATE mode=1 level=4 key_bytes=16. If the code is not shown, record the screen text and the log of one attempt up to the error or disconnect. On success, check that level 4 is restored on the next connection.

On ACCESSORY INPUT, session 9 ended with a 0x13 disconnect without a visible exchange of security parameters. In session 10, after INPUT requested, the board passed the six entered digits to the SoftDevice and got INPUT_REPLY submitted=1 rc=0x0. 29.979 s after DHKEY_REPLY a 0x05 disconnect was logged. The INPUT_REPLY line has no timestamp. SEC_UPDATE and AUTH_STATUS are absent from this log.

A check of code entry on the same image: free the board's only connection from the watch and the phone. If macOS has a previously saved bond with the test RNode CMP, forget this entry to test a new pairing. Leave the USB terminal open and from a second terminal run `bash watch/tools/check-macos-nus.sh 'RNode CMP'`. On INPUT requested, type the six digits shown by macOS into the USB terminal and press Enter. A new successful pairing is confirmed by INPUT_REPLY submitted=1, AUTH_STATUS=0x00 bonded=1 lesc=1 and SEC_UPDATE mode=1 level=4; the subscription result on the Mac is NUS TX isNotifying=true. If encryption was restored from saved keys without INPUT requested, code entry was not tested in this session.

The ACCESSORY INPUT check from the Mac completed a new pairing: peer_io=4, INPUT requested, INPUT_REPLY submitted=1 rc=0x0, SEC_UPDATE mode=1 level=4 key_bytes=16 and AUTH_STATUS=0x00 bonded=1 lesc=1. The board logged the TX subscription, but sending the test byte failed after a 0x13 disconnect. The Mac utility requests a disconnect when it finishes the subscription check. Delivery of the byte and key restoration on reconnect were not measured in this run.

### Full accessory input/output capabilities

The command `bash firmware/build-t114.sh --ble-accessory-keyboard-display` builds a separate image `firmware/.build/ble_accessory_keyboard_display/ble_compare.ino.uf2` for the spare HT-n5262. It declares KeyboardDisplay (local_io=4). The board offers printing the number to the terminal, USER confirmation and entry of six digits over USB. As in ACCESSORY INPUT, the watch must initiate security, NUS and the sensor require level 4, and bonding is used. peer_io=4 in the Mac check referred to the computer in the central role. In this experiment, the capabilities of the peripheral T114 change. This is a compatibility test; the previous check did not establish the cause of the timeout.

Close the Mac check, open miniterm and make sure the banner is RNode CMP KEYBOARD DISPLAY. From the Bip 6 system accessory search select RNode CMP. On Compare with watch, compare the numbers and confirm on both devices. On INPUT requested, type the number from the watch into the USB terminal and press Enter. On Enter on peer, the number from the terminal is meant for the peer's input field. For a new bond, check for SEC_UPDATE mode=1 level=4 key_bytes=16 and AUTH_STATUS=0x00 bonded=1 lesc=1. On success, check that level 4 is restored on reconnect, then the subscription and the RX write from Reticulum Client.

On the Bip 6, the KEYBOARD DISPLAY variant declared local_io=4 and got peer_io=1. In all three attempts, the stack chose Numeric Comparison (PASSKEY_DISPLAY match=1); the board logged USER and a local AUTH_KEY_REPLY rc=0x0. In the first two attempts, 29.999 and 29.959 s respectively passed from showing the number to the 0x05 disconnect, and 9.728 and 6.846 s from showing it to the local reply. The third fragment ends 14.561 s after the number was shown, at AUTH_KEY_REPLY; the outcome of the connection is unknown. No fragment has a level 4 confirmation or a completed pairing.

For the next hardware experiment, visibility of the SMP exchange after the local confirmation is needed. Keeping the numeric comparison and the level 4 requirement, it makes sense to compare the Bip 6 and the Mac with one peripheral build that logs the time, direction and type of the Pairing DHKey Check and Pairing Failed messages, the failure code and the encryption-enabled event. The SMP payload and key material do not need to be logged. Replacing the stack on the spare board would give an independent compatibility test; it does not recover the trace of the old S140. For a new image, loading the application at address 0x26000 on the existing HT-n5262, interrupt handling and the flash boundaries before the bootloader and the storage must be checked separately.

### Pairing with Zephyr on the spare HT-n5262

The image for the HT-n5262 with the UF2 bootloader and S140 6.1.1 installed is at `firmware/.build/zephyr-t114-r2/zephyr/zephyr.uf2`. The test stand advertises the name **RNode Z** and a heart-rate service so that it can be discovered in the Bip 6 system accessory menu. The stand does not send heart-rate measurements. This board runs the Zephyr 4.1.0 Bluetooth host and controller. The image starts at 0x26000. Zephyr stores its own bonds in NVS at addresses [0xE7000, 0xEB000). The Heltec queue and storage are located above.

1. Stop the previous miniterm, double-press Reset on the spare T114 and wait for the HT-n5262 drive. From the project root run `cp -X firmware/.build/zephyr-t114-r2/zephyr/zephyr.uf2 /Volumes/HT-n5262/`.
2. After the restart, run `.venv-rnode/bin/python -m serial.tools.miniterm - 115200` and select the board's USB port. Once the terminal is open, check the banner `RNode Z / Zephyr 4.1.0 / r2`. The stand checks function f4 against the standard Bluetooth example. Wait for `SELFTEST f4 rc=0` and `ADVERTISING rc=0`. If the self-test fails, send the line with the return code.
3. For the first attempt through the system search, turn off the phone's Bluetooth, stop the BLE check on the Mac and remove the old entry of the test T114 from the watch's accessories if it is still there. Find **RNode Z** in the watch's system accessories. When a number appears, compare it with the `COMPARE` line. If they match, confirm on the watch and briefly press USER on the board. Keep the USB terminal open until the result.
4. For the control check from the Mac, free the BLE connection to the watch. In a second terminal on the Mac run `bash watch/tools/check-macos-nus.sh 'RNode Z'`. If the system uses an old bond with the test board, forget exactly that test board before checking a fresh pairing. After a successful subscription the script disconnects by itself.

`SMP RX` is a message from the central device that the T114 host received. `SMP TX` is a local attempt to transmit into L2CAP; a queueing error is shown by `submit_err`. The exchange of check values is marked `0x0d DHKEY_CHECK`. On an explicit SMP rejection, the line `0x05 PAIRING_FAILED` contains the reason. A local timeout and the HCI disconnect reason are logged separately. A successful fresh pairing needs `SEC_UPDATE level=4 key_bytes=16 security_err=0` and `PAIR_COMPLETE bonded=1`. To restore a saved bond, a successful return to level 4 without a new comparison is enough. In Nordic UART mode the subscription yields one test byte, and a write to RX prints the length of the received write. To analyse one attempt, save the lines from CONNECTED to the result, replacing the six digits in COMPARE or DISPLAY with asterisks.

In the first Zephyr build the watch and the T114 exchanged public keys four times, after which the T114 sent `PAIRING_FAILED reason=0x08` before the first `Pairing Confirm`. In an ARM emulator, function f4 from the same ELF returned −5 on the Bluetooth reference vector. In r2, 8192 bytes are allocated for Mbed TLS. The calculation from the r2 ELF gave the expected value, including over 32 repetitions in a row. On the board the same calculation runs before advertising starts. The first sign of progress compared with the previous log is `SMP TX op=0x03`. On the spare T114 with r2 the self-test passed. In the first full attempt with the Bip 6, the board sent Pairing Confirm, exchanged Pairing Random with the watch and accepted USER 5.066 s after the matching numbers were shown. 29.479 s after they were shown, Zephyr logged HCI disconnect 0x05. Before the disconnect, the board's log contains no incoming DHKey Check (0x0d), no SMP Pairing Failed packet and no local timeout event. The security level stayed at 1. The second fragment ends at the local confirmation of a new attempt.

On the same r2 the Mac completed a fresh pairing. The board received `SMP RX op=0x0d` from the Mac before USER was pressed and sent `SMP TX op=0x0d` after the press. It then logged `SEC_UPDATE level=4 key_bytes=16 security_err=0`, `PAIR_COMPLETE bonded=1` and the NUS TX subscription. On the Mac the script printed `NUS TX isNotifying=true` and ended the connection. The board logged HCI 0x13 and resumed advertising. The line `NUS TX sample rc=0` confirms that the test byte was queued for sending. The Mac script checks the subscription state.

For comparison with the Bip 6 system menu, use the same r2 and a secured subscription from Reticulum Client GATT. Keep the USB terminal open, wait for `ADVERTISING rc=0` and leave the system accessory search on the watch. In the app select **Start search → Devices → RNode Z → Connect → Checks → A · No pairing**. After "Profile ready" press **Subscribe TX**. Mode A skips the explicit mstPair call. The descriptor write protection on the board requires level 4. When the same number appears, confirm it on both devices. For the comparison we need one USB log fragment from CONNECTED to the result and the subscription status on the watch.

In mode A from Reticulum Client GATT the numbers also matched. The T114 accepted the local confirmation, and 22.652 s later logged HCI disconnect 0x05 at level 1. The USB log of this session has no incoming DHKey Check. The user saw neither a subscription confirmation nor the first TX notification on the watch. To observe how Zepp OS responds to the descriptor write, a log in the "Report" section was added to the GATT app 0.3.3.

To rebuild in the prepared environment, run `bash firmware/build-zephyr.sh`. The script applies the SMP metadata registration patch to the local copy of Zephyr v4.1.0 and checks the UF2 headers, block addresses and initial vectors. The board and application sources are in `firmware/zephyr`. The west working directory is `firmware/.build/zephyr-work`; the modules from this tag's manifest are cmsis, cmsis_6, hal_nordic and mbedtls. This build used Python 3.12, CMake 3.31, Ninja and Arm GNU Toolchain 13.3.Rel1. The prefix of another installed ARM compiler can be passed via CROSS_COMPILE at the clean configuration stage.

### Zephyr r3 · rotating board address

On r2 in mode **C · Pair first** the watch called only `mstPair`. 30.662 s passed from the start of the call to the disconnect. On the board USER was accepted 4.313 s after COMPARE, and HCI disconnect 0x05 was recorded 29.992 s after COMPARE at level 1. There was no incoming DHKey Check. NUS preparation and the descriptor write had not yet started in this session.

Variant r3 enables BLE Privacy to check compatibility. Zephyr uses a rotating board address (RPA) and can negotiate distribution of the identity resolving key (IRK). To check a fresh pairing, r3 creates a separate local identity and uses it on subsequent boots. Numeric comparison and NUS protection at level 4 work as in r2. The reason for the disconnect on the Bip 6 is still unknown.

Build from the project root: `bash firmware/build-zephyr.sh --privacy`. To install on the spare T114, quit miniterm, double-press Reset and wait for the HT-n5262 drive. Copy the image with `cp -X firmware/.build/zephyr-t114-r3/zephyr/zephyr.uf2 /Volumes/HT-n5262/`. Open `.venv-rnode/bin/python -m serial.tools.miniterm - 115200`, select the board's port and wait for the banner `r3 privacy` and `ADVERTISING rc=0`.

Run a new search **RNode Z → Connect → Checks → C · Pair first**. Compare the numbers and confirm on both devices. The line `LINK local_id=1 local_rpa=1` shows that the connection was established via RPA. In the lines `FEATURES RX` (the watch's request) and `FEATURES TX` (the board's response), bit 0x02 in `resp_dist` means that the watch requested, and the board correspondingly offered, distribution of the board's identity information when pairing completes. On `SEC_UPDATE level=4 key_bytes=16 security_err=0` and `PAIR_COMPLETE bonded=1` press **NUS profile → Subscribe TX**. On a disconnect we need one USB log from CONNECTED to DISCONNECTED. To assess the result, the FEATURES fields, the DHKEY_CHECK direction and the security level are enough.

In the experiment with the Bip 6, r3 logged `local_id=1 local_rpa=1`. Both sides specified `io=1 auth=0x0d size=16`. The watch proposed `init_dist=resp_dist=0x0b`, the board answered `0x02` in both fields. USER was accepted 4.993 s after COMPARE. 29.993 s after COMPARE the board logged HCI 0x05 at level 1. No incoming DHKey Check was logged before the disconnect. In this session, negotiating the identity information exchange did not lead to the pairing completing.

For comparison with the Mac, use a fresh attempt **watch → RNode T**. Start a local capture of the Mac's controller in Apple PacketLogger before connecting. From the project root run `bash watch/tools/check-macos-nus.sh --tx-control --encrypted`; on the watch use **RNode T → Connect → Checks → A · No pairing → Subscribe TX**. When saved keys are reused, the numeric comparison may be skipped. If the Bip 6 is forgotten only on the Mac, the watch may request the old key on the TX subscription. In such a session the Mac answers `LE Long Term Key Request Negative Reply`, and checking a fresh pairing needs an incoming SMP Pairing Request. After confirming on both devices and the subscription being accepted, save the .pklg locally. The command `python3 watch/tools/summarize-pairing.py "/path/to/file.pklg"` prints the request and response parameters, the directions and the message intervals relative to the incoming Pairing Request. RX denotes reception on the Mac. For the comparison use the command output and the subscription result on the Mac.

When the Bip 6 connected to the Mac via **C · Pair first**, PacketLogger recorded a fresh Pairing Request. The watch proposed `io=1 auth=0x0d size=16 init_dist=resp_dist=0x0b`, the Mac answered `io=4` with the same flags, size and key distribution masks. 575 ms after the request the Pairing Random exchange completed. The user confirmed that the numbers matched on both devices. macOS logged acceptance of the response 5.6 s after the number was shown. 23.5 s after the Pairing Request the watch requested the NUS TX subscription, got ATT error 0x05, and about 0.12 s later the connection closed. Before the disconnect the Mac did not receive Pairing DHKey Check, and encryption was not enabled.

In the next attempt the user left the watch on "Pair request" for 40 seconds, without NUS preparation. The capture was recovered from PacketLogger on 22 Nov 2026 and saved locally in `firmware/.build/ble-captures/watch-mac-pair-wait-recovered-20261122.pklg`. Timing from the Pairing Request: Random completed at +586 ms, at +30574 ms the Mac sent HCI Disconnect, at +30633 ms disconnect 0x22 (LMP/LL Response Timeout) was logged. There is no incoming DHKey Check and no encryption enabled. There is no NUS CCCD write; the other ATT exchange on this link belongs to a system service. So in this experiment the app accessing NUS was not needed to reproduce the fault. The label "Pair request" by itself does not confirm an active link or a completed pairing. The analyser `watch/tools/summarize-pairing.py` now also prints Encryption Change and the disconnect for the connection in which a new Pairing Request was logged. It does not print key contents and does not declare level 4 or a saved bond based on a single encryption-enabled event.

### RNode L3 · separate Legacy Passkey test

The goal is to check PIN entry without the Secure Connections DHKey Check stage, at which the exchange stops in the previous experiments. This is a diagnostic variant with weaker Legacy security, not a replacement for the working Secure Connections L4 solution. [Zephyr separately classifies Legacy Just Works/Passkey as insecure methods](https://github.com/zephyrproject-rtos/zephyr/blob/v4.1.0/subsys/bluetooth/host/Kconfig). This variant is not intended for application data; NUS sends only the test byte.

Build: `bash firmware/build-zephyr.sh --legacy-pin`. Output: `firmware/.build/zephyr-t114-legacy-pin/zephyr/zephyr.uf2`. Only this variant turns off SC negotiation, via `CONFIG_APP_LEGACY_PIN` and a separate patch. NUS requires L3 authenticated encryption with at least 16 bytes of key. The device advertises as **RNode L3** and uses a separate identity 2 with RPA. The regular r2/r3 still require SC L4. Saved keys from different firmware builds should not be used as proof of a new pairing.

1. Stop miniterm (`Ctrl+]`). On the test T114 double-press Reset. Once HT-n5262 appears, run from the project root:

   ```sh
   cp -X firmware/.build/zephyr-t114-legacy-pin/zephyr/zephyr.uf2 /Volumes/HT-n5262/
   .venv-rnode/bin/python -m serial.tools.miniterm - 115200
   ```

2. Select the USB port `T114 Legacy PIN probe`. Wait for the banner `RNode L3 ... Legacy Passkey / L3 / diagnostic only`, `SELFTEST f4 rc=0` and `ADVERTISING rc=0`. Stop the previous BLE scripts on the Mac and turn off the phone's Bluetooth so that they do not take the single connection.
3. In the installed app: **Reticulum Client GATT → Devices → RNode L3 → Connect → Checks → C · Pair first**. On `PIN_INPUT` in the terminal, type **the six digits from the watch screen**, including leading zeros, and press Enter within 25 seconds. The input is not echoed. The USER button does not confirm the PIN in this variant. Enter without digits sends nothing; `n` cancels the request. A wrong length or wrong characters reject the whole line. If the watch did not show digits, leave the attempt until the timeout without substituting an old code.
4. `PIN_REPLY submitted=1 rc=0` only means that the stack accepted the PIN. Pairing is confirmed by `SEC_UPDATE level=3 key_bytes=16 security_err=0` **and** `PAIR_COMPLETE bonded=1`. Only after them press **NUS profile → Subscribe TX**. Then `NUS TX notifications=1`, `NUS TX sample rc=0` and a growing TX counter on the watch are expected.

We need one full USB log from CONNECTED to the result or DISCONNECTED. If the watch supports only SC, it may reject Legacy immediately — that is also a test result. In a normal Legacy exchange there is no PUBLIC_KEY (0x0c) and no DHKEY_CHECK (0x0d); FEATURES TX contains `io=2`, and the SC flag (0x08) is cleared.

First RNode L3 experiment through the app: `LINK local_id=2 local_rpa=1`; the watch's request `io=1 auth=0x0d`, the board's response `io=2 auth=0x05`, key distribution `0x03/0x03`. The watch did not show a PIN. 25004 ms after PIN_INPUT the board's application triggered a cancel; `security_err=1`, an outgoing `PAIRING_FAILED reason=0x01`, then disconnect 0x13 and `ADVERTISING rc=0` were logged. This is a local cancel due to missing input; this log does not prove an explicit rejection of Legacy by the watch. No number is generated in the USB terminal in this variant. The user reported immediate rejections of reconnection, but the provided fragment has no subsequent CONNECTED lines, so their cause is still unknown.

The next experiment uses the same firmware through **the watch's system accessories**, where a PIN for entry on the board appeared earlier with a different firmware. Close Reticulum Client, remove only the remaining RNode L3 test entry from the accessories if present, restart the watch and the board (one Reset), reopen the USB terminal. With the phone's Bluetooth off and the Mac BLE scripts stopped, find RNode L3 again in the system menu for adding accessories. If the watch shows a code, type it into the USB terminal and press Enter. The success criteria remain SEC_UPDATE L3 and PAIR_COMPLETE. If again there is no code or the connection is rejected, save the new board log and say whether a new CONNECTED line appeared. This will separate a link establishment fault from a pairing fault; whether this route succeeds has not yet been tested.

Checks on the Mac: building the three variants and checking the UF2 files, `python3 -m unittest discover -s watch/test -p test_packetlogger.py`. The USB PIN parsing is checked with `cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined firmware/host/test_pin_input.c -o firmware/.build/test-pin-input` and by running the resulting file. Completion of pairing on the Bip 6 requires a test on the watch.

Adding the RNode L3 accessory through the system also did not show a PIN. CONNECTED at 70518 ms, PIN_INPUT at 71782 ms; the board's response `io=2 auth=0x05`, key distribution `0x03/0x03`. At 96790 ms the local wait for input expired, and the board cancelled pairing with reason=0x01; then disconnect 0x13 and resumed advertising. Neither through the app nor through the system menu did Legacy Passkey get as far as code entry. This is not an error in the digits entered: there was no input. Repeating these two scenarios without changing the conditions is not needed.

### RNode P4 · Secure Connections with PIN entry

The next separate Zephyr variant replaces Numeric Comparison with SC Passkey Entry. A similar mode was tested earlier on the SoftDevice: through the system accessories the watch showed a PIN, but pairing did not complete. Here we test the same entry method on Zephyr, with an SMP log available. Method selection for KeyboardOnly is described in [the Zephyr 4.1.0 sources](https://github.com/zephyrproject-rtos/zephyr/blob/v4.1.0/subsys/bluetooth/host/smp.c).

Build: `bash firmware/build-zephyr.sh --sc-pin`; image `firmware/.build/zephyr-t114-sc-pin/zephyr/zephyr.uf2`. Name **RNode P4**, USB **T114 SC PIN probe**, a separate local identity 3. SC Only is enabled; NUS requires L4 and a 16-byte key. The Legacy patch is not active in this configuration. The input handler is the same as in L3: six digits, Enter, no echo, 25 seconds; USER does not confirm the input.

1. Close miniterm. Double-press Reset on the test T114; copy the image to HT-n5262 with `cp -X`. Reopen the USB terminal and check the banner `RNode P4 ... SC Passkey Entry / L4`, `SELFTEST f4 rc=0`, `ADVERTISING rc=0`.
2. Remove the RNode L3 test entry from the watch's system accessories, close Reticulum Client, stop the Mac BLE scripts and turn off the phone's Bluetooth. Find **RNode P4 through the system's add-accessory flow**.
3. If the watch shows a PIN, type it in full into the USB terminal and press Enter. If there are no digits, wait for the result and save the log; do not enter an old or arbitrary code.
4. Success needs `SEC_UPDATE level=4 key_bytes=16 security_err=0` and `PAIR_COMPLETE bonded=1`. An "added/connected" status on the watch is not enough by itself. Save the full USB log from CONNECTED to the result. Expected FEATURES TX response: `io=2 auth=0x0d`; SC Passkey Entry uses Public Key, repeated Confirm/Random and DHKey Check.

First P4 experiment through the system accessories: CONNECTED at 50569 ms, local_id=3 local_rpa=1, the watch's request `io=1 auth=0x0d`, the board's response `io=2 auth=0x0d`. At 52645–52646 ms the Public Key (0x0c) exchange took place, then PIN_INPUT. The user did not see a PIN on the watch. At 77655 ms the local wait expired; the firmware cancelled pairing with reason=0x01. The log contains no entered PIN (`submitted=1`), no Confirm/Random and no DHKey Check. The node restored advertising. This differs from Numeric Comparison, where the user confirmed that the digits matched: here the procedure stopped even before input. The reason for the missing dialog on the Bip 6 has not been established.

Control check **Mac → this same RNode P4**, without changing the image: remove the RNode P4 test entry from the watch's system accessories and turn the watch off to rule out its auto-connection. The phone's Bluetooth is off; the Mac's Bluetooth is on. Keep miniterm with the board open; if needed, press Reset on the board once and reopen the port. In a second terminal run `bash watch/tools/check-macos-nus.sh 'RNode P4'`. When macOS shows a number, type it (including leading zeros) in **the first terminal, the one with miniterm**, and press Enter before the 25-second timeout; USER is not used. The utility prints a hint for P4/L3 with the correct input direction. The script ends the connection after the subscription is confirmed; the subsequent disconnect by itself does not mean that pairing failed. Checking only saved keys without PIN_INPUT does not test the input handler.

The P4 control check with the Mac succeeded on the second attempt. The first ended with a local timeout without input. In the second, the Mac declared `io=4 auth=0x2d` and the board answered `io=2 auth=0x0d`. PIN_INPUT at 83894 ms, input accepted at 95239 ms (`submitted=1 rc=0`), then Confirm/Random passed, incoming DHKey Check at 99413 ms and outgoing at 99416 ms. `SEC_UPDATE level=4 key_bytes=16 security_err=0` at 99714 ms, `PAIR_COMPLETE bonded=1` at 99874 ms. NUS subscription at 99889 ms; queueing the sample for sending returned rc=0. The Mac script reported `NUS TX isNotifying=true` and closed the link normally (disconnect 0x13 on the board). Receipt of the byte itself by the script and restoring the bond after a restart were not tested in this experiment.

Thus USB input and full SC Passkey Entry L4 on the current image are confirmed with the Mac. With the Bip 6 the same image stopped before PIN entry: in the previous log there is not even the first Pairing Confirm from the watch, whereas the Mac sent it before input. This localises the difference to the behaviour of the central devices, but does not prove a specific Zepp bug or its cause. The Mac's success cannot be carried over to the watch; there is no automatic fallback of P4 to Just Works. Repeating this control check without new changes is not needed.

### RNode S4 · fixed address with SC Passkey

The user confirmed the Bip 6 version relevant for the test: **4.6.0.3**. The goal remains a fresh pairing of the watch with the node via PIN and L4, then a stable exchange and restoration of the secure link after a restart. Just Works is not considered a solution to this task.

Hypothesis S4: the rotating peripheral address may affect whether the SC Passkey dialog appears. P4 uses RPA; in an earlier SoftDevice ACCESSORY INPUT experiment the watch's system menu showed a PIN, although the pairing then ended with an error. Numeric Comparison has already been tested with both rotating and fixed addresses; the new experiment concerns Passkey Entry specifically. In the Zepp SDK, mstPair still takes only connectId; the public documentation found has no method for passing a PIN. Changing the address does not guarantee a fix.

`bash firmware/build-zephyr.sh --sc-pin-static` builds `firmware/.build/zephyr-t114-sc-pin-static/zephyr/zephyr.uf2`. Name **RNode S4**, USB **T114 SC static PIN probe**. The variant keeps the P4 algorithm, KeyboardOnly, SC Only, the L4 requirement for NUS, the 16-byte key, IRK support and key distribution. The option [BT_LE_ADV_OPT_USE_IDENTITY](https://github.com/zephyrproject-rtos/zephyr/blob/v4.1.0/include/zephyr/bluetooth/bluetooth.h) switches advertising to the fixed identity address. For a clean experiment a separate identity 4 is allocated, so that the saved P4 bond with the Mac is not used. A fixed address allows the device's presence to be tracked by its address; the encryption and authentication requirements are not lowered.

Installation: close miniterm, double-press Reset on the test T114, copy the UF2 with `cp -X`, open miniterm and select T114 SC static PIN probe. Check the S4 banner, SELFTEST f4 rc=0 and ADVERTISING rc=0. Remove the P4 test entry from the watch's system accessories, close Reticulum Client, turn off the phone's Bluetooth and stop the Mac BLE scripts. Find S4 through **the system's add-accessory flow**. On the board `LINK local_id=4 local_rpa=0` is expected. On PIN_INPUT type the six digits shown by the watch into the USB terminal and press Enter (no echo, 25 s). USER is not used. If there is no code, wait for the timeout and save one full attempt; repeating it without changes is not needed.

First success criterion: `SEC_UPDATE level=4 key_bytes=16 security_err=0` and `PAIR_COMPLETE bonded=1`, specifically with the watch. Once this stage is reached, check that L4 is restored after the node is switched off and on, and that a saved bond does not trigger a new PIN request. After that, a long two-way NUS exchange, repeated connections and a separate check that a wrong PIN is rejected will be needed. Until these hardware tests exist, the stability of the secure connection is not declared confirmed.

The first S4 experiment through the accessories did not show a PIN. `local_id=4 local_rpa=0` was confirmed, i.e. the fixed address was indeed used. At 52204 ms the watch sent a Pairing Request (`io=1 auth=0x0d`); the board answered `io=2 auth=0x0d`, then came the Public Key exchange and PIN_INPUT at 52845 ms. At 77854 ms the local wait expired and a cancel with reason=0x01 was sent; encryption stayed at L1, advertising was restored. The second attempt reached PIN_INPUT at 83724 ms; its outcome is missing from the provided fragment. Changing RPA to the identity address alone did not fix the missing code in the system accessories.

At the user's suggestion, the next S4 experiment is run from **Reticulum Client GATT**. Hypothesis: adding an accessory through the system and the app accessing protected GATT may initiate/handle the dialog differently. The watch's request `auth=0x0d` includes bonding, MITM and SC, so it cannot be taken as proven that the system accessories are designed only for devices without authentication. The app has not yet been tested on S4.

Remove only S4 from the system accessories to stop auto-connection. Dismiss any remaining system dialogs; restart the board with one Reset and reopen the USB terminal if needed. With the phone's Bluetooth off and the Mac BLE scripts stopped, run **Reticulum Client GATT → Devices → RNode S4 → Connect → Checks → A · No pairing → wait for "Profile ready" → Subscribe TX**. In this experiment do not press C or a separate Pair. A means no prior mstPair; access to NUS still requires L4 on the board side, so this mode does not disable protection. The expected PIN should be shown on the watch for entry in the USB terminal; a PIN entry field on the watch is not needed in the display role. If digits appear, type them into the USB terminal and press Enter. Save the full board log and the outcome on the watch. The success criteria are SEC_UPDATE L4, PAIR_COMPLETE and a TX subscription with a received notification, not just a true return value from the API.

The S4 experiment from the app, mode A, also did not show a code. CONNECTED at 68861 ms, Pairing Request after pressing subscribe at 109259 ms, FEATURES unchanged (`io=1/2`, `auth=0x0d`, response key_dist=0x02/0x02). Public Key passed at 109899–109900 ms, then PIN_INPUT. The fragment ends while waiting; in the next message the user confirmed the subsequent disconnect with a pairing error. Thus accessing the protected NUS from the app did not fix the missing PIN in this mode.

### RNode K4 · EncKey advertisement compatibility

The sources of the earlier SoftDevice ACCESSORY INPUT set `kdist_own.enc=1,id=1` and `kdist_peer.enc=1,id=1` (masks 0x03); in that experiment the watch showed a PIN. The actual SoftDevice Pairing Response over the air was not captured, so it is not proven that what it declared matched these settings. Zephyr explicitly clears EncKey and answers 0x02 in our logs. According to [Bluetooth Core 5.4, Vol 3 Part H, §3.6.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/host/security-manager-specification.html), EncKey is ignored for LE Secure Connections. K4 tests the hypothesis that its presence in the response affects the path the watch takes to handle the request.

Build `bash firmware/build-zephyr.sh --sc-enckey`, file `firmware/.build/zephyr-t114-sc-enckey/zephyr/zephyr.uf2`. Name **RNode K4**, USB **T114 SC EncKey probe**, a separate identity 5 with a fixed address. The patch `smp-sc-enckey.patch` adds to the stored and transmitted Pairing Response only the EncKey bit requested by the peer, and only with SC and bonding. The internal key distribution masks are computed before this and stay the same: Legacy keys are neither sent nor expected. The PIN method, auth, key size, cryptographic checks and L4 access to NUS are unchanged. In the other builds the patch is not active.

Installation as for S4: close miniterm, double Reset, `cp -X` of the new UF2 to HT-n5262, open miniterm and check the K4 banner/ADVERTISING rc=0. Remove the remaining S4 test accessories from the watch to stop auto-connections. We keep the last test route: **Reticulum Client GATT → Devices → RNode K4 → Connect → Checks → A · No pairing → Profile ready → Subscribe TX**. The phone's Bluetooth is off, the Mac BLE scripts are stopped. For the watch's request 0x0b/0x0b, `FEATURES TX io=2 auth=0x0d size=16 init_dist=0x03 resp_dist=0x03` and `LINK local_id=5 local_rpa=0` are expected. When a code appears on the watch, type the six digits into the USB terminal, Enter (no echo, 25 s); USER is not used. The final criterion is still SEC_UPDATE L4 and PAIR_COMPLETE, then receiving NUS TX. Success of this variant has not yet been tested.

`python3 firmware/host/test_sc_enckey.py` compiles the changed fragment of the real smp.c and iterates over all values of the key distribution bytes, the SC/bond flags and the enabled/disabled mode. It checks that the internal masks and io/auth/key size are unchanged and that the response has no unrequested bits. This is a check of the local change, not a hardware pairing test.

The K4 result is negative: local_id=5 local_rpa=0; at 62191 ms the response `io=2 auth=0x0d init_dist=0x03 resp_dist=0x03` was confirmed. After Public Key at 62789–62790 ms the watch did not show a code. At 87805 ms, local input timeout; submitted=0, L1, rejection with reason=0x01, disconnect 0x13 and advertising restored. Hence keeping EncKey in the response did not fix the missing PIN. The user rightly pointed out the repetitive nature of the tests. New parameter variations without a stronger basis are not a plan for a fix.

Boundary of the confirmed results: fresh SC Passkey L4 and NUS work with the Mac; on the Bip 6 4.6.0.3 they do not work in the tested scenarios. The differences between the traces are known, but the exact internal cause on the watch has not been established. No app method for passing/confirming the SMP PIN was found in Zepp's open BLE API; this is not proof that the OS has no internal capabilities of any kind.

Application-level protection via PAKE was discussed only as a separate architectural alternative. The user did not agree to it and asked about the risks of a home-made solution. It is not a fix for native BLE PIN/L4. RFC 9382 describes SPAKE2 (an informational IRTF RFC), but the choice of library, compatibility with the watch environment, the source of randomness, key storage, protection against brute force/replays and an independent review of the integration have not been done. The documented getRandomValues requires API_LEVEL 5.0, while the app's current manifest targets 3.0; whether the needed capabilities are available on the specific watch has not been checked. PAKE implementation has not started, the firmware builds have not been replaced, and the user's goal remains a standard, stable PIN pairing.

### Zephyr r3 · first completed Bip 6 pairing with numeric comparison (22 Nov 2026)

The firmware was not changed: `firmware/.build/zephyr-t114-r3/zephyr/zephyr.uf2` was installed from the regression build of 22 Nov 14:35, with the same r3 configuration that ended in a disconnect on 13 Nov. The experiment conditions were changed: the watch was fully switched off and on, the phone's Bluetooth was on and the watch was connected to Zepp, the K4 entry was removed from the watch's accessories, the Mac BLE scripts were stopped. The route was the same: **Reticulum Client GATT → RNode Z → Connect → Checks → C · Pair first**.

The parameters matched the failed r3 attempt: `LINK local_id=1 local_rpa=1`, the watch's request `io=1 auth=0x0d init_dist=resp_dist=0x0b`, the board's response `io=1 auth=0x0d 0x02/0x02`. The difference appeared after the comparison: an incoming `SMP RX op=0x0d DHKEY_CHECK` 10.372 s after COMPARE and before USER was pressed (USER 22.134 s after COMPARE). Then the board sent its own DHKey Check, exchanged keys (0x08/0x09 in both directions) and logged `SEC_UPDATE level=4 key_bytes=16 security_err=0` and `PAIR_COMPLETE bonded=1`.

Which of the two new conditions — rebooting the watch or connecting it to the phone — is necessary has not been established: both were changed at the same time. One attempt does not confirm reproducibility. Not yet tested: the NUS TX subscription and the RX write on this bond, and L4 restoration on reconnection without a new comparison and after a board Reset. Re-testing a fresh pairing will require deleting the bond on the board.

After a board Reset the watch reconnected: CONNECTED at 15165 ms (`local_id=1 local_rpa=1`, a new RPA), 215 ms later `SEC_UPDATE level=4 key_bytes=16 security_err=0` without COMPARE and without an SMP exchange. The bond was kept on both sides; the watch resolved the board's new address with the received IRK. At the same time Zephyr restored the subscription saved for the bond (`NUS TX notifications=1`), and the sample was queued for sending (`NUS TX sample rc=0`). Receipt of the byte on the watch, the RX write and restoration with the phone's Bluetooth off were not tested in this fragment.

Then the phone's Bluetooth was turned off. Two more connections from Reticulum Client GATT (CONNECTED at 116383 and 235399 ms) restored `SEC_UPDATE level=4 key_bytes=16` after 211 and 188 ms without COMPARE. In the second of them, after "D · Check RX → Subscribe TX → Write to RX", the board received `NUS RX bytes=4`: the watch's write to RX, protected by L4, went through. The watch showed "TX subscribed", TX counter 0. The cause lies in the test stand: the sample is sent once, ~10 ms after encryption is enabled, when Zephyr restores the bond's subscription, before "Subscribe TX" is pressed; the app counts notifications only after its own CCCD write. Writing the same value 0x0001 again does not call Zephyr's CCC handler (`gatt_ccc_changed` fires only on a change), so there was no second sample.

To test TX on request, a reply to KISS DETECT was added in `main.c`: writing `C0 08 73 C0` to RX makes the main loop send `C0 08 46 C0` (DETECT_RESP) over TX at L4 with an active subscription; the log shows `NUS RX bytes=4 KISS DETECT` and `NUS TX DETECT_RESP rc=…`. The r2/r3 banner now ends with `/ DETECT reply`. The syntax was checked with host gcc using the r3 build flags; the ARM build and a board test are still to come. The application image occupies [0x26000, 0xE7000); NVS with the bond [0xE7000, 0xEB000) is not touched by UF2 flashing, so the bond should survive the update.

The build with the DETECT reply was installed (banner `/ DETECT reply`). The bond survived the update: CONNECTED at 66844 ms, `SEC_UPDATE level=4 key_bytes=16` 185 ms later without COMPARE. The phone's Bluetooth was off. After "D · Check RX → Subscribe TX → Write to RX" the board logged `NUS RX bytes=4 KISS DETECT` (91627 ms) and 9 ms later `NUS TX DETECT_RESP rc=0`; the TX counter on the watch rose from 0 to 1. The exchange watch → node → watch over L4 on a saved bond without the phone is confirmed. The screen title "TX subscribed" reflects the subscription state and does not change by design of the code; the result of the RX write is shown on the first line below it. In this experiment it read "RX write confirmed": Zepp OS received a Write Response from the board.

Outcome of the r3 test stand as of 22 Nov 2026: a fresh Numeric Comparison L4 pairing with the Bip 6 completed; the bond with IRK is kept and restored without comparison after reconnection, a Reset and a board firmware update; with the phone's Bluetooth off, the protected RX write and the TX notification go through in both directions. It has not been established which condition — rebooting the watch or connecting it to the phone — allowed the fresh pairing to complete; a long exchange and the reproducibility of a fresh pairing have not been tested.

### Zephyr r3 · the NEWID command and the condition for a fresh pairing (22–24 Nov 2026)

In `main.c`, for the numeric comparison variants (r2, r3), the USB console is read line by line, case-insensitively. `ID` prints the identity address the board advertises with. `NEWID` stops advertising, drops the connection (waiting up to 3 s), calls `bt_id_reset(1, NULL, NULL)` and turns advertising back on: identity 1 gets a new address and IRK, its bonds are deleted from NVS, and the watch sees an unknown device without the bond being deleted on its side. In r2 (identity 0) the command answers `NEWID unavailable`. In Zephyr 4.1, `bt_id_reset` does not reset the cached RPA: the `BT_DEV_RPA_VALID` flag holds until the RPA timeout (900 s by default), and the board would advertise with an address from the old IRK. So after the reset `bt_le_oob_get_local()` is called for its side effect `le_force_rpa_timeout()`; the OOB data is not used. In r3 the `LINK` line also prints `local=` (the board's on-air RPA) and `remote=` (the watch's address). Zephyr's minimal libc has no `strcasecmp`, so the command is converted to upper case and compared with `strcmp`. The banner now includes `/ NEWID`. On the board the command works: `NEWID bt_id_reset rc=1`, `rpa_refresh rc=0`, and after each call a new identity address and a new RPA on air.

Each experiment: `NEWID`, then one attempt of "C · Pair first" in Reticulum Client GATT; the RNode Z entry in the watch's accessories was deleted.

| Experiment | Watch before the attempt | Phone Bluetooth | Result |
| --- | --- | --- | --- |
| 1 | rebooted | off | `SMP RX op=0x0d` 5.1 s after COMPARE, `SEC_UPDATE level=4 key_bytes=16 security_err=0`, `PAIR_COMPLETE bonded=1`. TX subscription, sample 0x54 received (TX counter 0 → 1); no RX write was made |
| 2 | not rebooted, after experiment 1 | on, Zepp connected | the code on the watch matched, ✓ on the watch and USER on the board; no DHKey Check from the watch, `PAIR_FAILED security_err=9` 27.7 s after COMPARE, disconnect 0x13 |
| 3 | rebooted | off | success, `op=0x0d` after 4.4 s |
| 4 | not rebooted, after experiment 3 (disconnect in the app, new search) | not recorded | failure, as in experiment 2: `security_err=9` 30 s after COMPARE (the board's SMP timer), disconnect 0x05 |
| 5 | not rebooted, after experiment 4; app closed and reopened | not recorded | failure according to the message on the watch; the log breaks off after `LOCAL_CONFIRM` |
| 6a | rebooted (build with addresses in `LINK`) | not recorded | success, `op=0x0d` after 5.3 s |
| 6b | not rebooted, after 6a | not recorded | failure, `security_err=9` 30 s after COMPARE, disconnect 0x05 |

Address in the search. After experiment 5 the search in the app showed RNode Z `70:e1:e1:63:11:79` time after time, including after restarting the app and turning off the watch's Bluetooth. In experiment 6, after reflashing the board and rebooting the watch, the search showed `66:85:0e:22:c2:de` (identity `CF:AD:52:C1:06:3D`, RPA created anew at board start), and after each `NEWID` a new address matching `local=` in `LINK`: `42:2B:88:5A:4C:B4`, then `6E:A6:FC:14:93:7D`. All these addresses are RPAs (top bits 01); the identity addresses from the log (`CF:…`, `F9:…`, `DB:…`) are static random (top bits 11) and never go on air. The address `70:e1:…` was apparently the RPA of identity `CF:AD`, obtained in experiment 5: searches without a new `NEWID` legitimately showed it, since the RPA changes at board start and once every 15 minutes. The guess about an address cache on the watch was not confirmed: in 6b the watch connected to the new RPA and still did not send DHKey Check. The watch connects from its public address `D8:80:3C:F7:D0:22`.

Outcome. Bip 6 on Zepp OS 4.6.0.3 completes a fresh Numeric Comparison L4 pairing only if it is the first one in the watch's boot. All four first attempts after a full reboot succeeded (22 Nov with the phone, experiments 1, 3, 6a); all four attempts after a pairing already done in the same boot ended in failure (2, 4, 5, 6b). The phone is not needed (1, 3) and does not help (2); restarting the app does not help (5). The failure matches the numeric comparison failure in the earlier variants: the watch shows the code and accepts ✓, but does not send DHKey Check. Working recipe: fully reboot the watch, then do the pairing first thing. Not tested: whether a failed or cancelled pairing, or an encryption restore from an old bond, uses up the attempt; whether L4 is restored from the stored bond after a watch reboot; the DETECT exchange on a bond from these experiments; whether the same condition applies to SoftDevice/Bluefruit. Each `NEWID` leaves a bond on the watch with an identity that no longer exists on the board; the limit on the number of bonds and the way to delete them on Bip 6 are unknown, so `NEWID` should be called only for experiments with a fresh pairing.

Restore after a watch reboot (24 Nov). Watch rebooted, "C · Pair first" without `NEWID` (no bond on the board, identity `DB:62:A8:74:E7:3C`): `op=0x0d` 3.0 s after COMPARE, `SEC_UPDATE level=4 key_bytes=16 security_err=0`, `PAIR_COMPLETE bonded=1`. This is the fifth success out of five first attempts after a reboot. The second connection in the same watch boot (in the order of the steps, the reboot was between the second and third connections) restored `SEC_UPDATE level=4` without COMPARE, but 18.4 s after CONNECTED rather than after ~0.2 s, as in all earlier restores. Probably the encryption here was started by an action in the app (access to a protected characteristic) rather than by the watch itself on connect. Then `NUS TX notifications=1`, `NUS RX bytes=4 KISS DETECT` and 17 ms later `NUS TX DETECT_RESP rc=0`. On disconnect Zephyr writes `NUS TX notifications=0`: this is a reset of the connection's active subscription; the subscription stored in the bond remains. The third connection, after a full watch reboot: `SEC_UPDATE level=4 key_bytes=16` after 168 ms without COMPARE or an SMP exchange, the stored subscription restored (`NUS TX notifications=1`), DETECT → DETECT_RESP in 13 ms; on the watch the exchange went through without remarks. The bond survives a watch reboot. The item about the repeatability of a fresh pairing is closed: reboot the watch, then pair; further connections, including after a watch reboot, a board Reset and a board reflash, restore L4 without a comparison.

### SoftDevice/Bluefruit · numeric comparison on a rebooted watch (24 Nov 2026)

The `--ble-compare` image (trace 3, sketch code unchanged since 11 Nov) was rebuilt and installed on the spare T114 over Zephyr r3. The layout was checked against the UF2: the SoftDevice image occupies [0x26000, 0x44F00) and does not touch the Zephyr NVS [0xE7000, 0xEB000), where the r3 bond is stored. Phone Bluetooth off. The watch was fully rebooted, then **Reticulum Client GATT → RNode CMP → Connect → Checks → C · Pair first**. Board log: `DHKEY request`, `DHKEY_REPLY rc=0x0`, numeric comparison, `Local confirmation: USER.`, `AUTH_KEY_REPLY rc=0x0`, `SEC_UPDATE mode=1 level=4 key_bytes=16`, `AUTH_STATUS=0x00 bonded=1 lesc=1`, `Pairing status: 0`.

This is the first completed Bip 6 pairing with SoftDevice. In November the same test bench gave `AUTH_KEY_REPLY rc=0x0` and disconnect 0x05 after 30 s. The earlier SoftDevice failures are explained by the same condition as with Zephyr: the watch goes through one fresh pairing per boot. The node's stack does not affect this; by the pairing criterion both platforms are suitable for the main firmware.

In the watch app, after "C · Pair first" the "Checks" screen shows the state of this mode. The mode selection buttons A–D are visible only in the `idle` state, and after the Pair request only one button is available, "NUS profile": a profile without the RX write (`buildProfile(false)`). The logic of `NusProbe.buildProfile(false, true)` allows mode D after Pair, but there is no button for it in `watch/gatt/page/index.js`. Workaround: disconnect, connect again and choose "D · Check RX"; this also tests the bond restore.

Reconnection without a watch reboot: `connected`, then `SEC_UPDATE mode=1 level=4 key_bytes=16` without `DHKEY request` and without numeric comparison: the bond was restored. In mode D, after "Subscribe TX" the board printed `TX subscribed; sample queued.`; according to the user, the TX counter on the watch went up and the RX write was confirmed. Unlike Zephyr, Bluefruit calls the subscription handler on every CCCD write, so the test byte here arrives after "Subscribe TX" is pressed and counts. Then one press of the board's Reset: a new start (`attempts=1`) and `connected`, but the log fragment ends before `SEC_UPDATE`. Probably the watch had not yet accessed a protected characteristic, and encryption had not started. In the same connection, after "Checks → D · Check RX → Subscribe TX", the log continued: `SEC_UPDATE mode=1 level=4 key_bytes=16` without `DHKEY request` or comparison, then `TX subscribed; sample queued.` The Bluefruit bond survived a board restart. Security on SoftDevice turns on at the watch's first access to a protected characteristic, not right after connecting.

SoftDevice outcome as of 24 Nov 2026: on a rebooted watch the `--ble-compare` bench, with no code changes, completed a fresh L4 numeric comparison, `bonded=1`. The bond is restored without a comparison after a reconnect and after a board Reset; the TX subscription and the RX write go through. On the BLE channel SoftDevice/Bluefruit is equivalent to Zephyr r3.

### Main T114 firmware · first run on the board (24 Nov 2026)

The build `bash firmware/build-t114.sh` with queue writes via SoftDevice succeeded: 115004 bytes, application [0x26000, 0x42200). After it was installed on the spare T114 the LED blinks, but no USB port appears on the Mac. Before that the main firmware had only been built; it had never run on the board. In the Heltec core `setup()` is called right after `TinyUSB_Device_Init`, and the HardFault handler in the build is an empty loop from `gcc_startup_nrf52840.S`. So a fault in `setup()` halts the chip before the Mac manages to see the port.

Boot diagnostics were added. The firmware waits up to 10 s for a terminal and prints the line `RETICULIM T114 / queue via SoftDevice flash / reset=0x… previous_stage=…`, then the stages `BOOT stage store-open`, `flash-program bank=N`, `rng`, `address` and the summary `BOOT ready store=… address=…`. The current stage is kept in `POWER->GPREGRET2`: the register survives a reset, and `GPREGRET` is taken by the bootloader. If the previous boot stopped inside a stage, the next one skips initialisation and reports `BOOT SAFE MODE: previous boot stopped at …`, and one more Reset press repeats a normal boot. The boot summary is repeated each time a terminal is opened. Because of the terminal wait, a standalone start without a client is delayed by 10 s; once the cause is found, the wait must be removed or shortened.

With the diagnostics the `HT-n5262` port appeared; log: `reset=0x00000000 previous_stage=none`, `BOOT stage store-open`, `BOOT stage address`, `BOOT ready store=1 address=1`. There were no `flash-program` and `rng` stages: a valid RTQ1 snapshot was already on the board, probably created by the previous build on its first run. The most likely, though unproven, cause of the missing port: the first initialisation wrote two pages while the Mac was connecting USB. With SoftDevice disabled, `sd_flash_*` run synchronously and stall the processor for about 0.1 s per page; the connection breaks, and macOS does not retry it. This can only be checked by erasing the queue banks together with the identity, so the experiment was not run. Solution for step 2: start flash work after USB connects, with no more than a couple of seconds of waiting without a host, instead of the 10-second terminal wait. The boot summary was printed twice (in `nodeBegin` and when the terminal opened); remove the duplicate.

On the same boot `INFO` answered `IDENTITY 9877cd99922271e0938596eb046d061e DELIVERY 6f447b7c1e8c27fd259e5ed03a848add`. The first `PUT 00…01 11…11 d09fd180d0b8d0b2d0b5d182` got no answer, and neither did the following `NEXT`; the port did not disappear. So the first flash write with USB connected stops the answers. This is consistent with the first run without a port, when the write happened while the queue was being created. Options: a hang inside the write, a crash (the HardFault handler in the build is an empty loop) or a running loop with failed USB. The "diag 2" build tells them apart: stage marks inside the write (`flash-lock`, `flash-cache`, `flash-flush(erase+program)`, `flash-unlock`) and in the `PUT`/`CANCEL`/`FORGET` commands are printed as `TRACE …` lines and stored in `GPREGRET2`. Our own `HardFault_Handler` marks the stage (top nibble 0xF) and reboots the board, after which safe mode reports `… by HardFault`. The LED blinks once a second while the main loop is alive. The duplicate boot summary was removed.

"diag 2" result: `NEXT` → `EMPTY`, i.e. the first `PUT 00…01` was not saved. `PUT 00…02` gave `TRACE command PUT`, `flash-program bank=1`, `flash-lock`, `flash-cache`, `flash-flush(erase+program)`, after which the board rebooted, and miniterm reported `Device not configured`. The fault happens in `flash_nrf5x_flush`, i.e. in `sd_flash_page_erase`/`sd_flash_write` with SoftDevice disabled. According to the S140 documentation such calls are allowed and run synchronously; the cause of the fault was not found. Write protection of the page (ACL) most likely does not explain it: the valid RTQ1 snapshot on the board could only have been written by the old version with direct NVMC access. With SoftDevice enabled, the same BSP path already worked on this board: `ble_compare` saved Bluefruit bonds with the USB terminal open.

The "diag 3" build tests the working configuration of step 2. `Bluefruit.begin()` (stage `ble-begin`, advertising is not turned on) runs before the queue is opened, so every write happens with SoftDevice enabled. With SoftDevice enabled, the key is taken from its pool (`sd_rand_application_vector_get`); whether bias correction is enabled there has not been checked yet. Stage marks are written via `sd_power_gpregret_set/clr`. Before SoftDevice is enabled, the ACL regions are printed (`BOOT acl[…]` or `BOOT acl none`). Summary: `BOOT ready ble=… store=… address=… softdevice=…`.

"diag 3" build: 187368 bytes, application [0x26000, 0x53c00). A full rebuild prints `RNG.cpp:63: warning: no hardware random number source detected for this platform` from Arduino Crypto 0.4.0: the `RNG` class has no branch for nRF52. The firmware does not call this class: the key comes from the hardware RNG or the SoftDevice pool, and `deriveAddress` uses the deterministic `Curve25519::eval` and `Ed25519::derivePublicKey`. `RNG.rand` is needed only by `Ed25519::generatePrivateKey` and `Curve25519::dh1`, both unused. **Important for microReticulum:** it depends on the same library. If it takes randomness from `RNG`, then on nRF52 without a noise source keys and nonces will be predictable. Before the integration, connect a noise source from the SoftDevice RNG to `RNG` or replace the calls.

`bash firmware/t114-console.sh [uf2]` was added for flashing and the T114 console. With an argument the script waits for the bootloader disk, copies the image, waits for the bootloader to go away (the disk and its own USB port), then for the application port, and immediately opens miniterm on the port path. Without an argument it opens only the console. The previous loop `until ls /dev/cu.usbmodem*` fired on the bootloader's USB port, which disappears after copying. With several ports the script stops: connect only the spare T114 or set `PORT=…`.

"diag 3" result: `BOOT acl none`, `BOOT ready ble=1 store=1 address=1 softdevice=1`. Then `PUT 00…03` crashed at the same step `flash-flush(erase+program)`, and miniterm reported `Device not configured`. After the fault the LED does not blink for about 3 s, then blinks again: the board rebooted and reached the main loop. So the fault does not depend on whether SoftDevice is enabled and is not explained by ACL protection. Comparing the builds shows that this is a hardware fault (HardFault), not a USB failure. In "diag 1", with the empty-loop handler, the port stayed in place after `PUT`: the processor sat in the handler. In "diag 2" and "diag 3" the handler reboots the board, and the port disappears. All three faults happened while writing bank 1 (0xEC000); in the memory map nothing is placed at addresses 0xEB000–0xED000, and the image ends at 0x53C00. The interrupt stack (MSP) in this build is 2 KB (0x2003F800–0x20040000).

The "diag 4" build saves fault data. `HardFault_Handler` (naked, picks MSP or PSP by EXC_RETURN) writes to the fixed RAM address 0x2003C000 the PC, LR and xPSR from the exception frame, the task PC from PSP, CFSR, HFSR, BFAR, MMFAR and the stage; the record is protected by a magic value and a check word. The address lies outside .data/.bss, above the used heap and below the MSP stack. The next boot prints `BOOT last_fault pc=… lr=… xpsr=… task_pc=…` and `BOOT last_fault cfsr=… hfsr=… bfar=… mmfar=… stage=…`. Addresses are mapped to functions by the script `python3 firmware/host/elf_addr.py firmware/.build/t114/t114.ino.elf <address>…` using the ELF of the same build; do not rebuild the firmware after a fault. `EXTRA_FLAGS="-D__thumb__"` in `arduino_syntax_check.py` also checks the Thumb-only code (one `naked` warning on the host is expected).

"diag 4" result: `previous_stage=flash-flush(erase+program) (HardFault)`, `pc=0x0004d07a lr=0x0004d04b xpsr=0x81000000 task_pc=0x0004d07a`, `cfsr=0x00008200 hfsr=0x40000000 bfar=0x98735a03`. Analysis with the ELF of the same build: `pc` and `lr` lie in `_malloc_r` (+0x56 and +0x26), i.e. in newlib's `malloc`. CFSR = PRECISERR + BFARVALID, a precise bus error escalated to HardFault (HFSR FORCED). The processor read from address 0x98735a03, which does not exist in nRF52840 memory; IPSR = 0, so the fault is in task code. The flash write itself has nothing to do with it. On the first write the BSP creates its semaphore for the first time (`xSemaphoreCreateCounting` in `fal_erase`), and `malloc` runs into a corrupted pointer in the free block list. The heap had been corrupted earlier, during boot. The most likely cause is a stack overflow of the Arduino `loop` task: `setup()` runs in it, its 4 KB stack (`LOOP_STACK_SZ (256*4)` in `cores/nRF5/main.cpp`) is allocated from the same heap, and during boot `Bluefruit.begin()`, Curve25519, Ed25519 (SHA512 and curve points on the stack) and `printf` ran there. The random look of the address 0x98735a03 is consistent with overwritten stack data.

The "diag 5" build moves `Bluefruit.begin()`, opening the queue and `deriveAddress` into a separate FreeRTOS task `init` with an 8 KB stack; `nodeBegin` waits for its semaphore. After boot it prints `BOOT stack init_used=… of 8192 bytes, loop_free=… of 4096 bytes` (from `uxTaskGetStackHighWaterMark`; the stacks are filled with a pattern, since `configUSE_TRACE_FACILITY 1`). If `init_used` is more than about 3.5 KB, the overflow of the old stack is confirmed.

"diag 5" result: `BOOT stack init_used=5600 of 8192 bytes, loop_free=3312 of 4096 bytes`, `BOOT ready ble=1 store=1 address=1 softdevice=1`. Then `PUT 00…05` passed all stages up to `TRACE flash-unlock`, answered `ACK STORED 00…05`, and `NEXT` returned `QUEUED 00…05 11…11 d09fd180d0b8d0b2d0b5d182`. The cause of all the earlier faults is established. Initialisation needs 5600 bytes of stack, and the `loop` task has 4096. The overflow of about 1.5 KB corrupted the heap, and the crash happened at the first `malloc` after boot, i.e. when the BSP created the flash semaphore. Queue writes via SoftDevice work. Rule for further work: run cryptography, `printf` and the future microReticulum in tasks with a sufficient stack, not in the Arduino `loop` task (4 KB).

Check after a full power-off (24 Nov 2026, same build): `INFO` → `IDENTITY 9877cd99922271e0938596eb046d061e DELIVERY 6f447b7c1e8c27fd259e5ed03a848add` (matches), `NEXT` → `QUEUED 00…05 11…11 d09fd180d0b8d0b2d0b5d182`, a repeated `PUT` → `ACK ALREADY_STORED 00…05` without a flash write. Step 1 is closed: the identity and the queue survive a power-off, and writes go through SoftDevice. `RESETREAS` after power-on is 0, as it should be for a power-on reset.

### Main T114 firmware · step 2: secure NUS channel (24 Nov 2026)

Diagnostics were simplified. There is no more terminal wait at boot: the boot summary (`RETICULIM T114 / queue + BLE NUS L4 (step 2) / reset=… previous_stage=…`, the line `BOOT last_fault …` if present, then `BOOT ready …`) is printed on every terminal connection. The `TRACE` lines in command replies and the ACL output were removed. Stage marks in `GPREGRET2`, the fault record and safe mode remain, but during commands they work silently. Initialisation still runs in the `init` task with an 8 KB stack; the summary shows its usage (`init_stack=…/8192`).

The Bluetooth channel is `firmware/t114/nus_link.cpp`. The name `ble.*` had to be changed: Bluefruit headers include `"ble.h"` from SoftDevice, and a sketch file with the same name could shadow it. The settings are taken from the base variant `ble_compare`, tested with Bip 6. Nordic UART with `SECMODE_ENC_WITH_LESC_MITM` permissions on the RX write and the TX CCCD (level 4); DisplayYesNo, i.e. numeric comparison with the watch; Bluefruit bonds stored in InternalFS; confirmation with the USER button within 25 s (the SMP timer is 30 s). There is no confirmation over USB: the USB console is taken by the queue protocol. Advertising is `RNode Reticulim` (the watch app looks for names starting with "RNode"), the NUS UUID is in the scan response, interval 100 ms, and advertising resumes after a disconnect. For a check with the watch app in mode D, writing `C0 08 73 C0` (KISS DETECT) to RX gets the answer `C0 08 46 C0` over TX. Bluetooth events go to the USB console as `# BLE …` lines (`CONNECTED`, `SEC_UPDATE level=… key_bytes=…`, `COMPARE …`, `PAIR_COMPLETE status=…`, `TX notifications=…`, `RX bytes=…`, `TX DETECT_RESP bytes=…`, `DISCONNECTED hci_reason=…`); a console client can skip lines starting with `#`. Bluefruit's LED blinking is off (`autoConnLed(false)`): the LED shows that the main loop is alive. The board advertises with the fixed FICR address, the same as `ble_compare`. The bond with the watch from the SoftDevice experiment should be restored without a new comparison. The phone has an old bond with this address, so keep its Bluetooth off during checks. Syntax checked with `arduino_syntax_check.py` (the negative check catches errors in Bluefruit types); the host tests pass.

Board test (24 Nov 2026), Bip 6 with Reticulum Client GATT, phone Bluetooth off. All items done, according to the user. The bond with the watch from the SoftDevice experiment was restored without a new comparison: in mode D the console shows `# BLE CONNECTED`, `# BLE SEC_UPDATE level=4 key_bytes=16`, `# BLE TX notifications=1`, `# BLE RX bytes=4 KISS DETECT`, `# BLE TX DETECT_RESP bytes=4`, and no `COMPARE` line. On the watch the TX counter went up by 1, "RX write confirmed". With the watch connected, `PUT …06` answered `ACK STORED`: queue writes to flash work with the radio active. After one press of the board's Reset, reconnecting and mode D again gave `SEC_UPDATE level=4` without a comparison. Step 2 is closed: the secure L4 channel has been moved into the main firmware.

### Protocol v0 watch ↔ node (25 Nov 2026)

The USB console commands (`INFO`, `PUT`, `NEXT`, `GET`, `CANCEL`, `FORGET`) are now accepted over the secure NUS channel as well. Line parsing and execution were moved into `firmware/t114/console.cpp` (`LineReader`, `Reply`, `execute`). The module does not depend on Arduino; it is tested by the host test `host/console_test.cpp` in `test-host.sh`: line assembly, including in pieces, all commands, errors and the longest reply. The NOR model for the tests was moved into `host/nor.h`. Each command is one ASCII line up to `\n` (a CR before it is dropped), and each gets one reply line with `\n`. An invalid line gets `ERR INVALID`.

On the node the Bluefruit callback (the callback task) only copies RX writes into a 1 KB ring buffer. Lines are assembled and commands executed in the `loop` task, the same as for USB, so the queue gets commands strictly one at a time. A separate 4-byte KISS DETECT write still gets its answer directly in the callback, so mode D of the diagnostic app works. The reply goes out over TX in 20-byte notifications: the default MTU is 23, and Bluefruit trims a notification to the `_max_len` of the TX characteristic (20). A new connection discards a partially assembled line; a buffer overflow gives `ERR INVALID`. The USB console shows `# BLE COMMAND …` and `# BLE REPLY …`. Commands are accepted only over a level 4 channel, i.e. from a paired device.

The watch app (`watch/lib/link.mjs`) cuts a line into 20-byte writes and sends them one at a time, each after the write is acknowledged. It assembles the reply from notifications up to `\n`. After connecting, the app sends DETECT, then `INFO`, and shows the node's LXMF address on the pairing screen and in the console. Firmware syntax checked; the host tests and 31 watch tests pass.

Hardware test on 25 Nov 2026: the user built and installed the firmware and the Reticulim 0.4.0 app and did the pairing or auto-connect. The watch console showed "Node answered: link works" and the node's LXMF address, matching `DELIVERY` from `INFO` in the USB console. On the node: `# BLE COMMAND INFO` and `# BLE REPLY IDENTITY …`. The USB console commands keep working. According to the user, all five steps went normally. Protocol v0 is confirmed.

### Step 3 · microReticulum reconnaissance (25 Nov 2026)

The sources were fetched from GitHub in the agent's sandbox and studied; they have not been added to the project yet. Commits: microReticulum `5dd9af9c0559271c0efba97ed24cf4d8600c90a6` (0.5.1, 10 Nov 2026), attermann/Crypto `984dc891330986c302a86c4e312d4f5abcc28359`, attermann/microStore `d5282e6d8849dfd3a2ba9999a5ef403310ed292d`, ArduinoJson v7.4.2 `733bc4ee…`, MsgPack v0.4.2 `1f552c31…` (depends on ArxContainer v0.7.0, ArxTypeTraits v0.3.2, DebugLog v0.8.4). The microReticulum license is Apache-2.0, including the example `examples/common/lora_interface`.

- **Build.** There is a `library.properties`, so the library can be used in arduino-cli. For nRF52 the author builds with `-std=gnu++17 -fexceptions -frtti --specs=nosys.specs` (the code has 96 `throw`). The Heltec package has `-std=gnu++11 -fno-rtti -fno-exceptions` and `--specs=nano.specs`. So `compiler.cpp.flags` and `compiler.ldflags` will have to be overridden in `build-t114.sh`. GCC 9-2019q4 supports C++17.
- **Memory.** For the RAK4630 (the same nRF52840) a TLSF pool `RNS_HEAP_POOL_ALLOCATOR` of 204800 bytes is used. We have 237 KB of RAM for the application, part of it taken by Bluefruit and the tasks. The pool size will have to be chosen and measured. `Reticulum::loop()` must be called regularly; per the lesson of step 1, this is done in its own FreeRTOS task with a large stack.
- **Randomness.** `Reticulum.cpp` calls `RNG.begin("Reticulum")`; connecting a noise source is commented out. All random values (`Cryptography::random`) come from the Crypto library's `RNG`. The attermann/Crypto fork defines `RNG_NRF52_TRNG` for `ARDUINO_ARCH_NRF52` / `ARDUINO_NRF52_ADAFRUIT`: on every `rand()` it mixes in up to 12 words from `sd_rand_application_vector_get`, and it adds FICR DEVICEID/DEVICEADDR to the initial state. This works only with SoftDevice enabled, and ours is enabled first. The `no hardware random number source` warning goes away with the fork. Switching from rweather Crypto 0.4.0 to the fork for our `address.cpp` was checked on the host: same result.
- **Key compatibility: a bug found.** The host build of microReticulum (CMake, `-DNATIVE`) with the test key `bytes(range(64))` gives identity `0f3ddb60…` and `lxmf.delivery` `5892534a…`. Python RNS 1.6.1 and our `address.cpp` give `aca31af0441d81dbec71e82da0b4b5f5` and `fae321c442e3c9bdcd7a3e79d850e03c`. Ed25519 matches; the X25519 public key differs: `X25519PrivateKey` in microReticulum calls `Curve25519::eval` with the key bytes as is, without the RFC 7748 scalar clamping, while Python (cryptography) clamps. Inside microReticulum this is consistent (both the public key and the exchange are computed from the same scalar), but a key from Python RNS or our key gives a different identity in it. If the first 32 bytes are clamped before `Identity::load_private_key` (`k[0] &= 248; k[31] = (k[31] & 127) | 64`), the result matches Python RNS and our code. Do exactly that: the node address already shown on the watch stays the same. The bug should be reported to the author.
- **LXMF.** It is not in the core; it is mentioned only in `examples/nomadnet`. The message format, signature and delivery have to be written by us, following Python LXMF.
- **LoRa.** `examples/common/lora_interface/LoRaInterface.cpp` runs on RadioLib (`jgromes/RadioLib ^7`), with a frame header like RNode's: a random high nibble, the `HEADER_SPLIT` flag, a sequence number; packets up to 500 bytes are split into two frames. It enables CRC. The SX1262 pins on the T114 are taken from `Boards.h` of RNode_Firmware (`56775c51…`, `BOARD_HELTEC_T114`): CS 24, RESET 25, DIO1 20, BUSY 17, SPI SCK 19 / MOSI 22 / MISO 23, `HAS_TCXO true`, `DIO2_AS_RF_SWITCH true`, button 42. Parameters of the stock RNode A7BB: 868.300 MHz, BW 125 kHz, SF7, CR 4/5.
- **Storage.** microStore has an `InternalFSFileSystem` adapter (the Heltec InternalFS is 24 KB). For a start, turn off saving paths and known destinations (do not define `RNS_USE_FS`), and provisioning too.

### Step 3a · Reticulum on the node without radio (25 Nov 2026)

**Dependencies.** `sh firmware/fetch-deps.sh` clones them at the pinned commits (see the reconnaissance) and lays them out as arduino-cli libraries in `.build/sketchbook/libraries`: microReticulum (only `src`), the Crypto fork (flat layout, with a `library.properties` added), ArduinoJson, MsgPack, ArxContainer, ArxTypeTraits, DebugLog. microStore is header-only, but the headers live in `include/`, which arduino-cli does not add to the search paths. So they are copied into `microReticulum/src/microStore`. rweather Crypto 0.4.0 was moved to `.build/disabled-libraries/Crypto-rweather-0.4.0`. `DEPS_DIR` sets the location of the git clones; in the sandbox it is `/tmp`, because git cannot manage its lock files in the mounted project folder. The build with the Crypto fork and no other changes gave a bit-for-bit identical image (sha256 `d304f1e1…`); the `RNG.cpp` warning is gone.

**Flags** (only for `t114`, `build-t114.sh`): `-std=gnu++17 -fno-rtti -fexceptions`, linking with `arm-none-eabi-g++` (pulls in libstdc++), without `--specs=nano.specs`. RTTI is off: neither microReticulum nor its dependencies use `dynamic_cast` and `typeid`, and `type_info` for exceptions is generated anyway. And with `-frtti` the Heltec core does not link: `HardwareSerial` declares virtual `begin/end/availableForWrite`, which are defined nowhere, and `typeinfo for HardwareSerial` is not generated. Defines: `RNS_DEFAULT_ALLOCATOR=RNS_HEAP_ALLOCATOR`, `RNS_CONTAINER_ALLOCATOR=RNS_HEAP_ALLOCATOR`, `RNS_LOG_LEVEL=RNS_LOG_LEVEL_VERBOSE`, `MSGPACK_USE_BOOST=OFF`, `USTORE_USE_NOOPFS`.

**Build noise.** The first build on the Mac (510252 bytes, sha256 `f7232ae1…`) succeeded, but the output consisted almost entirely of library warnings. Three sources:

- `#warning "Defaulting to a log level of: DEBUGLOG_DEFAULT_LOG_LEVEL_TRACE"` from DebugLog. It is emitted by `DebugLogRestoreState.h` at the end of `MsgPack.h`. In addition, `Link.cpp` and `Provisioning/Codec.h` write `#define MSGPACK_DEBUGLOG_ENABLE 0`, while MsgPack checks this macro with `#ifdef`, so in these files its errors stay enabled.
- The deprecated `StaticJsonDocument`/`DynamicJsonDocument` (ArduinoJson 7) in the MsgPack JSON adapter, which microReticulum does not use.
- GCC notes about the parameter passing changed in GCC 7.1 (`-Wpsabi`). Everything is built with one compiler, so this does not matter.

The flags `-Wno-psabi`, `DEBUGLOG_DISABLE_LOG`, `DEBUGLOG_DEFAULT_LOG_LEVEL_INFO` and `ARDUINOJSON_DEPRECATED(msg)=` remove all three. The INFO level matches the level DebugLog picks at run time anyway; MsgPack has only `LOG_ERROR` and `LOG_WARN` calls. Checked in the sandbox: a clean build without a single warning gave the same sha256 `ac0d4719…` as before. With `…_TRACE` instead of `…_INFO` the image differed by 3 bytes: the initial DebugLog level was 5 instead of 3. The image from the Mac is 1000 bytes larger than the image from the sandbox, and that is only the `__FILE__` strings in microReticulum's `assert`: the path `/Users/machine/Documents/ChatGPT/Reticulim/firmware/.build/sketchbook` is longer than `/tmp/ard/sketchbook`. The other sections match in size.

**Memory allocator.** On nRF52 microReticulum by default replaces the global `new`/`delete` with a TLSF pool (`Memory.cpp`). `pool_malloc` has no locking, and on every allocation it walks the whole pool and calls `tlsf_check`. Bluefruit allocates via `new` from its own tasks, so TLSF would corrupt memory for us. The container allocator is also TLSF by default and takes 80% of the free heap on the first allocation. So both are switched to the system heap: the core's `operator new` (`cores/nRF5/new.cpp` → `rtos_malloc`), thread-safe via FreeRTOS. With `RNS_HEAP_ALLOCATOR` the `new` replacement in `Memory.cpp` (lines 482–651) is excluded by the preprocessor.

**Core debug functions.** microReticulum calls `dbgHeapTotal`, `dbgHeapUsed` (via `dbgHeapFree`) and `dbgMemInfo` from the core's `utility/debug.cpp`. The same file defines a `HardFault_Handler` that only reboots the board; if `debug.cpp` got into the build, it would clash with our handler that saves fault data. `firmware/t114/core_debug.cpp` provides these three functions with the same semantics (heap size from linker symbols, usage from `mallinfo()`). According to the memory map, `debug.cpp` does not get into the build; `HardFault_Handler` comes from `node.cpp`.

**File system.** `Transport::start` accesses the file system in any case (cache directory, transport identity file) and, with no registered FS, is interrupted by the exception `FileSystem has not been registered` in its first lines; the library catches it itself and only writes to the log. This is visible on the host. In 3a `microStore::Adapters::NoopFileSystem` is registered: Transport starts fully (`Transport mode is disabled`, i.e. an end node), the transport identity is created anew at every boot, and nothing is written to flash. Persistent storage will be needed in 3c.

**Code.** `firmware/t114/rns_node.cpp`: Reticulum runs in its own FreeRTOS task `rns` with a 24 KB stack, calling `Reticulum::loop()` every 5 ms. microReticulum is not thread-safe, and the `loop` task is too small. The task registers the dummy FS, creates `Reticulum` and calls `start()`, loads the identity from the queue key via `reticulumPrivateKey()` (`address.cpp`: a copy with the X25519 scalar clamped) and creates `Destination(IN, SINGLE, "lxmf", "delivery")`. Then it checks both hashes against `deriveAddress()` and publishes a state snapshot. The microReticulum log goes to the USB console as `# RNS <level> …` lines (INFO level by default) and does not get into the Bluetooth channel. Exceptions are caught; the task remains with status `FAILED`. The console and BLE command `RNS` answers `RNS RUNNING match=1 identity=… delivery=… heap_used=… heap_total=… stack_free=… loops=…`, or `RNS STARTING`, `RNS FAILED <reason>`, `RNS OFF`. `rns_task=…` was added to the boot summary. The task starts after `Bluefruit.begin()`: the Crypto fork's RNG takes randomness from SoftDevice.

**Checks.** `sh firmware/test-host.sh --rns` builds microReticulum on the host with the ordinary compiler, without CMake, in about a minute. `host/rns_vector.cpp` repeats the RNS task start (dummy FS, `Reticulum`, `start()`, `Identity` from `reticulumPrivateKey`, `Destination`, 50 `loop()` calls) and prints the identity and `lxmf.delivery`. `check_rns.py` compares it and `address_vector` with Python RNS 1.6.1: both give `aca31af0441d81dbec71e82da0b4b5f5 fae321c442e3c9bdcd7a3e79d850e03c`. The ARM build in the agent's sandbox (`firmware/host/sandbox-arm-setup.sh`, the same arduino-cli 1.3.1 and GCC 9-2019-q4 for Linux aarch64): 509252 bytes (62% of 815104), static RAM 30224 bytes; without microReticulum but with the new flags, 258928 bytes.

**Result on the board (25 Nov, build from the Mac, 510252 bytes).** The user checked: everything works.
- `RNS RUNNING match=1 identity=9877cd99922271e0938596eb046d061e delivery=6f447b7c1e8c27fd259e5ed03a848add`: these are the same addresses that `INFO` gives.
- Two `RNS` checks some time apart: `loops` grew from 10752 to 96512. With a 5 ms pause this is about 200 loops per second, i.e. the task is not starved.
- `heap_used=52608` of `heap_total=205296` in both measurements. No leak at idle. About 150 KB free. `heap_used` also includes the FreeRTOS task stacks, among them the 24 KB of the `rns` task.
- `stack_free=18420` of 24576: the peak stack usage of the `rns` task is about 6.2 KB. It already includes the heaviest operations, parsing the Ed25519 and X25519 keys when the identity is loaded.
- The watch restored L4 without a comparison, then DETECT and `INFO` over BLE.
- `NEXT` after the reflash returned the earlier record `00…05` ("Привет", "Hello"): the queue survived the image change.
- `PUT` with a new number was not tested in this run.

There is no `BOOT ready` line in the log. The console was opened after boot, and the summary should have been printed when the terminal connected. The cause is pyserial: `Serial.open()` first raises DTR (on which the firmware immediately prints the summary) and then calls `_reset_input_buffer()` (`tcflush(TCIFLUSH)`), so everything that has already arrived is discarded. Fixed in 3b: the summary is printed 300 ms after the terminal connects.

### Step 3b · LoRa and `lxmf.delivery` announces (25 Nov 2026)

**Radio.** The driver is RadioLib 7.8.1 (`2325a38a…`, added to `fetch-deps.sh`). The SX1262 belongs to its own FreeRTOS task `radio` (`t114/radio.cpp`, 3 KB stack, priority `TASK_PRIO_NORMAL`). The task keeps the receiver in continuous receive and polls DIO1 every 2 ms. It puts every received frame into a 6-frame queue for the `rns` task and transmits frames from `rns` on request. So a long Reticulum step (signature verification, transmission) does not lose frames.

Pins and settings are taken from RNode_Firmware (`Boards.h`, `sx126x.cpp`, `BOARD_HELTEC_T114`):
- CS 24, DIO1 20, RESET 25, BUSY 17; default SPI from the HT-n5262 variant (MISO 23, MOSI 22, SCK 19);
- TCXO 1.8 V, DIO2 as the antenna switch, LDO regulator (RNode does not switch it), current limit 100 mA, boosted LNA gain;
- sync word 0x12, which is 0x1424 in the registers, as in RNode; CRC on.

Radio parameters as on A7BB: 868.3 MHz, BW 125 kHz, SF7, CR 4/5. Preamble of 24 symbols: that is what RNode computes in `updateBitrate()` for SF7/125 kHz with a 24 ms target. Power 14 dBm (25 mW), the limit of the EU868 band 868.0–868.6 MHz.

Transmission limits:
- Airtime budget in the firmware: 1% in a sliding hour (36 s, 60 one-minute buckets). A packet that would exceed it is not transmitted (`duty_block`).
- Before transmitting, the task waits for the reception to finish if a frame header has already arrived, but no longer than one longest frame. Full slotted CSMA as in RNode is not there yet.

**RNode frames.** Every frame starts with a header byte. The high nibble is random and serves as a sequence number; bit 0 (`FLAG_SPLIT`) marks a packet longer than 254 bytes. Such a packet goes as two frames with the same header: 1 + 254 bytes, then 1 + the remainder, up to 508 bytes in total. Packet reassembly mirrors `receive_callback()`. The `LoRaInterface` example from microReticulum 0.5.1 uses bit 3 for the flag and bits 0–2 for the number, so its two-frame packets do not match up with a real RNode. We do not use it. Our own implementation is `t114/rnode_frame.cpp`, host test `host/radio_test.cpp`. The Reticulum interface over the radio is `t114/rns_lora.cpp`: `MODE_FULL`, bitrate 5468 bit/s by the Python RNS formula, HW MTU 508, RSSI and SNR are passed into the packet.

**Announces.** The `rns` task registers the interface before `Reticulum::start()`, as in the `lora_announce` example. The `lxmf.delivery` announce goes out 30 s after start: a reboot loop shorter than that never goes on air. One more announce is triggered by the `ANNOUNCE` command (USB or BLE), at most once a minute. The announce data are as in LXMF 1.3.1: msgpack `[name, nil, [], nil]`, name `Reticulim T114`. An empty capability list means "compression not supported", which will come in handy in 3c. The announce takes 187 bytes and fits into one frame, about 0.32 s of airtime.

Other nodes' announces of all kinds are printed to the USB console: `# RNS ANNOUNCE heard dest=… aspect=lxmf.delivery|lxmf.propagation|nomadnetwork.node|other hops=… rssi=… snr=… name="…"`. The name is printed for `lxmf.delivery`, by the rules of `LXMF.display_name_from_app_data`; control characters are replaced, a long name is cut at a UTF-8 character boundary.

**Commands:**
- `RADIO`: `RADIO READY freq=868300000 bw=125000 sf=7 cr=4/5 txp=14 rx=… crc=… rx_err=… rx_drop=… tx=… tx_fail=… duty_block=… air_ms=…/36000 in=… out=… not_sent=… split_drop=… stack_free=… [rssi=… snr=…]`. If the SX1262 setup failed, `RADIO FAILED code=<RadioLib code>`, for example `-2`: chip not found.
- `ANNOUNCE`: reply `ANNOUNCE QUEUED`, `ERR WAIT <s>`, `ERR RNS` or `ERR RADIO`.
- `RNS` additionally reports `announced=… heard=…`.

**Found while comparing with Python RNS.**
1. Python RNS 1.6.1 appends an 18-byte extension to the data of every announce: marker 0xC1, flags, a 14-byte stamp and the channel cost (`STAMP_DESTINATIONS`). Python strips it after checking the stamp. microReticulum 0.5.1 does not know about it and passes it on in the data. For the LXMF msgpack list this is harmless, but a name in the old text format got broken. `announceAppDataSize()` (`t114/lxmf_data.cpp`) cuts off the extension at the marker. The byte 0xC1 never occurs in UTF-8 or in msgpack, so it cannot be mistaken for a name.
2. Our announces go without a stamp. Python 1.6.0 (on the Mac) and 1.6.1 accept them because `STAMPS_ENFORCED = False`. If future versions enable stamp checking by default, the node will have to compute a stamp, which is a hash search of the order of 2^23 (`DESTINATION_COST 23.5`), very expensive for the nRF52. This is a risk for the future.
3. The node has no clock: microReticulum on Arduino counts time from boot (`OS::time()`). The timestamp in an announce is seconds since boot. After a node reboot, a receiver with a saved path table considers its new announces "older" than the previous ones and discards them (`Transport.announce_prefilter`) until the path expires. LXMF in 3c will need the time anyway. Proposal: the watch sends the time with a command on connect, the node calls `OS::setTimeOffset`. That is why the script on the Mac starts with a clean path table every time.

**Checks.**
- `sh firmware/test-host.sh --rns` adds `host/radio_test.cpp` (frames, airtime budget, LXMF data) and `host/rns_announce.cpp` with `host/check_announce.py`.
- The node's announce, built by microReticulum with our key and data, is accepted by Python RNS 1.6.0 and 1.6.1: the signature is valid, the `lxmf.delivery` hash and the data match what Python itself would have packed.
- Announces made by Python (LXMF 1.3.1 with a ratchet and a Cyrillic name, an old text name, NomadNet) go through the same path as packets from LoRa. The node's handler recognises the kind and the name.
- ARM build in the sandbox without warnings: 632584 bytes (77%), static RAM 31500 bytes. The growth of 122 KB is RadioLib (25 KB) plus the parts of microReticulum that were discarded at link time without an interface (Link/Resource, parsing of incoming packets in Transport).

**Script on the Mac.** `.venv-rnode/bin/python firmware/host/lora_peer.py --port <A7BB port> [--node <node DELIVERY>]`. Python RNS through A7BB as an `RNodeInterface` with the node's parameters and a 1% airtime limit. A7BB is not reflashed; RNS only sets the radio parameters at start. The configuration is temporary (no shared instance, no transport, `~/.reticulum` is not touched). Only the Mac's identity is saved, in `firmware/.build/lora-peer/identity`. The script prints all heard announces and marks the node's announce with `<== T114 node`. It announces its own `lxmf.delivery` with the name `Mac A7BB` 3 s after start and on Enter. Both T114 boards show up over USB as `HT-n5262`, and on the first run the node's port was mistaken for A7BB: RNS wrote "Could not detect device" because our firmware answers KISS DETECT only over BLE. Now the script checks the port before starting RNS. An RNode answers DETECT, while our node gives itself away by its reply to `INFO` or by the boot summary, and the script reports that this is the node, not A7BB. The check can be skipped with the `--no-probe` option.

**Fixed along the way.** On a repeated run, the first version of `fetch-deps.sh` took the installed Crypto fork for rweather 0.4.0: it has the same version and author. The script moved the fork into `.build/disabled-libraries` over the backup copy of the original. Now the fork is recognised by the line `maintainer=Reticulim`, and an existing copy is never replaced. The original was restored from the Arduino library index: `arduino-cli lib download Crypto@0.4.0`, the archive was verified against the index checksum, sha256 `87dad207…`.

**First run on the board (25 Nov).**
- **Copying the UF2.** On the Mac, copying the 1.3 MB image to the bootloader disk ended with the error `cp: … fcopyfile failed: Input/output error` every time. Yet the firmware was written: the console shows `(step 3b)`. The bootloader reboots as soon as it gets the last block, while macOS is still writing the file's metadata. Now `t114-console.sh` does not stop on such an error but checks whether the bootloader disk has disappeared.
- **Boot.** The boot summary is now shown when the console is opened.
- **`RADIO`.** The reply `RADIO READY … tx=1 out=1 … air_ms=0/36000 … stack_free=2216`: the automatic announce went out; the radio task gets by with about 0.9 KB of stack.
- **Airtime accounting bug.** `air_ms=0` after a transmission means that RadioLib's `getTimeOnAir()` returned 0 (or an error code that turned into zero in the division). The airtime budget then limits nothing. Why it returned 0 was not found out. The accounting itself works on the host with the same call sequence. Airtime is now computed by our own function `loraAirtimeUs()` (formula from section 6.1.4 of the SX1261/2 documentation, checked by hand: a 188-byte announce takes 318.72 ms). `RADIO` gained `last_tx_ms=<measured>/<calculated>`, the IRQ flags at the end of the transmission, the packet type in the chip (1 = LoRa), RadioLib's estimate `rl_toa_us` and `tx_short`, the number of frames transmitted faster than 3/4 of the calculated time. If the measured time is much shorter than the calculated one, the chip is transmitting with the wrong modulation parameters.
- **`ERR INVALID` on the first command.** This is a tail of KISS bytes written there by the `lora_peer.py` script when it was started on the node's port by mistake. Now the USB console line is reset every time a terminal connects.

Build in the sandbox: 633464 bytes.

**Result on the board (25 Nov, build with the fixed airtime accounting): announces pass in both directions.**
- **Mac → node.** `lora_peer.py` on A7BB (`/dev/cu.usbmodem11401`, `RNode answered DETECT`, `RNodeInterface[A7BB] is configured and powered up`) sent the "Mac A7BB" announce. The node printed `# RNS ANNOUNCE heard dest=a852481a… aspect=lxmf.delivery hops=1 rssi=-36.0 snr=12.5 name="Mac A7BB"`.
- **Node → Mac.** On the `ANNOUNCE` command (reply `ANNOUNCE QUEUED`, then `# RNS ANNOUNCE sent (on request)`) the Mac printed `ANNOUNCE 6f447b7c… lxmf.delivery hops=1 rssi=-34 snr=13.5 name='Reticulim T114' <== T114 node`. So Python RNS 1.6.0 accepted the signature and the data, and the name was read by the LXMF rules. The first automatic announce, 30 s after start, went out before the script was started, so the Mac did not hear it.
- **`RADIO`:** `rx=1 crc=0 tx=2 tx_fail=0 duty_block=0 air_ms=638/36000 in=1 out=2 not_sent=0 split_drop=0 stack_free=2216 last_tx_ms=321/319 irq=0x0001 pkt=1 rl_toa_us=318720 tx_short=0`.
  - Two announces gave 638 ms of airtime; the budget is being counted.
  - A measured transmission of 321 ms against a calculated 319 ms: the modulation is exactly right (SF7, 125 kHz, CR 4/5, preamble 24). IRQ shows TX done.
  - The packet type in the chip is LoRa. RadioLib's estimate is correct this time (318720 µs); why the first build got 0 was never found out.
- **Signal.** The boards side by side, RSSI about −35 dBm, SNR 12–13 dB.
- **Memory after receiving and verifying an announce and sending two own announces.** `RNS … heap_used=59644 heap_total=203980 stack_free=18308 loops=93056 announced=2 heard=1`.
  - The heap grew by 7 KB compared with 3a. That is the radio task's stack (3 KB), its queues (about 1.6 KB), the interface and one known-destination record. About 144 KB is free.
  - The peak stack of the `rns` task is about 6.3 KB. Verifying another node's signature and signing our own announce added almost nothing on top of loading the keys.

Still to check: `PUT` with the radio running and the watch connecting. This does not block moving on to 3c.

### Step 3c · time from the watch and receiving LXMF messages (25 Nov 2026)

**Time.** The node has no clock of its own: microReticulum on Arduino counts `OS::time()` from boot. The new command `TIME <Unix seconds>` (reply `TIME OK <seconds>`) passes the time to the RNS task. It changes only the microReticulum clock offset (`OS::setTimeOffset`): a correction of no more than 2 s is skipped so that the time does not jump on every watch connection. Values from 1700000000 to 4102444800 are accepted.
- The console writes `# RNS TIME set unix=… (uptime … s)`, and on a repeated setting `# RNS TIME corrected by … ms`.
- If an announce has already gone out with seconds since boot, the node repeats it after the time is set (`# RNS ANNOUNCE sent (after time set)`), but not earlier than a minute after the previous one. This way receivers with a saved path table stop considering the node's announces old.
- `RNS` shows `time=<Unix seconds>` or `time=unset`, and also `received=`, the number of received messages.
- The watch app (0.5.0) sends `TIME` after `INFO`. Without the watch the time can be set by hand: `TIME` and the output of `date +%s` on the Mac.

**The LXMF 1.3.1 format.**
- A packed message (`LXMessage.pack`): destination hash (16) | source hash (16) | Ed25519 signature (64) | msgpack `[time, title, text, fields]`, with the stamp as a fifth element.
- The message hash is SHA-256 of "destination | source | payload without the stamp". The same bytes plus the hash are signed. "Without the stamp" means a four-element array: LXMF repacks `payload[:4]`. For an encoder with the same canonical packing as umsgpack, these are the original bytes of the first four elements after the 0x94 header, and that is what `lxmfHashedPart()` does.
- By default LXMF sends over a link (DIRECT). A single packet (OPPORTUNISTIC) is an encrypted Reticulum packet to `lxmf.delivery` without the destination hash. The receiver (`LXMRouter.delivery_packet`) proves every packet (`packet.prove()`).
- LXMF discards a message with an invalid signature. A message from a sender whose announce has not been heard is accepted as unverified (`SOURCE_UNKNOWN`).

**Receiving on the node.**
- **Parsing and verification.** `t114/lxmf_message.cpp` is parsing without Arduino: a msgpack walk with length and depth checks, time, title, text, stamp, hashed part, the inbox record. `t114/lxmf_receive.cpp` (microReticulum, without Arduino):
  - for a single packet, adds the destination hash;
  - computes the message hash, looks up the sender via `Identity::recall` and verifies the signature;
  - saves the record and only then proves delivery. LXMRouter proves before parsing, while with us there is no proof when the store is full or a write fails, and the sender will retry.
  - Invalid signature: no record and no proof.
- **Inbox store.** A second instance of the already tested `Store` in its own two flash pages [0xE9000, 0xEB000) (`t114.ld`, `__inbox_start`). The application must now end below 0xE9000; this is checked by `verify_uf2.py` and by a check in `t114.ld`.
  - On the spare board this area still held NVS data from the Zephyr test bench; `Store` does not accept them and starts with a clean snapshot on the first boot. Boot shows the `inbox-open` stage and `inbox=1` in `BOOT ready`.
  - Record: id is the first 16 bytes of the message hash (a repeat of the same message gives `ACK ALREADY_STORED` and is proved again), source is the sender's `lxmf.delivery` address, body is the Unix time (4 bytes), flags (1 — signature verified, 2 — text cut, 4 — had a title, 8 — sender unknown), up to 187 bytes of text cut at a UTF-8 character boundary.
  - The RNS task writes and the `loop` task reads and deletes, so every access goes under a mutex. Flash writes from the two tasks are ordered by the InternalFS lock.
  - `Store` gained `count()` and `remove()`.
- **Console.** The line `# LXMF IN from=… id=… via=packet rssi=… snr=… verified time=… stored, proof sent text="…"`.
- **Commands** (USB and BLE, `console.cpp`, `executeInbox`):
  - `INBOX` → `INBOX <count>`;
  - `READ` → the oldest message: `MSG <id> <sender> <time> <flags> <text in hex>`, or `EMPTY`;
  - `READ <id>` → that message;
  - `DONE <id>` → `ACK DONE <id>` (deleted) or `ERR UNKNOWN_ID <id>`.
- **Not accepted yet:** delivery over a link (DIRECT), which LXMF uses by default, and therefore messages from Sideband and NomadNet. This is the next step, together with sending from the node.

**Mac.** `host/lxmf_tools.py` packs LXMF messages with RNS alone; the LXMF package is not needed on the Mac. `lora_peer.py`: the line `m <text>` and Enter sends a single-packet message to the node and reports the proof: `DELIVERED: proof from the node after … s` or `no proof within 60 s`. This needs `--node`, and the node must have been heard, that is, the Mac must know its identity from an announce.

**Checks.**
- `host/lxmf_test.cpp`: msgpack (all types, truncation, depth, huge counts), parsing, stamp, hashed part, corrupted messages, the inbox record.
- `console_test`: inbox commands and the longest record on one line. `store_test`: `count`/`remove` with reopening.
- `test-host.sh --rns` adds `host/rns_lxmf.cpp` and `host/check_lxmf.py`. Python RNS makes the sender's announce and encrypted single packets; microReticulum on the host receives them by the same path as packets from LoRa. 6 cases are checked:
  - a verified message ("Привет с Mac", "Hello from Mac"): saved, the proof verified against the node's signature;
  - a repeat in a new packet: `duplicate`, proof again (the same packet would have been cut off by the Transport duplicate filter);
  - forged signature: no record and no proof;
  - unknown sender: saved with flag 8;
  - message with a stamp: the signature matches over the 4-element form;
  - long text: cut to 187 bytes, flags 2 and 4.
  Passes with RNS 1.6.0 and 1.6.1. With the real LXMF 1.3.1 (the PyPI package in the sandbox), `lxmf_tools.pack_message()` gives the same bytes as `LXMessage.pack()`. Without LXMF the check reports `SKIP`.
- The Python checks exit via `os._exit`: one run of `test-host.sh` once hung after the check, apparently because of RNS threads.

**Build in the sandbox:** 645328 bytes (79%). Static RAM 39412 bytes: +7.9 KB for the second `Store` (snapshot and page image). Watch: `npm test`, 32 checks.

**Result on the board (25 Nov): everything went as planned.**
- **Boot.** `BOOT ready … inbox=1 …`: the inbox store opened on the old Zephyr data.
- **Time.** The watch with app 0.5.0 connected (L4, DETECT, `INFO`) and sent `TIME 1795625801`. The node replied `# RNS TIME set unix=1795625801 (uptime 143 s)`, `TIME OK`, `INBOX 0`. After that the `(after time set)` announce went out: the first one, 30 s after start, was still without the time.
- **Announces in both directions.** The node hears "Mac A7BB" (rssi −29), the Mac hears the node after `ANNOUNCE`.
- **Message from the Mac.** `m Привет с Mac` in `lora_peer.py`: `sent message 1872ffbc… (19 bytes, 227-byte packet)`, after 1.4 s `DELIVERED: proof from the node`. On the node: `# LXMF IN from=a852481a… id=1872ffbc… via=packet rssi=-28.0 snr=12.8 verified time=1795626035 stored, proof sent text="Привет с Mac"`. The id on the node matched the message hash on the Mac.
- **Commands.** `INBOX` → `INBOX 1`, `READ` → `MSG 1872ffbc… a852481a… 1795626035 01 d09f…6163`.
- **The watch after reconnecting.** "Messages on the node: 1" and "Message from a852481a: Привет с Mac".
- **`RNS`:** `heap_used=60340 heap_total=196108 stack_free=17436 … announced=3 heard=1 received=1 time=1795626071`. The heap is 7.9 KB smaller: that is the static second `Store`. The `rns` stack peak is about 7.1 KB (it was 6.3): decryption and signature verification.
- **`RADIO`:** `rx=2 tx=4 air_ms=1123/36000 last_tx_ms=166/166`. 3 announces of 319 ms and one proof of 166 ms give exactly 1123 ms of airtime.
- **Input in the wrong window.** The line `m …`, typed in the node console instead of the script window, gave `ERR INVALID`, as expected.
- **Lost reply over BLE.** On the third watch connection `# BLE REPLY not sent: IDENTITY …`: the reply to `INFO` did not go out, the other replies did. Bluefruit has one notification buffer per connection (`hvn_qsize` 1), and `notify()` waits for a free one for no longer than 100 ms (`BLE_GENERIC_TIMEOUT`). If the watch keeps a long connection interval, a chunk is lost. Fixed: `bleWrite` repeats the same chunk for up to 3 s while the connection and the subscription are alive (nothing went out, so the repeat is safe). Build 645 KB; this fix has not been tested on the board yet. I did not increase `hvn_qsize`: that needs more SoftDevice RAM than the linker allots.

### Step 3c · sending LXMF messages from the node (25 Nov 2026)

**Outgoing queue.** A record now has a "delivered" state. This is the former reserved zero byte of `Message` (the RTQ1 format does not change; old snapshots read as "not delivered").
- `next()` and the new `pending(i)` return only records that still need sending: not cancelled and not delivered.
- `markDelivered(id)` writes the state to flash once. A cancelled record can be marked too: the message did get through after all.
- A delivered record cannot be cancelled (`ACK DELIVERED`); it can be forgotten (`FORGET`). A repeated `PUT` with the same id answers `ACK DELIVERED`.
- `NEXT`/`GET` show `DELIVERED <id> <recipient> <text>`.
- The queue is now also read by the RNS task, so the commands and the sender access it under the `queueLock` mutex.

**Sender.** `t114/lxmf_send.cpp`, microReticulum without Arduino: the same code runs on the board and in the host test. The RNS task calls `poll()` once a second.
- **No clock, no sending:** an LXMF message must have a correct timestamp (`… message(s) wait for the clock (TIME from the watch)`).
- **Recipient unknown** (its announce has not been heard): the node requests a path (`Transport::request_path`) at most once every 2 min and writes `no identity for to=… path requested`. Since 11 Dec the first retry is after 30 s, then 1, 2, 4… min, at least once every 30 min.
- **Recipient known**: the message is packed as in `LXMessage.pack()`: payload `lxmfPayload()` (`[time float64, b"", text, {}]`, bytes as with umsgpack), hash, signature with the node's key. Then it goes out as one encrypted packet to the recipient's `lxmf.delivery` and waits 30 s for a proof.
  - Proof received: the record is marked delivered: `# LXMF OUT delivered id=…, proof after … ms, try N`.
  - No proof: retry after 30 s, then 60, 120… up to 15 min. The number of tries is unlimited; one try every 15 min takes about 0.04% of airtime.
  - The timestamp is fixed at the first try, so a retry is the same message with the same hash, and the receiver recognises the duplicate. After a node reboot the timestamp will be new.
  - A packet not let through by the radio (airtime budget) also counts as a try.
- **At most one transmission per call.**

**The `SEND <recipient> <text>` command** (USB and BLE) queues ASCII text with a random id from the SoftDevice RNG. The reply is as for `PUT`: `ACK STORED <id>`. For non-ASCII text use `PUT <id> <recipient> <hex UTF-8>`. `RNS` also shows `sent=` (tries) and `delivered=`.

**Mac.** `lora_peer.py` receives messages for its own `lxmf.delivery` like LXMRouter: it first proves the packet, then unpacks it (`lxmf_tools.unpack_message`) and verifies the signature with the key from the announce (`verify`). It prints `MESSAGE from <address> verified, written <time>, id …: '<text>' <== T114 node`.

**Checks.** `host/rns_send.cpp` and `host/check_send.py` in `test-host.sh --rns`: Python plays the receiver.
1. Without the clock nothing goes out.
2. With the clock, one packet goes out. Python decrypts it with the receiver's key and checks the addresses, the node's signature, the text "Привет с ноды" ("Hello from the node"), the empty title and fields, the time.
3. Without a proof after a 1 s timeout, the sender waits out the pause and retries. The new packet carries the same message (the same hash), while the hash of the packet itself is new.
4. A proof from Python, signed with the receiver's key, marks the record delivered. It is not sent any more.
5. An unknown recipient gets a path request, not a message.

Passes with RNS 1.6.0 and 1.6.1. The real LXMF 1.3.1 (`LXMessage.unpack_from_bytes`) accepts the node's message with a verified signature. 22 checks in total.

**Build in the sandbox:** the application ends at 0xCD000, about 655 KB, static RAM 39436 bytes.

**Result on the board (27 Nov): everything works.**
- **Boot.** Banner `(step 3c)`, `inbox=1`. Time from the watch: `TIME 1795775917` at second 37 after start, then the `(after time set)` announce.
- **`SEND … Hello from the node`.** `sent id=b2b629c0… try 1, message 76b1f495…, 114 bytes`, after 1132 ms `delivered … try 1`. Mac: `MESSAGE from 6f447b7c… 'Hello from the node' <== T114 node`, the message id matches.
- **`PUT 00…07 … <hex "Привет с ноды">`.** Delivered after 1140 ms, the Mac showed `'Привет с ноды'`.
- **Retry.** The script on the Mac was closed, then `SEND`. After 30 s `no proof … next try in 30 s`. The script was restarted, the Mac's announce was heard again. Try 2 carried the same message `a529731b…` and was delivered after 1079 ms. The Mac showed the written time 11:41:17, that is, the time of the first try, and received the message at 11:42:18: the timestamp does not change on a retry.
- **"unverified" on the Mac.** The Mac marked the node's messages "unverified (sender not announced)". Every script run starts with an empty table, and the node's announces went out before it was started. Fixed:
  - `lora_peer.py` requests a path to the node (`--node`) at start, and on getting a message from an unknown sender it requests a path to that sender too.
  - microReticulum answers a path request to a local destination with an announce (path response), but without data, that is, without a name. The node now sets default announce data for `lxmf.delivery` (`set_default_app_data`). Verified on the host: the node answers a path request with a signed path response carrying the name "Reticulim T114" (`check_announce.py`, part 3).
- **Old test record.** A record `00…05` for the nonexistent recipient `1111…11` remained in the queue. The node requested a path to it every 2 min. Now the pause between path requests grows: 2, 4, 8… up to 30 min. The record can be removed with the commands `CANCEL 00000000000000000000000000000005` and `FORGET 00000000000000000000000000000005`.
- **Clocks.** The message timestamp from the watch's clock was 1–2 s ahead of the Mac's clock (written 11:40:02, received 11:40:00): the Bip 6 and Mac clocks differ by a second or two.

### Step 3c · delivery over a link (DIRECT, like Sideband and NomadNet) (27 Nov 2026)

**How LXMF sends.** By default `desired_method = DIRECT`. The sender opens a link to the receiver's `lxmf.delivery` and transfers the whole message (with the destination hash): as one link packet if it fits, otherwise as a resource (Resource). The receiver (`LXMRouter.delivery_link_established`) accepts packets and resources of this link and proves every packet.

**Shared service.** `t114/lxmf_service.cpp`, microReticulum without Arduino; it is used by the firmware and the host tests. `lxmfServe(delivery, name, inbox, note)`:
- **A single packet** goes the same way as before (`lxmfReceive`).
- **Link.** The establishment callback sets the packet handler, the `ACCEPT_APP` resource strategy, the resource advertisement and completion handlers and the link-closed handler.
  - A link packet goes through `lxmfReceive`: the message without adding the hash; the proof goes over the link (`Link::prove_packet`, Python RNS accepts it).
  - A resource, once complete, is passed to `lxmfAccept` (parsing without a packet proof: delivery is confirmed to the sender by the resource mechanism itself).
- **Refusing a resource.** In microReticulum the advertisement callback returns `void`, and `Resource::accept` is called right after it but skipped if the callback threw an exception. That is how the service refuses, having first closed the link so that the sender does not wait in vain.
  - Reasons for refusal: a compressed resource (microReticulum has no bz2), a resource with metadata, larger than `ResourceMax` = 4096 bytes, or made of several segments.
  - Without such a refusal, `Resource::accept` would allocate space for the part table in advance. For a picture of several megabytes that is hundreds of kilobytes, and when memory runs out microReticulum reboots the node.
- **Compression.** LXMF 1.3.1 compresses a resource only if the receiver's announce declares compression support. The node's announce declares an empty list (`[name, nil, [], nil]`), so resources come to it uncompressed. The sender needs the node's announce data. The reply to a path request carries them too, because `lxmfServe` sets `set_default_app_data`.
- `lxmf_receive.cpp` gained `lxmfAccept` (parsing without a proof) and `lxmfDescribe` (console line). The `# LXMF IN` lines are now shared by the firmware and the tests. New lines: `link … established`/`closed`, `link resource of N bytes accepted|refused: …`, `via=link`, `via=resource`.

**Mac.** `lora_peer.py` gained the command `l <text>`: DIRECT, as in LXMRouter. The script opens a link to the node (waits up to 60 s), sends a link packet or, if the text is longer, an uncompressed resource of up to 3900 bytes, and reports `DELIVERED over the link` or `DELIVERED as a resource`. The hidden option `--pipe <command>` substitutes a `PipeInterface` for the RNode (for testing on a computer). The script's announce goes out via `announce(send=False).send()`: with `send=True`, RNS 1.6.1 first computes a stamp in the background, and that can take a long time.

**Checks.** `host/rns_pipe_node.cpp`: the node code (`lxmfServe`, `LxmfSender`, stores on the NOR model) as a process for a Python `PipeInterface`, HDLC frames over stdin/stdout. Python RNS exchanges real traffic with it: announces, path requests, links, resources, proofs. `host/check_link.py`:
1. The reply to a path request carries the name "Reticulim T114".
2. A message from the node's queue is verified by Python; the proof from Python marks it delivered.
3. DIRECT as a link packet: verified, saved, the link proof accepted by RNS.
4. A 600-byte resource: saved with truncation.
5. A compressed resource and a resource larger than 4 KB are refused, the links closed.
6. The real LXMF 1.3.1 `LXMRouter` delivers DIRECT to the node (`message.state == DELIVERED`) and accepts its message with a verified signature.

Steps 1–5 pass with RNS 1.6.0 and 1.6.1, step 6 in the sandbox with LXMF from PyPI; without LXMF it is skipped. The same `rns_pipe_node` also tested `lora_peer.py` itself through `--pipe`: `l` as a packet, `l` as a 600-byte resource, `m`, the node's message verified. 29 checks in total.

**Build in the sandbox:** the application ends at 0xCE100, static RAM 39444 bytes.

**Result on the board (27 Nov, `lora_peer.py`): DIRECT works.**
- **Short message.** `l Привет по link` ("Hello over link"): link established (rtt 0.74 s), the link packet delivered in 1.4 s. On the node: `link … established`, `via=link verified … stored, proof sent`.
- **288-byte text.** Also went as one link packet: the link MDU holds it. Delivered in 1.8 s.
- **569-byte text.** Went as an uncompressed resource (`link resource of 681 bytes accepted`), delivered in 2.4 s, `via=resource verified … stored`.
- **The truncation is a consequence of the current inbox format, not a loss in transfer.** The signature was verified over the whole message, and the sender got a proof. Only the first 187 bytes of text are saved, though: a `Store` record holds 192 bytes, 16 records per 4 KB page. Cyrillic takes 2 bytes per letter, which is about 93 letters.
- **Two output bugs, fixed:**
  - The console line was assembled in a 320-byte buffer, so a long text was cut once more, and the `(cut)` mark did not fit. Now the buffer is 448 bytes.
  - A resource has no single signal level, yet `rssi=0.0 snr=0.0` was printed. The Heltec platform builds with `-Ofast` (`compiler.optimization_flag` in `platform.txt`), and it enables `-ffast-math`, under which GCC replaces `isnan()` with "false". This is visible in the disassembly: `movs r0, #0`. NaN is now checked by bits (`notANumber`, `lxmf_receive.h`).
  - In microReticulum, `Type::isNan` is also always false for the same reason. There it affects only optional signal statistics and does not affect operation.

### Step 3c · Sideband on the Mac through A7BB (30 Nov 2026)

**Setup.** `rnsd` from `.venv-rnode` is a shared instance without transport; it owns A7BB. Sideband starts after it and connects to it as a client: in the Hardware section Sideband says exactly that ("connected via a shared Reticulum instance"). Sideband takes its own config from `~/.reticulum`; we do not touch it.

**First attempt: a `SEND` to Sideband did not arrive.** The `rnsd` log had only the lines `An error ocurred while handling RPC call from local client: digest received was wrong`. The node console was not captured for this attempt.

**What the RPC errors mean.** A shared-instance client signs its RPC calls with a key from the transport identity of *its own* configuration directory (`full_hash` of the private key `storage/transport_identity`, RNS 1.6, `Reticulum.py`). For Sideband that is `~/.reticulum`, for `rnsd` it is `firmware/.build/rnsd-a7bb`; the keys differ, and `rnsd` rejects every call. Over RPC the client asks for the signal level, interface statistics, first-hop time, and since RNS 1.6.1 also the identities known to the instance (`get_known_destinations`). Packets still flow meanwhile: they go over the local interface, not over RPC.

**Reproduction in the sandbox: `host/check_shared.py`.** A Python RNS shared instance without transport, with the node code (`rns_pipe_node`) behind a `PipeInterface` instead of A7BB and LoRa. A client with its own configuration directory and a real `LXMRouter`, as in Sideband. Verified:
1. With different keys, the same `digest received was wrong` errors. The node's message arrives, but without signature verification ("source unknown"): the client cannot get from the instance the node's identity that the instance already knows.
2. With the client's `rpc_key` in the instance's config there are no errors. With RNS 1.6.1 the node's message is verified. RNS 1.6.0 has no such call, so only the errors disappear, and signature verification will appear once the client hears the node's announce itself.
3. Without a client announce, the instance forwards a path request from the node to the client (`Transport.path_request`, the "forward to local clients" branch), the reply comes, and the message from the queue goes out.
4. The client delivers DIRECT to the node through the instance: link, signature verified.

Passes with RNS 1.6.0 and 1.6.1 (LXMF 1.3.1); skipped without LXMF. Conclusion: the protocol works in this setup; the RPC errors only prevent signature verification in Sideband. The cause of the failure on the board must be looked for in the node console. The most likely one: the node has no time. Without `TIME` the queue waits (`# LXMF OUT 1 message(s) wait for the clock`), and in the Sideband test the watch may not have been connected.

**Launching: `host/sideband_rnsd.py`.**
- First checks the port (KISS DETECT, like `lora_peer.py`) and refuses to work on the node's port.
- Writes `firmware/.build/rnsd-a7bb/config` with the node's radio parameters and the `rpc_key` from `~/.reticulum/storage/transport_identity`.
- Starts `rnsd` in this window.

`rnstatus`/`rnpath` with `--config firmware/.build/rnsd-a7bb` read the same config and the same key. `--trace` starts `rnsd -vvv`; then path requests and announces are visible in the log. If RNS in `.venv-rnode` is older than 1.6.1, the script warns that Sideband will not get known identities from it.

**Result on the board (30 Nov): Sideband works with the node in both directions.** Sideband 2.3.1 on the Mac, `rnsd` 1.6.0 with A7BB. The watch was connected over L4 and sent `TIME` 14 s after start.

*Sideband → node (DIRECT):*
- A short text "Test Hello привет" arrived as a link packet: `via=link … verified … stored, proof sent`, rssi −31 dBm. Sideband marked the message Delivered.
- A text of about 400 characters arrived as a resource: `link resource of 442 bytes accepted`, `via=resource verified … stored (cut)`. The cut to 187 bytes is a limitation of the current inbox format.
- After a restart through `sideband_rnsd.py`, "Привет из Sideband" ("Hello from Sideband") again arrived over the link.

*Node → Sideband (`SEND`, opportunistic):*
- **First attempt, still without `rpc_key`.** Tries 1 and 2 got no proof. Try 3 went out right after a new Sideband announce and was proved in 1137 ms; Sideband shows Received 19:25:58. So the message from the previous report did arrive after all, only two and a half minutes later.
- **After a restart through `sideband_rnsd.py`.** The message was proved on the first try in 1145 ms. No `digest` errors. Sideband now shows Link Quality 100 %, RSSI −41 dBm and SNR 12.2 dB for the message: it gets these values over RPC.

*Minor things:*
- `ERR INVALID` was caused by a line typed with the cursor arrow keys. miniterm sends them as ESC sequences, and the node console has no line editing.
- "Anonymous Peer" is Sideband's default name; it is set in the Sideband settings.
- The conversation title in Sideband shows the node's address without a name. Most likely this is a feature of the split setup, not of the node. An RNS 1.6.1 client reads known addresses from `known_destinations.db` in its own `~/.reticulum`, while `rnsd` has a different store. The node's announce with the name itself has been verified with RNS 1.6.0 and 1.6.1 in `check_announce.py`.

**Why tries 1–2 did not arrive: the likely cause.** The `rnsd` log at level `-v` does not show this, so it is not proven, but there is a fitting mechanism in the RNS code. The shared instance keeps the path to the client's address (Sideband) via its local interface. If the client's connection was renewed, the path is removed together with the vanished interface (`Transport.jobs`: `not attached_interface in Transport.interfaces`). Until the client announces itself again, packets to it are not forwarded: transport is off. A new Sideband announce restored the path, and the next try went through.

**Fix in `lxmf_send.cpp`.** Starting with the second unproved try, the node requests the path to the receiver again (`no proof … path requested again`). LXMRouter 1.3.1 does the same for opportunistic ("trying to rediscover path"). The shared instance forwards the path request to its clients, and the client's reply restores the path. The cost is one short packet per try, and tries go no more often than once every 30 s. `check_send.py` checks it like this: tries 1 and 2 without a proof, a path request goes out after the second, the third try carries the same message and is proved.

**Minor test fixes.** `LXMRouter.announce()` in RNS 1.6.1 first computes the announce stamp in the background, and once this took more than 20 s. So the wait in step 6 of `check_link.py` and in `check_shared.py` was increased to 90 s. With LXMF, 36 checks pass. Build in the sandbox: 660480 bytes, the application ends at 0xCE500, static RAM 39444 bytes.

### Ring log · steps 1–3 (30 Nov 2026)

**The user's decisions.**
- Internal area — 52 KB: 13 sectors of 4 KB, 0xDE000–0xEB000. This is a compromise between capacity and headroom for code, about 54 KB after this build. Once a W25Q128 is soldered on, the same format will move to external memory, but it will not add room for code.
- When the ring is full, read messages (after `DONE`) are dropped first.
- Contacts — only those with whom there was a verified exchange, up to 64 (step 4).
- Outgoing messages stay in the old outgoing queue for now. Old test inbox messages are not migrated.

**Format (`t114/ring.h`, no Arduino).**
- *Sector:* a 16-byte header: tag `RLG1`, sequence number (the newest has the highest), erase count, CRC-32. A sector without a valid header is free and is erased before use.
- *Record:* a 16-byte header plus data padded to 4 bytes. Header fields: state word, length, type, check byte, arrival sequence number (a copy keeps it), CRC-32 over header and data.
  - The state word is not written on append. Later "deleted", "moved" or "corrupt" is written into it; any cleared bit means "dead record".
- *Types:* message, contact. The type "part" is reserved so that long messages and media can later be stored as a chain without changing the format.
- *Limit:* a record never crosses a sector boundary, so it holds at most 4064 bytes.

**Protection against power loss.**
- Appending goes only into erased words.
- If a record was cut off in the middle of its data, its length is intact: at the next mount such a record is skipped and marked corrupt.
- If the first word of the header was cut off, it is zeroed and becomes an 8-byte filler, after which the record continues.
- A sector is erased only after its live records have been copied forward. Duplicates left by an interrupted copy are resolved at mount: the newer copy wins.
- Each flash word is written at most twice between erases (an nRF52840 limit): the record once, the state once, a filler one more time.

**Freeing space.**
- One sector is always free. When there is no room, the oldest sector is compacted: its live records move to the head of the log — first into the rest of the active sector, then into the free one — after which the sector is erased.
- If everything that can be reclaimed is less than 1/6 of the capacity plus the new record itself, the ring is considered full of live data. Then the messages of the oldest sector are discarded all at once and counted in the `lost` counter, while contacts are always carried over.
- The 1/6 threshold limits wear; otherwise almost entirely live sectors would be rewritten for the sake of a few bytes.
- *A trap found by a test:* a `RecordRef` taken before an append goes stale, because compaction moves records. Hence `Ring::replace()` (append, then mark the old copies) for updating contacts.

**Inbox on the ring (`t114/inbox.h`).**
- A message is stored whole, up to 4024 bytes of text. Fields: id, sender, time, flags, RSSI, SNR, delivery method.
- `InboxPut` takes an `InboxEntry` with a pointer to the text inside the received message, so no 4 KB buffer is needed: `Ring::append` takes the record in two parts.
- The `# LXMF IN` line still shows the first 187 bytes, and for long messages adds `... (N bytes in all)`.

**Commands.**
- `INBOX`, `READ` and `DONE` are unchanged, so watch app 0.5.0 works. `MSG` carries the first 187 bytes, cut at a character boundary. Flag 02 means that a continuation follows.
- `PART <id> <offset>` → `PART <id> <offset> <size> <hex>`: the continuation of the text in chunks of up to 187 bytes.
- `SHOW [<id>]` — USB console only: the whole text as UTF-8, to check by eye.
- `RING` — statistics: sectors, records, messages, live bytes, losses, erases, flash errors.

**Writing to flash (`t114/ring_flash.cpp`).**
- The BSP page cache always erases and rewrites the whole page, and that is not safe against interruption during an append. So the driver calls `sd_flash_write` and `sd_flash_page_erase` itself.
- SoftDevice reports the end of each operation with a SoC event. The SoC task in Bluefruit hands it to `flash_nrf5x_event_cb` of the InternalFS driver, which releases its counting semaphore. Our event, landing there, would leave an extra count, and the next write of Bluetooth bonds or of the outgoing queue would return too early.
- Solution: the firmware is linked with `-Wl,--wrap=flash_nrf5x_event_cb`. It was checked in the disassembly that `adafruit_soc_task` calls `__wrap_flash_nrf5x_event_cb`, which passes other events on to the real handler.
- The InternalFS lock is taken for the whole operation, and every write and every erase is verified by reading back.

**Flash map.**
- `t114.ld`: `__ring_start = 0xDE000` (13 sectors), the outgoing queue at 0xEB000 unchanged, so the node's identity is preserved.
- The former inbox bank at 0xE9000 became part of the ring. The application must end below 0xDE000; `verify_uf2.py` checks this.

**Checks on the computer (`host/ring_test.cpp`, NOR model `host/ring_nor.h`).** The model itself checks that bits are only cleared and that a word is written at most twice. On an interruption it writes a word partially, and on an interrupted erase it leaves part of the sector as it was.
1. Basics: sizes 16–4064, limits, lookup, reading, marking, remounting.
2. Long random runs checked against the model after every operation. Results:
   - losses only when the ring is 81–83% or more full of live data;
   - contacts are never lost;
   - wear is even (a spread of 2 erases);
   - 2.3–3.3 erases per sector of new data with a permanently full ring.
3. Power loss: about 8000 points over two runs with compactions, including every erase.
   - After every interruption the remounted ring holds the state before or after the interrupted operation and nothing else, with no duplicates.
   - Then the operation is repeated, a new message is appended, and the ring is mounted again.

In addition:
- `console_test` runs the commands on the ring, including assembling a 3920-byte Cyrillic text from 21 chunks after a remount.
- `check_lxmf` checks that a 250-byte message is stored whole.
- `check_link` checks a 600-byte resource in full.

43 checks in total; ARM build: application up to 0xD0F00, static RAM 35348 bytes.

### Ring log · board test, a long message and the A7BB airtime limit (11 Dec 2026)

**What has already been verified on the board.**
- The firmware with the ring boots: `ring=1`.
- The first write and the first sector erase through SoftDevice succeeded: `flash_erases=1 flash_errors=0`.
- Messages via `lora_peer.py` (`m`) and from Sideband (link) are stored; `live_bytes` matches the calculation.
- The watch connects at L4 without numeric comparison.

**Long text from Sideband (2939 bytes, resource 3071 bytes).** The node stored it whole and with a verified signature. But Sideband did not get the proof:
- the node console shows three lines `Link … received DATA packet with UNKNOWN context`;
- the link closed, and Sideband sent the resource again (the node answered `already stored`).

The three lines are three "proof from cache" requests (`CACHE_REQUEST`). Python RNS sends them when it has sent all parts but there is no proof (`Resource.py`, `AWAITING_PROOF`, `retries_left = 3`). microReticulum does not know such requests, hence the warning. After the third one Python cancels the resource.

**The cause is our A7BB config.** It had `airtime_limit_short = 10` (10% per 15 s), and the RNode firmware held packets in its queue: about two resource parts per 15 s.
- Python counts the proof timeout from handing a part to rnsd, not from it going on air. So it gives up before A7BB has released everything from its queue.
- The node, not having received the parts, requests them again (a Python receiver would do the same). The retries clog the queue and the air even more.

**Reproduction.** `host/lora_channel.py` is a real-time LoRa channel between Python RNS and `rns_pipe_node`:
- airtime by the SX126x formula;
- splitting RNode packets into frames, half duplex, listen before talk;
- optionally, the RNode short-term limit.

| The same 7-part resource | Time | Sender airtime |
|---|---|---|
| With the 10%/15 s limit | 319 s | 38 s (more than 1% of an hour) |
| Without the limit | 6.6 s | 8.6 s, of which the resource itself 5.9 s |

**Fix.** `airtime_limit_short` was removed from the `sideband_rnsd.py` and `lora_peer.py` configs. `airtime_limit_long = 1.0` remains: 1% per hour — that is exactly the EU rule for 868.0–868.6 MHz.

A new check `host/check_air.py` (in `test-host.sh --rns`) pushes the 2939-byte text through `lora_channel.py`. It requires the proof in under 30 s and no more than 10 s of sender airtime.

**The rest of the board test (11 Dec).**
- **Persistence.** After Reset and after a power cut the ring is intact: `ring=1`, `flash_errors=0`, `erases=1..2` (the second sector was opened and erased). `DONE` survived the power cut.
- **The watch.** It connects at L4 without numeric comparison and reads the oldest message.
- **Fourth record.** After step 15 the ring holds 4 records, `live_bytes=6116 = 60 + 64 + 2996 + 2996`, that is, two long texts of 2939 bytes each. An exactly identical copy (same id) is excluded: `put` answers `Duplicate`, and duplicates are suppressed at mount. So the second copy has a different id. Most likely Sideband, after the failed delivery, sent the text as a new message.
- **The 4 KB limit.** A 4751-byte resource was rejected (`too large`); Sideband tried four times. The line `# RNS ERROR Error while executing resource accept callback … resource refused by the node` is microReticulum reporting our deliberate exception (that is how refusal works in it). It is harmless.
- **`SEND` after a reboot** got through only after ~2 min. The first path request to Sideband got no answer; the second (2 min later) came right before `ANNOUNCE heard dest=bb29…` and the sending. In the sandbox (`lora_channel.py --node-delay`: rnsd 1.6.0 and 1.6.1, the client knows the path, the node comes up after its announce) the path request is forwarded to the client and answered in ~1.2 s. Why the first one was lost on the board is unknown. Measure: the first path request retry after 30 s instead of 2 min.
- **`PART`** on the board first answered `ERR INVALID` because of edits in the line: Backspace made the line invalid. A line copied whole worked: `PART 99bc… 0` → `PART 99bc… 0 2939 <186 bytes>`. The chunk is cut before the letter "а" of the word "009-Проверка" ("009-Check"), at a character boundary; the next offset is 186.

**Console (11 Dec).**
- `LineReader` accepts Backspace (BS and DEL), skips arrow-key escape sequences and replaces a tab with a space.
- `PART <id>` without an offset returns the start of the text.
- New `LIST [<skip>]` → `LIST <total> <skip> <id> …`: up to 13 ids in arrival order.

Host: 44 checks; ARM build: application up to 0xD1700.

### Contacts, radio settings, screen and the USER button (11–12 Dec 2026, awaiting a board test)

**The user's decisions:**
- USER button: a short press shows the pairing code, holding for 2 s confirms;
- radio settings: frequency, bandwidth, SF, CR, power and airtime limit;
- new settings apply at once, without a reboot;
- any airtime limit can be set; one above the band rule comes with a warning;
- the next step is a settings menu and browsing contacts on the watch.

**Contacts (step 4 of the ring log).**
- `t114/contacts.h/.cpp` — `ring::Contact` records in the ring. A record holds: the `lxmf.delivery` address, the public key, the time of the last exchange, the name from the announce and the announce data itself (up to 128 bytes).
- A contact appears only after a verified exchange: a message with a verified signature arrived (`lxmf_service.cpp`), or the recipient sent a proof for ours (`lxmf_send.cpp`). The common handler is `Seen` (`lxmf_contacts.h`).
- At most 64 contacts; a new one evicts the least recent. An unchanged contact is rewritten at most once a day — for the sake of flash wear.
- At boot the RNS task hands the contacts to Reticulum (`Identity::remember`, `contactRemember`). So right after Reset the node sends to a known peer without a path request and verifies its signature without a new announce.
- Commands:
  - `CONTACTS [<skip>]` → `CONTACTS <total> <skip> <hash> …` (up to 13, most recent first);
  - `CONTACT <hash>` → `CONTACT <hash> <time> <name hex>`;
  - `DROP <hash>` → `ACK DROPPED <hash>`.
  - `contacts=` was added to `RING`. The console prints `# CONTACT restored N` and `# CONTACT saved <hash> name="…"`.
- Host:
  - `console_test` checks: an unchanged contact is not rewritten, update once a day, renaming, eviction at 64, commands, remounting.
  - `host/check_contacts.py`: `rns_pipe_node` keeps the ring in a file (`RETICULIM_RING`), so it survives a process restart. In the second run Python does not announce, and the node sends at once (without `no identity`) and verifies its signature.

**Radio settings.**
- `t114/radio_settings.h/.cpp`:
  - value checks (frequency 150–960 MHz, bandwidth — SX1262 steps 7.8–500 kHz, SF 5–12, CR 4/5–4/8, power −9…22 dBm, limit 0.1–100 %);
  - bitrate and preamble as in `updateBitrate()` of RNode_Firmware (56775c5), so that the node matches an RNode with the same settings;
  - EU sub-bands 863–870 MHz (ERC/REC 70-03), parsing of `SET`, writing `ring::Config` (kind 1).
- `radio.cpp` (`radioApply`): on request the radio task changes frequency, bandwidth, SF, CR, power and preamble without a reboot. On a chip error the previous settings stay. The airtime limit (`AirtimeBudget::setLimit`) and the bitrate of the Reticulum interface (`rns_lora.cpp`) follow the settings.
- Commands:
  - `CONFIG` → `CONFIG freq=868300000 bw=125000 sf=7 cr=5 txp=14 air=1.0 rule=1.0/14 warn=-`;
  - `SET key=value …` — change; frequency in Hz or in MHz with a decimal point, bandwidth in Hz or kHz, `air` in percent; `SET defaults` — restore the defaults.
  - `warn` lists `band` (channel outside the EU sub-bands), `airtime` (limit above the sub-band rule) and `power`.
  - Settings are stored in the ring and applied at boot before the radio starts.
- Mac: `lora_peer.py` and `sideband_rnsd.py` accept `--frequency --bandwidth --sf --cr --txpower --airtime`. A7BB must match the node's `CONFIG`.
- Host: `radio_test` checks the RNode bitrate and preamble, SF12 airtime with LDRO (1318.9 ms per the Semtech calculator), parsing, sub-bands and warnings, writing.

**Screen and the USER button.**
- `t114/screen.cpp`: ST7789 240×135 on SPI1 (CS 11, DC 12, RST 2), as in Heltec's T114 examples. Panel power (pin 3) and backlight (pin 15) are switched on only while something is shown.
- The rules are in `t114/ui_logic.cpp`, checked on the host (`host/ui_test.cpp`).
  - **Pairing.** The screen is off. A press shows 6 digits, the hint "Same on the watch? Hold USER 2 s" and a hold bar. Only a new press, made while the digits are on screen and held for 2 s, confirms: the press that brought up the digits cannot confirm. Then `CONFIRMED`, and after `PAIR_COMPLETE` — `PAIRED` or `NOT PAIRED` for 3 s. The code is still printed in the console as well.
  - **Outside pairing.** A press shows for 10 s: frequency, bandwidth, SF and CR, power and limit, airtime used over the hour, the sub-band rule or a warning, and also whether the watch is connected and how many messages and contacts there are.
  - Labels in Latin letters: the Adafruit GFX font has no Cyrillic.

**Sandbox build:** application up to 0xD9800 (18 KB left before the ring), static RAM 39132 bytes. Host: 49 checks. `RNS` shows `contacts_restored=`.

**Result on the board (12 Dec).**

*Works:*
- **Contacts.** A contact is saved after a verified exchange. After Reset it is restored: a message from Sideband is verified even before the announce, and `SEND` goes out at once, without `no identity`.
- **Radio settings.** `SET txp=10`, `air=5` (`warn=airtime`), `defaults`. Switching to 869.525 MHz worked, messages came through in both directions, then we went back to the defaults.
- **Screen during pairing.** Verified with the Mac: code on the screen, confirmation by holding for 2 s, `PAIR_COMPLETE status=0`. The bond with the watch was restored afterwards without numeric comparison.

*What was unclear on the board:*
- **`CONTACTS 0` after the first "contact test".** The node did not yet know Sideband's key: after the reflash Sideband did not announce, as it was already running. The message stayed "unverified", and without a key there is no contact. Measure: now the node immediately requests a path to an unknown sender (`sender … not known yet: path requested`, at most once a minute). The answer brings the key, so the next message is verified and the node's reply goes out at once. LXMF has no such thing. `check_contacts.py` checks this with an unknown sender.
- **No `CONTACT saved` line for a known contact.** Nothing changed, so nothing was written. Now `# CONTACT known (unchanged) …` is printed.
- **`CONTACT saved` after `SEND`.** This is the once-a-day update: 41 h had passed since the previous write. Besides, the announce data is now stored without the RNS 1.6 stamp extension (`announceAppDataSize`), so that differences in it do not cause rewrites.

**Node name (`NAME`, 12 Dec).**
- `NAME` → `NAME <name in hex>` (UTF-8).
- `NAME <text>` — a new name in Latin letters: the console accepts only ASCII.
- `NAME hex:<UTF-8 in hex>` — any name, for example in Cyrillic: `NAME hex:d09dd0bed0b4d0b0` → "Нода" ("Node").
- Limits: 1–32 bytes of valid UTF-8, no control characters and no spaces at the edges (`nodeNameValid`, test in `radio_test`).
- Applied at once: the name goes into announces and into path request replies (`lxmfSetDisplayName`), and a new announce goes out as soon as the interval allows (`# RNS ANNOUNCE sent (new name)`).
- Stored in the ring (`ring::Config`, kind 2) and read at boot before the RNS task starts.
- On the screen the name is in the title; non-Latin letters are shown as `?`.
- The BLE advertised name "RNode Reticulim" does not change: the watch app finds the node by it.

Host: 50 checks. ARM: application up to 0xDA400.

**Cyrillic, unknown senders (13 Dec).**

*Console.*
- `LineReader` accepts UTF-8: it checks validity and rejects fragments, "overlong" forms, surrogates and C1 controls.
- Backspace deletes a whole character, not one byte.
- `NAME Нода Т114` and `SEND <address> Привет` ("Hello") work directly. `NAME hex:…` remains for watches that send only ASCII.
- Reply `NAME <hex> "<text>"`.

*Screen.*
- Own font `t114/font_cyr.cpp`: the Russian and Ukrainian alphabets in the cell of the classic GFX font (5×8).
  - 18 letters that look like Latin ones (А→A, р→p…) are drawn with the built-in font.
  - The other 54 were drawn for the firmware; source — `host/font_glyphs.py`, preview — `host/font_preview.py`.
- `line()` parses UTF-8 and centres by the number of characters, not bytes.
- Test `ui_test`: all 64 letters А–я, Ё/ё and the Ukrainian ones have a glyph; unknown characters are shown as `?`.

*Unknown sender.*
- On 12 Dec the path request sent right after the message got no answer: a link exchange was still going on in the air.
- Now requests go out 3, 20 and 60 s after the message, until the key arrives (`lxmfServicePoll`).
- In the console: `sender … not known yet: path requested (try N)`, then `sender …: key known now` or `no answer to 3 path requests`.
- `check_contacts.py` expects that the stranger's key really arrived.

*Security.*
- Contacts are an address book of keys, not an allowlist. As in LXMF and Sideband, messages are accepted from anyone who knows the node's address.
- They are encrypted to the node's key; only the node can read them.
- "Unverified" means the sender is not confirmed: there is nothing to check the signature with. A message with a bad signature from a known key is discarded.
- The node does not execute messages, it only stores and shows them.

Host: 50 checks. ARM: application up to 0xDB000.

### Battery, blocklist, LED and silent mode, -Os (13 Dec 2026, awaiting a board test)

**Battery.**
- `t114/battery.cpp` measures the voltage as in Heltec's T114 examples: the divider on pin 4 is switched on by pin 6, internal range 3.0 V, multiplier `BAT_AMPLIFY` 4.9, average of 8 samples.
- Percentage — linear along a typical unloaded LiPo curve (`t114/battery_level.h`, the same points as in the default Meshtastic table).
- `battery=NN%/MMMMmV` was added to `CONFIG`. At the bottom of the settings screen there is a bar 3 pixels high, its length proportional to the charge (at least 1 pixel): red below 3 %, yellow from 3 to 50 %, green above 50 %.
- When powered from USB without a battery, the charger output is measured; such a value means little.

**Blocklist (`t114/blocklist.cpp`).**
- `ring::Block` records (address and time), up to 64.
- Commands `BLOCK <hash>` (also deletes the contact), `UNBLOCK <hash>`, `BLOCKED [<skip>]`.
- A message from a blocked sender is discarded as soon as the sender has been read from it (`lxmfAccept`): no hash and signature check, no flash write, contact, path request, LED or screen.
- Full silence (changed on 13 Dec on request): a blocked sender gets no proof of delivery, neither for a packet, nor for a packet over a link, nor for a resource, and the link is closed. A proof would reveal that the node accepted the message and is alive; without it the sender keeps retrying in vain.
- The resource case needed a library patch `patches/microReticulum-withhold-proof.patch`: a resource is proved after the callback, and the callback may withhold the proof (`Resource::withhold_proof()`). `fetch-deps.sh` applies the patch; `build-t114.sh` does not build without it.
- The packet has to be accepted and decrypted: the sender is written inside the ciphertext. A resource over a link has to be accepted whole — the sender is inside too.
- What cannot be hidden: link establishment (Reticulum proves it before the sender is known) and the path request reply; the node's presence is visible from its announces anyway.
- In the console: `# LXMF IN from=<address> via=… sender BLOCKED: dropped, no proof[, link closed]`. The address in `from=` is the one needed for `UNBLOCK`.
- Host: `console_test` (commands, limit, mount) and `check_contacts.py` (a blocked sender is not saved, no path request, no proof for a packet, a packet over a link or a resource).

**LED and silent mode (`t114/ui_settings.cpp`, `ledPoll` in `node.cpp`).**
- The green LED (P1.03) blinks for 120 ms once every 2 s, only while there are messages in the inbox, i.e. until `DONE`. Before, it blinked every 500 ms as a sign that the main loop was running.
- Brightness `led=0…100` via PWM with a quadratic curve (`ledDuty`).
- `silent=1`: the LED stays off, the button does not turn the screen on. The pairing code is still shown on a press; otherwise pairing would be possible only through the console.
- Both settings are set via `SET` together with the radio ones, shown in `CONFIG` (`led=30 silent=0`) and stored in the ring (`ring::Config`, kind 3). `SET defaults` resets everything.
- New command `DONE ALL` deletes the whole inbox.
- The red (orange) light is most likely the charger indicator: it is controlled by the charging chip, not by the firmware.

**-Os instead of -Ofast.**
- The application had reached 0xDC900, which is 6 KB from the ring (0xDE000).
- With `compiler.optimization_flag=-Os` in `build-t114.sh` it ends at 0x95000 — about 290 KB smaller. `-ffast-math` goes away as well.
- `T114_OPT=-Ofast bash firmware/build-t114.sh` builds the old way.
- Speed and stacks have to be checked on the board.

Host: 51 checks.

### GPS and location for Sideband (13 Dec 2026, awaiting a board test)

**Module (`t114/gps.cpp`).**
- L76K on the T114's standard GPS connector. Power VEXT (P0.21) driven high, STANDBY (P1.02) high — the module does not sleep, RESET (P1.06) high.
- NMEA 9600 baud on `Serial2`: module TX to pin 37 (P1.05), module RX to pin 39 (P1.07), as in the Heltec variant and in Meshtastic's T114 variant. If there is not a single byte for 5 s, the pins are swapped, and so on in a loop.
- As soon as data flows, the module is sent `$PCAS03,…` (as Meshtastic does): from then on only RMC and GGA, about 150 bytes per second instead of ~600. The `Serial2` receive buffer is only 64 bytes.
- Parsing in `t114/nmea.cpp` (no Arduino): RMC (coordinates, speed, course, UTC date and time), GGA (quality, satellites, HDOP, altitude above sea level and geoid height). The checksum is verified.
- The first fix sets the Reticulum clock if the time has not yet come from the watch: LXMF messages can be sent without the watch as well.
- Setting `gps=0|1` (default 1) in `SET`/`CONFIG`, stored in the ring (the kind 3 record is now version 2; version 1 is read with `gps=1`). The enabled module adds about 30 mA: Heltec gives "GPS OFF, TFT ON ~20 mA", "GPS ON, TFT ON ~51 mA", without screen and GPS ~9 mA. Disabled: VEXT off, the pins in a high-impedance state so as not to power the module through them.

**Commands.**
- `GPS`: `GPS off`, `GPS on nodata` (nothing from the module), `GPS on fix=0 sats=3 hdop=25.50 [last=<s>s] nmea=<good>/<bad>`, `GPS on fix=1 lat=48.768724 lon=9.192387 alt=312.4m sats=7 hdop=1.20 speed=18.5km/h course=123.5 age=1s nmea=…`. At the end ` pins=swapped` if the module answered on the swapped pins.
- `SENDLOC <lxmf.delivery address> [text]`: queues the current position (a fix no older than 30 s) and an optional text of up to 161 bytes. Reply as for `SEND`: `ACK STORED <id>`. Errors: `ERR GPS_OFF`, `ERR NOFIX`, `ERR INVALID`, `ERR STORAGE`.

**Format for Sideband (`t114/telemetry.cpp`).**
- The position goes into the LXMF field `FIELD_TELEMETRY` (0x02) the way Sideband's `Telemeter.packed()` packs it (`sbapp/sideband/sense.py`): `{0x01 time, 0x02 [lat, lon, altitude, speed, course, accuracy — big-endian struct bytes, last_update], 0x04 [charge %, false, nil]}`.
- Latitude and longitude in degrees ×1e6, altitude above the WGS84 ellipsoid in cm (Sideband subtracts the geoid itself, as for Android), speed in km/h ×100, course ×100, accuracy ≈ 5 m × HDOP.
- The telemetry time is the moment of `SENDLOC`, `last_update` is the fix time. Sideband shows on the map only telemetry no older than 90 days.
- By default Sideband accepts telemetry from untrusted peers too (`telemetry_receive_trusted_only = False`). If there is no text, the message counts as "telemetry only": there is no notification and no bubble in the conversation, but the position is saved, and the map button in the conversation shows it.
- Outgoing queue: in the `Message` record the former reserved byte became `kind` (0 — text, 1 — position + text); old records are read as text. The sender (`lxmf_send.cpp`) builds the field on every attempt.
- The field is packed exactly as umsgpack would pack it: LXMF repacks the payload for the hash, and any mismatch would break the signature.

**Verified on the host.**
- `gps_test`: NMEA parsing (hemispheres, empty fields, bad checksum, a too long line, fix loss), Unix time, position record, exact telemetry bytes.
- `check_send.py`: Python RNS decrypts the message with the position, the signature is valid, the fields and values are as they should be. LXMF 1.3.1 `unpack_from_bytes()` accepts it. With `SIDEBAND_SRC=<path to sbapp>` Sideband's own `Telemeter.from_packed()` reads latitude, longitude, altitude, speed, course, accuracy, time and charge.

Host: 53 checks. ARM: application up to 0x96500.

**Board test on 13–14 Dec and fixes.**
- `RNS`, `CONFIG` are fine. GPS (L76K, by the window) got its first fix about 11 minutes after power-on: a cold start without an almanac. Data flowed at once (`nmea=…/0`, no errors, `PCAS03` accepted: about two lines per second). The first fix set the clock by itself and triggered an announce: `# GPS time set the clock`, `# RNS TIME set …`, `# RNS ANNOUNCE sent (after time set)`.
- The green LED was lit all the time and did not react to `led=`/`silent=`: it lights on a low level (like `LED_STATE_ON 0` in the Meshtastic variant), not on a high one as the Heltec variant says. PWM 0 kept it on. Now `LedActiveLow`: the brightness is inverted, and in the dark state the pin is handed back to GPIO at a high level; the PWM module stops if nobody else uses it.
- `GPS` shows the satellites in view and the best signal: `view=<count> snr=<dBHz>` (GSV parsing; the module sends it every 5 s). They show whether the module does not see the sky at all (`view=0`) or hears the satellites too weakly (snr below ~25).
- Battery: ADC acquisition time 40 µs instead of 3 (a divider made of high-value resistors), 16 samples. The 4.02–4.17 V jumps in the log happened while charging from USB, where the charger itself changes the voltage; without USB they should disappear.
- Console: up arrow and Enter repeat the previous command; the node prints it as `> <command>` (miniterm echoes the input itself, the node cannot put the line back into the terminal). An empty Enter no longer answers `ERR INVALID`. Over BLE everything is as before.
- There is most likely no onboard flash chip: on the T114 V1, V2.0 and V2.1 schematics the MX25R1635F (U9) is an optional footprint, the Heltec variant has the QSPI pins commented out, and MeshCore on the T114 does not assume it. The same schematic has a place for a PCF8563 clock with a supercapacitor — to check whether they are populated.

Host: 53 checks. ARM: application up to 0x96800.

**SENDLOC without proof (14 Dec): a suspended rnsd was to blame.**
- Messages with a position went out (`sent … with position`), but there were no proofs. After restarting rnsd and Sideband nothing got through any more, and Sideband could not get the node's keys.
- `ps` showed two rnsd: one, started at 15:06, in state `T` (stopped by Ctrl+Z), the second a new one. The stopped one held the A7BB port and the shared instance port 37428. New rnsd, Sideband and `rnstatus` connected to it and got no answer: `Local shared instance appears to be running, but it could not be connected … Operation timed out`.
- In the rnsd storage (`firmware/.build/rnsd-a7bb/storage`) there is not a single new announce after 15:22. The last ones: the node at 15:17:23 (after the time from GPS), Sideband at 15:07:00.
- The node's long packets have nothing to do with it. The 275-byte SENDLOC packet is split into two frames (254 + 21), and `rnstatus`, briefly opening A7BB itself, received exactly 275 bytes (`↓275 B`), i.e. A7BB assembled both frames. The node's `RADIO`: `tx=100 out=74` — 26 packets went out in two frames, `tx_fail=0`.
- `sideband_rnsd.py` and `lora_peer.py` now refuse to start if port 37428 is busy or the A7BB port is open in another program, and they print those processes with their PID and a hint about Ctrl+Z.

**Verified on the board on 14 Dec: Sideband shows the node's position.** After removing the hung rnsd, `SENDLOC … Я здесь` ("I am here") was confirmed on the first try within 2 s; the message and the point on the map are in Sideband.

**`ERR FULL` on the third SENDLOC.** The outgoing queue (16 records) kept delivered and cancelled records until `FORGET`, and `SEND`/`SENDLOC` in the console do not call it, so over days of tests the queue filled up. Now, with a full queue, a new record takes the place of the oldest delivered or cancelled one, in a single flash write; `ERR FULL` only when all 16 are still unsent. `GET` on an evicted id answers `ERR UNKNOWN_ID`. Along the way the commands now tolerate trailing spaces (`GPS ` gave `ERR INVALID`).

Host: 54 checks. ARM: application up to 0x96900.

### Review of the firmware: faults, heap, UART buffers, GPS (14–15 Dec 2026, awaiting a board test)

Another agent sent a review of the image. Checked against the link map and the disassembly; three items from it were done, and two at the user's request.

**Uncaught C++ exception.** Before, `std::terminate` went to the libstdc++ handler: it prints the type to stderr (here that goes nowhere), then `abort()` → `_exit` from libnosys, which is an infinite loop `b .`. The node would hang silently, without a reboot and without a report. Now `-Wl,--wrap=_ZN9__gnu_cxx27__verbose_terminate_handlerEv` substitutes our own handler (`node.cpp`): the fault record gets the task, the type (in mangled form, e.g. `St13runtime_error`) and `what()`, then a reboot, as on a HardFault. The next boot is safe mode with a report:
```
… previous_stage=outside-a-stage (uncaught exception)
BOOT last_fault terminate: an exception nobody caught, lr=0x… stage=0x00
BOOT last_fault task=loop type=St13runtime_error what=FAULT THROW test
BOOT SAFE MODE: previous boot stopped at outside-a-stage by uncaught exception. …
```
Along the way the libstdc++ name demangler (`cp-demangle.o`, 27.8 KB of code and tables) left the image: the application ends at 0x8F000 instead of 0x96900, which is 30 KiB smaller. Checked in the ELF: `__cxxabiv1::__terminate_handler` points to the new handler, and there are no `d_print_comp`/`__cxa_demangle` symbols.

**Fault record and heap.** The record lives at 0x2003C000: this address survives a reboot and the bootloader (verified on 24 Nov). It is inside the linker's heap area (0x2000FCE4…0x2003F800). The advice "move it to .noinit" is dangerous: a section right after .bss lands in RAM that the bootloader uses. So the address was kept, and the heap now ends before it: `-Wl,--wrap=_sbrk`, `__wrap__sbrk` in `core_debug.cpp`, the address in `t114/fault_record.h`. The heap became about 174 KiB (`heap_total` in `RNS`); usually about 60 KiB is in use. The record grew to 108 bytes (room for the exception text); the check is an XOR of all words.

**Board test.** Commands for the USB console only: `FAULT HARD` (undefined instruction → HardFault) and `FAULT THROW` (an exception without `catch` in the loop task). After each one — safe mode with a report, then Reset — a normal boot.

**UART buffers of 512 bytes** (`-DSERIAL_BUFFER_SIZE=512` for all C++ files, so that the `RingBuffer` layout matches everywhere). It used to be 64 bytes: at ~250 bytes/s from GPS any pause of the loop task longer than ~0.25 s (a BLE reply, waiting for the ring, the screen) lost an NMEA line — on the board there were 5–7 bad lines out of ~2000. Now the margin is about 2 s. RAM: `Serial1`/`Serial2` 1064 bytes each, +2.7 KB in total.

**GPS off by default** (`UiSettings.gps = false`), turned on with `SET gps=1` or from the watch. A saved setting is not changed: on a node where `SET` has already been used, the previous value stays.

**GPS icon on the settings screen.** At the top right, "GPS" and a drop-shaped marker: green with a fresh fix, yellow while the module is searching for satellites; with GPS off there is no icon. The node name next to the icon — up to 16 characters.

**What from the review was not done.** microReticulum logs VERBOSE→INFO (1.5 KiB, and the `# RNS WARNING` lines are needed), LTO (the space is not needed), trimming microReticulum. Power consumption: the main consumer is GPS (~30 mA), and it is now off by default; next come SX1262 receive (~5 mA) and frequent task wake-ups (loop every 1 ms, RNS every 5 ms, radio every 2 ms) — after a current measurement.

Host: 30 checks without `--rns` (a full run is not needed: only Arduino files and `ui_settings` changed). ARM: application up to 0x8F000.

### Announce feed, events for the watch, telemetry settings (15 Dec 2026, awaiting a board test)

For watch 0.7.0 (`watch/README.md`): chats are stored on the watch, the node is a receive buffer; the watch's main screen shows a feed of those the node has heard; the telemetry for `SENDLOC` is configured from the watch. The new commands also work in the USB console.

**`HEARD`** (`t114/heard.*`). The node remembers the last 24 `lxmf.delivery` announces (in RAM; after a reboot the list is empty), newest first; a repeated announce moves the entry to the top and keeps the known name. `HEARD` → `HEARD <count>`; `HEARD <i>` → `HEARD <i> <count> <address> <Unix time> <hops> <RSSI> <SNR×4> <name hex>`. RSSI −128 and SNR −128 mean unknown (the announce did not come over LoRa). The time is by the node's clock, which the watch sets (`TIME`); until then it is 0.

**`EVENTS ON|OFF`.** After `EVENTS ON` the node itself sends lines starting with `!` that do not answer any command:
```
!MSG <id> <sender>         message stored in the inbox
!HEARD <address>           lxmf.delivery announce
!DLV <id>                  a queued message was delivered (a proof arrived)
!GPS off|search|fix        GPS off / searching / fresh fix (checked every 0.5 s)
```
The flag is separate for BLE (reset on every new watch connection) and for USB. The old watch app does not send `EVENTS ON` and receives no events. The RNS task puts events into a queue of 16 entries, and the loop task sends them between commands, so an event does not break a reply line. If the queue is full, the event is lost; the watch fetches the inbox on every connection anyway. In the USB console every event that went to the watch is visible as a line `# BLE EVENT !…`.

**`TEL`** (`t114/telemetry_settings.*`): what `SENDLOC` puts into the telemetry. Stored in the ring (settings record 4), survives a reboot.
```
TEL                       → TEL prec=0 alt=1 spd=1 crs=1 bat=1 temp=0 sig=0 status=0 node=0 text=
TEL prec=1 temp=1         → new state (saved at once; " unsaved" at the end if the write failed)
TEL text=<hex UTF-8>      → status text, up to 32 bytes, like the node name; text= — empty
TEL defaults              → default values
TEL foo=1                 → ERR INVALID foo=1
```
`prec`: 0 — exact, 1 — ~100 m (latitude and longitude are rounded to 0.001°, the accuracy in the telemetry is no less than 111 m), 2 — ~1 km (to 0.01°, accuracy 655 m — Sideband does not transmit a larger value). `alt`, `spd`, `crs`, when switched off, are sent as zeros. `bat`: percentage and the charging flag (USB connected, VBUS). `temp`: the nRF52 die temperature (step 0.25 °C, a few degrees above the air). `status`: text. `sig`: RSSI and SNR of the last packet from the recipient that the node heard (announce or message), — in the same status line: Sideband overwrites its own "signal" field with its own measurement. `node`: RAM (heap) and NVM (the ring) in the "memory" section of Sideband's telemetry card.

**`SENDLOC` since 15 Dec** builds the telemetry on the node according to `TEL` and puts it into the queue whole (record type 2: length, telemetry, text). The largest telemetry with all fields is 169 bytes; if it does not fit together with the text — `ERR TOOLONG`. The telemetry bytes with default settings have not changed. Verified on the host: `Telemeter.from_packed()` from the Sideband sources reads the ~100 m position, charging, temperature, the status and signal string, heap and ring (`host/check_telemetry.py`); sending a type 2 record and its fields — in `check_send.py`.

Host: 56 checks with `--rns`. ARM: application up to 0x90B00 (1707 UF2 blocks), RAM 44,784 bytes.

**Verified on the board on 15 Dec** (blocks D–K of the plan `TEST-PLAN-0.7.0.md`): events, `HEARD`, all `TEL` keys from the watch, fetching the inbox from the watch (`LIST`/`READ`/`PART` 880 bytes/`DONE`), `PUT` and `!DLV`, `SENDLOC` from the watch and from the console with precision 0/1/2. Result: heap 66.6 of 176 KB, `sent=8 delivered=8`, `tx_fail=0`, `flash_errors=0`.

### GPS beacon, position text in hex, the "GPS searching" delay (16 Dec 2026, awaiting a board test)

**Beacon** (`t114/beacon.*`, sending — `BeaconSender` in `t114/lxmf_send.*`). The node itself sends its position to a list of recipients once per interval, also when the watch is closed. One pulse is one GPS sample and one telemetry by the `TEL` settings, without the signal string: it is different for each recipient. Then the messages go out one by one: the next one after the proof of the previous one and a 1 s pause, or after 10 s without a proof. LoRa does not receive while it transmits, so a proof arriving during the next transmission would be lost. Beacon messages:
- **no text:** Sideband treats such a message as a service message and silently moves the point on the map, without a notification (the user's decision on 15 Dec);
- **no retries:** an undelivered message is not repeated, and a new pulse replaces an old one that has not been fully sent;
- **not through the flash queue:** RAM only. A pulse every few minutes would wear out the queue pages: two erases per recipient per pulse, about 860 erases a day per page with 3 recipients every 5 minutes, while the nRF52840 endurance is 10,000 erases.

Without a fresh fix the pulse is skipped; the beacon cannot switch GPS on by itself. The option "Pause while not moving" (`still=1`, on by default) skips the pulse if the node has moved less than 50 m. The position still goes out every sixth interval, as an "I am online" sign. A new recipient gets the position at once if there is a fix.

```
BEACON                    → BEACON n=<count> interval=<s> still=0|1 max=<recipients allowed> caps=<the same for 1,2,5,10,15,30,60 min>
                            msg_ms=<airtime of one message> next=<s to the pulse|-> gps=off|search|fix pulses=… sent=… proved=…
                            last=<sent>/<proved> <addresses…> [unsaved]
BEACON ADD <address>      → BEACON … | ERR AIRTIME <max> | ERR FULL (8) | ERR INVALID
BEACON DEL <address>      → BEACON …
BEACON OFF                → BEACON … (list empty)
BEACON SET interval=<s> still=0|1   intervals 60, 120, 300, 600, 900, 1800, 3600; ERR AIRTIME if there are more current recipients than allowed
BEACON NOW                → BEACON … | ERR GPS_OFF | ERR NOFIX
```
Stored in the ring (settings record 5). In the console every pulse is visible as a line `# BEACON pulse (…)`, skips — `# BEACON pulse skipped: …`, sending — `# LXMF OUT beacon sent to … / beacon proved by … / beacon: no proof from … (not repeated)`.

**How many recipients.** The beacon gets half of the node's airtime limit (`air`); the rest remains for conversations, proofs and announces. The node computes the airtime of one message itself from its radio settings and the size of the current telemetry. At SF7/125 kHz a message of about 260–355 bytes is two LoRa frames, 0.48–0.61 s. At 1 % (36 s per hour) and 0.49 s per message this gives:

| Interval | 1 min | 2 min | 5 min | 10 min | 15 min | 30 min and more |
|---|---|---|---|---|---|---|
| Recipients at 1 % | 0 | 1 | 3 | 6 | 8 | 8 |
| at 3 % | 1 | 3 | 8 | 8 | 8 | 8 |
| at 10 % (869.525 MHz) | 6 | 8 | 8 | 8 | 8 | 8 |

The upper limit is 8 recipients. Each proof (≈0.17 s) is the recipient's airtime, but it occupies the channel too.

**`SENDLOC <address> hex:<UTF-8>`.** The watch's command line is ASCII only, so it sends text like "📍 Position" as hex. A one-off position send from the watch now goes with this text: Sideband shows it as an ordinary message with a notification, not just a point on the map.

**`!GPS search` only after 3 s without a fix.** On 15 Dec, right after the first fix there was `fix → search → fix` within a second, and the icon on the watch blinked blue.

The telemetry for `SENDLOC` and for the beacon is built by one function, `makeTelemetry`. Its buffers and the `BEACON` buffers are static: commands run in the loop task with a 4 KB stack.

Host: 57 checks with `--rns`. New: beacon settings, packet size, airtime and number of recipients (`gps_test`), the beacon itself against Python RNS (`check_send.py`, step 8: two recipients in turn, a pause until the proof, no text, no retries, a path request for an unknown one, a new pulse replaces the old one). ARM: application up to 0x93A00 (1754 UF2 blocks), RAM 46,840 bytes.

**Verified on the board on 16 Dec** (`TEST-PLAN-0.8.0.md`):
- **`FAULT THROW`:** report and safe mode, as intended.
- **Beacon:** `BEACON ADD` gave a pulse and a proof in about 2 s; `SET` of the interval and of `still` works, the list survived a Reset. The line `skipped: not moving` appeared when the node was standing still.
- **`SENDLOC … hex:`** from the watch was delivered.
- **Result:** heap 68 of 174 KB, `tx_fail=0`, `flash_errors=0`.
- **Found:** without a fix the node estimated the message airtime at 401 ms instead of 469, and `caps` came out too high. Fixed below.

### Beacon: airtime share, rotation when short, estimate without a fix (16 Dec 2026, awaiting a board test)

- **`share=` and `tel=` in the `BEACON` reply.** `share` is the percentage of the `air` airtime limit that the beacon takes with the current recipients and interval, rounded up. Up to 50 the beacon fits into its half. `tel` is the telemetry size in bytes: from it the watch computes the airtime for other radio settings itself. Computed from `air`, not by the EU rule (the user's decision on 16 Dec).
- **More recipients than the airtime allows.** This happens only after a change of radio settings: the node does not accept `ADD` and `SET interval` beyond the limit. The pulse then goes to those who fit, and the next one to the rest, in rotation (`beaconRotation`). In the console: `# BEACON over the airtime: k of n this pulse, the others next time`. If there is airtime for no one: `# BEACON pulse skipped: the airtime allows no recipient at this interval`. This check comes before "Pause while not moving".
- **Estimate without a fix.** The size of the last real telemetry is taken. If there has been none yet — the size with a zero position plus 8 bytes: the real time and fix time are five-byte numbers, zeros are one-byte.

Host: 57 checks (airtime share and recipient rotation added to `gps_test`). ARM: application up to 0x93D00 (1757 UF2 blocks).

**Verified on the board on 19 Dec** (`TEST-PLAN-0.8.1.md`; GPS had no fix during the whole test):
- `FAULT HARD`: report `(HardFault)` and safe mode.
- `BEACON` with `tel=` and `share=`: 14 % at 2 min, 27 % at 1 min, 3 % at 10 min (`air=3.0`).
- At SF12 one beacon message would take 10.7 s of airtime (`msg_ms=10666`, `caps=0,0,0,0,1,2,5`).
- Without a fix after a Reset — `msg_ms=469`, the same as with a fix.

Found:
- **Announce timing.** An announce heard before the clock was set was given to the watch with time 0 (`HEARD 0 1 … 0 1 -40 50 …`), and "Nearby" showed a dash instead of the time.
- **Telemetry estimate.** When the node's time is already known, its size without a fix was overestimated by 4 bytes (`tel=57` instead of 53).
- **Order of skipping a pulse.** At SF12 the pulse was skipped as `no current fix`, although the main reason was the airtime.

### Announce timing, beacon estimate (19 Dec 2026, awaiting a board test)

- **Announces before the time is set.** `HeardInfo` stores the `millis()` of reception. When the node's time is set for the first time (via `TIME` or GPS), entries with time 0 get the Unix time of their reception (`HeardList::datedBefore`, checked in `console_test`).
- **Estimate without a fix** with the time already known — plus 4 bytes (only the fix time is zero), without the time — plus 8.
- **Order of pulse checks:** first the airtime (`the airtime allows no recipient`), then the fix, then "Pause while not moving".

Host: a quick run without `--rns` (`heard.cpp`, `beacon.cpp` and the Arduino files changed). ARM: application up to 0x93D00 (1757 blocks).

### Positions from others: receiving telemetry, `LOC`, `!LOC`, `ASKLOC` (20 Dec 2026, awaiting a board test)

Previously the node kept only the text of an incoming LXMF: a position in the telemetry field was lost, and a message with telemetry only reached the watch empty.

- **Parsing the telemetry field** (`telemetry.h`):
  - `lxmfFieldsInfo` — what is in the `fields` field: `FIELD_TELEMETRY` (0x02), `FIELD_COMMANDS` (0x09) with a telemetry request;
  - `sidebandPosition` — the location from Sideband telemetry. The format is the same as the one we send: `struct` bytes in six elements; old Sideband versions send numbers — it understands those too. Plus the time and the battery. `nil` (no fix) and a latitude out of range mean "no position".
- **A message without a title and text, only with fields** (telemetry, request) does not go to the inbox — the watch will not get an empty message, just as such messages are silent in Sideband. The proof of delivery goes out the same way as for a stored one. In the console: `telemetry only, no inbox record` or `a telemetry request (not answered), no inbox record`, and for a position — `position lat=… lon=… acc=…`.
- **Last positions** (`positions.h`): one per sender, 16 entries, newest first, only in RAM (the watch keeps a copy). Taken from a verified signature or from a sender whose key is still unknown. Another sender's position with an invalid signature is discarded together with the message.
- **Commands:**
  - `LOC` → `LOC <count>`;
  - `LOC <i>` or `LOC <hash>` → `LOC <i> <count> <hash> <lat*1e6> <lon*1e6> <altitude cm> <accuracy cm> <speed km/h*100> <course*100> <fix time> <telemetry time> <received> <battery %|-1> <signature 1|0>`; if there is no such entry — `ERR INVALID`;
  - the event `!LOC <hash>` — a position arrived from this sender;
  - `ASKLOC <hash>` → `ACK STORED <id>`: a telemetry request is queued, the way Sideband itself sends it: `{FIELD_COMMANDS: [{TELEMETRY_REQUEST: [timebase, false]}]}`, without text (a new kind of queue record, `MessageFields`). Sideband answers with its last telemetry if it has "allow requests" enabled for us (in the conversation) or "allow requests from all trusted". The answer arrives as an ordinary message with telemetry → `!LOC`.
- The node does not yet answer telemetry requests addressed to itself (it only reports them in the console).

Checks:
- `gps_test`: parsing back its own telemetry with all additions, all buffer truncations, the old number format, `nil`, latitude out of range, odd types; the request field byte for byte; the position book and the `LOC` line.
- `check_receive.py`: the request field matches what umsgpack packs, and Sideband reads it as its own (`handle_commands`); telemetry packed by Sideband's own sensors (`Location`, `Battery`, `Information`) is read by the node with the same numbers: north/south, east/west, negative altitude, extreme values, no battery, no fix.
- `check_link.py`: a real LXMRouter sends the node a position without text over a link (delivered, not in the inbox, the position in the book with all fields) and a telemetry request (delivered, not in the inbox).
- `check_send.py`: the `MessageFields` record goes out with this field and without text; Python verifies the signature.

Host: the full `--rns` run is green. ARM: application up to 0x95100 (1777 blocks).

### Voice messages, step 0: a file from the watch to USB (21 Dec 2026, awaiting a board test)

The goal of the step is to find out what kind of Opus the watch's voice recorder writes and to measure the watch → node speed. This determines how the node will transcode the voice into Codec2 for Sideband. The user limited a voice message to 10 seconds.

- **Commands** (`voice.h`, without Arduino):
  - `VOICE BEGIN <size>` → `ACK VOICE BEGIN` (no more than 2 MB — the user's ceiling for one file);
  - `VOICE <offset> <base64>` → `ACK VOICE <next offset>`; chunks strictly in order, up to 360 bytes;
  - `VOICE END <crc32>` → `ACK VOICE END <size> <crc32>`.
  - Errors: `ERR VOICE ORDER <expected offset>`, `ERR VOICE SIZE`, `ERR VOICE IDLE`, `ERR VOICE CRC <crc32>`, `ERR INVALID`.
- **The node stores nothing.** It shows every chunk on USB as a line `# VOICE <offset> <base64>`, and at the end — `# VOICE END <size> <crc32> ok|bad`. The `# BLE COMMAND` and `# BLE REPLY` echo is not printed for chunks; errors are printed.
- **`host/voice_capture.py`** (pyserial from `.venv-rnode`): listens to the node's port (with the console closed), assembles the file in `firmware/.build/voice/`, checks the size and CRC32 and parses the format:
  - Ogg Opus: channels, sample rate, packets, frame mode from the TOC, duration, bitrate;
  - otherwise: a hex dump and guesses (raw Opus packets with a length before each, constant-size frames).

  The `--analyse <file>` mode parses an already saved file.

Checks:
- `console_test`: base64 with and without `=`, CRC32 as in zlib (`123456789` → `cbf43926`), order, size, end, USB lines, a 330-byte chunk;
- `voice_capture.py`: checked in the sandbox on Ogg Opus from ffmpeg (16 kHz, SILK WB 20 ms, 4.01 s, 15.5 kbit/s), assembly from 330-byte chunks and recognition of raw packets with a 2-byte length.

ARM: application up to 0x95600 (1782 blocks).

**The watch's recording format** (21 Dec, Zepp FAQ): packets back to back — length (4 bytes, big-endian), the encoder's "final range" (4 bytes), the Opus packet. This is the `opus_demo` format, 16 kHz mono. `voice_capture.py` recognises it:
- shows the number of packets, frame mode, duration and bitrate;
- without transcoding, packs the packets into a regular Ogg Opus (`.ogg` next to the `.bin`, RFC 7845, its own Ogg CRC);
- if ffmpeg is present, also makes a `.wav` and the same speech through Codec2 2400, 1200 and 700C.

Verified in the sandbox: packets from an ffmpeg Ogg, rearranged into the watch format, are recognised, and the `.ogg` assembled back is read by ffmpeg in strict mode (`-xerror`), duration 4.02 s. For 4 s of speech Codec2 takes 1213 / 613 / 411 bytes (2400 / 1200 / 700C).

**What this means for the node:** an Opus decoder is needed (SILK, 16 kHz) → downsampling to 8 kHz → Codec2. In the other direction: Codec2 → MP3 8 kHz, which the watch plays.

### Position request: at most three tries (21 Dec 2026, awaiting a board test)

A telemetry request (`ASKLOC`, queue record `MessageFields`) without a proof was repeated endlessly, every 15 minutes: that is how the request from the 0.9.0 test hung while Sideband was off. The user's decision: three tries. An answer half an hour later is already useless.

After the third unproved try the sender gives up:
- `Outbox.expired` cancels the record in the queue, `GET` → `CANCELLED`;
- in the console: `no proof for id=… (try 3): a telemetry request, given up, cancelled in the queue`.

Other messages are repeated as before. Check — `check_send.py` (section 8b): exactly 3 sends, then giving up and `STATE cancelled`. ARM: application up to 0x95700 (1783 blocks).

### Voice, step 1: assessing an Opus decoder and Codec2 for the node (21 Dec 2026)

Prototype in the sandbox: the watch's recording (`opus_demo`) → libopus (fixed point, `DISABLE_FLOAT_API`) 16 kHz → half-band FIR, 31 taps, → 8 kHz → gain → Codec2 2400. The user chose Codec2 2400 with gain (variant "louder", +12 dB); the prototype puts the peak at −3 dB from full scale, but with no more than +18 dB (on the first recording it came to +13 dB).

| | Value |
|---|---|
| Time on the host (aarch64, 7.3 s of speech) | decoding 3 ms, Codec2 2400 12 ms |
| Estimate for a Cortex-M4F at 64 MHz (60–150 times slower) | 1–2 s per message |
| Flash, `-Os`, gc-sections: Opus decoder + Codec2 2400 (encoder and decoder) | 115 KB |
| The same with Codec2 1200 | 158 KB |
| Free now up to the ring | ~297 KB |
| RAM: Opus decoder state | 18.4 KB |
| RAM: Codec2 2400 state (on the host) | 31.5 KB |
| RAM: stack for the VLAs of both codecs | a separate task of ~16 KB, for the duration of the transcoding |

An Opus packet of 20 ms = 320 samples at 16 kHz = 160 samples at 8 kHz = exactly one Codec2 2400 frame (6 bytes). 10 s of speech is about 3 KB.

Licences: libopus — BSD, Codec2 — LGPL 2.1 (the project's sources are open, static linking is allowed).

### The green LED was lit all the time (21 Dec 2026, fixed, verified on the board)

- **Symptom:** after an old position request was cancelled, the green LED (P1.03) was lit all the time, although there were no incoming messages (`RING … messages=0`). `SET gps=0` had no effect.
- **Cause:** the board library InternalFileSystem shows every write of its flash cache on the LED (`libraries/InternalFileSytem/src/flash/flash_cache.c`: `ledOn(LED_BUILTIN)` before the erase, `ledOff` after). The outgoing queue and the Bluetooth bonds are written through this cache; the ring is not. The Heltec variant sets `LED_STATE_ON 1`, but on the T114 the LED lights on a low level. So the library's "off" sets LOW and lights it. `ledPoll` wrote the pin only when the brightness changed and did not correct it by itself.
- **Why it was not noticed before:** the next incoming message, with its blinking, returned the LED to normal.
- **Fix:** while the LED should be dark, `ledPoll` sets the "off" level again once a second (`LedRestoreMs`). After a queue write the LED may stay lit for no longer than a second.

ARM: application up to 0x95700.

### Voice, step 1a: the node sends a voice message over a link (DIRECT), `VOICETEST` (21 Dec 2026, awaiting a board test)

A voice message (Codec2 2400, 10 s ≈ 3 KB) does not fit into one packet. Until now the node sent only single packets (OPPORTUNISTIC). Now it can do the same as Sideband and LXMRouter:
- open a link to the recipient's `lxmf.delivery`;
- send the packed message as one packet over the link (if it fits into the link MDU) or as a resource without compression;
- wait for the proof or for the resource to conclude, and close the link.

**`lxmf_link_send.h`** (`LxmfLinkSender`, without Arduino):
- one message at a time; if the recipient's key is unknown — a path request every 30 s;
- link — up to 30 s, delivery — up to 120 s, 4 tries with a 60 s pause, then giving up;
- the message timestamp is the same for all tries;
- Reticulum callbacks only set flags; `poll()` in the RNS task does the work.

**Audio field** (`voice.h`, `lxmfAudioFields`): `{FIELD_AUDIO 0x07: [mode, bin(Codec2 frames back to back)]}`, the way umsgpack packs it and Sideband reads it (`sideband/core.py`). The mode `AudioCodec2_2400` = 0x08.

**`VOICETEST <address>`** (USB and BLE) sends a test recording:
- the recording from `voice_clip.h`: "Reticulim voice test. One, two, three, four.", a flite voice from ffmpeg, Codec2 2400, 1050 bytes, 3.5 s;
- reply: `ACK VOICETEST <id>`; `ERR BUSY` while the previous one is in progress; `ERR INVALID`; `ERR STORAGE` without RNS;
- progress in the console: `# LXMF LINK opening a link …`, `link up: … as a resource`, `delivered id=… over the link after … ms`. The watch gets `!DLV <id>`.

Handover from the console task to the RNS task: `rnsSendAudio` (up to 3600 bytes of Codec2), one buffer, the busy flag under a critical section.

**Verified:** `check_link.py` — the node sends the recording to LXMRouter over a link (LXMF 1.3.1, RNS 1.6.1):
- the recording went as a resource;
- the signature is verified, `fields[FIELD_AUDIO] == [AM_CODEC2_2400, 1050 bytes]`;
- the node marked the delivery by the resource proof.

The Reticulum library on the node (microReticulum) opened a link and transferred a resource compatible with Python RNS on the first attempt. `console_test`: the audio field bytes (bin 8 and bin 16).

The resource is created through the new microReticulum interface: `Resource(data, link)`, then `auto_compress(false)`, `set_concluded_callback` and `start()`. The old constructor is marked deprecated and gave a warning when building on the Mac.

ARM: application up to 0x96F00 (1807 blocks), global variables 52 KB.

**Verified on the node on 21 Dec 2026:** `VOICETEST` reached Sideband on the Mac (Sideband from Python, behind `rnsd` with A7BB), the message played at once. Delivery of the 1167-byte resource — 4.1–4.2 s. `ERR BUSY` on a second command in a row. `RADIO`: `tx_fail=0`.

What was fixed after this check:
- **First try "no link".** After a reboot the node knew Sideband's key (from the contacts) but not the path to it. The link request went out blindly and was lost; the second try succeeded only after an Announce in Sideband. Now the link is opened only when there is a path (`Transport::has_path`). While there is none — a path request every 30 s: `no path for to=… yet: path requested`.
- **Pause between tries.** If the path appears during the pause (an Announce or an answer to the path request), the next try goes at once, not after 60 s.
- **Stale path.** If the link did not come up, the path is dropped (`remove_path`) and requested again.
- **No path — not forever.** No path for 10 min — giving up: `id=…: no path to=… for 600 s, given up`. Without this, one command occupied the sending forever, and all the following ones got `ERR BUSY`.
- **The test recording sounded hoarse.** This was a bug in the test recording generator: the flite voice already reached −1.7 dBFS, and I added another +3 dB. The new recording is −5 dB, peak after Codec2 −5.3 dBFS, no clipping.

`check_link.py`: the second send goes to an address nobody has announced. Expected: the link is not opened, the path is requested, after 8 s (in the test) it gives up.

ARM: application up to 0x97200 (1810 blocks), global variables 52 KB.

Audio for comparing processing variants before Codec2 2400 is in `firmware/.build/voice/compare/`. Two recordings from the watch were taken, and everything went through Codec2 2400 — that is how Sideband will hear them:
- A — gain only;
- B — band 150–3400 Hz and loudness levelling;
- C — B and a 2 kHz boost;
- D — C and a noise gate;
- E — "robotic, but clear": 300–3000 Hz, +7 dB at 2.5 kHz, −3 dB at 500 Hz, gate and compressor.

**The user's choice (21 Dec 2026):** variant E. B–D sound the same to him, and E is less natural but clearer. Clarity matters more than naturalness.

### Voice, step 1b: the node transcodes the watch's recording itself (21 Dec 2026)

The watch sends a recording (`VOICE …`, as in step 0). The node now keeps the file and makes Codec2 2400 with filter chain E from it. `VOICESEND <address>` sends the result, like `VOICETEST`.

**Libraries.** Releases are pinned in `fetch-deps.sh`:
- Opus v1.5.2 (`ddbe4838`, BSD licence);
- Codec2 1.2.0 (`06d4c11e`, LGPL 2.1).

Both are cloned without history: the Codec2 history is large. The needed sources are copied into `.build/codecs-src`.

Two parts of Codec2 are generated by CMake itself; we make them without CMake:
- the codebook tables are written by `host/codec2_codebooks.py`. The files match byte for byte what Codec2's own program `generate_codebook` produces;
- `codec2/version.h` is built from the template.

**Build.** `build-codecs.sh` builds both libraries into one, `libreticulimcodecs.a`:
- for ARM — as a ready-made (precompiled) arduino-cli library `ReticulimCodecs`, with the same compiler as the firmware. Adafruit_nRFCrypto is built the same way;
- for the host — for the tests.

A separate build is needed because arduino-cli cannot set flags for a single library. Opus needs `FIXED_POINT` and its own include directories, and they must not get into the rest of the firmware.

Flags:
- **Opus:** fixed point, `VAR_ARRAYS`. After `--gc-sections` only the decoder remains of Opus.
- **Codec2:** `__EMBEDDED__` (the tables stay in flash), only the 2400 mode, `-fsingle-precision-constant`, as in Codec2's own builds for STM32. Checked with the disassembler: there are no double calls in the working loop.

`build-t114.sh` calls `build-codecs.sh` itself. As long as the sources, flags and compiler have not changed, the library is not rebuilt.

**Transcoder** (`voice_transcode.h`, without Arduino):
- Opus decodes the watch's recording into 16 kHz;
- filter chain E (`voice_dsp.h`) runs there too, at 16 kHz, as ffmpeg did in the listening test;
- a 63-tap half-band filter converts to 8 kHz: flat up to 3.4 kHz, −6 dB at 4 kHz;
- a −6 dBFS limiter;
- Codec2 2400.

The transcoder goes through the file twice. The first pass only measures the peaks: the normaliser looks at the whole recording. The second one encodes. The work goes in chunks of 4 packets (80 ms of audio) per RNS task cycle, so Reticulum does not stop.

**The processing repeats the ffmpeg chain** that the user listened to:
- RBJ filters;
- gate and compressor — the same envelope and soft-knee curves (agate, acompressor);
- a normaliser like dynaudnorm: 150 ms frames, peak 0.5, gain no more than ×16 with soft erf limiting, minimum and Gaussian over 15 frames.

Differences from ffmpeg:
1. **Recording edges.** dynaudnorm starts the recording with a gain of 0.5; here the first and last frames are repeated. The first word is no quieter than the rest.
2. **Compressor makeup ×3.5 instead of ×4.** With these edges the recordings came out about 1 dB louder. Besides, Codec2 synthesis raises the peaks of loud frames about 5 dB above the input: −6 dBFS at the input became −0.8 dBFS after decoding. With ×3.5 the loudness is the same as in the E files the user listened to.
3. **Processing rate.** At 8 kHz the E filters sit too close to the Nyquist frequency, and the 3–3.6 kHz band came out 4.6 dB weaker. So the processing runs at 16 kHz.

Comparison with ffmpeg E on two of the user's recordings, after Codec2 decoding (as in Sideband):

| | RMS | Bands 80–300 / 300–700 / 700–1500 / 1500–2200 / 2200–3000 / 3000–3600 Hz, dB relative to the total |
|---|---|---|
| 144434, ffmpeg E | −22.9 | −9.9 / −3.4 / −11.2 / −8.9 / −7.1 / −14.6 |
| 144434, node | −22.8 | −10.8 / −3.0 / −10.3 / −9.0 / −7.9 / −14.5 |
| 155737, ffmpeg E | −28.1 | −12.8 / −0.4 / −15.0 / −28.9 / −27.9 / −36.3 |
| 155737, node | −27.8 | −12.8 / −0.4 / −14.6 / −29.5 / −28.0 / −35.2 |

For listening: `firmware/.build/voice/compare/*-E-node.wav`.

**On the node** (`voice_node.h`):
- the loop task puts the file into the heap. The limit is 48 KB; the file is accepted if its size plus 64 KB for the codecs is free. Measured on the host: Opus 18.5 KB, Codec2 31.5 KB, transcoder 7 KB;
- the RNS task transcodes; the result is up to 3600 bytes of Codec2 in a static buffer;
- the result is kept until the next recording.

Stack: the deepest chain in Codec2 is about 14 KB of the RNS task's 24 KB, according to `-fstack-usage`. On the board this will be shown by `stack free` in the READY line.

Lines on USB:
- `# VOICE KEPT <n> bytes: transcoding to Codec2 2400`;
- `# VOICE NOT KEPT: …` — with the reason;
- `# VOICE READY <s> s, <frames> frames, <bytes> bytes … in <ms> ms; packets … bad … cut …; peak in … dBFS, gain …; heap free min …, stack free …`;
- `# VOICE FAILED: …`.

Commands:
- **`VOICESEND <address>`** — reply `ACK VOICESEND <id>`, or `ERR VOICE NONE`, `ERR VOICE BUSY` (still transcoding), `ERR BUSY`, `ERR INVALID`;
- **`VOICEDUMP`** (USB only) — Codec2 as base64 lines. `voice_capture.py` requests it by itself after `# VOICE READY` and saves `<recording>-node.c2` next to the `.bin`. With this pair the node's result can be compared with a transcoding of the same file on the host.

**Tests.** `host/voice_test.cpp` (in `test-host.sh`, if the codec sources are present) checks:
- filters: −3 dB at 300 Hz, +7 dB at 2.5 kHz, 80 Hz hum below −30 dB;
- gate, normaliser (×9.06 for a quiet tone, as with dynaudnorm), compressor (+6 dB at the input gives about +1 dB at the output), limiter (0.95 → 0.5);
- the test recording `host/data/voice-flite-zepp.bin`: a flite voice in the watch format, 320 SILK WB packets. It is made by `host/make_voice_fixture.py`. Expected: 320 frames, 1920 bytes, repeatable with any step size, a buffer overflow cuts off the end;
- that Ogg, a truncated file and zero length are rejected, and that a corrupted packet is replaced by Opus concealment.

`console_test`: the base64 encoder and VoiceSink (begin, chunks in order, end, interruption by a new BEGIN).

ARM: application up to 0xB2700 (2247 blocks, +112 KB: Opus and Codec2), global variables 55.7 KB (+3.6 KB for the result). Up to the ring at 0xDE000 there are 174 KB left.

**First run on the node (21 Dec 2026, evening):** `# VOICE FAILED: a packet length outside the file or above 1275`. The file `voice-20261221-192751.bin` (27348 bytes) arrived intact; the CRC matched on the node and on the Mac.

What turned out to be in it:
- 496 packets went back to back;
- at offset 26853 there are 42 bytes without the 8-byte header. They start with TOC 0x48, like all packets, and decode into 20 ms;
- after them, 9 more packets with headers;
- all 505 packets with a header decode to the `final range` value that the watch wrote next to them. So the packets themselves are intact; the watch simply sometimes does not write the header of one packet.

What changed in the file parsing (`voice_transcode.cpp` and `voice_capture.py`):
- **The stream TOC** is taken from the first header that is followed by two more with the same TOC configuration. A single "header" can happen to be inside a packet: that was the case in the test with a broken first header;
- **a header is accepted** if the length 1–1275 fits in the file and the packet starts with the stream's TOC configuration;
- **otherwise — a search for the next such header.** A piece before it that starts like the stream's packets is decoded as a packet without a header. A match from the eighth byte is a corrupted header; its 8 bytes are skipped. Everything else is skipped;
- **every packet's `final range` is checked** when it is written.

The READY line now has `no header`, `wrong range` and `skipped`.

This recording on the host: 506 packets, one without a header, no range errors, 10.12 s → 3036 bytes, RMS −24.4 dBFS.

`voice_test` tests:
- a header removed from a packet in the middle — the same 1920 bytes of Codec2 as for the intact file;
- the first length zeroed — 8 bytes skipped, the bytes are the same;
- a truncated last packet is skipped, giving 319 frames;
- with the real `final range` values there are no errors, a corrupted packet is detected;
- noise without headers is rejected.

ARM: 0xB2900, 2249 blocks.

Other:
- the host codec library now lives in its own directory for each system, `.build/host/codecs-<system>-<machine>`. The Mac and the sandbox write into one folder and previously overwrote each other's libraries;
- the empty `silk/debug.c` was removed from the build — on the Mac `ranlib` warned about it;
- `fetch-deps.sh` downloads Opus and Codec2 by commit, not by tag. A clone by an annotated tag gave the warning `refs/tags/v1.5.2 … is not a commit!`.

**Verified on the node on 21 Dec 2026 (second run):** a recording of 10.24 s (27912 bytes, 512 packets) → `# VOICE READY`:
- 3072 bytes of Codec2 in 13721 ms;
- input peak −9.2 dBFS, gain 1.76..6.51 — the same numbers as for the transcoding of this file on the host;
- minimum free heap 20888 bytes, free RNS task stack 7276 bytes.

`VOICESEND` → Sideband: a 3189-byte resource delivered in 8.1 s on the first try (the path came with Sideband's Announce).

The user: "just super, exactly what is needed; it may sound more metallic, but the speech intelligibility is top-notch… let's keep it". **Filter chain E is locked in.**

`VOICETEST` of the old recording (flite straight into Codec2, without processing) — "an order of magnitude worse".

What changed after this run:
- **Test phrase** (`voice_clip.h`) — the test recording `host/data/voice-flite-zepp.bin` passed through the node's transcoder (the host tool `voice_test`). 6.4 s, 320 frames, 1920 bytes: "… The quick brown fox jumps over the lazy dog."
- **Speed:**
  - Codec2 is built with `-O2` (+3 KB);
  - `voice_dsp.cpp` and `voice_transcode.cpp` have `#pragma GCC optimize("O2")`;
  - Codec2's own ARM variant is enabled (`FDV_ARM_MATH`, as in the SM1000): FFT from the platform's CMSIS-DSP instead of kiss_fft;
  - the RNS task works in chunks of 40 ms, not of 4 packets.
- **FFT only at 512 points.** Our own `codecs/codec2_fft_cmsis.c` replaces `codec2_fft.c`. The original called `arm_rfft_fast_init_f32()`, and that pulls in the tables of all sizes: +128 KB of flash. Mode 2400 needs only 512-point FFTs, so the tables cost about 10 KB.
- **Codec2 memory:** heap 31.5 → 12.1 KB (tables in flash), stack ~14 → ~10 KB (FFT in place, without a 4 KB copy). `VoiceCodecHeap` 64 → 48 KB.
- **Time breakdown** in READY: `(Opus …, Codec2 …, filters …, Reticulum between …)`.
- **Checking the ARM branch on the host.** `test-host.sh` builds the same Codec2 variant with the portable CMSIS-DSP 5.7.0 sources (`build-codecs.sh host-cmsis`) and runs `voice_test` with it. On three recordings the RMS after decoding matches kiss_fft (−25.1 / −22.9 and −22.8 / −27.8 dBFS); 53 frames of 512, 1 of 364 and 0 of 508 differ.
- **`voice_capture.py`:** the `VOICEDUMP` request was sent without `\n`, and the node ends a line only on `\n`. The request stayed in its input line, and the user's first `VOICESEND` got `ERR INVALID`. Now `\nVOICEDUMP\r\n` is sent. The new `--dump` fetches the last result without a new recording.

ARM: 0xB6200, 2306 blocks (+14 KB: FFT 512 tables and `-O2`).

**Verified on the node on 22 Dec 2026 (section E):** a recording of 10.16 s (27912 bytes, 508 packets) → 3048 bytes of Codec2 in **10721 ms** instead of 13721 — now faster than real time.

| Part | Time |
|---|---|
| Opus (both passes) | 2539 ms |
| Codec2 | 4318 ms |
| filters | 2779 ms |
| Reticulum between chunks | 1085 ms |

Memory: minimum free heap 40264 bytes (was 20888), free stack 11596 bytes (was 7276).

`VOICESEND` (first "no path … path requested", after Sideband's Announce — a link on the first try): 3165 bytes delivered in 8.1 s. The user: "the speech quality is very intelligible". **Step 1b verified.**

It can still be made faster: Opus with `-O2` and ARM assembly inlines (`OPUS_ARM_INLINE_EDSP`). Not needed now.

In this recording `skipped 35 bytes` with `no header 0`. Where exactly cannot be seen without the file (`voice_capture.py` was not running this time, and the file cannot be assembled from the console log). Up to 20 ms of audio was lost. Now the node writes the first such place as a separate line: `# VOICE FRAMING first gap at <offset>: <n> bytes skipped | taken as a packet without its header, after the packet at <offset> (<length> bytes); bytes: …`.

Codec2 under LGPL 2.1 is statically linked into the firmware. `build-codecs.sh` always rebuilds it from the sources, so the library can be replaced.


### Faster Bluetooth watch → node (22 Dec 2026, firmware + watch 0.11.0)

A 27 KB recording took about a minute to reach the node, an estimated 0.2–0.5 KB/s. The cause was waiting, not channel bandwidth:
- base64 added +33 % to the size;
- 330-byte lines were cut into 20-byte writes (MTU 23);
- each write waited for an acknowledgement;
- after each chunk came one more `ACK VOICE` reply.

**Node** (`nus_link.cpp`):
- `Bluefruit.configPrphBandwidth(BANDWIDTH_MAX)` before `Bluefruit.begin()`: ATT MTU up to 247, long connection events, 3 notification buffers. The standard Adafruit `bleuart` example does the same on the same RAM layout (0x20006000);
- the `BLEUart` RX FIFO is 1024 bytes, the RX ring buffer 4096 bytes;
- after encryption (level 4) the node itself asks for MTU 247 and long link-layer packets (`requestMtuExchange`, `requestDataLengthUpdate`);
- for the duration of `VOICE BIN` it asks for a 15 ms interval, afterwards for the watch's previous interval. The watch may refuse;
- on USB: `# BLE CONNECTED interval_x1.25ms=…`, `# BLE LINK asked: …`, `# BLE LINK mtu …`, `interval_x1.25ms=…`, `data_length=…`, `phy=…`.

**Commands:**
- `BLE` → `BLE connected=1 mtu=… interval_ms=… data_length=… phy=…`;
- `BLETEST <anything>` → `ACK BLETEST <line length>`: a probe for the watch whether an n-byte write arrived whole.

**`VOICE BIN <size>`** (BLE only, `voice.h`):
- reply `ACK VOICE BIN 4096`;
- then the file bytes as they are. After every 4096 bytes and at the end, `ACK VOICE <received>`;
- then `VOICE END <crc>`, as before;
- in `pollBle`, while `binary()`, the bytes go to `voiceRaw` rather than to line parsing;
- on USB, the same `# VOICE <offset> <base64>` lines of 330 bytes, so `voice_capture.py` works unchanged.

Errors:
- **New connection**: the transfer is broken off.
- **Lost bytes** (ring buffer overflowed): the rest of the window is discarded until 300 ms of silence, then `ERR VOICE LOST`. Parsed as text, it would give random commands, and the watch would take their replies for its own.
- **5 s without bytes**: `ERR VOICE TIMEOUT`.

`console_test` tests:
- an 8292-byte file arrives in 64-byte chunks, replies `ACK VOICE 4096`, `8192`, `8292`;
- nothing extra is taken after the end;
- CRC and `END` match, the USB lines add back up to the file;
- a break-off by `TIMEOUT` is passed on to the sink, `BIN 0` is rejected.

ARM: 0xB6D00, 2317 blocks. Global variables 59.6 KB: +3 KB for the ring buffer, the FIFO is on the heap.

**What only a test will show:**
- whether the watch agrees to MTU 247 and a 15 ms interval;
- whether `mstWriteCharacteristic` lets writes longer than 20 bytes through.

The Zepp OS documentation has no functions for MTU or for writes without response. A probe on the watch will show it. If more than 20 bytes do not get through, binary mode still removes base64 and the replies to each chunk.

**Verified 22 Dec 2026:**
- `ble=1`;
- the watch holds a 40 ms interval (32 × 1.25 ms), briefly 11.25 ms on connect;
- `mtu answered by the watch=247`, `data_length=251`, `BLE connected=1 mtu=247 interval_ms=40.00 data_length=251 phy=1`;
- "Test Bluetooth": `BLETEST` lines of 20…244 bytes arrived whole;
- voice 27912 bytes: binary, 115 writes of 244 bytes, 25.7 s (1.06 KB/s). About 220 ms per write, that is 5–6 intervals of 40 ms;
- the watch accepted the 15 ms interval (`interval_x1.25ms=12`) and immediately went back to 40 ms (`=32`).

The time goes into each write, not each byte: the acknowledgement, the JS reply on the watch, the next write. It could be sped up further by sending the next write without waiting for the acknowledgement of the previous one. Whether that is possible on the watch is unknown.

To see where the waiting happens, the node now prints at the end: `# VOICE BLE <bytes> bytes in <n> writes over <ms> ms: … bytes a write, one every … ms (longest gap … ms), interval … x1.25 ms`. ARM: 0xB6E00.

**A finding of the same test.** The tail of the 22 Dec recording (the last 192 bytes) matched the recording of 21 Dec 20:09. The watch's voice recorder does not truncate the old file. "A packet without a header" and "35 bytes skipped" were the boundary between the new and the old recording. Watch 0.11.1 deletes the file before recording.

**Verified 22 Dec (0.11.1):** a 5 s recording is 13451 bytes, no tail. Writes arrive exactly once every 182–186 ms (57 writes in 10.4 s, 113 in 20.5 s), that is ~1.3 KB/s; the longest gap, 401–440 ms, is at window boundaries. The node acknowledges a write at once (SoftDevice), the time is spent on the watch.

**Stream without acknowledgements (22 Dec, watch 0.11.2).** The user's wish: a recording is short and easy to send again or re-record, so acknowledgements along the way are not needed, only a CRC of the whole file at the end.

`VOICE BIN <size> <crc32> [TEST]` (BLE only, `voice.h`):
- reply `ACK VOICE BIN 0` (window 0: no replies along the way);
- then all the file bytes in a row;
- after the last byte the node replies by itself: `ACK VOICE END <size> <crc>` or `ERR VOICE CRC <crc>`. There is no longer a `VOICE END` line from the watch, so a lost byte cannot "eat" its beginning;
- `TEST`: a queue probe from the watch's lab: the bytes are only counted and checked. Nothing is stored or transcoded, there are no `# VOICE …` lines on USB, at the end comes a `# VOICE BLE TEST …` line;
- the old form `VOICE BIN <size>` (4096-byte windows) remains for watch 0.11.0–0.11.1.

Errors:
- `ERR VOICE TIMEOUT <received>`: 3 s without bytes (was 5 s);
- `ERR VOICE LOST <received>`: the ring buffer overflowed. The rest is discarded until 1 s of silence (was 300 ms: the stream has no pauses of its own, and a watch pause longer than 300 ms would have sent file bytes into command parsing);
- new connection: break-off, as before.

The `# VOICE BLE …` line now also shows bytes per second and the kind of writes: `write requests N, commands M` (`BLE_GATTS_EVT_WRITE`, field `op`). A Write Request waits for the node's response, and under ATT only one can be in flight; a Write Command does not wait for a response, and there can be several per connection event. So the test will show which way Zepp OS writes.

`console_test` tests: an 8292-byte stream in chunks of 64, one reply at the end, sink and USB lines as with windows; a wrong CRC; `TEST` without sink and USB; `TEST` breaks off a stored transfer and vice versa; a break-off in the middle (`ERR VOICE LOST 4`); 10 wrong forms of the `BIN` line.

ARM: 0xB7100, 2321 blocks, global variables 59.7 KB.

**Queue probe 22 Dec (watch 0.11.2):** depth 1: 20 writes, one every 269 ms; depth 2: 19 of 20 arrived (`ERR VOICE TIMEOUT 4636`), still once every 191 ms. Zepp silently drops a write handed over while the previous one is not yet acknowledged. All writes are Write Requests (`write requests 20, commands 0`). The first probe ran slower because of the request for a 15 ms interval: the watch accepts it and immediately goes back to 40 ms, and the link stalls for that time.

**For watch 0.11.4 (write without response):**
- we no longer ask for the 15 ms interval (`bleFast(true)` is not called);
- the RX ring buffer is 8 KB: Write Commands can bring several writes in one connection event;
- `ring max N` added to `# VOICE BLE …`: the most bytes that ever waited in the ring buffer. Close to 8192 means the node cannot keep up and it is time to enlarge it.

The protocol did not change. ARM: 0xB7200, global variables 63.8 KB.

**Verified 22 Dec (0.11.4):** the write-without-response call exists on the Bip 6 (`true`), the watch acknowledges such writes too; with two at once, one is again lost. Voice 26435 bytes: 109 Write Commands in 15.2 s (140 ms per write, 1739 bytes/s), was 20.5 s. `ring max 244`.

### Voice messages in chats (22 Dec, watch 0.12.0)

The user's decisions: recording by holding "Reply", a review screen before sending, not delivered within 10 minutes → "Retry" on the watch.

**`VOICE BIN <size> <crc> TO <address> <id>`** (BLE only; parsing in `voiceTarget`, `voice.h`):
- the id is the watch's, the id of the message in its conversation. The node replies `ACK VOICE BIN 0`, receives the stream as usual and after the last byte replies `ACK VOICE END …`;
- from there the node works on its own: it transcodes and, when the link sender is free, hands the voice message to Reticulum (`voiceDeliveryPoll` in the loop, `rnsSendAudio`). After `ACK VOICE END` the watch may sleep;
- `ERR VOICE BUSY`: the previous voice message is still being transcoded or is waiting for its turn; the watch tries again after 15 s. While one is waiting for its turn, no other recording (from the lab either) will replace it;
- `ERR VOICE MEMORY`: the node cannot keep the recording (heap, size).

**Events and state:**
- `!DLV <id>`: delivered;
- `!NDLV <id>` (new): not delivered: Reticulum gave up (10 minutes without a path), it was not transcoded, or Reticulum did not take it;
- `VOICESTATE <id>` → `VOICESTATE <id> WAITING | SENDING | DELIVERED | FAILED | UNKNOWN`: for a watch that was not connected at the moment of the event. The `VoiceFates` table keeps the last 8 (in RAM; after a reboot, `UNKNOWN`).
- On USB, the lines `# VOICE TO id=…: complete…`, `on its way`, `transfer broken off`, `not transcoded, given up`.

`voice_node`: `voiceKeeping()` tells whether the stream now under way is being stored. If not, a stream for a contact is broken off at once.

`console_test` tests: parsing of `TO` (9 wrong forms, a buffer that is too short), `VoiceFates` (replacement, eviction of the oldest, names). ARM: 0xB7C00, global variables 64.0 KB.

### Build on GitHub, browser installer and storage eraser (23 Dec 2026, awaiting a board test)

The user wants a public install path: GitHub's free runner builds the latest firmware, a page on GitHub Pages installs it from the browser, with all three ways offered side by side, and a question that cannot be skipped: what is on the node now? An update of Reticulim installs directly; anything else (including a new board, which usually ships with Meshtastic) runs a storage eraser first. Plan: `docs/test-plans/TEST-PLAN-web-installer.md`.

**Why an eraser is needed.** `Store::open` treats non-blank queue pages (0xEB000–0xED000) without a valid RTQ1 snapshot as damage and the node answers `ERR STORAGE`; whatever another firmware left there is exactly that. The ring treats sectors without its magic as free and erases them before use, so it is not affected. A value another firmware left in `GPREGRET2` that looks like one of our boot stages (0xb1–0xbb, 0xf0–0xff) would start one safe-mode boot.

**Why an application and not a data-only UF2.** In the Adafruit bootloader (`src/usb/uf2/ghostfat.c`, `write_block`) application blocks are written only when `in_app_space(addr)` (`USER_FLASH_START..USER_FLASH_END`); the App Data area above it, which is InternalFS (0xED000–0xF4000, where Meshtastic, MeshCore and Bluefruit keep settings and bonds), is refused. So the eraser is a small application, `firmware/eraser/eraser.ino` (62 KB, built with `bash firmware/build-t114.sh --eraser`):
- reads the bootloader address from UICR (`NRFFW[0]`, 0xF4000 on the T114) and refuses anything outside 0xED000 < address ≤ 0xFE000;
- erases every page from 0xDE000 up to it (22 pages) with the NVMC directly (the SoftDevice is not enabled, no Bluefruit), skipping blank pages, and verifies each page;
- feeds a watchdog a previous firmware may have left running (it survives a soft reset);
- clears `GPREGRET2`;
- shows the progress on the TFT ("RETICULIM ERASER", "Erasing 22 pages", bar, "Done: N erased", "Opening UF2 drive") and the LED (fast blink, then lit; slow blink on an error), prints the same over USB;
- after 3 s calls the core's `enterUf2Dfu()`, so the `HT-n5262` drive appears again for the firmware. Running it twice is harmless.
The MBR, SoftDevice, bootloader, its settings page and UICR are never touched. The old application code stays until the firmware's UF2 overwrites it.

**Build from scratch.** `firmware/host/bootstrap-build.sh` makes `firmware/.build` on an empty machine in the Mac's layout: arduino-cli 1.3.1 (sha256 of the four release archives pinned in the script), the Heltec BSP fetched shallow at `b69d5fb6` with `tools/platform_git.txt` copied to `platform.txt` (what `get.py` does), Arm GCC 9-2019q4 and CMSIS 5.7.0 from the URLs and MD5/SHA-256 checksums of the BSP's own `package/package_index.template.json`, the two tool links in the BSP, `sketchbook/hardware/heltec/nrf52`, `arduino-cli.yaml`. Checked in the sandbox (Linux aarch64) on a copy of the repository: bootstrap 52 s, `fetch-deps.sh` 43 s, `test-host.sh` 44 OK lines with nothing skipped (the voice tests and the CMSIS variant run, because CMSIS is where `test-host.sh` looks), the firmware built without warnings in 84 s (ends at 0xB7E00 there; the paths differ from the Mac's), the eraser without warnings (also with `--warnings all` its own code has none; four warnings come from the BSP core).

**GitHub Actions** (`.github/workflows/firmware.yml`, Ubuntu 24.04, x86_64): on every push and pull request — bootstrap (downloads cached), fetch-deps, host tests, both builds, a step that fails on any `warning:` in the build logs, `firmware/host/make-site.sh _site`, artifact `firmware`. On `main` the site goes to GitHub Pages (`actions/deploy-pages`; the repository setting Pages → Source must be "GitHub Actions"). A tag `v*` creates a release with the versioned UF2 files, the HEX, `SHA256SUMS`, `NOTICE.txt` and `manifest.json` (`gh release create`). Pages are deployed only from `main` because the `github-pages` environment allows only the default branch unless configured.

**The site** (`web/index.html`, `flasher.js`, `style.css`, no external dependencies; `make-site.sh` adds `firmware/` with `reticulim-t114.uf2`, `reticulim-t114-eraser.uf2`, `reticulim-t114.hex`, `manifest.json` with version, commit, date, sizes and SHA-256, `SHA256SUMS`, `NOTICE.txt` with the licences and the source address of the build; Codec2 is LGPL 2.1 and linked statically, the notice points to the complete source and the rebuild scripts). The files sit next to the page (same origin) because GitHub release downloads most likely cannot be read by a script on another origin (no CORS headers; not checked).
- Steps: what you need → **what is on the node now** (two choices; nothing below opens before an answer; changing it resets the later steps) → open the `HT-n5262` drive (confirm) → erase (only for "anything else": warning, the two ways, what the node shows, confirm "Done and the drive is back") → install (locked until then) → check and connect the watch. Locked steps are `inert` and their file links have no `href`.
- **B, Write to the node:** `showDirectoryPicker` is called first in the click (it needs the user's gesture; the file downloads in the meantime). The page reads `INFO_UF2.TXT` of the chosen folder: no file → not a UF2 drive; `Board-ID` other than `HT-n5262` → refused; `SoftDevice` other than S140 6.1.1 → refused. It checks the UF2 magic and nRF52840 family and the SHA-256 from the manifest, then writes the file. An error while closing is reported as expected: Chrome writes into a `.crswap` file and renames it on close, but the bootloader takes UF2 blocks whatever the file is called and restarts after the last one. Untested: whether Chrome on macOS lets a site open the root of `/Volumes/HT-n5262` (the CircuitPython web editor opens `CIRCUITPY` the same way, which suggests yes).
- **A, Download and copy:** plain links, same gate.
- **Step 6:** a Web Serial console at 115200 baud (`usbVendorId` 0x239A) with `INFO`, `RNS`, `CONFIG` and a command line. Never 1200 baud: closing a port opened at 1200 baud is the touch that restarts the node into serial DFU (`tud_cdc_line_state_cb` → `TinyUSB_Port_EnterDFU` → `enterSerialDfu()`).
- **C, one click over serial DFU**, comes after the board test: the same 1200-baud touch, then the adafruit-nrfutil serial protocol (SLIP, HCI packets) in JS with a `genpkg` zip (the zip recipe is switched off in `build-t114.sh` today). Open question first: whether serial DFU writes single-bank or could use the area above the application (the ring and the queue) as a second bank.
- Design: a cool grey "field manual" page; a trace down the left links the numbered steps, amber marks the current one, teal the finished ones.
