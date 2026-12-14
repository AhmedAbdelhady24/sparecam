"""Write protocol/fixtures/golden.bin from the reference encoder."""

from pathlib import Path

from sparecam_protocol import decode_all, golden_bytes


def main() -> None:
    blob = golden_bytes()
    messages = decode_all(blob)
    if len(messages) != 8:
        raise SystemExit(f"expected 8 messages, got {len(messages)}")
    out = Path(__file__).resolve().parents[1] / "fixtures" / "golden.bin"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(blob)
    print(f"wrote {out} ({len(blob)} bytes)")


if __name__ == "__main__":
    main()
