import AVFoundation

final class VoiceRecording: NSObject, AVCaptureAudioDataOutputSampleBufferDelegate, @unchecked Sendable {
    private static let sessionQueue = DispatchQueue(label: "SaringMic.VoiceRecording.session")
    private static let sampleQueue = DispatchQueue(label: "SaringMic.VoiceRecording.samples")

    private let session = AVCaptureSession()
    private let buffer: AVAudioPCMBuffer
    private let lock = NSLock()
    private var sealed = false

    init(device: AudioDevice) throws {
        guard let uid = device.uid, let microphone = AVCaptureDevice(uniqueID: uid) else {
            throw AudioError("Mikrofon \(device.name) tidak tersedia. Pilih mikrofon lain atau segarkan daftar perangkat.")
        }
        guard let format = AVAudioFormat(standardFormatWithSampleRate: 48_000, channels: 1),
              let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: 5 * 48_000) else {
            throw AudioError("Buffer tes suara tidak tersedia.")
        }
        self.buffer = buffer
        super.init()

        // Bind the preview directly to its device so an audio-engine reconfiguration cannot stop the capture.
        let input = try AVCaptureDeviceInput(device: microphone)
        guard session.canAddInput(input) else {
            throw AudioError("Tes Suara tidak bisa memakai mikrofon \(device.name).")
        }
        session.addInput(input)
        let output = AVCaptureAudioDataOutput()
        guard session.canAddOutput(output) else {
            throw AudioError("Output perekaman Tes Suara tidak tersedia.")
        }
        output.audioSettings = [
            AVFormatIDKey: kAudioFormatLinearPCM,
            AVSampleRateKey: format.sampleRate,
            AVNumberOfChannelsKey: format.channelCount,
            AVLinearPCMBitDepthKey: 32,
            AVLinearPCMIsFloatKey: true
        ]
        output.setSampleBufferDelegate(self, queue: Self.sampleQueue)
        session.addOutput(output)
    }

    func start() async throws {
        let started = await withCheckedContinuation { continuation in
            Self.sessionQueue.async { [self] in
                session.startRunning()
                continuation.resume(returning: session.isRunning)
            }
        }
        guard started else { throw AudioError("Tes Suara gagal memulai mikrofon.") }
    }

    func stop() {
        lock.withLock { sealed = true }
        Self.sessionQueue.async { [self] in session.stopRunning() }
    }

    func finish() throws -> AVAudioPCMBuffer {
        stop()
        guard buffer.frameLength > 0 else {
            throw AudioError("Mikrofon tidak mengirim audio. Periksa sambungan atau pilih mikrofon lain.")
        }
        return buffer
    }

    func captureOutput(_ output: AVCaptureOutput, didOutput sampleBuffer: CMSampleBuffer, from connection: AVCaptureConnection) {
        guard let format = sampleBuffer.formatDescription?.audioStreamBasicDescription,
              format.mFormatID == kAudioFormatLinearPCM,
              format.mFormatFlags & kAudioFormatFlagIsFloat != 0,
              format.mSampleRate == buffer.format.sampleRate,
              format.mChannelsPerFrame == 1,
              format.mBytesPerFrame == MemoryLayout<Float>.stride else { return }
        lock.withLock {
            guard !sealed, let destination = buffer.floatChannelData?[0] else { return }
            let offset = Int(buffer.frameLength)
            let count = min(sampleBuffer.numSamples, Int(buffer.frameCapacity) - offset)
            guard count > 0 else { return }
            var audio = AudioBufferList(mNumberBuffers: 1, mBuffers: AudioBuffer(
                mNumberChannels: 1,
                mDataByteSize: UInt32(count * MemoryLayout<Float>.stride),
                mData: destination.advanced(by: offset)
            ))
            if CMSampleBufferCopyPCMDataIntoAudioBufferList(sampleBuffer, at: 0, frameCount: Int32(count), into: &audio) == noErr {
                buffer.frameLength += AVAudioFrameCount(count)
            }
        }
    }
}
