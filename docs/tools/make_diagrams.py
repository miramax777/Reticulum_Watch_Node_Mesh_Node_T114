#!/usr/bin/env python3
"""Generates docs/img/*.svg. Run: python3 docs/tools/make_diagrams.py"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from svgkit import Svg, sequence  # noqa: E402

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "img")
os.makedirs(OUT, exist_ok=True)


def save(name, svg):
    with open(os.path.join(OUT, name), "w", encoding="utf-8") as f:
        f.write(svg)
    print("wrote", name)


# ---------------------------------------------------------------- 1. system overview
def system_overview():
    s = Svg(1000, 470, "System overview")
    s.text(500, 30, "System overview: watch, node and the Reticulum network", size=18, weight="bold", anchor="middle")
    s.box(30, 70, 250, 190, "Amazfit Bip 6", [
        "watch client 'Reticulim Watch'",
        "(Zepp OS mini app, own repository:",
        " miramax777/Reticulum_Watch_ZephOS)",
        "• chats, positions, node settings",
        "• hold-to-talk voice",
        "• no Reticulum stack on board",
    ], "watch")
    s.box(375, 70, 250, 190, "Heltec T114 node", [
        "nRF52840 + SX1262 (868 MHz)",
        "• microReticulum + LXMF",
        "• outbox queue, inbox ring log",
        "• Opus -> Codec2 transcoder",
        "• GPS, TFT, USER button, LED",
        "• also works as a stand-alone node",
    ], "node")
    s.box(720, 70, 250, 190, "Reticulum network", [
        "LoRa mesh (RNode framing)",
        "• Sideband (phone / desktop)",
        "• other T114 / RNode nodes",
        "• NomadNet / LXMF clients",
        "• transport nodes (rnsd)",
    ], "net")
    s.arrow(280, 150, 375, 150, "", both=True)
    s.text(327, 128, "BLE", size=13, weight="bold", anchor="middle")
    s.text(327, 142, "NUS, L4", size=11, anchor="middle")
    s.arrow(625, 150, 720, 150, "", both=True)
    s.text(672, 128, "LoRa", size=13, weight="bold", anchor="middle")
    s.text(672, 142, "LXMF", size=11, anchor="middle")
    s.box(30, 300, 250, 140, "Link properties (watch <-> node)", [
        "• LE Secure Connections, level 4",
        "• numeric comparison + USER button",
        "• MTU 247, 244-byte writes",
        "• text lines + raw voice stream",
        "• bond survives reboots/reflash",
    ], "plain", size=11)
    s.box(375, 300, 250, 140, "Node responsibilities", [
        "• keeps messages while watch sleeps",
        "• retries delivery, proves receipt",
        "• enforces airtime limit (1 %/h)",
        "• holds the Reticulum identity",
        "• transcodes voice for Sideband",
    ], "plain", size=11)
    s.box(720, 300, 250, 140, "Interoperability", [
        "• Sideband messages both ways",
        "• Telemetry shows on Sideband map",
        "• Voice plays in Sideband (Codec2)",
        "• Opportunistic, link and resource",
        "• Python RNS/LXMF checked on host",
    ], "plain", size=11)
    s.arrow(155, 260, 155, 300, "", color="#888", dash=True)
    s.arrow(500, 260, 500, 300, "", color="#888", dash=True)
    s.arrow(845, 260, 845, 300, "", color="#888", dash=True)
    save("system-overview.svg", s.render())


# ---------------------------------------------------------------- 2. node architecture
def node_architecture():
    s = Svg(1000, 640, "Node firmware architecture")
    s.text(500, 30, "Node firmware architecture (FreeRTOS tasks, modules, flash)", size=18, weight="bold", anchor="middle")
    s.box(30, 60, 300, 230, "loop task (4 KB stack)", [
        "nodePoll() every ~1 ms",
        "• USB console + BLE command parser",
        "• event queue -> '!' lines",
        "• LED, GPS poll, TFT, USER button",
        "• beacon schedule, voice delivery poll",
        "• BLE link poll (MTU, bleFast)",
        "light work only: static buffers",
    ], "node", size=11)
    s.box(350, 60, 300, 230, "rns task (24 KB stack)", [
        "Reticulum::loop() every ~5 ms",
        "• LXMF receive: packet / link / resource",
        "• LxmfSender (opportunistic outbox)",
        "• BeaconSender, LxmfLinkSender (voice)",
        "• announce, path requests, clock",
        "• voiceNodePoll(): Opus->Codec2",
        "  in 40 ms slices (~10 KB stack)",
    ], "node", size=11)
    s.box(670, 60, 300, 110, "radio task (3 KB, prio normal)", [
        "SX1262 via RadioLib, continuous RX",
        "• TX requests, airtime budget",
        "• RNode framing (split > 254 B)",
    ], "node", size=11)
    s.box(670, 180, 300, 110, "init task (8 KB, one-shot)", [
        "Bluefruit begin, queue open, keygen",
        "• ring mount, settings, BLE, screen",
        "• starts rns task, then deletes itself",
    ], "node", size=11)
    s.box(30, 320, 300, 130, "Interfaces", [
        "BLE NUS peripheral (S140 SoftDevice)",
        "USB CDC console (same parser)",
        "ST7789 TFT 240x135, USER button",
        "L76K GPS (UART, VEXT switched)",
    ], "plain", size=11)
    s.box(350, 320, 300, 130, "Libraries", [
        "microReticulum + patches (withhold proof)",
        "RadioLib 7.8.1, Crypto fork (nRF TRNG)",
        "Opus 1.5.2 (decoder), Codec2 1.2.0 (2400)",
        "ArduinoJson, MsgPack, microStore",
    ], "plain", size=11)
    s.box(670, 320, 300, 130, "Safety nets", [
        "fault record at 0x2003C000 (survives reset)",
        "GPREGRET2 boot stage -> safe mode",
        "terminate handler -> record + reset",
        "SoftDevice flash API only (no raw NVMC)",
    ], "warn", size=11)
    # flash map
    s.text(500, 485, "Flash map (nRF52840, 1 MB)", size=14, weight="bold", anchor="middle")
    segs = [("MBR + S140", 0x26000, "#d9d9d9"), ("Application (-Os, ~0xB7C00 end)", 0xDE000 - 0x26000, "#bcd2f7"),
            ("Ring log 52 KB", 0xEB000 - 0xDE000, "#ffd9a0"), ("Queue", 0xED000 - 0xEB000, "#ffb870"),
            ("InternalFS", 0xF4000 - 0xED000, "#cfe9d4"), ("Boot", 0x100000 - 0xF4000, "#d9d9d9")]
    total = 0x100000
    x = 30
    W = 940
    for name, size, col in segs:
        w = max(18, W * size / total)
        s.add(f'<rect x="{x}" y="500" width="{w}" height="46" fill="{col}" stroke="#555"/>')
        x += w
    s.text(30 + 940 * 0x13000 / total, 528, "MBR+SD", size=10, anchor="middle")
    s.text(30 + 940 * (0x26000 + 0xB8000 / 2) / total, 528, "Application 0x26000 - 0xDE000", size=12, anchor="middle")
    s.text(30 + 940 * (0xDE000 + 0xD000 / 2) / total, 518, "Ring", size=10, anchor="middle")
    s.text(30 + 940 * (0xDE000 + 0xD000 / 2) / total, 531, "52 KB", size=10, anchor="middle")
    for xo, lab, yy in ((0xEC000, "Queue 0xEB000 (8 KB)", 562), (0xF0A00, "Bonds / InternalFS 0xED000", 576), (0xFA000, "Bootloader 0xF4000", 590)):
        px = 30 + 940 * xo / total
        s.line(px, 546, px, yy - 11, color="#888", dash=False, width=1)
        s.text(px, yy, lab, size=10, anchor="end")
    s.text(30, 612, "Ring log holds inbox messages, contacts, blocklist and settings (config kinds 1-5). Queue holds identity key + 16 outgoing records.",
           size=11, fill="#555")
    save("node-architecture.svg", s.render())


# ---------------------------------------------------------------- 3. text send sequence
def seq_send():
    actors = ["Watch app", "Node (console)", "Node (RNS task)", "LoRa", "Recipient (Sideband)"]
    kinds = ["watch", "node", "node", "net", "net"]
    steps = [
        ("msg", "Watch app", "Node (console)", "PUT <id> <dest> <hex text>"),
        ("msg", "Node (console)", "Watch app", "ACK STORED <id>", True),
        ("note", "Node (console)", "outbox record (flash queue, <=192 B)"),
        ("msg", "Node (console)", "Node (RNS task)", "poll 1/s"),
        ("note", "Node (RNS task)", "needs clock + path (else path request)"),
        ("msg", "Node (RNS task)", "LoRa", "LXMF opportunistic packet (signed)"),
        ("msg", "LoRa", "Recipient (Sideband)", "air time ~0.3 s"),
        ("msg", "Recipient (Sideband)", "LoRa", "proof of delivery", True),
        ("msg", "LoRa", "Node (RNS task)", "", True),
        ("msg", "Node (RNS task)", "Node (console)", "mark delivered"),
        ("msg", "Node (console)", "Watch app", "!DLV <id>   (event)", True),
        ("sep", "no proof within 30 s: retry after 30 s, 1 min, 2 min ... up to 15 min, same message hash"),
    ]
    save("seq-send-text.svg", sequence("Sending a text message (opportunistic LXMF)", actors, steps, width=1100, actor_kinds=kinds, actor_w=170))


# ---------------------------------------------------------------- 4. receive sequence
def seq_receive():
    actors = ["Sender (Sideband)", "LoRa", "Node (RNS task)", "Node ring log", "Watch app"]
    kinds = ["net", "net", "node", "store", "watch"]
    steps = [
        ("msg", "Sender (Sideband)", "LoRa", "LXMF packet / link packet / resource"),
        ("msg", "LoRa", "Node (RNS task)", "received"),
        ("note", "Node (RNS task)", "blocked? drop silently (no proof)"),
        ("note", "Node (RNS task)", "check signature (known key)"),
        ("msg", "Node (RNS task)", "Node ring log", "store (<=4024 B text)"),
        ("msg", "Node (RNS task)", "LoRa", "proof (after storing)", True),
        ("msg", "Node (RNS task)", "Watch app", "!MSG <id> <source>  (if watch online)", True),
        ("msg", "Watch app", "Node ring log", "LIST / READ <id> / PART <id> <off>"),
        ("msg", "Node ring log", "Watch app", "MSG <id> ... hex text", True),
        ("note", "Watch app", "store chat on watch, show card/vibrate"),
        ("msg", "Watch app", "Node ring log", "DONE <id>  (frees space)"),
        ("sep", "watch asleep: message waits in the ring log (52 KB) and the LED blinks; sync happens at next connect"),
    ]
    save("seq-receive.svg", sequence("Receiving a message and syncing it to the watch", actors, steps, width=1100, actor_kinds=kinds, actor_w=170))


# ---------------------------------------------------------------- 5. voice
def voice_pipeline():
    s = Svg(1000, 520, "Voice message pipeline")
    s.text(500, 30, "Voice message pipeline: watch -> node -> Sideband", size=18, weight="bold", anchor="middle")
    x = 20
    boxes = [
        ("Watch recorder", ["hold 'Reply' 0.5 s", "Opus, 16 kHz mono", "SILK WB, 20 ms packets", "max 10 s, min 1 s", "~26 KB for 10 s"], "watch"),
        ("BLE upload", ["VOICE BIN <size>", " <crc> TO <dest> <id>", "raw 244-byte Write", "Commands, one in flight", "CRC checked once at end"], "plain"),
        ("Node: decode", ["parse opus_demo frames", "resync lost headers", "libopus fixed point", "-> 16 kHz PCM"], "node"),
        ("Node: chain E", ["300-3000 Hz band", "gate + compressor", "normaliser, limiter", "-> 8 kHz (63-tap)", "'clarity first'"], "node"),
        ("Node: Codec2", ["2400 bit/s, 6 B / 20 ms", "10 s -> ~3 KB", "FIELD_AUDIO = [0x08, bin]"], "node"),
    ]
    bw, gap = 172, 20
    for i, (t, ls, k) in enumerate(boxes):
        bx = 20 + i * (bw + gap)
        s.box(bx, 60, bw, 150, t, ls, k, size=11)
        if i:
            s.arrow(bx - gap, 135, bx, 135, "")
    s.box(600, 260, 380, 130, "Delivery over LoRa (DIRECT link)", [
        "link request -> ACTIVE (30 s) -> packet or",
        "uncompressed Resource (3 KB, ~8 s on air)",
        "up to 4 tries, path requests every 30 s",
        "no path for 10 min -> !NDLV <id>",
    ], "net", size=11)
    s.box(310, 260, 260, 130, "Sideband", [
        "receives LXMF with FIELD_AUDIO",
        "decodes Codec2 (libcodec2)",
        "plays the message",
        "proof returns over LoRa",
    ], "net", size=11)
    s.box(20, 260, 260, 130, "Back to the watch", [
        "!DLV <id> / !NDLV <id>",
        "VOICESTATE <id> after reconnect",
        "bubble: queued / sent /",
        "delivered / not delivered + Retry",
    ], "watch", size=11)
    s.arrow(874, 210, 874, 260, "", color="#888")
    s.arrow(600, 325, 570, 325, "")
    s.arrow(310, 325, 280, 325, "", dash=True)
    s.box(20, 420, 960, 80, "Timing measured on the board (10.16 s clip, 22 Dec 2026)", [
        "Opus decode 2.5 s + filters 2.8 s + Codec2 4.3 s + Reticulum 1.1 s = 10.7 s on the node;  BLE upload of 26 KB ~15 s;  resource delivery ~8 s",
        "Not implemented yet: node -> watch audio (Codec2 -> MP3) for loud playback and incoming voice from Sideband",
    ], "plain", size=11)
    save("voice-pipeline.svg", s.render())


# ---------------------------------------------------------------- 6. BLE pairing
def seq_pairing():
    actors = ["User", "Watch (Bip 6)", "Node (T114)", "Node TFT"]
    kinds = ["plain", "watch", "node", "node"]
    steps = [
        ("note", "Watch (Bip 6)", "fully reboot the watch first (once per boot)"),
        ("msg", "User", "Watch (Bip 6)", "Settings > Device pairing > Search"),
        ("msg", "Watch (Bip 6)", "Node (T114)", "scan 'RNode Reticulim', connect"),
        ("msg", "Watch (Bip 6)", "Node (T114)", "SMP: LE Secure Connections, numeric compare"),
        ("msg", "User", "Node (T114)", "short press USER"),
        ("msg", "Node (T114)", "Node TFT", "show 6-digit code"),
        ("msg", "Watch (Bip 6)", "User", "shows the same code, asks Done?", True),
        ("msg", "User", "Watch (Bip 6)", "tap Done"),
        ("msg", "User", "Node (T114)", "hold USER 2 s (confirm)"),
        ("msg", "Node (T114)", "Watch (Bip 6)", "DHKey check, level 4, bond saved both sides", True),
        ("msg", "Watch (Bip 6)", "Node (T114)", "KISS DETECT C0 08 73 C0 -> reply C0 08 46 C0"),
        ("sep", "later: reconnect restores level 4 in ~170 ms without any code (also after reset / reflash / watch reboot)"),
    ]
    save("seq-pairing.svg", sequence("Secure pairing (LE Secure Connections, numeric comparison, level 4)", actors, steps, width=1000, actor_kinds=kinds, actor_w=160))


# ---------------------------------------------------------------- 7. autonomy modes
def autonomy():
    s = Svg(1000, 450, "Node power and the always-on buffer")
    s.text(500, 30, "Node power: an always-on buffer for an occasional watch", size=18, weight="bold", anchor="middle")
    s.box(20, 60, 300, 230, "LoRa side (always on)", [
        "SX1262 in continuous RX",
        "announces, proofs, path answers",
        "outgoing queue retried for hours",
        "  (30 s ... 15 min back-off)",
        "beacon pulses without the watch",
        "airtime budget: 1 % per hour",
        "  (36 s), beacon <= half of it",
    ], "net", size=11)
    s.box(350, 60, 300, 230, "Node (buffer + worker)", [
        "inbox ring log 52 KB in flash",
        "  messages wait while the watch sleeps",
        "events queued only for a connected",
        "  watch; missed ones recovered by sync",
        "transcoding, crypto, retries here",
        "TFT off, LED only for unread messages",
        "GPS off by default (~ +30 mA)",
        "no deep sleep implemented yet",
    ], "node", size=11)
    s.box(680, 60, 300, 230, "Watch client (occasional)", [
        "connects, syncs, disconnects:",
        "  TIME, EVENTS ON, LIST/READ/DONE,",
        "  GET, VOICESTATE",
        "screen off = pause (link closed)",
        "three battery modes, documented in",
        "  the client repository:",
        "  Reticulum_Watch_ZephOS, section 8",
    ], "watch", size=11)
    s.arrow(320, 175, 350, 175, "", both=True)
    s.arrow(650, 175, 680, 175, "", both=True)
    s.box(20, 310, 960, 120, "Node power figures (no lab measurement yet)", [
        "about 9 mA idle (BLE advertising 100 ms, LoRa RX on, TFT and GPS off)  -  datasheet-derived, to be measured",
        "TFT lit: about +11 mA for 10 s after a USER press;  GPS on: about +30 mA;  LED: PWM stopped while dark",
        "tasks wake every 1-5 ms (loop, rns, radio): a tickless idle / sleep mode is a possible future saving",
        "connection interval 40 ms is chosen by the watch; the node no longer asks for 15 ms (it only stalled the link)",
    ], "plain", size=12)
    save("autonomy-modes.svg", s.render())


# ---------------------------------------------------------------- 8. protocol layers
def protocol_layers():
    s = Svg(1000, 330, "Protocol stack")
    s.text(500, 30, "Protocol stack between watch, node and network", size=18, weight="bold", anchor="middle")
    cols = [("Watch app", "watch", ["UI + stores", "text protocol", "lines + raw"]),
            ("BLE (NUS, L4)", "plain", ["20-byte notifies", "244-byte writes", "one write in flight"]),
            ("Node console", "node", ["PUT/LIST/READ/DONE", "CONFIG/SET/TEL/BEACON", "VOICE BIN, events '!'"]),
            ("LXMF", "net", ["message + signature", "fields: telemetry, audio", "proof per message"]),
            ("Reticulum / LoRa", "net", ["packets, links, resources", "RNode framing", "868 MHz SX1262"])]
    for i, (t, k, ls) in enumerate(cols):
        x = 20 + i * 196
        s.box(x, 60, 176, 130, t, ls, k, size=11)
        if i:
            s.arrow(x - 20, 125, x, 125, "", both=True)
    s.text(500, 230, "Everything left of 'LXMF' is private to the watch/node pair (see docs/PROTOCOL.md);", size=12, anchor="middle")
    s.text(500, 250, "everything from 'LXMF' to the right is standard Reticulum and is accepted by Sideband and Python RNS.", size=12, anchor="middle")
    s.text(500, 290, "Airtime of one 275-byte position message = 2 LoRa frames, about 0.5 s at SF7/125 kHz; proof about 0.17 s.", size=11, fill="#555", anchor="middle")
    save("protocol-layers.svg", s.render())


if __name__ == "__main__":
    system_overview()
    node_architecture()
    seq_send()
    seq_receive()
    voice_pipeline()
    seq_pairing()
    autonomy()
    protocol_layers()
