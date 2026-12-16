"""Fail if protocol/fixtures/golden.bin drifts from the reference encoder."""

from pathlib import Path

from sparecam_protocol import AUDIO, CONTROL, HELLO, PAIR_REJECT, PING, PONG, VIDEO, decode_all, golden_bytes


def main() -> None:
    path = Path(__file__).resolve().parents[1] / "fixtures" / "golden.bin"
    blob = path.read_bytes()
    if blob != golden_bytes():
        raise SystemExit("golden.bin does not match sparecam_protocol.golden_bytes()")
    messages = decode_all(blob)
    desktop = messages[0].json_obj()
    phone = messages[1].json_obj()
    control = messages[2].json_obj()
    pts, width, height, jpeg = messages[3].video()
    apts, rate, channels, pcm = messages[4].audio()
    assert messages[0].msg_type == HELLO and desktop["pairing"] == "123456"
    assert messages[1].msg_type == HELLO and phone == {
        "role": "phone",
        "name": "Pixel",
        "version": 1,
        "width": 1280,
        "height": 720,
        "fps": 24,
        "audio": True,
    }
    assert messages[2].msg_type == CONTROL
    assert control["facing"] == "back" and control["zoom"] == 1.0 and control["ev"] == 0.0
    assert control["buffer"] == "latest" and control["jpegQuality"] == 60 and control["mic"] is True
    assert control["mirror"] is False
    assert control["deskView"] is False and control["deskPreset"] == "custom"
    assert control["deskX0"] == 0.0 and control["deskY0"] == 0.0
    assert control["deskX1"] == 1.0 and control["deskY1"] == 0.0
    assert control["deskX2"] == 1.0 and control["deskY2"] == 1.0
    assert control["deskX3"] == 0.0 and control["deskY3"] == 1.0
    assert control["deskFallback"] is False
    assert messages[3].msg_type == VIDEO
    assert (pts, width, height, jpeg) == (1_000_000, 640, 480, bytes([0xFF, 0xD8, 0xFF, 0xD9]))
    assert messages[4].msg_type == AUDIO
    assert (apts, rate, channels, pcm) == (2_000_000, 48000, 1, b"\x00\x00\xff\x7f")
    assert messages[5].msg_type == PING and messages[5].payload == b""
    assert messages[6].msg_type == PONG and messages[6].payload == b""
    assert messages[7].msg_type == PAIR_REJECT and messages[7].json_obj()["reason"] == "bad-code"
    print("golden.bin matches the reference protocol")


if __name__ == "__main__":
    main()
