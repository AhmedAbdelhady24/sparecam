import Foundation
import Network

final class DiscoveredPhone: Identifiable, ObservableObject {
    let id: String
    let name: String
    let address: String
    init(name: String, address: String) {
        self.name = name
        self.address = address
        id = address
    }
    var label: String { "\(name)  \(address)" }
}

final class PhoneSession: ObservableObject {
    @Published var status = "Looking for phones…"
    @Published var phones: [DiscoveredPhone] = []
    @Published var paired = false
    @Published var preview = Data()
    @Published var latency = "Delay —"
    @Published var remoteControl: ControlState?

    private var connection: NWConnection?
    private var listener: DispatchSourceRead?
    private var udp: Int32 = -1
    private let queue = DispatchQueue(label: "sparecam.phone")
    private var buffer = Data()
    private var pairedFlag = false
    private var generation = 0

    func startDiscovery() {
        udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)
        guard udp >= 0 else {
            status = "Discovery is off."
            return
        }
        var reuse: Int32 = 1
        setsockopt(udp, SOL_SOCKET, SO_REUSEADDR, &reuse, socklen_t(MemoryLayout.size(ofValue: reuse)))
        var addr = sockaddr_in()
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_port = UInt16(4748).bigEndian
        addr.sin_addr.s_addr = INADDR_ANY
        let bound = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { bind(udp, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) }
        }
        guard bound == 0 else {
            status = "Discovery port 4748 is busy."
            return
        }
        let fd = udp
        listener = DispatchSource.makeReadSource(fileDescriptor: fd, queue: queue)
        listener?.setEventHandler { [weak self] in self?.readBeacon(fd) }
        listener?.resume()
        DispatchQueue.main.async { self.status = "Listening for phones on the network." }
    }

    func connect(host: String, pairing: String) {
        disconnect()
        generation += 1
        let token = generation
        let port = NWEndpoint.Port(rawValue: 4747)!
        let endpointHost = NWEndpoint.Host(host.trimmingCharacters(in: .whitespaces))
        let connection = NWConnection(host: endpointHost, port: port, using: .tcp)
        self.connection = connection
        connection.stateUpdateHandler = { [weak self] state in
            guard let self, token == self.generation else { return }
            switch state {
            case .ready:
                self.send(FrameCodec.encodeHelloDesktop(name: "SpareCam", pairing: pairing.trimmingCharacters(in: .whitespaces)))
                self.receive(token)
                DispatchQueue.main.async { self.status = "Connected. Waiting for the phone to accept the code." }
            case .failed(let error):
                DispatchQueue.main.async { self.status = error.localizedDescription }
            default:
                break
            }
        }
        connection.start(queue: queue)
    }

    func connectUsb(pairing: String) {
        DispatchQueue.global().async { [weak self] in
            guard let self else { return }
            let devices = Self.runAdb("devices")
            if !devices.contains("\tdevice") {
                let message = devices.contains("unauthorized")
                    ? "The phone has not allowed USB debugging yet."
                    : "No phone is visible to adb. Turn on USB debugging and install platform-tools."
                DispatchQueue.main.async { self.status = message }
                return
            }
            _ = Self.runAdb("forward tcp:4747 tcp:4747")
            DispatchQueue.main.async { self.connect(host: "127.0.0.1", pairing: pairing) }
        }
    }

    func sendControl(_ state: ControlState) {
        guard pairedFlag else { return }
        send(FrameCodec.encodeControl(state))
    }

    func disconnect() {
        generation += 1
        pairedFlag = false
        connection?.cancel()
        connection = nil
        buffer.removeAll()
        DispatchQueue.main.async {
            self.paired = false
        }
    }

    private func receive(_ token: Int) {
        connection?.receive(minimumIncompleteLength: 1, maximumLength: 1024 * 1024) { [weak self] data, _, _, error in
            guard let self, token == self.generation else { return }
            if let data {
                self.buffer.append(data)
                self.drain()
            }
            if error != nil || data == nil && error == nil && self.connection?.state != .ready {
                if token == self.generation {
                    self.pairedFlag = false
                    DispatchQueue.main.async {
                        self.paired = false
                        self.status = "The phone disconnected."
                    }
                }
                return
            }
            self.receive(token)
        }
    }

    private func drain() {
        while buffer.count >= 4 {
            let length = Int(buffer.prefix(4).withUnsafeBytes { UInt32(littleEndian: $0.load(as: UInt32.self)) })
            if length < 1 || length > FrameCodec.maxBody {
                disconnect()
                return
            }
            if buffer.count < 4 + length { return }
            let body = buffer.subdata(in: 4 ..< (4 + length))
            buffer.removeSubrange(0 ..< (4 + length))
            var framed = Data()
            var len = UInt32(length).littleEndian
            framed.append(Data(bytes: &len, count: 4))
            framed.append(body)
            guard let message = try? FrameCodec.decodeAll(framed).first else { continue }
            handle(message)
        }
    }

    private func handle(_ message: StreamMessage) {
        switch message {
        case let .hello(fields):
            pairedFlag = true
            let name = (try? fields["name"]?.asString()) ?? "phone"
            DispatchQueue.main.async {
                self.paired = true
                self.status = "Paired with \(name)."
            }
        case let .video(pts, width, height, jpeg):
            let now = Int64(Date().timeIntervalSince1970 * 1_000_000)
            let delay = Double(now - pts) / 1000
            let label = delay > -2000 && delay < 10000 ? String(format: "Delay %.0f ms", delay) : "Delay —"
            DispatchQueue.main.async {
                self.preview = jpeg
                self.latency = label
            }
            FrameWriter.shared.publish(jpeg: jpeg, sourceWidth: width, sourceHeight: height, ptsUs: pts)
        case let .audio(_, _, _, pcm):
            AudioMonitor.shared.write(pcm)
        case let .control(fields):
            if let state = try? ControlState.fromJson(fields) {
                DispatchQueue.main.async { self.remoteControl = state }
            }
        case .ping:
            send(FrameCodec.encodePong())
        case let .pairReject(reason):
            let text = reason == "busy" ? "The phone is already paired with another computer." : "The pairing code was rejected."
            DispatchQueue.main.async { self.status = text }
            disconnect()
        default:
            break
        }
    }

    private func send(_ data: Data) {
        connection?.send(content: data, completion: .contentProcessed { _ in })
    }

    private func readBeacon(_ fd: Int32) {
        var storage = [UInt8](repeating: 0, count: 2048)
        var addr = sockaddr_in()
        var len = socklen_t(MemoryLayout<sockaddr_in>.size)
        let count = storage.withUnsafeMutableBytes { raw -> Int in
            withUnsafeMutablePointer(to: &addr) { addrPtr in
                addrPtr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sock in
                    recvfrom(fd, raw.baseAddress, storage.count, 0, sock, &len)
                }
            }
        }
        guard count > 0 else { return }
        let text = String(decoding: storage.prefix(count), as: UTF8.self)
        guard let fields = try? FlatJson.parse(text), (try? fields["app"]?.asString()) == "sparecam" else { return }
        let ip = String(cString: inet_ntoa(addr.sin_addr))
        let name = (try? fields["name"]?.asString()) ?? "Phone"
        DispatchQueue.main.async {
            if let index = self.phones.firstIndex(where: { $0.address == ip }) {
                self.phones[index] = DiscoveredPhone(name: name, address: ip)
            } else {
                self.phones.append(DiscoveredPhone(name: name, address: ip))
            }
        }
    }

    private static func runAdb(_ args: String) -> String {
        let process = Process()
        process.executableURL = URL(fileURLWithPath: "/usr/bin/env")
        process.arguments = ["adb"] + args.split(separator: " ").map(String.init)
        let pipe = Pipe()
        process.standardOutput = pipe
        process.standardError = pipe
        do {
            try process.run()
            process.waitUntilExit()
            return String(data: pipe.fileHandleForReading.readDataToEndOfFile(), encoding: .utf8) ?? ""
        } catch {
            return "adb is not on PATH. Install Android platform-tools."
        }
    }
}
