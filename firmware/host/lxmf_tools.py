"""Minimal LXMF message packing with RNS only (no LXMF package needed on the Mac).

Same bytes as LXMF 1.3.1 LXMessage.pack() (checked by host/check_lxmf.py against the real
LXMF when it is installed): payload [timestamp, title, content, fields] as umsgpack,
message hash = SHA-256(destination | source | payload), signature over
destination | source | payload | hash by the source destination, then
destination | source | signature | payload (with the stamp as 5th element if given).
"""
import time

import RNS
from RNS.vendor import umsgpack


def pack_message(destination_hash, source, content, title=b"", fields=None, timestamp=None, stamp=None):
    """source: the sender's lxmf.delivery RNS.Destination (IN, with the private key)."""
    if isinstance(content, str):
        content = content.encode("utf-8")
    if isinstance(title, str):
        title = title.encode("utf-8")
    payload = [time.time() if timestamp is None else timestamp, title, content, {} if fields is None else fields]
    hashed = destination_hash + source.hash + umsgpack.packb(payload)
    message_hash = RNS.Identity.full_hash(hashed)
    signature = source.sign(hashed + message_hash)
    if stamp is not None:
        payload.append(stamp)
    packed = destination_hash + source.hash + signature + umsgpack.packb(payload)
    return packed, message_hash


def unpack_message(packed):
    """LXMessage.unpack_from_bytes() without LXMF: fields, the message hash and the bytes
    the signature covers (a stamp, 5th payload element, is left out of both)."""
    destination, source = packed[:16], packed[16:32]
    signature, payload = packed[32:96], packed[96:]
    items = umsgpack.unpackb(payload)
    stamp = None
    if len(items) > 4:
        stamp = items[4]
        items = items[:4]
        payload = umsgpack.packb(items)
    hashed = destination + source + payload
    message_hash = RNS.Identity.full_hash(hashed)
    return {"destination": destination, "source": source, "signature": signature, "timestamp": items[0],
            "title": items[1], "content": items[2], "fields": items[3], "stamp": stamp,
            "hash": message_hash, "signed": hashed + message_hash}


def verify(message):
    """True/False for a known sender, None if its identity is unknown (no announce heard)."""
    identity = RNS.Identity.recall(message["source"])
    if identity is None:
        return None
    return identity.validate(message["signature"], message["signed"])


def opportunistic_packet(destination, packed):
    """One encrypted packet to the recipient's lxmf.delivery (RNS.Destination OUT):
    LXMRouter leaves out the destination hash, the packet's destination implies it."""
    return RNS.Packet(destination, packed[RNS.Identity.TRUNCATED_HASHLENGTH // 8:])
