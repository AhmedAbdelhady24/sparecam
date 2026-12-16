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
    @Published var status = "Disconnected"
    @Published var phones: [DiscoveredPhone] = []
    @Published var paired = false
    @Published var wantsLink = false
    @Published var preview = Data()
    @Published var latency = "Delay —"
    @Published var remoteControl: ControlState?

    private var connection: NWConnection?
    private var listener: DispatchSourceRead?
    private var udp: Int32 = -1
    private let queue = DispatchQueue(label: "sparecam.phone")
    private var buffer = Data()
    private var pairedFlag = false
    private var overUsb = false
    private var generation = 0
    private var lastPreview = Date.distantPast
    private var lastHost = ""
    private var lastPairing = ""
    private var reconnectAttempt = 0
    private var reconnectWork: DispatchWorkItem?
    /// Synchronous flag; `@Published wantsLink` is mirrored on the main queue for UI.
    private var wantLink = false

    var reconnecting: Bool { wantsLink && !paired }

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
        DispatchQueue.main.async {
            if !self.wantLink { self.status = "Disconnected" }
        }
    }

    func connect(host: String, pairing: String, overUsb: Bool) {
        cancelReconnectTimer()
        closeSocket()
        wantLink = true
        self.overUsb = overUsb
        lastHost = host.trimmingCharacters(in: .whitespaces)
        lastPairing = pairing.trimmingCharacters(in: .whitespaces)
        generation += 1
        let token = generation
        DispatchQueue.main.async {
            self.wantsLink = true
            self.paired = false
            self.status = overUsb ? "Connecting · USB" : "Connecting · Wi-Fi"
        }
        openTcp(token: token)
    }

    func connectUsb() {
        cancelReconnectTimer()
        closeSocket()
        wantLink = true
        overUsb = true
        lastHost = "127.0.0.1"
        lastPairing = ""
        DispatchQueue.main.async {
            self.wantsLink = true
            self.paired = false
            self.status = "Forwarding USB port 4747…"
        }
        DispatchQueue.global().async { [weak self] in
            guard let self else { return }
            guard self.wantLink else { return }
            guard let adb = Self.adbExecutable() else {
                DispatchQueue.main.async {
                    self.status = "SpareCam cannot find adb. Install Android platform-tools. It is usually in ~/Library/Android/sdk/platform-tools."
                    self.scheduleReconnect()
                }
                return
            }
            let listed = Self.runAdb(adb, ["devices", "-l"])
            guard let serial = Self.preferredSerial(in: listed) else {
                let message = listed.contains("unauthorized")
                    ? "The phone has not allowed USB debugging yet. Tap Allow on the phone."
                    : "No phone is visible to adb. Turn on USB debugging and accept the prompt."
                DispatchQueue.main.async {
                    self.status = message
                    self.scheduleReconnect()
                }
                return
            }
            _ = Self.runAdb(adb, ["forward", "--remove-all"])
            let forwarded = Self.runAdb(adb, ["-s", serial, "forward", "tcp:4747", "tcp:4747"])
                .trimmingCharacters(in: .whitespacesAndNewlines)
            guard forwarded == "4747" || forwarded.isEmpty else {
                DispatchQueue.main.async {
                    self.status = "USB forward failed: \(forwarded)"
                    self.scheduleReconnect()
                }
                return
            }
            guard self.wantLink else { return }
            self.generation += 1
            let token = self.generation
            DispatchQueue.main.async {
                self.status = "Connecting · USB"
            }
            self.openTcp(token: token)
        }
    }

    func sendControl(_ state: ControlState) {
        guard pairedFlag else { return }
        send(FrameCodec.encodeControl(state))
    }

    func disconnect() {
        wantLink = false
        reconnectAttempt = 0
        cancelReconnectTimer()
        closeSocket()
        DispatchQueue.main.async {
            self.wantsLink = false
            self.paired = false
            self.status = "Disconnected"
        }
    }

    private func openTcp(token: Int) {
        let port = NWEndpoint.Port(rawValue: 4747)!
        let endpointHost = NWEndpoint.Host(lastHost)
        let connection = NWConnection(host: endpointHost, port: port, using: .tcp)
        self.connection = connection
        connection.stateUpdateHandler = { [weak self] state in
            guard let self, token == self.generation else { return }
            switch state {
            case .ready:
                self.send(FrameCodec.encodeHelloDesktop(name: "SpareCam", pairing: self.lastPairing))
                self.receive(token)
                DispatchQueue.main.async {
                    self.status = self.overUsb ? "Connecting · USB" : "Connecting · Wi-Fi"
                }
            case .failed(let error):
                DispatchQueue.main.async {
                    self.paired = false
                    self.status = error.localizedDescription
                    if self.wantLink { self.scheduleReconnect() }
                }
            case .cancelled:
                break
            default:
                break
            }
        }
        connection.start(queue: queue)
    }

    private func closeSocket() {
        generation += 1
        pairedFlag = false
        connection?.cancel()
        connection = nil
        buffer.removeAll()
    }

    private func scheduleReconnect() {
        guard wantLink else { return }
        cancelReconnectTimer()
        reconnectAttempt = max(1, reconnectAttempt + 1)
        let attempt = reconnectAttempt
        let text = ReconnectPolicy.statusText(attempt)
        let delay = Double(ReconnectPolicy.delayMs(attempt)) / 1000.0
        DispatchQueue.main.async { self.status = text }
        let work = DispatchWorkItem { [weak self] in
            guard let self, self.wantLink else { return }
            if self.overUsb {
                self.connectUsb()
            } else {
                self.connect(host: self.lastHost, pairing: self.lastPairing, overUsb: false)
            }
        }
        reconnectWork = work
        DispatchQueue.main.asyncAfter(deadline: .now() + delay, execute: work)
    }

    private func cancelReconnectTimer() {
        reconnectWork?.cancel()
        reconnectWork = nil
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
                    let retry = self.wantLink
                    DispatchQueue.main.async {
                        self.paired = false
                        if retry {
                            self.scheduleReconnect()
                        } else {
                            self.status = "Disconnected"
                        }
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
        case .hello:
            pairedFlag = true
            reconnectAttempt = 0
            cancelReconnectTimer()
            let label = self.overUsb ? "Connected · USB" : "Connected · Wi-Fi"
            DispatchQueue.main.async {
                self.wantLink = true
                self.wantsLink = true
                self.paired = true
                self.status = label
            }
        case let .video(pts, width, height, jpeg):
            let now = Int64(Date().timeIntervalSince1970 * 1_000_000)
            let delay = Double(now - pts) / 1000
            let label = delay > -2000 && delay < 10000 ? String(format: "Delay %.0f ms", delay) : "Delay —"
            let showPreview = Date().timeIntervalSince(lastPreview) > 0.1
            if showPreview { lastPreview = Date() }
            if showPreview {
                DispatchQueue.main.async {
                    self.preview = jpeg
                    self.latency = label
                }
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
            wantLink = false
            reconnectAttempt = 0
            cancelReconnectTimer()
            closeSocket()
            DispatchQueue.main.async {
                self.wantsLink = false
                self.paired = false
                self.status = text
            }
        default:
            break
        }
    }

    private func send(_ data: Data) {
        connection?.send(content: data, completion: .contentProcessed { _ in })
    }

    private func readBeacon(_ fd: Int32) {
        var storage = [UInt8](repeating: 0, count: 2048)
        let capacity = storage.count
        var addr = sockaddr_in()
        var len = socklen_t(MemoryLayout<sockaddr_in>.size)
        let count = storage.withUnsafeMutableBytes { raw -> Int in
            withUnsafeMutablePointer(to: &addr) { addrPtr in
                addrPtr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sock in
                    recvfrom(fd, raw.baseAddress, capacity, 0, sock, &len)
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

    private static func preferredSerial(in listing: String) -> String? {
        let rows = listing.split(separator: "\n").map(String.init).filter { !$0.hasPrefix("List of") && !$0.isEmpty }
        let online = rows.filter { $0.contains("\tdevice") || $0.contains(" device") }
        let usb = online.filter { $0.contains("usb:") }
        let chosen = usb.first ?? (online.count == 1 ? online[0] : nil)
        return chosen?.split(whereSeparator: { $0 == " " || $0 == "\t" }).first.map(String.init)
    }

    private static func adbExecutable() -> URL? {
        var candidates: [String] = []
        let env = ProcessInfo.processInfo.environment
        for key in ["ANDROID_HOME", "ANDROID_SDK_ROOT"] {
            if let root = env[key] { candidates.append(root + "/platform-tools/adb") }
        }
        let home = FileManager.default.homeDirectoryForCurrentUser.path
        candidates.append(contentsOf: [
            "/opt/homebrew/bin/adb",
            "/usr/local/bin/adb",
            home + "/Library/Android/sdk/platform-tools/adb",
            home + "/Android/Sdk/platform-tools/adb",
        ])
        if let path = env["PATH"] {
            candidates.append(contentsOf: path.split(separator: ":").map { "\($0)/adb" })
        }
        return candidates
            .map { URL(fileURLWithPath: $0) }
            .first { FileManager.default.isExecutableFile(atPath: $0.path) }
    }

    private static func runAdb(_ adb: URL, _ args: [String]) -> String {
        let process = Process()
        process.executableURL = adb
        process.arguments = args
        let pipe = Pipe()
        process.standardOutput = pipe
        process.standardError = pipe
        do {
            try process.run()
            process.waitUntilExit()
            return String(data: pipe.fileHandleForReading.readDataToEndOfFile(), encoding: .utf8) ?? ""
        } catch {
            return "adb failed to start."
        }
    }
}
