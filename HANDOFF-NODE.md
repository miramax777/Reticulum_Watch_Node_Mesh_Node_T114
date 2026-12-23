# T114 node firmware — context handoff (23 Dec 2026)

A document for a new chat that works on **the node firmware only**. The watch app lives in a separate repository, `~/IdeaProjects/Reticulum_Watch_ZephOS`, and in a separate chat. Until 23 December both projects lived in one folder, `~/Documents/ChatGPT/Reticulim` (`firmware/` and `watch/`).

Sources:
- the detailed journal of all steps and experiments — `firmware/README.md` (chronological, newest at the end);
- `HANDOFF.md` in the root — the old combined handoff (watch + node, November — 22.12), long, with the pairing history;
- test plans — `docs/test-plans/`.

Paths in the old documents and plans are given from the former common root: `firmware/…` paths are the same, `watch/…` paths refer to the watch repository.

Talk to the user **in Russian**. Everything written into the repository (documents, code comments, test plans) is **in English** (the user's decision of 23.12).

## 1. What this is

Custom firmware for the **Heltec Mesh Node T114 V2** (nRF52840 + SX1262, 868 MHz; ST7789 1.14″ screen; L76K GPS on its connector; USER button; green LED P1.03, active low). The node is a bridge between an **Amazfit Bip 6** watch and the **Reticulum/LXMF** network (compatible with Sideband):
- watch ⟷ BLE Nordic UART, LE Secure Connections + MITM, level 4, numeric comparison (USER button + screen);
- node ⟷ LoRa ⟷ Reticulum: own stack on **microReticulum** (attermann) + **RadioLib 7.8.1**, own **LXMF** (opportunistic, DIRECT over a link, resource).

**The watch ↔ node protocol is `docs/PROTOCOL.md`.** It is the shared contract with the watch chat; a copy lives in their repository. Changes only by the rule at the top of that file.

Platform: Arduino (Heltec nRF52 BSP) + Bluefruit/SoftDevice S140 6.1.1, UF2 bootloader (Board-ID HT-n5262), application from 0x26000. The Zephyr bench (`firmware/zephyr/`, `build-zephyr.sh`) was the November pairing experiment and is no longer used.

## 2. The user's hardware

| Device | What it is |
| --- | --- |
| **Node** (the spare T114) | Our firmware. Announce name currently "Reticulim Node 1". lxmf.delivery `6f447b7c1e8c27fd259e5ed03a848add`, identity `9877cd99922271e0938596eb046d061e`. Bond with the watch in InternalFS. |
| **A7BB** (the second T114) | Stock RNode 1.86 on the Mac's second USB cable; `rnsd` on the Mac reaches LoRa through it. **Do not reflash.** |
| **Mac** | Build, flashing, console, `rnsd` + Sideband (the user runs Sideband from Python, with codec2). Sideband: lxmf.delivery `bb295188792e7180ab77f94e95d56a60` ("Anonymous Peer"). |
| **Bip 6** | The Reticulim Watch app (currently 0.12.1). The phone with Zepp is only for installation; its Bluetooth is off during tests. |

Default radio: 868.3 MHz / 125 kHz / SF7 / CR 4/5 (as A7BB). The user has used `txp=19 air=3.0` — above the EU rules (1 %, 14 dBm); the node warns but does not forbid.

The node's port on the Mac changes: last time `/dev/cu.usbmodem11401`, A7BB `11101`.

## 3. Moving the build environment (do this first)

Only the sources moved to the new folder. **Not moved:**
- `firmware/.build/` (5.1 GB): arduino-cli, Heltec BSP, Arm GCC, libraries at pinned versions, cache, built images, `rnsd-a7bb/`, voice recordings `voice/`;
- `.venv-rnode/` (Python 3.9: rns 1.6.0, pyserial 3.5 — for miniterm, `sideband_rnsd.py`, `voice_capture.py`, `lora_peer.py`).

Steps for the user (Terminal on the Mac):
```
mv ~/Documents/ChatGPT/Reticulim/firmware/.build ~/IdeaProjects/Reticulum_Watch_Node_Mesh_Node_T114/firmware/
cd ~/IdeaProjects/Reticulum_Watch_Node_Mesh_Node_T114
sh firmware/host/relocate-build.sh
python3 -m venv .venv-rnode
.venv-rnode/bin/pip install rns==1.6.0 pyserial==3.5
bash firmware/build-t114.sh
```
- Before `mv`, check that the new folder has no `firmware/.build` yet (`test-host.sh` creates one). If it exists, it only holds test outputs: remove it, otherwise `mv` puts the old folder inside it (`firmware/.build/.build`).
- `mv` within one disk is instant.
- `relocate-build.sh` rewrites the absolute paths in `.build/arduino-cli.yaml` and three Heltec BSP links.
- The build must end with the line `OK: … app range [0x26000, …)` and no `warning`.
- If `.build` is gone completely: `sh firmware/fetch-deps.sh` restores the libraries, but arduino-cli/BSP/toolchain must be installed again (history in `firmware/README.md`, the section about step 1; the root `README.md`, section 14, has the build instructions).

Add `.venv-rnode/` to `.gitignore`. `.build/` and `*.uf2` are already there.

## 4. Build, checks, flashing

All commands from the repository root. The scripts change into `firmware/` themselves.

| What | Command |
| --- | --- |
| Dependencies (pinned by sha) | `sh firmware/fetch-deps.sh` |
| Host tests (ASan/UBSan, `-Werror`; ~42 OK lines) | `sh firmware/test-host.sh`. Without the codec sources in `firmware/.build/codecs-src` the voice part is skipped (`SKIP: voice transcoding`, 32 OK — as on 23.12 in the new folder before `.build` was moved). With `--rns`, also the checks against Python RNS/LXMF/Sideband (their sources must be installed again in the sandbox). **Do not run before `.build` is moved:** the script creates `firmware/.build/host`, and `mv` then puts the old folder inside the new one. |
| Sketch syntax | `python3 firmware/host/arduino_syntax_check.py` |
| ARM build on the Mac | `bash firmware/build-t114.sh` → `firmware/.build/t114/t114.ino.uf2` |
| ARM build in the agent's sandbox | `sh firmware/host/sandbox-arm-setup.sh` (once per session, ~2 min; `/tmp` is wiped), then `ARDUINO_CLI=/tmp/armtc/arduino-cli ARDUINO_CONFIG=/tmp/ard/cli.yaml BUILD_OUT=/tmp/ard/build bash firmware/build-t114.sh`. Needs `firmware/.build` in the folder: the BSP and libraries come from it. |
| Flash + console (the user) | `bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2`, double-press Reset. Only the node on USB. Without an argument — console only. Exit — Ctrl+]. |
| Mac: rnsd with A7BB for Sideband | `.venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodem<A7BB>`, then Sideband |
| Mac: receiving voice from the node | `.venv-rnode/bin/python firmware/host/voice_capture.py --port …` (`--dump`, `--analyse FILE`); files in `firmware/.build/voice/` |
| Mac: a LoRa peer without Sideband | `.venv-rnode/bin/python firmware/host/lora_peer.py --port <A7BB>` |
| `.build` from nothing (CI, clean Linux/macOS) | `sh firmware/host/bootstrap-build.sh` — arduino-cli 1.3.1 (sha256 pinned), BSP at `b69d5fb6`, Arm GCC + CMSIS from the BSP's package index with checksums, same layout as the Mac. Verified on Linux aarch64 (sandbox, 23.12): 44 host tests OK, both builds without warnings. **Not on the Mac's real `.build`** (it refuses a `.build/heltec-sdk` it did not make). |
| Storage eraser | `bash firmware/build-t114.sh --eraser` → `firmware/.build/eraser/eraser.ino.uf2` (`firmware/eraser/eraser.ino`) |
| Installer site | `sh firmware/host/make-site.sh _site` (after both builds) → `web/` + `_site/firmware/{reticulim-t114.uf2, reticulim-t114-eraser.uf2, .hex, manifest.json, SHA256SUMS, NOTICE.txt}` |
| GitHub | `.github/workflows/firmware.yml`: on push to `main` — bootstrap, fetch-deps, host tests, both builds, warning check, Pages deploy (https://miramax777.github.io/Reticulum_Watch_Node_Mesh_Node_T114/); tag `v*` — GitHub release. Pages source must be "GitHub Actions" in the repository settings. |

- **Never suggest an `until ls /dev/cu.usbmodem*` loop:** it catches the UF2 bootloader's own port. Only `t114-console.sh`.
- Optimisation `-Os` (`T114_OPT=-Ofast` restores the old one). The application currently ends at **0xB7C00** (sandbox); on the Mac the image is smaller (0xB2600 vs 0xB6200 for the same code) — not an error. Limit: the application must end below **0xDE000** (the 52 KB ring log follows, 0xDE000–0xEB000, `t114.ld`).

## 5. How the firmware is organised (`firmware/t114/`)

**FreeRTOS tasks:**
- the Arduino loop task — 4 KB stack, no heavy work here: commands, BLE, screen, GPS, events;
- init — 8 KB, at boot;
- **RNS** — 24 KB: Reticulum, LXMF, the senders, voice transcoding in 40 ms slices;
- radio — 3 KB, owns the SX1262.

The heap is capped below the fault record at 0x2003C000 (`--wrap=_sbrk`).

| Modules | What they do |
| --- | --- |
| `t114.ino`, `node.cpp/.h` | Boot, stages, safe mode, all commands (`run()`), BLE polling (`pollBle`), `!` events, voice messages in chats (`voiceTo`, `voiceDeliveryPoll`, `VoiceFates`) |
| `console.cpp/.h` | Line assembly, outgoing queue (`PUT/GET/…`), inbox (`LIST/READ/PART/DONE`), contacts, blocking. No Arduino, tested on the host. |
| `nus_link.cpp/.h` | Level-4 NUS, numeric comparison via USER, MTU 247 + DLE, 8 KB RX ring, 20-byte TX notifications, write statistics (`# VOICE BLE …`) |
| `rns_node.cpp/.h`, `rns_lora.cpp`, `rnode_frame.cpp`, `radio.cpp`, `radio_settings.cpp` | The Reticulum task, the LoRa interface with RNode framing (seq in the upper nibble, FLAG_SPLIT bit 0), radio, settings with EU rules |
| `lxmf_message.cpp`, `lxmf_receive.cpp`, `lxmf_send.cpp`, `lxmf_link_send.cpp`, `lxmf_service.cpp`, `lxmf_data.cpp`, `lxmf_contacts.cpp` | LXMF: parsing and packing (as LXMF 1.3.1); receiving (signature check, storing, then the proof); opportunistic sending with retries; sending over link/resource (voice); serving link connections |
| `store.cpp`, `ring.cpp`, `ring_flash.cpp`, `inbox.cpp`, `contacts.cpp`, `blocklist.cpp` | The outgoing queue (16 records of 192 bytes) and the ring log in internal flash (inbox messages whole up to 4024 bytes, contacts, settings), safe against power loss |
| `heard.cpp`, `positions.cpp`, `telemetry*.cpp`, `beacon.cpp`, `gps.cpp`, `nmea.cpp` | Announces, positions of others (Sideband FIELD_TELEMETRY), own telemetry, GPS beacon, GPS |
| `screen.cpp`, `ui_logic.cpp`, `ui_settings.cpp`, `font_cyr.cpp`, `battery*.cpp` | Screen, button, LED, Cyrillic font, battery |
| `voice.cpp/.h` | Receiving the file from the watch (text, windows, stream, `TO`), CRC, `voiceTarget`, `VoiceFates`, the LXMF FIELD_AUDIO field |
| `voice_dsp.cpp`, `voice_transcode.cpp`, `voice_node.cpp` | Opus → Codec2 2400 transcoding with filter chain E in the RNS task |
| `codecs/`, `build-codecs.sh` | Opus v1.5.2 (fixed point) and Codec2 1.2.0 — the precompiled `ReticulimCodecs` library (arduino-cli has no per-library defines), own CMSIS FFT for 512 points only |
| `host/` | C++ host tests (`*_test.cpp`), benches against Python RNS/LXMF (`rns_pipe_node.cpp` + `check_*.py`), Mac tools |

## 6. Pitfalls (found by experience)

**Build and platform**
- microReticulum needs C++17, exceptions and the full newlib. `-frtti` breaks the core (HardwareSerial typeinfo).
- Heltec's `platform.txt` builds with `-Ofast`: `isnan()` folds to false. Check NaN by bits (`lxmf_receive.h`).
- Heavy work (crypto, printf, microReticulum) must not run in the 4 KB loop task: in November it corrupted the heap.
- Key generation fails while the SoftDevice is enabled: the queue is opened after `Bluefruit.begin()`.
- X25519 in microReticulum does not clamp: the key is clamped before `Identity::load_private_key`, otherwise the address will not match Python RNS.
- The RNG of Crypto 0.4.0 has no nRF52 noise source — the attermann fork with `sd_rand` is used.
- The ring is written through `sd_flash_write` with `-Wl,--wrap=flash_nrf5x_event_cb`.
- LED: the Heltec variant treats P1.03 as active high — wrong. InternalFS's `flash_cache_flush` toggles it on every write, so `ledPoll` restores the level once a second.
- The generic CMSIS FFT init (`arm_rfft_fast_init_f32`) pulls in +128 KB of tables — own `codec2_fft_cmsis.c` for 512 points only.
- The host codec library is built per system (`.build/host/codecs-<OS>-<arch>`), otherwise the Mac and the sandbox overwrite each other's `.a`.
- `#pragma GCC optimize` only under `#if defined(__GNUC__) && !defined(__clang__)`: clang on the Mac fails with `-Werror`.

**BLE (Bluefruit + Bip 6)**
- `BANDWIDTH_MAX` before `Bluefruit.begin()` works (MTU 247, 3 notification buffers).
- One notification write waits at most 100 ms for a buffer (`hvn_qsize`), so `bleWrite` retries a piece for up to 3 s (a reply was lost once).
- The TX characteristic has max_len 20: notifications are 20 bytes.
- The Bip 6 keeps a 40 ms interval; asking for 15 ms only stalls the link — removed.
- The Bip 6 writes either Write Requests or Write Commands, but only one write at a time (it drops a second one).
- The watch completes a fresh pairing only as the first one after its own reboot — do not change the node for it (about 15 node variants in November achieved nothing).

**Reticulum / LXMF / Sideband**
- The node has no clock of its own: the time comes from `TIME` from the watch or the first GPS fix (followed by a repeated announce). Without a time, announces carrying "time since boot" are dropped by receivers.
- RNS 1.6.1 appends an 18-byte stamp (marker 0xC1) to the announce app_data: it is cut off. Our announces without a stamp are accepted while `STAMPS_ENFORCED` is off (a future risk).
- Sideband goes through `rnsd` on the Mac. `sideband_rnsd.py` is mandatory: it takes the rpc_key from `~/.reticulum`, otherwise RPC breaks ("digest received was wrong") and the node's messages show as "unverified" in Sideband.
- An `rnsd` stopped with Ctrl+Z keeps holding the port and the shared instance 37428 — Ctrl+C only. `sideband_rnsd.py` and `lora_peer.py` check this themselves.
- `rnsd` forgets the path to a local client when it reconnects: the sender requests the path again from the second try.
- DIRECT: a link is opened only with a known path; a new path during a pause → a try at once; after "no link" the path is dropped; 10 minutes without a path → give up (`pathWaitMs`).
- Resources without compression: there is no bz2 on the node, and LXMF does not compress for a recipient whose announce does not promise compression.
- Blocking is full silence: not even proofs go out. Needs the patch `patches/microReticulum-withhold-proof.patch`, applied by `fetch-deps.sh`.
- Fields-only messages (telemetry, commands, voice) are proved by the node but not put into the inbox.
- Sideband plays Codec2 only if it has codec2. The Sideband map takes telemetry not older than 90 days.

**Voice**
- The watch's recording: opus_demo framing `[length BE32][final range BE32][packet]`. The range field is real (it matches `OPUS_GET_FINAL_RANGE`).
- The watch's recorder did not truncate the old file: the tail of an earlier recording was mistaken for "a packet without a header". The watch now deletes the file. The parser is robust against glitches (looks for the next header, `# VOICE FRAMING …` on USB).
- **Filter chain E is final** (the user's choice: "robotic but clear", intelligibility matters more than naturalness):
  - HPF 300 Hz ×2, LPF 3000 Hz, +7 dB at 2.5 kHz, −3 dB at 500 Hz;
  - gate;
  - a dynaudnorm-like normaliser;
  - compressor;
  - limiter 0.5 after the half-band filter at 8 kHz;
  - Codec2 2400.
  Do not change it. On the host it matches the ffmpeg variant E within ~1 dB.
- Heap during transcoding: Opus 18.5 KB + Codec2 12.1 KB + transcoder 7 KB (`VoiceCodecHeap` 48 KB). The file is held in the heap up to 48 KB.

## 7. State on 23.12

**Verified on the board:**
- steps 1–3 (storage, BLE level 4, Reticulum, LoRa, LXMF both ways, DIRECT, Sideband both ways);
- ring log, contacts, radio settings, screen;
- battery, blocking, LED, GPS, telemetry on the Sideband map;
- announces, events, beacon, positions and `ASKLOC`;
- voice: `VOICETEST`, transcoding with `VOICESEND`. 10 s are transcoded in 10.7 s, "very intelligible";
- BLE speed: 26 KB of voice in 15.2 s — Write Commands one at a time, 140 ms per write.

**Voice messages in chats** (`VOICE BIN … TO`, `!NDLV`, `VOICESTATE`) — verified 22.12 with watch 0.12.0: reached Sideband, "Retry" works.

The latest build ends at 0xB7C00 and is on the user's board.

**Browser installer, CI, eraser** (coded 23.12, plan `docs/test-plans/TEST-PLAN-web-installer.md`, not yet run): the user wants all three install ways from the browser, offered side by side, and a mandatory question before the firmware (what is on the node now: Reticulim update → install directly; anything else, including a new board — they usually ship with Meshtastic — → eraser first). Done now: A "Download and copy" and B "Write to the node" (File System Access API, checks `INFO_UF2.TXT` Board-ID `HT-n5262` + `SoftDevice: S140 6.1.1` and the file's SHA-256), a Web Serial console at 115200 in step 6. **C** (one click: 1200-baud touch → `enterSerialDfu()` in `Adafruit_USBD_CDC.cpp`, then the adafruit-nrfutil serial DFU protocol in JS with a genpkg zip) **only after a board test**: it is not known whether the bootloader's serial DFU writes single-bank or could touch 0xDE000+ (ring, queue). Why an eraser app and not a data-only UF2: the Adafruit bootloader writes UF2 blocks only inside `USER_FLASH_START..USER_FLASH_END`, which excludes InternalFS (`ghostfat.c` `in_app_space`); it takes blocks whatever the file name (so Chrome's `.crswap` temp file still flashes). Why the eraser is needed: `Store::open` fails on non-blank queue pages without a valid snapshot → `ERR STORAGE`; foreign `GPREGRET2` values can start one safe-mode boot.

**Open questions:**
- On 22.12 the user reported: after Sideband was restarted the node saw neither its announce nor "Query Network For Keys". Suspicion: `rnsd` was not running, or Sideband started its own instance without A7BB. The requested checks (`ps`, `rnstatus`, `RADIO` rx, `ANNOUNCE`) were never answered.
- The proposal to replace the beacon's 10-second proof wait with a short receive window was left unanswered.
- The user plans to solder an external SPI NOR W25Q128 (16 MB) for the log, inbox, contacts and media. Design storage with it in mind: the current limits are placeholders. The MX25R1635F on the T114 is only a footprint, most likely not populated.

## 8. Next (proposed 22.12, awaiting the user's decision)

1. **The reverse audio path node → watch.** It serves two tasks at once:
   - the user's own voice message sounds quiet on the watch: the watch plays the raw recording, speech at −32 dBFS, while the recipient hears the processed one at −20.8 dBFS;
   - incoming voice messages from Sideband do not reach the watch.
   
   On the node side:
   - store incoming FIELD_AUDIO (fields-only messages are not stored now; Codec2 2400 voice is 6 bytes per 20 ms, ~3 KB per 10 s);
   - Codec2 → PCM → MP3 (the watch plays MP3 at 8–32 kHz, verified; candidate: shine, fixed point);
   - sending the file to the watch: the TX path is 20-byte notifications now; it needs a 244-byte TX characteristic and several notification buffers.
   
   Design the protocol together with the watch chat, by the rule in `docs/PROTOCOL.md`.
2. **Transcoding while receiving:** hide the ~10 s of transcoding inside the 15 s transfer. The protocol does not change.
2a. **Installer way C** (one click over USB serial DFU) after `TEST-PLAN-web-installer.md` passes; first a board test of serial DFU with `adafruit-nrfutil dfu serial --singlebank` that the ring and queue survive. A firmware version (date + commit) visible over USB would also help users; a new command `VERSION` would be a protocol change (note for the watch chat).
3. Later: files and pictures (2 MB ceiling; over LoRa at 1 % airtime that is ~15–20 KB per hour); external flash.

## 9. How to work with the user

- The user builds, flashes, runs programs on the Mac and tests on the watch himself, and sends logs. He is not a BLE or embedded specialist: exact steps are needed.
- **Every change that has to be tested on the board gets a plan** `docs/test-plans/TEST-PLAN-<what>.md`, **in English**, handed over as a file (present_files), not as text in the chat. Watch UI labels are quoted in English as in the app's English language table. The plan is laid out like the earlier ones:
  - at the top: what we test, what is needed and what must be running;
  - windows: **window 1** — node console, **window 2** — `rnsd`/`lora_peer`, **window 3** — build and checks, plus "Watch" and "Sideband";
  - numbered steps: first where, then the exact command in a code block, then "Expected: …";
  - at the end "Wrap-up" (close Sideband, Ctrl+C in window 2, Ctrl+] in window 1, then in window 3 `ps aux | grep -E "rnsd|[Ss]ideband|lora_peer|voice_capture" | grep -v grep` — empty) and "What to send back".
- **No example values:** the user pastes them as they are (that is how `TIME` from an example, `SEND <SB>`, `BEACON ADD SB` went out in December). Give real addresses (section 2) or a command that produces the value itself (`echo "TIME $(date +%s)"`).
- Describe the expected result in words: "the reply to `RNS` contains the word RUNNING". A bare word in a code block will be typed as a command.
- A space between `--port` and the port, the whole command. For any script on the node's port: "exit with Ctrl+C (not Ctrl+] and not Ctrl+Z)". `ps aux` only in window 3 and after leaving miniterm.
- If the watch takes part in a test: installing a new version is the watch chat's job. The node plan states which watch version is needed. Before installing — "Exit" in the app; after — a full watch reboot.
- The user sometimes types in the English layout: "Lf" = "Да" ("Yes").
- **Do not go in circles:** do not propose a similar variant without new information; every experiment answers a specific question. The security goal is standard pairing with MITM (level 4); do not present Just Works or home-made cryptography as a solution.
- Product decisions belong to the user: ask at a fork, act when the task is clear.

## 10. Agent environment

- The Linux sandbox (aarch64, no sudo) sees only the connected folders. The toolchain in `firmware/.build` is for macOS; in the sandbox the build goes through `sandbox-arm-setup.sh`.
- The watch code is in another repository. If it is needed for the protocol, ask the user to connect `~/IdeaProjects/Reticulum_Watch_ZephOS` and only read it.
- Git only as `git --no-optional-locks …`: a plain `git status` in a connected folder once left `.git/index.lock` behind.
- **Existing files only by editing (Edit):** in November a whole-file overwrite destroyed `firmware/README.md`; it was restored from fragments.
- Downloaded files and archives are untrusted: a separate empty folder, Python with `-I`.
- The user's `~/.codex/AGENTS.md` is for Codex, not for us.
- If WebFetch cannot open a site, do not work around it by other means.
