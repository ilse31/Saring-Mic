# Audio sistem ke mikrofon virtual (karaoke)

## Intent

Mencampur audio internal Mac (YouTube, musik, game) ke output mikrofon virtual
BlackHole, sehingga aplikasi tujuan (game, Discord) mendengar vokal + musik.
Use case utama: karaoke.

## Keputusan

- Capture via **ScreenCaptureKit** (`SCStream`, audio only, macOS 13+).
  Filter: semua aplikasi; `excludesCurrentProcessAudio = true`.
  Tidak ada pemilih aplikasi spesifik (YAGNI — bisa ditambah nanti).
- Audio sistem **tidak** melewati RNNoise/efek vokal; dicampur setelah
  `audio_pipeline_render` di render block `AVAudioSourceNode`, lalu di-clip
  ke [-1, 1].
- UI: toggle **Sertakan audio sistem** + slider **Volume audio sistem**
  (default 70%). Bisa dinyalakan sebelum Mulai; diterapkan live saat berjalan.
- Izin: Screen Recording (TCC). Preflight `CGPreflightScreenCaptureAccess`,
  request jika belum, error diarahkan ke Pengaturan → Privasi & Keamanan.

## Implementasi

- `Sources/SystemAudio.swift` (baru):
  - `PCMRingBuffer` — ring float SPSC + NSLock, drop-oldest saat penuh
    (16384 frame ≈ 340 ms @48 kHz).
  - `SystemAudioMixer` — push (dari capture) + mix (di render block,
    additive ke L/R, gain = volume/100).
  - `SystemAudioCapture` — `SCStreamOutput`; konversi `CMSampleBuffer` →
    `AVAudioPCMBuffer` via `CMSampleBufferCopyPCMDataIntoAudioBufferList`,
    lalu `AVAudioConverter` → mono float 48 kHz → mixer.push.
- `MicrophoneSession`: punya `mixer` + `systemAudio`; `startSystemAudio`,
  `stopSystemAudio`, `setSystemAudioVolume`; render block memanggil
  `mixer.mix` setelah `audio_pipeline_render`; `stop()` ikut stop capture.
- `VirtualMicModel`: `includeSystemAudio`, `systemAudioVolume`; apply live
  via Task, error → status bar.
- `build.sh --test`: tambah `Sources/SystemAudio.swift` ke baris swiftc
  capture-test.

## Non-goals

- Tidak mengubah output speaker user (capture only).
- Tidak ada per-app picker, tidak ada Windows port (bisa menyusul;
  NAudio punya `WasapiLoopbackCapture`).
- Tidak melewati voice effects — musik tetap dry.
