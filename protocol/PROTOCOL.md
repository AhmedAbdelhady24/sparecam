# SpareCam stream protocol

Version 1. The phone is the TCP server. The desktop connects, then both sides exchange length-prefixed messages. This is a clean-room protocol. Ports, JSON shapes, and the golden fixture are defined here so the Kotlin, C#, and Swift code stay aligned.

## Transport

- TCP port **4747**. The phone listens on all interfaces. One desktop client at a time.
- UDP beacon port **4748**. The phone broadcasts a UTF-8 JSON object about once a second while it is streaming. There is no length prefix on the beacon.

Beacon object, key order fixed:

```json
{"app":"sparecam","v":1,"name":"Pixel","port":4747,"id":"abc"}
```

USB debugging uses the same TCP server. The desktop runs `adb forward tcp:4747 tcp:4747` and connects to `127.0.0.1`. The phone treats a loopback peer as USB and accepts it without the pairing code. A Wi-Fi peer still has to send the code. USB tethering needs nothing extra: the beacon shows up on that interface.

## Framing

Every TCP message is little-endian:

| field | type | meaning |
| --- | --- | --- |
| length | uint32 | number of bytes that follow |
| type | uint8 | message type |
| payload | bytes | `length - 1` bytes |

`length` includes the type byte. `length` must be from 1 to 8000000. A reader that runs out of bytes before `length` is a disconnect.

| type | name | payload |
| --- | --- | --- |
| 1 | hello | UTF-8 JSON |
| 2 | video | `uint64 ptsUs`, `uint16 width`, `uint16 height`, JPEG bytes |
| 3 | audio | `uint64 ptsUs`, `uint32 sampleRate`, `uint16 channels`, PCM s16le |
| 4 | control | UTF-8 JSON |
| 5 | ping | empty |
| 6 | pong | empty |
| 7 | pairReject | UTF-8 JSON |

Multi-byte integers are little-endian. `ptsUs` is Unix epoch microseconds taken on the phone when the frame or audio block is produced. JPEG payload is the raw file bytes, including the SOI marker. The golden video payload uses the four bytes `FF D8 FF D9` and is only a framing fixture, not a picture.

Audio defaults are 48000 Hz, 1 channel, signed 16-bit little-endian.

## Session

1. Desktop sends `hello`. Wi-Fi includes the pairing code shown on the phone. USB may send an empty `pairing`; the phone accepts that only when the peer address is loopback.
2. If a Wi-Fi code is wrong, the phone sends `pairReject` and closes. If another desktop is already paired, `reason` is `busy`.
3. If the code matches, or the peer is USB, the phone sends its own `hello`, then video and audio.
4. Either side may send `control` after pairing. Applying a received control must not echo a new control.
5. Either side may send `ping`. The peer answers `pong`. If no bytes arrive for 6 seconds, the socket is dead.

Desktop hello:

```json
{"role":"desktop","name":"SpareCam","version":1,"pairing":"123456"}
```

Phone hello:

```json
{"role":"phone","name":"Pixel","version":1,"width":1280,"height":720,"fps":24,"audio":true}
```

Control, key order fixed:

```json
{"type":"set","facing":"back","torch":false,"rotation":0,"zoom":1.0,"ev":0.0,"wb":"auto","preset":"balanced","width":1280,"height":720,"fps":24,"jpegQuality":60,"mic":true,"buffer":"latest","mirror":false,"deskView":false,"deskPreset":"custom","deskX0":0.0,"deskY0":0.0,"deskX1":1.0,"deskY1":0.0,"deskX2":1.0,"deskY2":1.0,"deskX3":0.0,"deskY3":1.0,"deskFallback":false}
```

`facing` is `back` or `front`. `mirror` flips left↔right after rotation once on the phone (so Teams matches the toggle). Lens switch defaults `mirror` to front=on / back=off. `rotation` is clockwise degrees after sensor orientation: `0`, `90`, `180`, or `270`. `wb` is `auto`, `daylight`, `cloudy`, `tungsten`, or `fluorescent`. `preset` is `latency`, `balanced`, or `quality`. `buffer` is `latest` or `smooth`. `zoom` and `ev` are JSON numbers with one decimal place (tenths). Other numbers are integers. Bools are `true` or `false`. JSON is compact UTF-8 with no extra spaces. On the phone, `torch` with the back camera is the LED. With the front camera it lights the screen instead, because the front camera has no LED.

`deskView` toggles Desk View on the existing SpareCam camera (synced like `mirror`). When on, the phone prefers the ultra-wide lens, crops to the desk quad, perspective-warps and rotates 180° on the GPU before JPEG encode. `deskPreset` is `custom`, `monitor`, or `stand`. `deskX0`…`deskY3` are normalized 0–1 corner coords in image space, order TL → TR → BR → BL (defaults are the full frame). `deskFallback` is set by the phone when Desk View is on but no ultra-wide exists (main lens is used with a warning).

Pair reject:

```json
{"reason":"bad-code"}
```

Presets, applied by whoever changes `preset`:

| preset | size | fps | jpeg quality | buffer |
| --- | --- | --- | --- | --- |
| latency | 640x480 | 15 | 45 | latest |
| balanced | 1280x720 | 24 | 60 | latest |
| quality | 1920x1080 | 30 | 80 | latest |

## Golden fixture

[`fixtures/golden.bin`](fixtures/golden.bin) is the concatenation, in order, of:

1. desktop hello `SpareCam` / `123456`
2. phone hello `Pixel`, 1280x720, 24 fps, audio on
3. the control object above
4. video pts `1000000`, 640x480, JPEG `FF D8 FF D9`
5. audio pts `2000000`, 48000 Hz, 1 channel, PCM samples `0` and `32767`
6. ping
7. pong
8. pair reject `bad-code`

Regenerate it with `python3 protocol/tools/build_golden.py`. Check it with `python3 protocol/tools/check_golden.py`.

## Local frame bus

The desktop process that receives JPEG is not the process that serves the virtual camera. They share an NV12 frame.

Little-endian header, 40 bytes, then NV12 bytes (`width * height * 3 / 2`):

| offset | type | field |
| --- | --- | --- |
| 0 | uint32 | magic `0x4D435053` (`SPCM`) |
| 4 | uint32 | width |
| 8 | uint32 | height |
| 12 | uint32 | stride (bytes per Y row, equal to width) |
| 16 | uint64 | frameIndex |
| 24 | uint64 | ptsUs |
| 32 | uint32 | flags, bit 0 set when the frame is readable |
| 36 | uint32 | payloadBytes |

Windows mapping name: `Local\SpareCamFrame`. Mutex: `Local\SpareCamFrameMutex`. Size: 4194304 bytes. macOS uses the same header in the app-group file `sparecam.nv12`.
