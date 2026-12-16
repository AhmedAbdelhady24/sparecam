import Foundation

enum MessageType: UInt8 {
    case hello = 1
    case video = 2
    case audio = 3
    case control = 4
    case ping = 5
    case pong = 6
    case pairReject = 7
}

enum JsonValue {
    case string(String)
    case bool(Bool)
    case int(Int)
    case decimal(Double)

    func asString() throws -> String {
        if case let .string(value) = self { return value }
        throw ProtocolError.badJson
    }

    func asBool() throws -> Bool {
        if case let .bool(value) = self { return value }
        throw ProtocolError.badJson
    }

    func asInt() throws -> Int {
        switch self {
        case let .int(value): return value
        case let .decimal(value): return Int(value)
        default: throw ProtocolError.badJson
        }
    }

    func asDouble() throws -> Double {
        switch self {
        case let .int(value): return Double(value)
        case let .decimal(value): return value
        default: throw ProtocolError.badJson
        }
    }
}

enum StreamMessage {
    case hello([String: JsonValue])
    case video(ptsUs: Int64, width: Int, height: Int, jpeg: Data)
    case audio(ptsUs: Int64, sampleRate: Int, channels: Int, pcm: Data)
    case control([String: JsonValue])
    case ping
    case pong
    case pairReject(String)
}

struct ControlState: Equatable {
    var facing = "back"
    var torch = false
    var rotation = 0
    var zoom = 1.0
    var ev = 0.0
    var whiteBalance = "auto"
    var preset = "balanced"
    var width = 1280
    var height = 720
    var fps = 24
    var jpegQuality = 60
    var mic = true
    var buffer = "latest"
    var mirror = false
    var deskView = false
    var deskPreset = "custom"
    var deskX0 = 0.0
    var deskY0 = 0.0
    var deskX1 = 1.0
    var deskY1 = 0.0
    var deskX2 = 1.0
    var deskY2 = 1.0
    var deskX3 = 0.0
    var deskY3 = 1.0
    var deskFallback = false

    /// Front starts mirrored; back starts off.
    static func defaultMirror(for facing: String) -> Bool { facing == "front" }

    mutating func applyPreset() {
        switch preset {
        case "latency":
            width = 640
            height = 480
            fps = 15
            jpegQuality = 45
            buffer = "latest"
        case "quality":
            width = 1920
            height = 1080
            fps = 30
            jpegQuality = 80
            buffer = "latest"
        default:
            preset = "balanced"
            width = 1280
            height = 720
            fps = 24
            jpegQuality = 60
            buffer = "latest"
        }
    }

    static func fromJson(_ fields: [String: JsonValue]) throws -> ControlState {
        var state = ControlState()
        if let value = fields["facing"] { state.facing = try value.asString() }
        if let value = fields["torch"] { state.torch = try value.asBool() }
        if let value = fields["rotation"] { state.rotation = try value.asInt() }
        if let value = fields["zoom"] { state.zoom = try value.asDouble() }
        if let value = fields["ev"] { state.ev = try value.asDouble() }
        if let value = fields["wb"] { state.whiteBalance = try value.asString() }
        if let value = fields["preset"] { state.preset = try value.asString() }
        if let value = fields["width"] { state.width = try value.asInt() }
        if let value = fields["height"] { state.height = try value.asInt() }
        if let value = fields["fps"] { state.fps = try value.asInt() }
        if let value = fields["jpegQuality"] { state.jpegQuality = try value.asInt() }
        if let value = fields["mic"] { state.mic = try value.asBool() }
        if let value = fields["buffer"] { state.buffer = try value.asString() }
        if let value = fields["mirror"] { state.mirror = try value.asBool() }
        if let value = fields["deskView"] { state.deskView = try value.asBool() }
        if let value = fields["deskPreset"] { state.deskPreset = try value.asString() }
        if let value = fields["deskX0"] { state.deskX0 = try value.asDouble() }
        if let value = fields["deskY0"] { state.deskY0 = try value.asDouble() }
        if let value = fields["deskX1"] { state.deskX1 = try value.asDouble() }
        if let value = fields["deskY1"] { state.deskY1 = try value.asDouble() }
        if let value = fields["deskX2"] { state.deskX2 = try value.asDouble() }
        if let value = fields["deskY2"] { state.deskY2 = try value.asDouble() }
        if let value = fields["deskX3"] { state.deskX3 = try value.asDouble() }
        if let value = fields["deskY3"] { state.deskY3 = try value.asDouble() }
        if let value = fields["deskFallback"] { state.deskFallback = try value.asBool() }
        return state
    }
}

enum ProtocolError: Error {
    case truncated
    case badLength
    case badJson
    case unknownType
}

enum FrameCodec {
    static let maxBody = 8_000_000

    static func encodeHelloDesktop(name: String, pairing: String, version: Int = 1) -> Data {
        frame(.hello, json([
            ("role", "desktop"),
            ("name", name),
            ("version", version),
            ("pairing", pairing),
        ]))
    }

    static func encodeHelloPhone(name: String, width: Int, height: Int, fps: Int, audio: Bool, version: Int = 1) -> Data {
        frame(.hello, json([
            ("role", "phone"),
            ("name", name),
            ("version", version),
            ("width", width),
            ("height", height),
            ("fps", fps),
            ("audio", audio),
        ]))
    }

    static func encodeControl(_ state: ControlState) -> Data {
        frame(.control, json([
            ("type", "set"),
            ("facing", state.facing),
            ("torch", state.torch),
            ("rotation", state.rotation),
            ("zoom", state.zoom),
            ("ev", state.ev),
            ("wb", state.whiteBalance),
            ("preset", state.preset),
            ("width", state.width),
            ("height", state.height),
            ("fps", state.fps),
            ("jpegQuality", state.jpegQuality),
            ("mic", state.mic),
            ("buffer", state.buffer),
            ("mirror", state.mirror),
            ("deskView", state.deskView),
            ("deskPreset", state.deskPreset),
            ("deskX0", state.deskX0),
            ("deskY0", state.deskY0),
            ("deskX1", state.deskX1),
            ("deskY1", state.deskY1),
            ("deskX2", state.deskX2),
            ("deskY2", state.deskY2),
            ("deskX3", state.deskX3),
            ("deskY3", state.deskY3),
            ("deskFallback", state.deskFallback),
        ]))
    }

    static func encodeVideo(ptsUs: Int64, width: Int, height: Int, jpeg: Data) -> Data {
        var payload = Data()
        payload.append(le64(UInt64(bitPattern: ptsUs)))
        payload.append(le16(UInt16(width)))
        payload.append(le16(UInt16(height)))
        payload.append(jpeg)
        return frame(.video, payload)
    }

    static func encodeAudio(ptsUs: Int64, sampleRate: Int, channels: Int, pcm: Data) -> Data {
        var payload = Data()
        payload.append(le64(UInt64(bitPattern: ptsUs)))
        payload.append(le32(UInt32(sampleRate)))
        payload.append(le16(UInt16(channels)))
        payload.append(pcm)
        return frame(.audio, payload)
    }

    static func encodePing() -> Data { frame(.ping, Data()) }
    static func encodePong() -> Data { frame(.pong, Data()) }
    static func encodePairReject(_ reason: String) -> Data { frame(.pairReject, json([("reason", reason)])) }

    static func encodeBeacon(name: String, port: Int, id: String, version: Int = 1) -> Data {
        Data(FlatJson.encode([
            ("app", "sparecam"),
            ("v", version),
            ("name", name),
            ("port", port),
            ("id", id),
        ]).utf8)
    }

    static func decodeAll(_ blob: Data) throws -> [StreamMessage] {
        var messages: [StreamMessage] = []
        var offset = 0
        while offset < blob.count {
            if offset + 4 > blob.count { throw ProtocolError.truncated }
            let length = Int(read32(blob, offset))
            offset += 4
            if length < 1 || length > maxBody { throw ProtocolError.badLength }
            if offset + length > blob.count { throw ProtocolError.truncated }
            let type = blob[offset]
            let payload = blob.subdata(in: (offset + 1) ..< (offset + length))
            offset += length
            guard let messageType = MessageType(rawValue: type) else { throw ProtocolError.unknownType }
            messages.append(try decode(messageType, payload))
        }
        return messages
    }

    static func frame(_ type: MessageType, _ payload: Data) -> Data {
        var data = Data()
        data.append(le32(UInt32(1 + payload.count)))
        data.append(type.rawValue)
        data.append(payload)
        return data
    }

    private static func json(_ fields: [(String, Any)]) -> Data {
        Data(FlatJson.encode(fields).utf8)
    }

    private static func decode(_ type: MessageType, _ payload: Data) throws -> StreamMessage {
        switch type {
        case .hello:
            return .hello(try FlatJson.parse(String(decoding: payload, as: UTF8.self)))
        case .control:
            return .control(try FlatJson.parse(String(decoding: payload, as: UTF8.self)))
        case .pairReject:
            let fields = try FlatJson.parse(String(decoding: payload, as: UTF8.self))
            return .pairReject(try fields["reason"]!.asString())
        case .ping:
            return .ping
        case .pong:
            return .pong
        case .video:
            let pts = Int64(bitPattern: read64(payload, 0))
            let width = Int(read16(payload, 8))
            let height = Int(read16(payload, 10))
            return .video(ptsUs: pts, width: width, height: height, jpeg: payload.subdata(in: 12 ..< payload.count))
        case .audio:
            let pts = Int64(bitPattern: read64(payload, 0))
            let rate = Int(read32(payload, 8))
            let channels = Int(read16(payload, 12))
            return .audio(ptsUs: pts, sampleRate: rate, channels: channels, pcm: payload.subdata(in: 14 ..< payload.count))
        }
    }

    private static func le16(_ value: UInt16) -> Data { withUnsafeBytes(of: value.littleEndian) { Data($0) } }
    private static func le32(_ value: UInt32) -> Data { withUnsafeBytes(of: value.littleEndian) { Data($0) } }
    private static func le64(_ value: UInt64) -> Data { withUnsafeBytes(of: value.littleEndian) { Data($0) } }

    private static func read16(_ data: Data, _ offset: Int) -> UInt16 {
        data.subdata(in: offset ..< offset + 2).withUnsafeBytes { UInt16(littleEndian: $0.load(as: UInt16.self)) }
    }

    private static func read32(_ data: Data, _ offset: Int) -> UInt32 {
        data.subdata(in: offset ..< offset + 4).withUnsafeBytes { UInt32(littleEndian: $0.load(as: UInt32.self)) }
    }

    private static func read64(_ data: Data, _ offset: Int) -> UInt64 {
        data.subdata(in: offset ..< offset + 8).withUnsafeBytes { UInt64(littleEndian: $0.load(as: UInt64.self)) }
    }
}

enum FlatJson {
    static func encode(_ fields: [(String, Any)]) -> String {
        var parts: [String] = []
        for (key, value) in fields {
            parts.append("\"\(escape(key))\":\(format(value))")
        }
        return "{\(parts.joined(separator: ","))}"
    }

    static func parse(_ json: String) throws -> [String: JsonValue] {
        var parser = Parser(json)
        let object = try parser.parseObject()
        parser.skipWs()
        if !parser.done { throw ProtocolError.badJson }
        return object
    }

    static func formatTenths(_ value: Double) -> String {
        let tenths = Int64((value * 10).rounded())
        let sign = tenths < 0 ? "-" : ""
        let absolute = abs(tenths)
        return "\(sign)\(absolute / 10).\(absolute % 10)"
    }

    private static func format(_ value: Any) -> String {
        switch value {
        case let bool as Bool: return bool ? "true" : "false"
        case let int as Int: return String(int)
        case let double as Double: return formatTenths(double)
        case let string as String: return "\"\(escape(string))\""
        default: return "null"
        }
    }

    private static func escape(_ value: String) -> String {
        var out = ""
        for scalar in value.unicodeScalars {
            switch scalar {
            case "\\": out += "\\\\"
            case "\"": out += "\\\""
            case "\n": out += "\\n"
            case "\r": out += "\\r"
            case "\t": out += "\\t"
            default:
                if scalar.value < 0x20 {
                    out += String(format: "\\u%04x", scalar.value)
                } else {
                    out.unicodeScalars.append(scalar)
                }
            }
        }
        return out
    }
}

private struct Parser {
    let text: String
    var index: String.Index

    init(_ text: String) {
        self.text = text
        index = text.startIndex
    }

    var done: Bool { index >= text.endIndex }

    mutating func parseObject() throws -> [String: JsonValue] {
        skipWs()
        try expect("{")
        var map: [String: JsonValue] = [:]
        skipWs()
        if peek("}") {
            index = text.index(after: index)
            return map
        }
        while true {
            skipWs()
            let key = try parseString()
            skipWs()
            try expect(":")
            skipWs()
            map[key] = try parseValue()
            skipWs()
            if peek("}") {
                index = text.index(after: index)
                return map
            }
            try expect(",")
        }
    }

    mutating func skipWs() {
        while index < text.endIndex, text[index].isWhitespace {
            index = text.index(after: index)
        }
    }

    private mutating func parseValue() throws -> JsonValue {
        guard index < text.endIndex else { throw ProtocolError.badJson }
        let ch = text[index]
        if ch == "\"" { return .string(try parseString()) }
        if ch == "t" || ch == "f" { return .bool(try parseLiteral()) }
        if ch == "-" || ch.isNumber { return try parseNumber() }
        throw ProtocolError.badJson
    }

    private mutating func parseString() throws -> String {
        try expect("\"")
        var out = ""
        while index < text.endIndex {
            let ch = text[index]
            index = text.index(after: index)
            if ch == "\"" { return out }
            if ch != "\\" {
                out.append(ch)
                continue
            }
            guard index < text.endIndex else { throw ProtocolError.badJson }
            let esc = text[index]
            index = text.index(after: index)
            switch esc {
            case "\"": out.append("\"")
            case "\\": out.append("\\")
            case "/": out.append("/")
            case "n": out.append("\n")
            case "r": out.append("\r")
            case "t": out.append("\t")
            case "u":
                guard let end = text.index(index, offsetBy: 4, limitedBy: text.endIndex) else { throw ProtocolError.badJson }
                let hex = text[index ..< end]
                index = end
                guard let code = UInt32(hex, radix: 16), let scalar = UnicodeScalar(code) else { throw ProtocolError.badJson }
                out.unicodeScalars.append(scalar)
            default:
                throw ProtocolError.badJson
            }
        }
        throw ProtocolError.badJson
    }

    private mutating func parseLiteral() throws -> Bool {
        if text[index...].hasPrefix("true") {
            index = text.index(index, offsetBy: 4)
            return true
        }
        if text[index...].hasPrefix("false") {
            index = text.index(index, offsetBy: 5)
            return false
        }
        throw ProtocolError.badJson
    }

    private mutating func parseNumber() throws -> JsonValue {
        let start = index
        if peek("-") { index = text.index(after: index) }
        while index < text.endIndex, text[index].isNumber { index = text.index(after: index) }
        var decimal = false
        if peek(".") {
            decimal = true
            index = text.index(after: index)
            while index < text.endIndex, text[index].isNumber { index = text.index(after: index) }
        }
        let token = String(text[start ..< index])
        if decimal {
            guard let value = Double(token) else { throw ProtocolError.badJson }
            return .decimal(value)
        }
        guard let value = Int(token) else { throw ProtocolError.badJson }
        return .int(value)
    }

    private func peek(_ ch: Character) -> Bool { index < text.endIndex && text[index] == ch }

    private mutating func expect(_ ch: Character) throws {
        guard peek(ch) else { throw ProtocolError.badJson }
        index = text.index(after: index)
    }
}
