import AppKit
import AVFoundation
import SwiftUI

@MainActor
final class VirtualMicModel: ObservableObject {
    @Published private(set) var inputs: [AudioDevice] = []
    @Published private(set) var output: AudioDevice?
    @Published var selectedInput: AudioDeviceID = 0
    @Published var settings = AudioSettings() {
        didSet { session?.apply(settings) }
    }
    @Published private(set) var running = false
    @Published private(set) var starting = false
    @Published private(set) var error: String?

    private var session: MicrophoneSession?
    private var observers: [NSObjectProtocol] = []

    var status: String {
        if running { return "Mikrofon virtual aktif" }
        if starting { return "Menyiapkan mikrofon…" }
        return "Mikrofon virtual berhenti"
    }

    func toggleSession() {
        if running {
            stop()
        } else {
            Task { await start() }
        }
    }

    func refreshDevices() {
        let devices = AudioDevice.list()
        let availableInputs = devices.filter { $0.hasInput && !$0.isVirtualCable }
        let virtualOutput = devices.first { $0.hasVirtualOutput && $0.hasInput }
        if running, (virtualOutput?.id != output?.id || !availableInputs.contains { $0.id == selectedInput }) {
            stop()
            error = "Perangkat audio terlepas. Pilih mikrofon, lalu mulai lagi."
        }

        inputs = availableInputs
        output = virtualOutput
        if !inputs.contains(where: { $0.id == selectedInput }) {
            let defaultInput = AudioDevice.defaultInput
            selectedInput = inputs.first { $0.id == defaultInput }?.id ?? inputs.first?.id ?? 0
        }
    }

    private func start() async {
        guard !starting, !running else { return }
        error = nil
        refreshDevices()
        guard output != nil, selectedInput != 0 else {
            error = output == nil ? "BlackHole 2ch belum terdeteksi." : "Mikrofon sumber belum terdeteksi."
            return
        }
        starting = true
        defer { starting = false }

        let allowed = await AVCaptureDevice.requestAccess(for: .audio)
        guard allowed else {
            error = "Aktifkan izin Saring Mic di Pengaturan Sistem → Privasi & Keamanan → Mikrofon."
            return
        }

        refreshDevices()
        guard let input = inputs.first(where: { $0.id == selectedInput }), let output else {
            error = "Perangkat audio berubah. Pilih mikrofon dan coba lagi."
            return
        }

        do {
            let session = try MicrophoneSession(settings: settings)
            try session.start(input: input, output: output)
            self.session = session
            running = true
            observers = session.engines.map { engine in
                NotificationCenter.default.addObserver(
                    forName: .AVAudioEngineConfigurationChange, object: engine, queue: nil
                ) { [weak self] _ in
                    Task { @MainActor in self?.handleConfigurationChange() }
                }
            }
            handleConfigurationChange()
        } catch {
            self.error = "Gagal memulai audio. \(error.localizedDescription)"
        }
    }

    func stop() {
        for observer in observers { NotificationCenter.default.removeObserver(observer) }
        observers.removeAll()
        session?.stop()
        session = nil
        running = false
    }

    private func handleConfigurationChange() {
        guard let session, !session.isRunning else { return }
        stop()
        refreshDevices()
        error = "Konfigurasi audio berubah. Klik Mulai untuk menyambungkan kembali."
    }
}

@MainActor
struct VirtualMicView: View {
    @ObservedObject var model: VirtualMicModel
    @Binding var voiceTestDevice: AudioDevice?

    var body: some View {
        VStack(alignment: .leading, spacing: 20) {
            HStack(spacing: 13) {
                Image(nsImage: NSApplication.shared.applicationIconImage)
                    .resizable()
                    .scaledToFit()
                    .frame(width: 52, height: 52)
                    .accessibilityHidden(true)
                VStack(alignment: .leading, spacing: 4) {
                    Text("Saring Mic").font(.title2.bold())
                    Text(model.status).font(.subheadline).foregroundStyle(.secondary)
                }
            }

            VStack(spacing: 14) {
                HStack {
                    Picker("Mikrofon sumber", selection: $model.selectedInput) {
                        if model.inputs.isEmpty { Text("Tidak ada perangkat").tag(AudioDeviceID(0)) }
                        ForEach(model.inputs) { device in
                            Text(device.name).tag(device.id)
                        }
                    }
                    .disabled(model.running || model.starting || model.inputs.isEmpty)

                    Button {
                        model.refreshDevices()
                    } label: {
                        Image(systemName: "arrow.clockwise")
                    }
                    .help("Segarkan daftar perangkat")
                    .accessibilityLabel("Segarkan daftar perangkat")
                }

                AudioSettingsControls(settings: $model.settings)

                Divider()

                HStack {
                    Text("Output virtual")
                    Spacer()
                    Text(model.output?.name ?? "BlackHole 2ch belum terdeteksi")
                        .foregroundStyle(.secondary)
                        .multilineTextAlignment(.trailing)
                }
                .font(.callout)
            }
            .padding(16)
            .background(.background, in: RoundedRectangle(cornerRadius: 14))

            if let error = model.error {
                Label(error, systemImage: "exclamationmark.triangle")
                    .font(.callout)
                    .foregroundStyle(.orange)
            } else if model.output == nil {
                Link("Instal BlackHole 2ch", destination: URL(string: "https://github.com/ExistentialAudio/BlackHole/wiki/Installation")!)
                    .font(.callout)
            } else {
                Text("Pilih BlackHole 2ch sebagai mikrofon di aplikasi tujuan.")
                    .font(.callout)
                    .foregroundStyle(.secondary)
            }

            HStack {
                Button {
                    voiceTestDevice = model.inputs.first { $0.id == model.selectedInput }
                } label: {
                    Label("Tes Suara", systemImage: "waveform")
                }
                .controlSize(.large)
                .disabled(model.starting || model.running || model.selectedInput == 0)

                Spacer()
                Button(model.running ? "Berhenti" : "Mulai", action: model.toggleSession)
                .buttonStyle(.borderedProminent)
                .controlSize(.large)
                .disabled(model.starting || model.selectedInput == 0 || model.output == nil)
            }
        }
        .padding(22)
        .frame(width: 460, alignment: .leading)
        .sheet(item: $voiceTestDevice) { VoiceTestView(device: $0, settings: $model.settings) }
        .onAppear { model.refreshDevices() }
        .onDisappear { voiceTestDevice = nil }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in
            model.refreshDevices()
        }
    }
}

struct AudioSettingsControls: View {
    @Binding var settings: AudioSettings

    private var toneSelection: Binding<AudioTone> {
        Binding {
            settings.tone
        } set: { tone in
            var updated = settings
            updated.tone = tone
            if tone == AudioToneConcert {
                updated.suppression = 0
                updated.echo = 100
                updated.reverb = 100
            }
            settings = updated
        }
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Picker("Karakter vokal", selection: toneSelection) {
                Text("Netral").tag(AudioToneClean)
                Text("Studio").tag(AudioToneStudio)
                Text("Vokal Konser").tag(AudioToneConcert)
            }
            .help("Studio memperjelas ucapan. Vokal Konser memakai EQ dan kompresi untuk nyanyian, serta menyalakan Echo dan Reverb.")
            levelSlider("Penyaring bising", level: $settings.suppression)
            levelSlider("Echo ringan", level: $settings.echo)
                .help("Tambahkan satu pantulan pendek pada suara.")
            levelSlider("Reverb", level: $settings.reverb)
                .help("Tambahkan gema ruangan yang memudar.")
        }
    }

    private func levelSlider(_ title: String, level: Binding<UInt32>) -> some View {
        let value = Binding(get: { Double(level.wrappedValue) }, set: { level.wrappedValue = UInt32($0.rounded()) })
        return HStack {
            Text(title)
                .frame(width: 112, alignment: .leading)
                .accessibilityHidden(true)
            Slider(value: value, in: 0...100, step: 1)
                .accessibilityLabel(Text(title))
                .accessibilityValue(Text("\(level.wrappedValue)%"))
            Text("\(level.wrappedValue)%")
                .monospacedDigit()
                .frame(width: 42, alignment: .trailing)
                .accessibilityHidden(true)
        }
    }
}

@MainActor
struct VirtualMicMenu: View {
    @ObservedObject var model: VirtualMicModel
    let isTesting: Bool
    @Environment(\.openWindow) private var openWindow

    var body: some View {
        Text(model.status)
        if let error = model.error {
            Text(error)
        }
        Button(model.running ? "Berhenti" : "Mulai", action: model.toggleSession)
            .disabled(model.starting || isTesting)

        Divider()
        Button("Buka Pengaturan…") {
            openWindow(id: "virtual-mic")
            if #available(macOS 14, *) {
                NSApp.activate()
            } else {
                NSApp.activate(ignoringOtherApps: true)
            }
        }
        Button("Keluar dari Saring Mic") {
            model.stop()
            NSApp.terminate(nil)
        }
        .keyboardShortcut("q")
    }
}

@main
struct VirtualMicApp: App {
    @StateObject private var model = VirtualMicModel()
    @State private var voiceTestDevice: AudioDevice?

    var body: some Scene {
        Window("Saring Mic", id: "virtual-mic") {
            VirtualMicView(model: model, voiceTestDevice: $voiceTestDevice)
        }
        .windowResizability(.contentSize)

        MenuBarExtra("Saring Mic", systemImage: model.running ? "mic.fill" : "mic") {
            VirtualMicMenu(model: model, isTesting: voiceTestDevice != nil)
        }
    }
}
