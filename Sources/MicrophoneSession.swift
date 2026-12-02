import AVFoundation
import CoreAudio
import Foundation

struct AudioError: LocalizedError {
    let message: String
    var errorDescription: String? { message }
    init(_ message: String) { self.message = message }
}

struct AudioSettings: Equatable {
    var suppression: UInt32 = 100
    var tone = AudioToneClean
    var echo: UInt32 = 0
    var reverb: UInt32 = 0
}

final class Pipeline {
    let pointer: OpaquePointer

    init() throws {
        guard let pointer = audio_pipeline_create() else {
            throw AudioError("RNNoise gagal dimulai.")
        }
        self.pointer = pointer
    }

    deinit { audio_pipeline_destroy(pointer) }
}

final class MicrophoneSession {
    private let capture = MicrophoneInput()
    private let playback = AVAudioEngine()
    private let pipeline: Pipeline
    private let mixer = SystemAudioMixer()
    private let systemAudio: SystemAudioCapture

    var engines: [AVAudioEngine] { [capture.engine, playback] }
    var isRunning: Bool { capture.engine.isRunning && playback.isRunning }

    init(settings: AudioSettings) throws {
        systemAudio = SystemAudioCapture(mixer: mixer)
        pipeline = try Pipeline()
        apply(settings)
    }

    func start(input: AudioDevice, output: AudioDevice) throws {
        let outputNode = playback.outputNode
        try MicrophoneInput.select(output, on: outputNode)

        guard outputNode.outputFormat(forBus: 0).channelCount >= 2,
              let stereo = AVAudioFormat(standardFormatWithSampleRate: 48_000, channels: 2) else {
            throw AudioError("Output stereo BlackHole tidak tersedia.")
        }

        let source = AVAudioSourceNode(format: stereo) { [pipeline, mixer] _, _, frames, buffers in
            let channels = UnsafeMutableAudioBufferListPointer(buffers)
            guard channels.count == 2,
                  let left = channels[0].mData?.assumingMemoryBound(to: Float.self),
                  let right = channels[1].mData?.assumingMemoryBound(to: Float.self) else {
                return kAudio_ParamError
            }
            audio_pipeline_render(pipeline.pointer, left, right, Int(frames))
            mixer.mix(left: left, right: right, count: Int(frames))
            return noErr
        }
        playback.attach(source)
        playback.connect(source, to: playback.mainMixerNode, format: stereo)

        do {
            try playback.start()
            guard MicrophoneInput.currentDevice(on: outputNode) == output.id else {
                throw AudioError("BlackHole tidak menjadi output Core Audio.")
            }
            try capture.start(device: input) { [pipeline] samples, count in
                audio_pipeline_capture(pipeline.pointer, samples, count)
            }
        } catch {
            stop()
            throw error
        }
    }

    func apply(_ settings: AudioSettings) {
        audio_pipeline_set_suppression(pipeline.pointer, settings.suppression)
        audio_pipeline_set_effects(pipeline.pointer, settings.tone, settings.echo, settings.reverb)
    }

    func startSystemAudio(volume: Float) async throws {
        mixer.gain = volume
        try await systemAudio.start()
    }

    func stopSystemAudio() {
        systemAudio.stop()
    }

    func setSystemAudioVolume(_ volume: Float) {
        mixer.gain = volume
    }

    func stop() {
        systemAudio.stop()
        capture.stop()
        playback.stop()
    }

    deinit { stop() }
}

final class MicrophoneInput {
    let engine = AVAudioEngine()
    private var inputTapInstalled = false

    func start(device: AudioDevice, consume: @escaping (UnsafePointer<Float>, Int) -> Void) throws {
        let inputNode = engine.inputNode
        try Self.select(device, on: inputNode)
        let format = inputNode.outputFormat(forBus: 0)
        guard format.sampleRate > 0, format.channelCount > 0 else {
            throw AudioError("Format input \(device.name) tidak tersedia.")
        }
        let ingest = try MicrophoneCapture(format: format, consume: consume)
        inputNode.installTap(onBus: 0, bufferSize: 480, format: format) { buffer, _ in
            ingest.accept(buffer)
        }
        inputTapInstalled = true

        do {
            try engine.start()
            guard Self.currentDevice(on: inputNode) == device.id else {
                throw AudioError("Core Audio tidak memakai mikrofon \(device.name).")
            }
        } catch {
            stop()
            throw error
        }
    }

    func stop() {
        engine.stop()
        if inputTapInstalled {
            engine.inputNode.removeTap(onBus: 0)
            inputTapInstalled = false
        }
    }

    deinit { stop() }

    static func select(_ device: AudioDevice, on node: AVAudioIONode) throws {
        guard let unit = node.audioUnit else { throw AudioError("Core Audio tidak tersedia.") }
        if currentDevice(on: node) == device.id { return }
        var id = device.id
        let setResult = AudioUnitSetProperty(
            unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0,
            &id, UInt32(MemoryLayout<AudioDeviceID>.size)
        )
        guard setResult == noErr else {
            throw AudioError("Gagal memilih \(device.name) (Core Audio \(setResult)).")
        }
        guard currentDevice(on: node) == device.id else {
            throw AudioError("Core Audio tidak memakai perangkat \(device.name).")
        }
    }

    static func currentDevice(on node: AVAudioIONode) -> AudioDeviceID? {
        guard let unit = node.audioUnit else { return nil }
        var id: AudioDeviceID = 0
        var size = UInt32(MemoryLayout<AudioDeviceID>.size)
        let result = AudioUnitGetProperty(
            unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &id, &size
        )
        return result == noErr ? id : nil
    }
}

final class MicrophoneCapture {
    private let consume: (UnsafePointer<Float>, Int) -> Void
    private let converter: AVAudioConverter?
    private let pending: AVAudioPCMBuffer?
    private let converted: AVAudioPCMBuffer?

    init(format: AVAudioFormat, consume: @escaping (UnsafePointer<Float>, Int) -> Void) throws {
        self.consume = consume
        guard format.commonFormat == .pcmFormatFloat32 && !format.isInterleaved else {
            throw AudioError("Format audio mikrofon tidak didukung oleh Core Audio.")
        }
        if format.sampleRate == 48_000 {
            converter = nil
            pending = nil
            converted = nil
        } else {
            guard let source = AVAudioFormat(standardFormatWithSampleRate: format.sampleRate, channels: 1),
                  let target = AVAudioFormat(standardFormatWithSampleRate: 48_000, channels: 1),
                  let converter = AVAudioConverter(from: source, to: target),
                  let pending = AVAudioPCMBuffer(pcmFormat: source, frameCapacity: 4096),
                  let converted = AVAudioPCMBuffer(pcmFormat: target, frameCapacity: 4096) else {
                throw AudioError("Format mikrofon tidak bisa dikonversi ke 48 kHz.")
            }
            self.converter = converter
            self.pending = pending
            self.converted = converted
        }
    }

    func accept(_ buffer: AVAudioPCMBuffer) {
        guard let converter, let pending, let converted else {
            publish(buffer)
            return
        }
        guard let samples = buffer.floatChannelData?[0], let scratch = pending.floatChannelData?[0] else { return }

        var offset: AVAudioFrameCount = 0
        while true {
            let result = converter.convert(to: converted, error: nil) { requested, status in
                let count = min(requested, buffer.frameLength - offset, pending.frameCapacity)
                guard count > 0 else {
                    status.pointee = .noDataNow
                    return nil
                }
                scratch.update(from: samples.advanced(by: Int(offset)), count: Int(count))
                offset += count
                pending.frameLength = count
                status.pointee = .haveData
                return pending
            }
            guard result != .error, converted.frameLength > 0 else { return }
            publish(converted)
            if result != .haveData { return }
        }
    }

    private func publish(_ buffer: AVAudioPCMBuffer) {
        guard let samples = buffer.floatChannelData?[0] else { return }
        consume(samples, Int(buffer.frameLength))
    }
}
