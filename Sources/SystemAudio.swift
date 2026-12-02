import AVFoundation
import CoreMedia
import Foundation
import ScreenCaptureKit

final class PCMRingBuffer {
    private var samples: [Float]
    private var head = 0
    private var tail = 0
    private var count = 0
    private let lock = NSLock()

    init(capacity: Int) {
        samples = [Float](repeating: 0, count: capacity)
    }

    func write(_ source: UnsafePointer<Float>, _ length: Int) {
        lock.lock()
        defer { lock.unlock() }
        for i in 0..<length {
            if count == samples.count {
                head += 1
                if head == samples.count { head = 0 }
                count -= 1
            }
            samples[tail] = source[i]
            tail += 1
            if tail == samples.count { tail = 0 }
            count += 1
        }
    }

    func read(into destination: UnsafeMutablePointer<Float>, maxCount: Int) -> Int {
        lock.lock()
        defer { lock.unlock() }
        let length = Swift.min(maxCount, count)
        for i in 0..<length {
            destination[i] = samples[head]
            head += 1
            if head == samples.count { head = 0 }
        }
        count -= length
        return length
    }
}

final class SystemAudioMixer {
    private let ring = PCMRingBuffer(capacity: 16384)
    private var scratch: [Float] = []
    var gain: Float = 0.7

    func push(_ samples: UnsafePointer<Float>, count: Int) {
        ring.write(samples, count)
    }

    func mix(left: UnsafeMutablePointer<Float>, right: UnsafeMutablePointer<Float>, count: Int) {
        guard count > 0 else { return }
        if scratch.count < count {
            scratch = [Float](repeating: 0, count: count)
        }
        let available = scratch.withUnsafeMutableBufferPointer { buffer in
            ring.read(into: buffer.baseAddress!, maxCount: count)
        }
        guard available > 0 else { return }
        let gain = self.gain
        for i in 0..<available {
            let music = scratch[i] * gain
            let l = left[i] + music
            let r = right[i] + music
            left[i] = min(1, max(-1, l))
            right[i] = min(1, max(-1, r))
        }
    }
}

final class SystemAudioCapture: NSObject {
    private let mixer: SystemAudioMixer
    private let queue = DispatchQueue(label: "saringmic.systemaudio")
    private let targetFormat = AVAudioFormat(standardFormatWithSampleRate: 48_000, channels: 1)!
    private var stream: SCStream?
    private var sourceFormat: AVAudioFormat?
    private var converter: AVAudioConverter?
    private var pending: AVAudioPCMBuffer?
    private var converted: AVAudioPCMBuffer?
    private var inputDelivered = false

    init(mixer: SystemAudioMixer) {
        self.mixer = mixer
        super.init()
    }

    var isRunning: Bool { stream != nil }

    func start() async throws {
        guard stream == nil else { return }
        if !CGPreflightScreenCaptureAccess() {
            _ = CGRequestScreenCaptureAccess()
        }
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: false)
        guard let display = content.displays.first else {
            throw AudioError("Layar untuk menangkap audio sistem tidak ditemukan.")
        }
        let filter = SCContentFilter(display: display, excludingApplications: [], exceptingWindows: [])
        let configuration = SCStreamConfiguration()
        configuration.capturesAudio = true
        configuration.excludesCurrentProcessAudio = true
        if #available(macOS 15, *) {
            configuration.captureMicrophone = false
        }
        configuration.width = 2
        configuration.height = 2
        configuration.minimumFrameInterval = CMTime(value: 1, timescale: 1)

        let stream = SCStream(filter: filter, configuration: configuration, delegate: nil)
        try stream.addStreamOutput(self, type: .audio, sampleHandlerQueue: queue)
        try await stream.startCapture()
        self.stream = stream
    }

    func stop() {
        guard let stream else { return }
        self.stream = nil
        Task { try? await stream.stopCapture() }
    }
}

extension SystemAudioCapture: SCStreamOutput {
    func stream(_ stream: SCStream, didOutputSampleBuffer sampleBuffer: CMSampleBuffer, of type: SCStreamOutputType) {
        guard type == .audio,
              CMSampleBufferGetNumSamples(sampleBuffer) > 0,
              let description = CMSampleBufferGetFormatDescription(sampleBuffer) else { return }
        let format = AVAudioFormat(cmAudioFormatDescription: description)

        if sourceFormat != format || converter == nil {
            sourceFormat = format
            converter = AVAudioConverter(from: format, to: targetFormat)
            pending = nil
            converted = nil
        }
        guard let converter else { return }

        let frames = Int(CMSampleBufferGetNumSamples(sampleBuffer))
        if pending?.frameCapacity ?? 0 < frames {
            pending = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: AVAudioFrameCount(frames))
        }
        guard let pending, pending.frameCapacity >= frames else { return }
        pending.frameLength = AVAudioFrameCount(frames)
        let copyStatus = CMSampleBufferCopyPCMDataIntoAudioBufferList(
            sampleBuffer, at: 0, frameCount: Int32(frames), into: pending.mutableAudioBufferList
        )
        guard copyStatus == noErr else { return }

        if converted?.frameCapacity ?? 0 < frames * 2 {
            converted = AVAudioPCMBuffer(pcmFormat: targetFormat, frameCapacity: AVAudioFrameCount(frames * 2))
        }
        guard let converted else { return }

        inputDelivered = false
        while true {
            converted.frameLength = 0
            let result = converter.convert(to: converted, error: nil) { _, status in
                if self.inputDelivered {
                    status.pointee = .endOfStream
                    return nil
                }
                self.inputDelivered = true
                status.pointee = .haveData
                return self.pending
            }
            guard result != .error, converted.frameLength > 0,
                  let samples = converted.floatChannelData?[0] else { return }
            mixer.push(samples, count: Int(converted.frameLength))
            if result != .haveData { return }
        }
    }
}
