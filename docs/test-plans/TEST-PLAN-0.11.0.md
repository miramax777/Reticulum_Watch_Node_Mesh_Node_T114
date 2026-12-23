# Test plan: firmware of 22 Dec + Reticulim Watch 0.11.0 — faster over Bluetooth

What we test:
1. The node offers the watch a large packet (MTU 247) and logs what the watch agreed to.
2. Watch: "Test Bluetooth" finds which writes (20…244 bytes) reach the node intact.
3. Voice goes to the node in binary form, noticeably faster than in 0.10.2.
4. Normal operation (chats, sync) is not broken by the large writes.

Needed: the node and the watch. A7BB, `rnsd` and Sideband are not needed.

Windows:
- **window 1** — the node console; while the voice is being sent, the file receiving program;
- **window 3** — build and installation.

Working directory: the project root. Stop programs only with **Ctrl+C**; leave the node console with **Ctrl+]**.

## A. Firmware

**A1.** Only the node is connected over USB. **Window 3:**
```
bash firmware/build-t114.sh
```
Expected:
- no `warning` at all;
- at the end `OK: … app range [0x26000, …)`. In the sandbox it was 0xB6D00, 2317 blocks; on the Mac it is usually a little smaller.

**A2. Window 1.**
```
bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2
```
Expected: the line `BOOT ready ble=1 …`. **If it shows `ble=0`**, do not go on; send this line: it means the SoftDevice did not have enough memory for the large packet.

Note the port from the first line `--- Miniterm on /dev/cu.usbmodem…`.

## B. Watch: installation

**B1.** If the app is open on the watch in the scheduled-check mode, leave it with "Exit". **Phone:** Bluetooth on. **Window 3:** `cd watch && npm run preview:app`, QR in Zepp, install. **Phone:** Bluetooth off, **window 3:** `cd ..`.

**B2. Watch:** fully restart the watch: hold the bottom button for 5 s → "Restart". Open Reticulim Watch and wait for "Online".

**B3. Window 1:** right after the watch connects. Expected:
- `# BLE CONNECTED interval_x1.25ms=…`: the interval the watch chose (×1.25 ms);
- after `# BLE SEC_UPDATE level=4 …`: `# BLE LINK asked: mtu 247 sent, data length sent`;
- then, if the watch agreed, the lines `# BLE LINK mtu answered by the watch=…` and/or `# BLE LINK data_length=…`.

Send all `# BLE` lines from `CONNECTED` to `COMMAND INFO`.

**B4. Window 1:**
```
BLE
```
Expected: the reply to `BLE` contains `connected=1` and `mtu=`. Send the whole reply.

## C. Bluetooth test on the watch

**C1. Watch:** gear → "Voice: test" → scroll down to "Bluetooth" → "Test Bluetooth".

Expected: after a few seconds the line `MTU …, interval … ms; 20 ✓ · 60 ✓ · …; from now on … bytes`.
- If the MTU is 23, there will be only `20 ✓`, and 20-byte writes from then on. That is a result too.
- ✗ at some size means that such a write did not arrive intact.

Write down this line.

**C2. Window 1:** during the test the lines `# BLE COMMAND BLETEST xxxx…` show up, each whole on a single line.

## D. Voice in binary form

**D1. Window 1:** Ctrl+], then (the port is from A2; a space between `--port` and the port):
```
.venv-rnode/bin/python firmware/host/voice_capture.py --port /dev/cu.usbmodem<node port>
```
Expected: `listening on …`.

**D2. Watch:** "Record (up to 10 s)", 8–10 seconds of speech → "Send to the node".

Expected:
- **watch:** `Sent … bytes in … s: … KB/s, CRC … · binary, … bytes per write`;
- **window 1:** `# VOICE BEGIN …`, then `OK: saved …`, `# VOICE KEPT …`, `# VOICE READY …`, `OK: the node's Codec2 2400 saved …`.

Send the watch line (time and KB/s) and the `# VOICE READY` line. For comparison: in 0.10.2 a similar recording took about a minute.

**D3. Window 1:** Ctrl+C.

## E. Normal operation

**E1. Window 1:**
```
bash firmware/t114-console.sh
```

**E2. Watch:** go to the app's main screen and open any chat. Expected: the chat opens; the console shows the usual `# BLE COMMAND …` without `ERR`.

**E3. Watch:** gear → "Journal". Expected: the lines `Bluetooth: MTU …`, `Bluetooth: writes of … bytes (MTU …)`, `Voice: sent binary, … bytes per write`. There must be no `Bluetooth: a write failed` line.

**E4. Window 1:**
```
RNS
RING
```
Expected:
- the reply to `RNS` contains the word RUNNING;
- the reply to `RING` contains `flash_errors=0`.

## Wrap-up

1. **Window 1:** Ctrl+] (leave the node console).
2. **Only after that, window 3:**
   ```
   ps aux | grep -E "rnsd|[Ss]ideband|lora_peer|voice_capture" | grep -v grep
   ```
   Expected: empty.

## What to send back

- B3 and B4: the `# BLE` lines and the `BLE` reply.
- C1: the result line of the Bluetooth test.
- D2: the watch line with the speed and the `# VOICE READY` line.
- If something went wrong: the lines with `ERR` from window 1 and the watch journal.
