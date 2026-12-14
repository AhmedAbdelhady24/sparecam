import AudioToolbox
import CoreAudio
import Foundation

final class AudioMonitor {
    static let shared = AudioMonitor()
    private var queue: AudioQueueRef?
    private var buffers: [AudioQueueBufferRef] = []
    private var index = 0
    private let lock = NSLock()

    func playbackNames() -> [String] {
        var ids = [AudioDeviceID](repeating: 0, count: 64)
        var size = UInt32(MemoryLayout<AudioDeviceID>.size * ids.count)
        var address = AudioObjectPropertyAddress(
            mSelector: kAudioHardwarePropertyDevices,
            mScope: kAudioObjectPropertyScopeGlobal,
            mElement: kAudioObjectPropertyElementMain
        )
        let status = AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &address, 0, nil, &size, &ids)
        guard status == noErr else { return [] }
        let count = Int(size) / MemoryLayout<AudioDeviceID>.size
        return (0 ..< count).compactMap { name(of: ids[$0]) }
    }

    func cableName() -> String? {
        playbackNames().first { $0.localizedCaseInsensitiveContains("BlackHole") }
    }

    func start(deviceName: String?) {
        lock.lock()
        defer { lock.unlock() }
        stopLocked()
        var format = AudioStreamBasicDescription(
            mSampleRate: 48000,
            mFormatID: kAudioFormatLinearPCM,
            mFormatFlags: kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked,
            mBytesPerPacket: 2,
            mFramesPerPacket: 1,
            mBytesPerFrame: 2,
            mChannelsPerFrame: 1,
            mBitsPerChannel: 16,
            mReserved: 0
        )
        var created: AudioQueueRef?
        AudioQueueNewOutput(&format, { _, _, _ in }, nil, nil, nil, 0, &created)
        queue = created
        if let name = deviceName, let id = deviceId(named: name), let queue {
            var device = id
            AudioQueueSetProperty(queue, kAudioQueueProperty_CurrentDevice, &device, UInt32(MemoryLayout<AudioDeviceID>.size))
        }
        if let queue {
            for _ in 0 ..< 6 {
                var buffer: AudioQueueBufferRef?
                if AudioQueueAllocateBuffer(queue, 4096, &buffer) == noErr, let buffer {
                    buffers.append(buffer)
                }
            }
            AudioQueueStart(queue, nil)
        }
    }

    func write(_ pcm: Data) {
        lock.lock()
        defer { lock.unlock() }
        guard let queue, !buffers.isEmpty, pcm.count <= 4096 else { return }
        let buffer = buffers[index % buffers.count]
        _ = pcm.withUnsafeBytes { raw in
            memcpy(buffer.pointee.mAudioData, raw.baseAddress, pcm.count)
        }
        buffer.pointee.mAudioDataByteSize = UInt32(pcm.count)
        if AudioQueueEnqueueBuffer(queue, buffer, 0, nil) == noErr {
            index += 1
        }
    }

    func stop() {
        lock.lock()
        stopLocked()
        lock.unlock()
    }

    private func stopLocked() {
        if let queue {
            AudioQueueStop(queue, true)
            AudioQueueDispose(queue, true)
        }
        queue = nil
        buffers.removeAll()
        index = 0
    }

    private func deviceId(named wanted: String) -> AudioDeviceID? {
        var ids = [AudioDeviceID](repeating: 0, count: 64)
        var size = UInt32(MemoryLayout<AudioDeviceID>.size * ids.count)
        var address = AudioObjectPropertyAddress(
            mSelector: kAudioHardwarePropertyDevices,
            mScope: kAudioObjectPropertyScopeGlobal,
            mElement: kAudioObjectPropertyElementMain
        )
        guard AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &address, 0, nil, &size, &ids) == noErr else { return nil }
        let count = Int(size) / MemoryLayout<AudioDeviceID>.size
        for index in 0 ..< count where name(of: ids[index]) == wanted {
            return ids[index]
        }
        return nil
    }

    private func name(of id: AudioDeviceID) -> String? {
        var address = AudioObjectPropertyAddress(
            mSelector: kAudioDevicePropertyDeviceNameCFString,
            mScope: kAudioObjectPropertyScopeGlobal,
            mElement: kAudioObjectPropertyElementMain
        )
        var name: CFString = "" as CFString
        var size = UInt32(MemoryLayout<CFString>.size)
        let status = withUnsafeMutablePointer(to: &name) { pointer in
            AudioObjectGetPropertyData(id, &address, 0, nil, &size, pointer)
        }
        return status == noErr ? name as String : nil
    }
}
