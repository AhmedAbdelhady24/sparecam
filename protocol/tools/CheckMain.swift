import Foundation

@main
enum CheckMain {
    static func main() throws {
        let path = CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : "protocol/fixtures/golden.bin"
        let golden = try Data(contentsOf: URL(fileURLWithPath: path))
        let messages = try FrameCodec.decodeAll(golden)
        guard messages.count == 8 else {
            fputs("expected 8 messages\n", stderr)
            exit(1)
        }

        guard case let .hello(desktop) = messages[0], try desktop["pairing"]?.asString() == "123456" else { exit(2) }
        guard case let .hello(phone) = messages[1], try phone["name"]?.asString() == "Pixel", try phone["audio"]?.asBool() == true else { exit(3) }
        guard case let .control(controlFields) = messages[2] else { exit(4) }
        let state = try ControlState.fromJson(controlFields)
        guard state.facing == "back", state.zoom == 1.0, state.buffer == "latest", state.jpegQuality == 60 else { exit(5) }
        guard case let .video(pts, width, height, jpeg) = messages[3],
              pts == 1_000_000, width == 640, height == 480, jpeg == Data([0xFF, 0xD8, 0xFF, 0xD9]) else { exit(6) }
        guard case let .audio(apts, rate, channels, pcm) = messages[4],
              apts == 2_000_000, rate == 48000, channels == 1, pcm == Data([0x00, 0x00, 0xFF, 0x7F]) else { exit(7) }
        guard case .ping = messages[5], case .pong = messages[6] else { exit(8) }
        guard case let .pairReject(reason) = messages[7], reason == "bad-code" else { exit(9) }

        var rebuilt = Data()
        rebuilt.append(FrameCodec.encodeHelloDesktop(name: "SpareCam", pairing: "123456"))
        rebuilt.append(FrameCodec.encodeHelloPhone(name: "Pixel", width: 1280, height: 720, fps: 24, audio: true))
        rebuilt.append(FrameCodec.encodeControl(state))
        rebuilt.append(FrameCodec.encodeVideo(ptsUs: pts, width: width, height: height, jpeg: jpeg))
        rebuilt.append(FrameCodec.encodeAudio(ptsUs: apts, sampleRate: rate, channels: channels, pcm: pcm))
        rebuilt.append(FrameCodec.encodePing())
        rebuilt.append(FrameCodec.encodePong())
        rebuilt.append(FrameCodec.encodePairReject("bad-code"))
        guard rebuilt == golden else {
            fputs("re-encoded bytes differ\n", stderr)
            exit(10)
        }
        print("swift golden.bin matches")
    }
}
