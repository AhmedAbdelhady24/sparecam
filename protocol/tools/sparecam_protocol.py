"""Reference encoder and decoder for the SpareCam stream protocol.

The golden fixture and the Kotlin, C#, and Swift implementations follow this file.
"""

from __future__ import annotations

import json
import struct
from dataclasses import dataclass
from typing import Any


HELLO = 1
VIDEO = 2
AUDIO = 3
CONTROL = 4
PING = 5
PONG = 6
PAIR_REJECT = 7

MAGIC = 0x4D435053
FRAME_BUS_BYTES = 4 * 1024 * 1024


def frame(msg_type: int, payload: bytes = b"") -> bytes:
    rest = bytes([msg_type]) + payload
    if len(rest) > 8_000_000:
        raise ValueError("payload too large")
    return struct.pack("<I", len(rest)) + rest


def encode_hello_desktop(name: str, pairing: str, version: int = 1) -> bytes:
    payload = _obj(
        [
            ("role", "desktop"),
            ("name", name),
            ("version", version),
            ("pairing", pairing),
        ]
    )
    return frame(HELLO, payload)


def encode_hello_phone(
    name: str,
    width: int,
    height: int,
    fps: int,
    audio: bool,
    version: int = 1,
) -> bytes:
    payload = _obj(
        [
            ("role", "phone"),
            ("name", name),
            ("version", version),
            ("width", width),
            ("height", height),
            ("fps", fps),
            ("audio", audio),
        ]
    )
    return frame(HELLO, payload)


def encode_control(
    facing: str,
    torch: bool,
    zoom: float,
    ev: float,
    wb: str,
    preset: str,
    width: int,
    height: int,
    fps: int,
    jpeg_quality: int,
    mic: bool,
    buffer: str,
    rotation: int = 0,
    mirror: bool = False,
    desk_view: bool = False,
    desk_preset: str = "custom",
    desk_x0: float = 0.0,
    desk_y0: float = 0.0,
    desk_x1: float = 1.0,
    desk_y1: float = 0.0,
    desk_x2: float = 1.0,
    desk_y2: float = 1.0,
    desk_x3: float = 0.0,
    desk_y3: float = 1.0,
    desk_fallback: bool = False,
) -> bytes:
    payload = _obj(
        [
            ("type", "set"),
            ("facing", facing),
            ("torch", torch),
            ("rotation", rotation),
            ("zoom", zoom),
            ("ev", ev),
            ("wb", wb),
            ("preset", preset),
            ("width", width),
            ("height", height),
            ("fps", fps),
            ("jpegQuality", jpeg_quality),
            ("mic", mic),
            ("buffer", buffer),
            ("mirror", mirror),
            ("deskView", desk_view),
            ("deskPreset", desk_preset),
            ("deskX0", desk_x0),
            ("deskY0", desk_y0),
            ("deskX1", desk_x1),
            ("deskY1", desk_y1),
            ("deskX2", desk_x2),
            ("deskY2", desk_y2),
            ("deskX3", desk_x3),
            ("deskY3", desk_y3),
            ("deskFallback", desk_fallback),
        ]
    )
    return frame(CONTROL, payload)


def encode_video(pts_us: int, width: int, height: int, jpeg: bytes) -> bytes:
    payload = struct.pack("<QHH", pts_us, width, height) + jpeg
    return frame(VIDEO, payload)


def encode_audio(pts_us: int, sample_rate: int, channels: int, pcm: bytes) -> bytes:
    payload = struct.pack("<QIH", pts_us, sample_rate, channels) + pcm
    return frame(AUDIO, payload)


def encode_ping() -> bytes:
    return frame(PING)


def encode_pong() -> bytes:
    return frame(PONG)


def encode_pair_reject(reason: str) -> bytes:
    return frame(PAIR_REJECT, _obj([("reason", reason)]))


def encode_beacon(name: str, port: int, device_id: str, version: int = 1) -> bytes:
    return _obj(
        [
            ("app", "sparecam"),
            ("v", version),
            ("name", name),
            ("port", port),
            ("id", device_id),
        ]
    )


@dataclass
class Message:
    msg_type: int
    payload: bytes

    def json_obj(self) -> dict[str, Any]:
        return json.loads(self.payload.decode("utf-8"))

    def video(self) -> tuple[int, int, int, bytes]:
        pts, width, height = struct.unpack_from("<QHH", self.payload)
        return pts, width, height, self.payload[12:]

    def audio(self) -> tuple[int, int, int, bytes]:
        pts, rate, channels = struct.unpack_from("<QIH", self.payload)
        return pts, rate, channels, self.payload[14:]


def decode_all(blob: bytes) -> list[Message]:
    messages: list[Message] = []
    offset = 0
    while offset < len(blob):
        if offset + 4 > len(blob):
            raise ValueError("truncated length")
        (length,) = struct.unpack_from("<I", blob, offset)
        offset += 4
        if length < 1 or length > 8_000_000:
            raise ValueError(f"bad length {length}")
        if offset + length > len(blob):
            raise ValueError("truncated body")
        body = blob[offset : offset + length]
        offset += length
        messages.append(Message(body[0], body[1:]))
    return messages


def golden_bytes() -> bytes:
    jpeg = bytes([0xFF, 0xD8, 0xFF, 0xD9])
    pcm = struct.pack("<hh", 0, 32767)
    parts = [
        encode_hello_desktop("SpareCam", "123456"),
        encode_hello_phone("Pixel", 1280, 720, 24, True),
        encode_control(
            "back",
            False,
            1.0,
            0.0,
            "auto",
            "balanced",
            1280,
            720,
            24,
            60,
            True,
            "latest",
        ),
        encode_video(1_000_000, 640, 480, jpeg),
        encode_audio(2_000_000, 48000, 1, pcm),
        encode_ping(),
        encode_pong(),
        encode_pair_reject("bad-code"),
    ]
    return b"".join(parts)


def _obj(fields: list[tuple[str, Any]]) -> bytes:
    return json.dumps(_ordered(fields), separators=(",", ":"), ensure_ascii=False).encode("utf-8")


def _ordered(fields: list[tuple[str, Any]]) -> dict[str, Any]:
    out: dict[str, Any] = {}
    for key, value in fields:
        if isinstance(value, float):
            tenths = int(round(value * 10))
            sign = "-" if tenths < 0 else ""
            absolute = abs(tenths)
            # Keep one decimal so 1 and 0 stay 1.0 and 0.0 on the wire.
            out[key] = json.loads(f"{sign}{absolute // 10}.{absolute % 10}")
        else:
            out[key] = value
    return out
