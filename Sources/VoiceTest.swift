import AVFoundation
import SwiftUI

@MainActor
private final class VoiceTestModel: ObservableObject {
    enum Version {
        case original
        case processed
        case withoutTone
    }

    @Published private(set) var preparing = false
    @Published private(set) var recording = false
    @Published private(set) var playing: Version?
    @Published private(set) var original: AVAudioPCMBuffer?
    @Published private(set) var error: String?

    private var storage: VoiceRecording?
    private var playback: AVAudioEngine?
    private var player: AVAudioPlayerNode?
    private var recordingTask: Task<Void, Never>?

    func record(device: AudioDevice) {
        guard !preparing, !recording else { return }
        stopPlayback()
        error = nil
        preparing = true
        recordingTask = Task {
            let allowed = await AVCaptureDevice.requestAccess(for: .audio)
            guard !Task.isCancelled else { return }
            guard allowed else {
                preparing = false
                error = "Aktifkan izin Saring Mic di Pengaturan Sistem → Privasi & Keamanan → Mikrofon."
                return
            }
            do {
                let storage = try VoiceRecording(device: device)
                self.storage = storage
                try await storage.start()
                guard !Task.isCancelled else { return }
                preparing = false
                original = nil
                recording = true
                try await Task.sleep(for: .seconds(5))
                finishRecording()
            } catch is CancellationError {
                return
            } catch {
                guard !Task.isCancelled else { return }
                storage?.stop()
                storage = nil
                preparing = false
                self.error = error.localizedDescription
            }
        }
    }

    func finishRecording() {
        guard let storage else { return }
        recordingTask?.cancel()
        self.storage = nil
        recording = false

        do {
            original = try storage.finish()
        } catch {
            self.error = error.localizedDescription
        }
    }

    func play(_ version: Version, settings: AudioSettings) {
        guard let original else { return }
        stopPlayback()

        let buffer: AVAudioPCMBuffer
        do {
            var playbackSettings = settings
            if version == .withoutTone { playbackSettings.tone = AudioToneClean }
            buffer = version == .original ? original : try render(original, settings: playbackSettings)
        } catch {
            self.error = error.localizedDescription
            return
        }

        let playback = AVAudioEngine()
        let player = AVAudioPlayerNode()
        playback.attach(player)
        playback.connect(player, to: playback.mainMixerNode, format: buffer.format)
        do {
            try playback.start()
        } catch {
            self.error = "Gagal memutar rekaman. \(error.localizedDescription)"
            return
        }

        error = nil
        self.playback = playback
        self.player = player
        playing = version
        player.scheduleBuffer(buffer, completionCallbackType: .dataPlayedBack) { [weak self, weak player] _ in
            Task { @MainActor in
                guard let self, let player, self.player === player else { return }
                self.stopPlayback()
            }
        }
        player.play()
    }

    private func render(_ original: AVAudioPCMBuffer, settings: AudioSettings) throws -> AVAudioPCMBuffer {
        let count = Int(original.frameLength)
        let frames = AVAudioFrameCount(audio_preview_output_count(count, settings.echo, settings.reverb))
        guard let output = AVAudioPCMBuffer(pcmFormat: original.format, frameCapacity: frames),
              let inputSamples = original.floatChannelData?[0],
              let outputSamples = output.floatChannelData?[0],
              audio_preview_render(inputSamples, outputSamples, count,
                                   settings.suppression, settings.tone, settings.echo, settings.reverb) else {
            throw AudioError("Efek audio gagal memproses rekaman.")
        }
        output.frameLength = frames
        return output
    }

    func stopPlayback() {
        let previous = player
        player = nil
        previous?.stop()
        playback?.stop()
        playback = nil
        playing = nil
    }

    func close() {
        recordingTask?.cancel()
        preparing = false
        storage?.stop()
        storage = nil
        recording = false
        stopPlayback()
        original = nil
    }
}

@MainActor
struct VoiceTestView: View {
    let device: AudioDevice
    @Binding var settings: AudioSettings
    @Environment(\.dismiss) private var dismiss
    @StateObject private var model = VoiceTestModel()

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            Text("Tes Suara").font(.title2.bold())
            VStack(alignment: .leading, spacing: 4) {
                Label(device.name, systemImage: "mic")
                Text("Rekam hingga 5 detik, lalu bandingkan suara asli dengan pengaturan efek yang dipilih.")
                    .foregroundStyle(.secondary)
            }
            .font(.callout)

            HStack(spacing: 10) {
                Button(model.recording ? "Selesai Merekam" : "Mulai Rekam") {
                    if model.recording {
                        model.finishRecording()
                    } else {
                        model.record(device: device)
                    }
                }
                .disabled(model.preparing)
                .buttonStyle(.borderedProminent)

                if model.recording {
                    Label("Merekam…", systemImage: "record.circle")
                        .foregroundStyle(.red)
                } else if model.preparing {
                    Text("Menyiapkan mikrofon…").foregroundStyle(.secondary)
                }
            }

            AudioSettingsControls(settings: $settings)

            HStack(spacing: 10) {
                Button { model.play(.original, settings: settings) } label: {
                    Label("Putar Asli", systemImage: "play.fill")
                }
                .disabled(model.original == nil || model.recording || model.preparing)
                Button { model.play(.processed, settings: settings) } label: {
                    Label("Putar dengan Efek", systemImage: "play.fill")
                }
                .disabled(model.original == nil || model.recording || model.preparing)
                if model.playing != nil {
                    Button("Hentikan", action: model.stopPlayback)
                }
            }

            if settings.tone != AudioToneClean {
                Button {
                    model.play(.withoutTone, settings: settings)
                } label: {
                    Label(settings.tone == AudioToneStudio ? "Putar Tanpa Studio" : "Putar Tanpa EQ dan Kompresi", systemImage: "play.fill")
                }
                .disabled(model.original == nil || model.recording || model.preparing)
                .help("Bandingkan Studio dengan pengaturan penyaring bising, Echo, dan Reverb yang sama.")
            }

            if let error = model.error {
                Text(error).foregroundStyle(.orange).font(.callout)
            }

            HStack {
                Spacer()
                Button("Tutup") { dismiss() }
                    .keyboardShortcut(.cancelAction)
            }
        }
        .padding(22)
        .frame(width: 430, alignment: .leading)
        .onChange(of: settings) { _ in
            if model.playing != .original { model.stopPlayback() }
        }
        .onDisappear { model.close() }
    }
}
