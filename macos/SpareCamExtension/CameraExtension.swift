import CoreMedia
import CoreMediaIO
import CoreVideo
import Foundation

let spareCamDeviceID = UUID(uuidString: "B1E0C4A2-7F33-4C9A-8E21-5D6A9C0B12F4")!

@main
enum SpareCamExtensionMain {
    static func main() {
        let source = SpareCamProviderSource(clientQueue: nil)
        CMIOExtensionProvider.startService(provider: source.provider)
        dispatchMain()
    }
}

final class SpareCamProviderSource: NSObject, CMIOExtensionProviderSource {
    private(set) var provider: CMIOExtensionProvider!

    init(clientQueue: DispatchQueue?) {
        super.init()
        provider = CMIOExtensionProvider(source: self, clientQueue: clientQueue)
        let deviceSource = SpareCamDeviceSource()
        let device = CMIOExtensionDevice(localizedName: "SpareCam", deviceID: spareCamDeviceID, legacyDeviceID: nil, source: deviceSource)
        deviceSource.attach(to: device)
        try? provider.addDevice(device)
    }

    func connect(to client: CMIOExtensionClient) throws {}
    func disconnect(from client: CMIOExtensionClient) {}
    var availableProperties: Set<CMIOExtensionProperty> { [] }

    func providerProperties(forProperties properties: Set<CMIOExtensionProperty>) throws -> CMIOExtensionProviderProperties {
        CMIOExtensionProviderProperties(dictionary: [:])
    }

    func setProviderProperties(_ providerProperties: CMIOExtensionProviderProperties) throws {}
}

final class SpareCamDeviceSource: NSObject, CMIOExtensionDeviceSource {
    private var streamSource: SpareCamStreamSource?
    private weak var device: CMIOExtensionDevice?

    func attach(to device: CMIOExtensionDevice) {
        self.device = device
        let format = SpareCamStreamSource.makeFormat()
        let source = SpareCamStreamSource(format: format)
        let stream = CMIOExtensionStream(
            localizedName: "SpareCam",
            streamID: UUID(uuidString: "C2F1D5B3-8A44-4D0B-9F32-6E7B0D1C23A5")!,
            direction: .source,
            clockType: .hostTime,
            source: source
        )
        source.stream = stream
        streamSource = source
        try? device.addStream(stream)
    }

    var availableProperties: Set<CMIOExtensionProperty> { [.deviceTransportType, .deviceModel] }

    func deviceProperties(forProperties properties: Set<CMIOExtensionProperty>) throws -> CMIOExtensionDeviceProperties {
        let values = CMIOExtensionDeviceProperties(dictionary: [:])
        if properties.contains(.deviceTransportType) {
            // kIOAudioDeviceTransportTypeVirtual ('virt') — CMIOExtensionDevice.TransportType was removed.
            values.transportType = 0x7669_7274
        }
        if properties.contains(.deviceModel) {
            values.model = "SpareCam"
        }
        return values
    }

    func setDeviceProperties(_ deviceProperties: CMIOExtensionDeviceProperties) throws {}
}

final class SpareCamStreamSource: NSObject, CMIOExtensionStreamSource {
    let format: CMIOExtensionStreamFormat
    weak var stream: CMIOExtensionStream?
    private var timer: DispatchSourceTimer?
    private let queue = DispatchQueue(label: "sparecam.extension.frames")

    init(format: CMIOExtensionStreamFormat) {
        self.format = format
        super.init()
    }

    static func makeFormat() -> CMIOExtensionStreamFormat {
        var description: CMVideoFormatDescription?
        CMVideoFormatDescriptionCreate(
            allocator: kCFAllocatorDefault,
            codecType: kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
            width: 1280,
            height: 720,
            extensions: nil,
            formatDescriptionOut: &description
        )
        let duration = CMTime(value: 1, timescale: 30)
        return CMIOExtensionStreamFormat(
            formatDescription: description!,
            maxFrameDuration: duration,
            minFrameDuration: duration,
            validFrameDurations: nil
        )
    }

    var formats: [CMIOExtensionStreamFormat] { [format] }
    var availableProperties: Set<CMIOExtensionProperty> { [.streamActiveFormatIndex, .streamFrameDuration] }

    func streamProperties(forProperties properties: Set<CMIOExtensionProperty>) throws -> CMIOExtensionStreamProperties {
        let values = CMIOExtensionStreamProperties(dictionary: [:])
        if properties.contains(.streamActiveFormatIndex) { values.activeFormatIndex = 0 }
        if properties.contains(.streamFrameDuration) { values.frameDuration = format.maxFrameDuration }
        return values
    }

    func setStreamProperties(_ streamProperties: CMIOExtensionStreamProperties) throws {}
    func authorizedToStartStream(for client: CMIOExtensionClient) -> Bool { true }

    func startStream() throws {
        let timer = DispatchSource.makeTimerSource(queue: queue)
        timer.schedule(deadline: .now(), repeating: 1.0 / 30.0)
        timer.setEventHandler { [weak self] in self?.sendFrame() }
        self.timer = timer
        timer.resume()
    }

    func stopStream() throws {
        timer?.cancel()
        timer = nil
    }

    private func sendFrame() {
        guard let stream else { return }
        guard let pixel = pixelBuffer() else { return }
        var description: CMVideoFormatDescription?
        guard CMVideoFormatDescriptionCreateForImageBuffer(allocator: kCFAllocatorDefault, imageBuffer: pixel, formatDescriptionOut: &description) == noErr,
              let description else { return }
        var timing = CMSampleTimingInfo(
            duration: CMTime(value: 1, timescale: 30),
            presentationTimeStamp: CMClockGetTime(CMClockGetHostTimeClock()),
            decodeTimeStamp: .invalid
        )
        var sample: CMSampleBuffer?
        guard CMSampleBufferCreateReadyWithImageBuffer(
            allocator: kCFAllocatorDefault,
            imageBuffer: pixel,
            formatDescription: description,
            sampleTiming: &timing,
            sampleBufferOut: &sample
        ) == noErr, let sample else { return }
        let host = UInt64(timing.presentationTimeStamp.seconds * Double(NSEC_PER_SEC))
        stream.send(sample, discontinuity: [], hostTimeInNanoseconds: host)
    }

    private func pixelBuffer() -> CVPixelBuffer? {
        let width = 1280
        let height = 720
        var pixel: CVPixelBuffer?
        let attributes: [String: Any] = [kCVPixelBufferIOSurfacePropertiesKey as String: [:]]
        CVPixelBufferCreate(
            kCFAllocatorDefault,
            width,
            height,
            kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
            attributes as CFDictionary,
            &pixel
        )
        guard let pixel else { return nil }
        CVPixelBufferLockBaseAddress(pixel, [])
        if let baseY = CVPixelBufferGetBaseAddressOfPlane(pixel, 0),
           let baseUV = CVPixelBufferGetBaseAddressOfPlane(pixel, 1) {
            let yBytes = CVPixelBufferGetBytesPerRowOfPlane(pixel, 0) * height
            let uvBytes = CVPixelBufferGetBytesPerRowOfPlane(pixel, 1) * height / 2
            memset(baseY, 0, yBytes)
            memset(baseUV, 128, uvBytes)
            if let frame = try? Data(contentsOf: frameURL()), frame.count >= 40 {
                let magic = frame.withUnsafeBytes { $0.load(as: UInt32.self).littleEndian }
                let flags = frame.withUnsafeBytes { $0.load(fromByteOffset: 32, as: UInt32.self).littleEndian }
                let frameWidth = frame.withUnsafeBytes { $0.load(fromByteOffset: 4, as: UInt32.self).littleEndian }
                let frameHeight = frame.withUnsafeBytes { $0.load(fromByteOffset: 8, as: UInt32.self).littleEndian }
                if magic == 0x4D435053 && (flags & 1) == 1 && frameWidth == 1280 && frameHeight == 720 {
                    let payload = frame.dropFirst(40)
                    payload.withUnsafeBytes { raw in
                        guard let src = raw.baseAddress else { return }
                        let ySize = width * height
                        memcpy(baseY, src, min(ySize, yBytes))
                        memcpy(baseUV, src.advanced(by: ySize), min(ySize / 2, uvBytes))
                    }
                }
            }
        }
        CVPixelBufferUnlockBaseAddress(pixel, [])
        return pixel
    }

    private func frameURL() -> URL {
        let group = Bundle.main.object(forInfoDictionaryKey: "SpareCamAppGroup") as? String ?? "com.sparecam.app"
        if let container = FileManager.default.containerURL(forSecurityApplicationGroupIdentifier: group) {
            return container.appendingPathComponent("sparecam.nv12")
        }
        return URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("sparecam.nv12")
    }
}
