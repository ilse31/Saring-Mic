# Saring Mic

Aplikasi macOS dan Windows yang meneruskan suara dari mikrofon pilihanmu ke perangkat audio virtual.
RNNoise memproses suara secara lokal. Output selalu dua kanal mono yang identik.

Paket yang dipublikasikan tersedia di [GitHub Releases](https://github.com/ilse31/Saring-Mic/releases).

## Setup di Windows

### 1. Pilih paket Saring Mic

Buka **Settings → System → About**, lalu lihat **System type** di bagian
**Device specifications**. [Panduan Microsoft](https://support.microsoft.com/en-us/windows/experience/find-information-about-your-windows-device)

| Tipe prosesor | Paket Saring Mic |
| --- | --- |
| x64 (Intel atau AMD) | `Saring-Mic-Windows-x64.zip` |
| ARM64 (Windows on Arm) | `Saring-Mic-Windows-arm64.zip` |

Ekstrak seluruh ZIP dengan **Extract All**. Simpan `Saring Mic.exe` dan semua
file pendampingnya di folder hasil ekstrak. Runtime .NET sudah tersedia di
paket. Jika kamu memakai kode sumber, ikuti
[Build Windows](#build-windows).

### 2. Pasang driver VB-CABLE

Cara tercepat: buka `Saring Mic.exe` dan klik **Pasang VB-CABLE** — aplikasi
mengunduh paket resmi lalu menjalankan installer (Windows akan meminta izin
administrator). Alternatifnya, unduh paket **VB-CABLE** untuk Windows dari
situs resmi. Untuk Windows on Arm, pilih paket yang mencantumkan dukungan
**ARM64**. [Unduh VB-CABLE](https://vb-audio.com/Cable/)

1. Ekstrak seluruh isi ZIP driver. Klik kanan `VBCABLE_Setup_x64.exe` lalu pilih
   **Run as administrator**. Nama installer 64-bit ini juga dipakai di paket
   VB-CABLE yang mendukung ARM64.
2. Klik **Install Driver**, lalu restart Windows. Setelah masuk kembali, buka
   **Settings → System → Sound** dan cek bahwa **CABLE Input** muncul di
   **Output** serta **CABLE Output** muncul di **Input**.
   [Panduan VB-CABLE](https://vb-audio.com/Cable/VBCABLE_ReferenceManual.pdf#page=3)

### 3. Aktifkan Saring Mic dan pilih mikrofon di aplikasi tujuan

1. Hubungkan mikrofon atau headset. Buka `Saring Mic.exe`, klik **Segarkan** jika
   daftar perangkat belum diperbarui, lalu pilih perangkat fisik di
   **Mikrofon sumber**.
2. Biarkan **Penyaring bising** di **100%** untuk pengujian awal, lalu klik **Mulai**. Status akan berubah menjadi
   **Mikrofon virtual aktif**.
3. Pilih **CABLE Output (VB-Audio Virtual Cable)** sebagai **Microphone** di
   pengaturan audio Zoom atau Discord, atau sebagai perangkat **Audio Input
   Capture** di OBS. Bicara dan cek apakah indikator input di aplikasi tujuan
   bergerak.
4. Gunakan speaker atau headphone untuk output suara Windows dan aplikasi
   panggilan. Dengan begitu, suara dari panggilan dan aplikasi lain tetap
   terdengar di speaker atau headphone.

Alur suara yang diproses adalah `Mikrofon fisik → Saring Mic → CABLE Input →
CABLE Output → Zoom / Discord / OBS`.

### 4. Bagikan audio sistem untuk karaoke atau streaming

Aktifkan **Sertakan audio sistem** untuk mencampur musik atau suara aplikasi
dengan mikrofon yang sudah diproses. Atur **Volume audio sistem** (awal **70%**)
untuk menyeimbangkannya dengan vokal. Sakelar dan volume bisa diubah selagi
mikrofon virtual aktif.

Windows menangkap suara yang diputar pada speaker atau headphone default saat
fitur diaktifkan. Jika mengganti output, matikan lalu aktifkan kembali sakelarnya.
Aplikasi tujuan tetap memakai **CABLE Output** sebagai mikrofon. Suara peserta
panggilan juga bisa ikut terkirim jika diputar lewat perangkat yang sama.

### 5. Tes Suara dan kontrol dari system tray

Untuk membandingkan efek, klik **Berhenti** jika mikrofon virtual sedang aktif.
Di **Tes Suara**, klik **Mulai Rekam**, lalu bicara hingga lima detik atau klik
**Selesai Rekam**. Pilih **Putar Asli** dan **Putar dengan Efek** untuk mendengar
perbedaannya. Tes ini juga bisa dipakai sebelum VB-CABLE dipasang.

Menutup jendela menyembunyikan Saring Mic ke system tray. Mikrofon virtual tetap
aktif jika sebelumnya sudah dimulai, dan rekaman tes dibuang dari memori. Klik
kanan ikon tray untuk **Buka Pengaturan**, **Berhenti**, atau **Keluar dari Saring Mic**.

### Jika ada masalah di Windows

| Gejala | Yang perlu diperiksa |
| --- | --- |
| Tombol **Mulai** tidak aktif | Selesaikan Tes Suara jika sedang merekam. Klik **Segarkan**, lalu pilih mikrofon fisik dan pastikan **CABLE Input** serta **CABLE Output** aktif di pengaturan suara Windows. |
| Mikrofon fisik tidak muncul atau gagal merekam | Pastikan Windows mendeteksi mikrofon di **Settings → System → Sound → Input**. Di Windows 11, buka **Settings → Privacy & security → Microphone**, lalu aktifkan **Microphone access**, **Let apps access your microphone**, dan **Let desktop apps access your microphone**. [Panduan izin mikrofon Microsoft](https://support.microsoft.com/en-us/windows/privacy/turn-on-app-permissions-for-your-microphone-in-windows) |
| **Tes Suara** berhasil, tetapi aplikasi tujuan tidak menerima suara | Pastikan status Saring Mic **Mikrofon virtual aktif** dan aplikasi tujuan memakai **CABLE Output**. Uji juga **CABLE Output** dari **Settings → System → Sound → Input** untuk memeriksa sinyal sebelum masuk ke aplikasi tujuan. [Panduan tes mikrofon Microsoft](https://support.microsoft.com/en-us/windows/hardware/drivers/how-to-set-up-and-test-microphones-in-windows) |
| Suara panggilan atau suara sistem ikut masuk ke mikrofon virtual | Matikan **Sertakan audio sistem** jika hanya ingin mengirim suara mikrofon. Gunakan speaker atau headphone untuk output Windows dan panggilan. **CABLE Input** dipakai Saring Mic untuk mengirim campuran ke mikrofon virtual. |
| `Saring Mic.exe` gagal dibuka setelah dipindahkan | Ekstrak ulang ZIP sesuai tipe prosesor, lalu jalankan EXE dari folder hasil ekstrak beserta file pendampingnya. |

### Build Windows

Gunakan Python 3.12+, [Zig 0.15.2](https://ziglang.org/download/) dan
[.NET 10 SDK](https://dotnet.microsoft.com/download/dotnet/10.0) di PATH. Dari
root repo di Windows atau macOS, jalankan:

```sh
python3 Windows/build.py
python3 Windows/build.py --arch arm64
```

Di Windows, gunakan `py -3` jika perintah `python3` tidak tersedia.
Hasil rilis ada di `.build/win-x64/` atau `.build/win-arm64/`. Distribusikan
seluruh folder. Runtime .NET sudah disertakan dan VB-CABLE dipasang terpisah.

### Uji port Windows di macOS

Jalankan tes macOS untuk membangun mesin C, lalu uji penghubung .NET dengan mesin
yang sama. Tes ini mencakup output stereo dual mono, bypass, dan pemutaran rekaman
asli serta yang sudah diproses.

```sh
./build.sh --test
mkdir -p .build/windows-audio-smoke
xcrun clang -dynamiclib .build/AudioPipeline.o .build/rnnoise-0.2/.libs/librnnoise.a \
  -o .build/windows-audio-smoke/libSaringMicAudio.dylib
DYLD_LIBRARY_PATH="$PWD/.build/windows-audio-smoke" \
  dotnet run --project Tests/WindowsAudioSmoke --artifacts-path .build/windows-dotnet -p:NoWarn=CA1416
```

## Menjalankan di macOS

1. Instal BlackHole 2ch satu kali. Cara tercepat: buka `Saring Mic.app` dan
   klik **Pasang BlackHole 2ch** — aplikasi mengunduh installer resmi lalu
   membukanya; selesaikan instalasi di jendela Installer dan restart Mac jika
   diminta. Alternatifnya, instal lewat Homebrew:

   ```sh
   brew install --cask blackhole-2ch
   ```

   [Installer resmi BlackHole](https://github.com/ExistentialAudio/BlackHole/wiki/Installation) juga bisa dipakai.

2. Ekstrak `Saring-Mic-macOS-arm64.zip` untuk Apple Silicon atau
   `Saring-Mic-macOS-x64.zip` untuk Intel, lalu buka `Saring Mic.app`.
   Jika membangun dari kode sumber, app tersedia di `.build`.
   Dari ikon mikrofon di menu bar,
   pilih **Buka Pengaturan…** untuk membuka jendela. Pilih **Mikrofon sumber**,
   atur **Penyaring bising**, lalu klik **Mulai**. Izinkan akses mikrofon
   ketika macOS menanyakannya.

3. Di Zoom, Discord, atau OBS, pilih **BlackHole 2ch** sebagai mikrofon.
   Persentase efek bisa diubah saat aplikasi berjalan untuk membandingkan suara.
   Klik **Berhenti** untuk menghentikan pengambilan audio.

### Karaoke: ikutkan suara sistem

Aktifkan **Sertakan audio sistem** untuk mencampur suara YouTube, musik, atau
aplikasi lain ke mikrofon virtual — vokal dan musik terdengar di game atau
aplikasi panggilan. Atur **Volume audio sistem** untuk menyeimbangkan musik
dengan suara kamu. Audio sistem tidak melewati penyaring bising dan efek
vokal.

Fitur ini menangkap audio lewat ScreenCaptureKit dan memerlukan izin
**Rekaman Layar & Audio Sistem**: buka **Pengaturan Sistem → Privasi &
Keamanan → Rekaman Layar & Audio Sistem**, aktifkan **Saring Mic**, lalu
**keluar dan buka ulang aplikasi** — macOS baru menerapkan izin setelah
aplikasi dibuka ulang. Kamu tetap mendengar suara sistem seperti biasa
karena fitur ini hanya menyalin, bukan mengalihkan, audio. Karena aplikasi
memakai tanda tangan ad-hoc, izin ini perlu diaktifkan ulang setiap kali
aplikasi diperbarui.

Saring Mic tampil di menu bar tanpa ikon Dock. Menutup jendela pengaturan
membiarkan mikrofon virtual tetap aktif. Gunakan **Mulai** atau **Berhenti**
dari menu bar untuk mengontrol mikrofon, atau pilih **Keluar dari Saring Mic**
untuk menutup aplikasi sepenuhnya.

Jika driver baru dipasang saat aplikasi terbuka, klik tombol segarkan di sebelah
pemilih mikrofon. Jika izin mikrofon pernah ditolak, aktifkan **Saring Mic** di
**Pengaturan Sistem → Privasi & Keamanan → Mikrofon**. Pertahankan headphone
atau speaker sebagai output aplikasi panggilan.

Jika Gatekeeper menahan paket dari GitHub Releases, verifikasi ZIP dengan
`SHA256SUMS.txt`, lalu ikuti petunjuk Apple untuk membuka aplikasi dari sumber
yang kamu percayai. [Panduan Apple](https://support.apple.com/en-us/102445)

## Efek dan Tes Suara

**Penyaring bising**, **Echo ringan**, dan **Reverb** bisa diatur secara terpisah
dari **0%** hingga **100%**. Nilai awalnya masing-masing **100%, 0%, dan 0%**.
Untuk setiap efek, 0% mematikannya dan 100% memakai kekuatan penuh yang sama
dengan pengaturan aktif di versi sebelumnya.

Untuk memeriksa suara langsung di aplikasi, pilih mikrofon lalu klik **Tes Suara**
sebelum mengaktifkan output virtual. Klik **Mulai Rekam**, bicara atau bernyanyi hingga lima detik,
lalu gunakan **Putar Asli** dan **Putar dengan Efek** untuk membandingkan rekaman
yang sama. Ubah persentasenya lalu klik **Putar dengan Efek** lagi untuk
memproses ulang rekaman yang sama. Untuk mengecek suara kipas, rekam beberapa
detik saat kipas menyala dan bandingkan **Putar Asli** dengan penyaring **100%**
serta Echo dan Reverb di **0%**.

- **Studio** mengurangi gemuruh dan frekuensi yang membuat suara terdengar tebal,
  memperjelas artikulasi, dan meratakan volume. Saat karakter vokal selain Netral
  aktif, gunakan **Putar Tanpa Karakter Vokal** untuk membandingkan dengan pengaturan
  penyaring bising serta Echo dan Reverb yang sama.
- Pilih **Karakter vokal → Vokal Konser** untuk bernyanyi. Preset memakai EQ parametrik
  dengan high-pass 90 Hz untuk meredam gemuruh, potongan 2,5 dB di 280 Hz untuk
  mengurangi suara mendem, dan tambahan 2,5 dB di 2,8 kHz untuk memperjelas vokal.
  Kompresi ringan meratakan bagian yang keras. Saat dipilih, preset menyalakan
  **Echo ringan** dan **Reverb** ke **100%**, serta mengatur **Penyaring bising**
  ke **0%**. Ketiga persentase bisa diubah lagi setelah memilih preset.
- **Serak Basah** menghangatkan suara lalu menambahkan distorsi halus, getaran
  serak, dan desah yang mengikuti volume bicara.
- **Suara Berat** menebalkan nada rendah dan meredupkan nada tinggi. Tinggi nada
  asli tidak diubah, sehingga tidak ada tambahan delay.
- **Echo ringan** mengatur volume satu pantulan pendek.
- **Reverb** mengatur volume gema ruangan yang memudar.

Pengaturan di Tes Suara juga dipakai ketika output BlackHole aktif. Tes ini bisa
dipakai tanpa BlackHole. Rekaman hilang saat panel ditutup.

## Build dan uji

Gunakan macOS dengan Xcode atau Command Line Tools. Target build adalah macOS 13
ke atas. Build pertama mengunduh rilis RNNoise 0.2 dari Xiph, memverifikasi
checksum, lalu menautkannya secara statis ke aplikasi.

```sh
./build.sh
open ".build/Saring Mic.app"
./build.sh --test
```

Uji otomatis mencakup bypass, routing dual mono, pemulihan saat buffer kosong,
atenuasi noise sintetis, EQ dan kompresi Studio dan Vokal Konser, karakter Serak Basah dan Suara Berat, Echo dan Reverb pada pratinjau
dan output langsung, serta konversi input 16, 44,1, serta 48 kHz.

## CI/CD dan rilis

GitHub Actions menjalankan build dan tes untuk macOS Apple Silicon dan Intel,
serta Windows x64 dan ARM64, pada pull request dan push ke `main`. Paket ZIP
tersedia di tab **Actions → Build and release**, termasuk untuk build manual.
Tes otomatis menggunakan audio sintetis dan dapat berjalan tanpa BlackHole,
VB-CABLE, atau mikrofon fisik.

Untuk memublikasikan rilis, buat tag `vX.Y.Z` dari commit `main` yang akan
dirilis dan push tag tersebut. Contoh untuk versi pertama.

```sh
git tag -a v0.1.0 -m "Saring Mic v0.1.0"
git push origin v0.1.0
```

Setelah semua build dan tes lulus, workflow memublikasikan empat ZIP bersama
`SHA256SUMS.txt` ke GitHub Releases. Versi aplikasi pada paket rilis mengikuti
tag. Kedua platform memeriksa rilis terbaru dari GitHub saat aplikasi dibuka
dan menawarkan tombol **Perbarui** yang mengunduh paket resmi, memverifikasi
checksum, lalu memasangnya secara otomatis. Build macOS memakai tanda tangan
ad-hoc dan belum dinotarisasi oleh Apple.
Paket Windows menyertakan runtime .NET dan memakai driver VB-CABLE yang dipasang terpisah.
