import CoreGraphics
import Foundation
import ImageIO

final class FrameWriter {
    static let shared = FrameWriter()
    static let width = 1280
    static let height = 720
    private let queue = DispatchQueue(label: "sparecam.frames")
    private var latest: (jpeg: Data, ptsUs: Int64)?
    private var busy = false
    /// The host preview uses the JPEG directly. The NV12 file is only for the system camera extension.
    var feedsExtension = false

    func publish(jpeg: Data, sourceWidth: Int, sourceHeight: Int, ptsUs: Int64) {
        _ = sourceWidth
        _ = sourceHeight
        guard feedsExtension else { return }
        queue.async { [weak self] in
            guard let self else { return }
            self.latest = (jpeg, ptsUs)
            self.drain()
        }
    }

    private func drain() {
        guard !busy, let job = latest else { return }
        latest = nil
        busy = true
        write(jpeg: job.jpeg, ptsUs: job.ptsUs)
        busy = false
        if latest != nil { drain() }
    }

    private func write(jpeg: Data, ptsUs: Int64) {
        guard let nv12 = Self.nv12(jpeg: jpeg, width: Self.width, height: Self.height) else { return }
        var data = Data(count: 40 + nv12.count)
        data.withUnsafeMutableBytes { raw in
            let base = raw.bindMemory(to: UInt8.self).baseAddress!
            func put32(_ offset: Int, _ value: UInt32) {
                var le = value.littleEndian
                withUnsafeBytes(of: &le) { base.advanced(by: offset).update(from: $0.bindMemory(to: UInt8.self).baseAddress!, count: 4) }
            }
            func put64(_ offset: Int, _ value: UInt64) {
                var le = value.littleEndian
                withUnsafeBytes(of: &le) { base.advanced(by: offset).update(from: $0.bindMemory(to: UInt8.self).baseAddress!, count: 8) }
            }
            put32(4, UInt32(Self.width))
            put32(8, UInt32(Self.height))
            put32(12, UInt32(Self.width))
            put64(24, UInt64(bitPattern: ptsUs))
            put32(36, UInt32(nv12.count))
            nv12.withUnsafeBufferPointer { src in
                base.advanced(by: 40).update(from: src.baseAddress!, count: nv12.count)
            }
            var index = UInt64(0)
            if raw.count >= 24 {
                index = raw.load(fromByteOffset: 16, as: UInt64.self).littleEndian &+ 1
            }
            put64(16, index)
            put32(32, 1)
            put32(0, 0x4D435053)
        }
        try? data.write(to: Self.frameURL(), options: .atomic)
    }

    static func frameURL() -> URL {
        let group = Bundle.main.object(forInfoDictionaryKey: "SpareCamAppGroup") as? String ?? "com.sparecam.app"
        if let container = FileManager.default.containerURL(forSecurityApplicationGroupIdentifier: group) {
            return container.appendingPathComponent("sparecam.nv12")
        }
        return URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("sparecam.nv12")
    }

    private static func nv12(jpeg: Data, width: Int, height: Int) -> [UInt8]? {
        guard let source = CGImageSourceCreateWithData(jpeg as CFData, nil),
              let image = CGImageSourceCreateImageAtIndex(source, 0, nil) else { return nil }
        var rgba = [UInt8](repeating: 0, count: width * height * 4)
        guard let space = CGColorSpace(name: CGColorSpace.sRGB),
              let context = CGContext(
                data: &rgba,
                width: width,
                height: height,
                bitsPerComponent: 8,
                bytesPerRow: width * 4,
                space: space,
                bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
              ) else { return nil }
        context.translateBy(x: 0, y: CGFloat(height))
        context.scaleBy(x: 1, y: -1)
        context.draw(image, in: CGRect(x: 0, y: 0, width: width, height: height))
        var nv12 = [UInt8](repeating: 0, count: width * height * 3 / 2)
        for y in 0 ..< height {
            for x in 0 ..< width {
                let i = (y * width + x) * 4
                nv12[y * width + x] = luma(rgba[i], rgba[i + 1], rgba[i + 2])
            }
        }
        var uv = width * height
        var y = 0
        while y < height {
            var x = 0
            while x < width {
                let samples = [(x, y), (min(x + 1, width - 1), y), (x, min(y + 1, height - 1)), (min(x + 1, width - 1), min(y + 1, height - 1))]
                var r = 0, g = 0, b = 0
                for sample in samples {
                    let i = (sample.1 * width + sample.0) * 4
                    r += Int(rgba[i])
                    g += Int(rgba[i + 1])
                    b += Int(rgba[i + 2])
                }
                nv12[uv] = chroma(-38 * (r / 4) - 74 * (g / 4) + 112 * (b / 4))
                nv12[uv + 1] = chroma(112 * (r / 4) - 94 * (g / 4) - 18 * (b / 4))
                uv += 2
                x += 2
            }
            y += 2
        }
        return nv12
    }

    private static func luma(_ r: UInt8, _ g: UInt8, _ b: UInt8) -> UInt8 {
        let y = ((66 * Int(r) + 129 * Int(g) + 25 * Int(b) + 128) >> 8) + 16
        return UInt8(max(0, min(255, y)))
    }

    private static func chroma(_ value: Int) -> UInt8 {
        let c = ((value + 128) >> 8) + 128
        return UInt8(max(0, min(255, c)))
    }
}
