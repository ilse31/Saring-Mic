"""Publish Saring Mic for Windows using Python 3.12+, Zig 0.15.2 and .NET 10."""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile
import urllib.request


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--arch", choices=("x64", "arm64"), default="x64")
    args = parser.parse_args()

    root = Path(__file__).resolve().parent.parent
    os.chdir(root)
    output = Path(".build", f"win-{args.arch}").resolve()
    output.mkdir(parents=True, exist_ok=True)
    cache = Path(".build/windows-deps")
    cache.mkdir(parents=True, exist_ok=True)

    archive = cache / "rnnoise-0.2.tar.gz"
    expected = "90fce4b00b9ff24c08dbfe31b82ffd43bae383d85c5535676d28b0a2b11c0d37"
    with tempfile.TemporaryDirectory(dir=cache) as work:
        work = Path(work)
        download = work / archive.name
        release_archive = archive
        if not archive.exists():
            url = "https://github.com/xiph/rnnoise/releases/download/v0.2/rnnoise-0.2.tar.gz"
            with urllib.request.urlopen(url, timeout=60) as response, download.open("wb") as target:
                shutil.copyfileobj(response, target)
            release_archive = download

        if hashlib.sha256(release_archive.read_bytes()).hexdigest() != expected:
            parser.exit(1, f"Checksum RNNoise berbeda. Periksa {archive} lalu ulangi build.\n")
        if release_archive == download:
            download.replace(archive)

        with tarfile.open(archive) as release:
            release.extractall(work, filter="data")
        rnnoise = work / "rnnoise-0.2"
        source = rnnoise / "src"
        # Apply the same RNNoise 0.2 upstream fixes as build.sh.
        for name in ("vec_neon.h", "vec.h"):
            header = source / name
            header.write_bytes(header.read_bytes().replace(b'"os_support.h"', b'"common.h"')
                               .replace(b"OPUS_CLEAR", b"RNN_CLEAR"))

        sources = (
            "denoise", "rnn", "pitch", "kiss_fft", "celt_lpc", "nnet", "nnet_default",
            "parse_lpcnet_weights", "rnnoise_data", "rnnoise_tables",
        )
        cpu = {"x64": "x86_64", "arm64": "aarch64"}[args.arch]
        dll = work / "SaringMicAudio.dll"
        subprocess.run([
            "zig", "cc", "-target", f"{cpu}-windows-gnu", "-std=c11", "-O2", "-shared",
            "-I", rnnoise / "include", "-I", source,
            "Sources/AudioPipeline.c", "Windows/AudioPipeline.def",
            *(source / f"{name}.c" for name in sources),
            "-o", dll,
        ], check=True)

        subprocess.run([
            "dotnet", "publish", "Windows/SaringMic.csproj", "-c", "Release",
            "-r", f"win-{args.arch}", "--self-contained", "--artifacts-path",
            Path(".build/windows-dotnet").resolve(), "-o", output,
        ], check=True)
        shutil.copyfile(dll, output / dll.name)
        shutil.copyfile(rnnoise / "COPYING", output / "RNNoise-LICENSE.txt")
        shutil.copyfile("Windows/NAudio-LICENSE.txt", output / "NAudio-LICENSE.txt")
    print(output / "Saring Mic.exe")


if __name__ == "__main__":
    main()
