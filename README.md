# Saring Mic

Aplikasi macOS yang meneruskan suara dari mikrofon pilihanmu ke BlackHole 2ch.
RNNoise memproses suara secara lokal. Output selalu dua kanal mono yang identik.

## Menjalankan

1. Instal BlackHole 2ch satu kali. macOS akan meminta otorisasi administrator.

   ```sh
   brew install --cask blackhole-2ch
   ```

   [Installer resmi BlackHole](https://github.com/ExistentialAudio/BlackHole/wiki/Installation) juga bisa dipakai.

2. Buka `Saring Mic.app` hasil build di `.build`. Pilih **Mikrofon sumber**,
   aktifkan **Penyaring bising**, lalu klik **Mulai**. Izinkan akses mikrofon
   ketika macOS menanyakannya.

3. Di Zoom, Discord, atau OBS, pilih **BlackHole 2ch** sebagai mikrofon. Sakelar
   **Penyaring bising** bisa diubah saat aplikasi berjalan untuk membandingkan suara.
   Klik **Berhenti** untuk menghentikan pengambilan audio.

Jika driver baru dipasang saat aplikasi terbuka, klik tombol segarkan di sebelah
pemilih mikrofon. Jika izin mikrofon pernah ditolak, aktifkan **Saring Mic** di
**Pengaturan Sistem → Privasi & Keamanan → Mikrofon**. Pertahankan headphone
atau speaker sebagai output aplikasi panggilan.

## Build dan uji

Untuk memeriksa suara langsung di aplikasi, pilih mikrofon lalu klik **Tes Suara**
sebelum mengaktifkan output virtual. Klik **Mulai Rekam**, bicara hingga lima detik,
lalu gunakan **Putar Asli** dan **Putar dengan Efek** untuk membandingkan rekaman
yang sama. Ubah pengaturan dan putar lagi untuk mencoba kombinasi lain.

- **Studio** mengurangi gemuruh dan frekuensi yang membuat suara terdengar tebal,
  memperjelas artikulasi, dan meratakan volume. Saat Studio aktif, gunakan
  **Putar Tanpa Studio** untuk membandingkan dengan pengaturan penyaring bising
  dan Echo yang sama.
- **Echo ringan** menambahkan satu pantulan pendek. Sakelar ini terpisah dari Studio.

Pengaturan di Tes Suara juga dipakai ketika output BlackHole aktif. Tes ini bisa
dipakai tanpa BlackHole. Rekaman hilang saat panel ditutup.

Gunakan macOS dengan Xcode atau Command Line Tools. Target build adalah macOS 13
ke atas. Build pertama mengunduh rilis RNNoise 0.2 dari Xiph, memverifikasi
checksum, lalu menautkannya secara statis ke aplikasi.

```sh
./build.sh
open ".build/Saring Mic.app"
./build.sh --test
```

Uji otomatis mencakup bypass, routing dual mono, pemulihan saat buffer kosong,
atenuasi noise sintetis, EQ dan kompresi Studio, Echo pada pratinjau dan output
langsung, dan konversi input 16, 44,1, serta 48 kHz.
