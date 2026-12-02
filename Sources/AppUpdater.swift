import AppKit
import CryptoKit
import Foundation

private struct ReleaseAsset: Decodable {
    let name: String
    let browser_download_url: URL
}

private struct LatestRelease: Decodable {
    let tag_name: String
    let assets: [ReleaseAsset]
}

@MainActor
final class AppUpdater: ObservableObject {
    @Published private(set) var latestVersion: String?
    @Published private(set) var updating = false
    @Published private(set) var updateError: String?

    private var release: LatestRelease?
    private let repository = "ilse31/Saring-Mic"

    static var currentVersion: String {
        Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "0"
    }

    func check() async {
        do {
            var request = URLRequest(
                url: URL(string: "https://api.github.com/repos/\(repository)/releases/latest")!
            )
            request.setValue("Saring-Mic", forHTTPHeaderField: "User-Agent")
            let (data, response) = try await URLSession.shared.data(for: request)
            guard (response as? HTTPURLResponse)?.statusCode == 200 else { return }
            let release = try JSONDecoder().decode(LatestRelease.self, from: data)
            let version = release.tag_name.hasPrefix("v") ? String(release.tag_name.dropFirst()) : release.tag_name
            guard Self.isNewer(version, than: Self.currentVersion) else { return }
            self.release = release
            latestVersion = version
        } catch {
            // Pemeriksaan pembaruan opsional; kegagalan diabaikan.
        }
    }

    func install() {
        guard let release, !updating else { return }
        #if arch(arm64)
        let assetName = "Saring-Mic-macOS-arm64.zip"
        #else
        let assetName = "Saring-Mic-macOS-x64.zip"
        #endif
        guard let asset = release.assets.first(where: { $0.name == assetName }) else {
            updateError = "Paket macOS untuk arsitektur ini tidak ada di rilis tersebut."
            return
        }
        updating = true
        updateError = nil
        Task {
            defer { updating = false }
            do {
                try await apply(release: release, asset: asset)
            } catch {
                updateError = "Gagal memperbarui. \(error.localizedDescription)"
            }
        }
    }

    private func apply(release: LatestRelease, asset: ReleaseAsset) async throws {
        let work = FileManager.default.temporaryDirectory
            .appendingPathComponent("saring-mic-update", isDirectory: true)
        try? FileManager.default.removeItem(at: work)
        try FileManager.default.createDirectory(at: work, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: work) }

        let zip = work.appendingPathComponent(asset.name)
        let (downloaded, response) = try await URLSession.shared.download(from: asset.browser_download_url)
        guard (response as? HTTPURLResponse)?.statusCode == 200 else {
            throw AudioError("Server menolak unduhan pembaruan.")
        }
        try FileManager.default.moveItem(at: downloaded, to: zip)

        if let sums = release.assets.first(where: { $0.name == "SHA256SUMS.txt" }) {
            try await verifyChecksum(zip: zip, sums: sums, assetName: asset.name)
        }

        let extract = work.appendingPathComponent("app", isDirectory: true)
        try run("/usr/bin/ditto", ["-x", "-k", zip.path, extract.path])
        let newApp = extract.appendingPathComponent("Saring Mic.app")
        guard FileManager.default.fileExists(atPath: newApp.path) else {
            throw AudioError("Berkas .app tidak ditemukan dalam paket pembaruan.")
        }

        let current = Bundle.main.bundleURL
        let translocated = current.path.contains("/AppTranslocation/")
        let homeApplications = FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Applications", isDirectory: true)
        var folder = translocated ? homeApplications : current.deletingLastPathComponent()
        if !FileManager.default.isWritableFile(atPath: folder.path) {
            folder = homeApplications
        }
        let destination = folder.appendingPathComponent("Saring Mic.app")
        let backup = folder.appendingPathComponent(".Saring Mic.app.backup")

        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        try? FileManager.default.removeItem(at: backup)
        if FileManager.default.fileExists(atPath: destination.path) {
            try FileManager.default.moveItem(at: destination, to: backup)
        }
        do {
            try FileManager.default.moveItem(at: newApp, to: destination)
        } catch {
            try? FileManager.default.moveItem(at: backup, to: destination)
            throw error
        }
        try? FileManager.default.removeItem(at: backup)

        NSWorkspace.shared.open(destination)
        NSApp.terminate(nil)
    }

    private func verifyChecksum(zip: URL, sums: ReleaseAsset, assetName: String) async throws {
        let (data, response) = try await URLSession.shared.data(from: sums.browser_download_url)
        guard (response as? HTTPURLResponse)?.statusCode == 200,
              let text = String(data: data, encoding: .utf8) else {
            throw AudioError("Gagal mengunduh SHA256SUMS.txt.")
        }
        var expected: String?
        for line in text.split(separator: "\n") {
            let fields = line.split { $0 == " " || $0 == "*" }
            if fields.count == 2, fields[1] == assetName {
                expected = String(fields[0])
            }
        }
        guard let expected else {
            throw AudioError("Checksum untuk \(assetName) tidak ditemukan.")
        }
        let digest = SHA256.hash(data: try Data(contentsOf: zip))
            .map { String(format: "%02x", $0) }.joined()
        guard digest == expected.lowercased() else {
            throw AudioError("Checksum paket pembaruan tidak cocok.")
        }
    }

    @discardableResult
    private func run(_ path: String, _ arguments: [String]) throws -> Int32 {
        let process = Process()
        process.executableURL = URL(fileURLWithPath: path)
        process.arguments = arguments
        try process.run()
        process.waitUntilExit()
        guard process.terminationStatus == 0 else {
            throw AudioError("\(URL(fileURLWithPath: path).lastPathComponent) gagal (kode \(process.terminationStatus)).")
        }
        return process.terminationStatus
    }

    static func isNewer(_ candidate: String, than current: String) -> Bool {
        func parts(_ version: String) -> [Int] {
            version.split(separator: ".").compactMap { Int($0) }
        }
        let a = parts(candidate), b = parts(current)
        for index in 0..<max(a.count, b.count) {
            let left = index < a.count ? a[index] : 0
            let right = index < b.count ? b[index] : 0
            if left != right { return left > right }
        }
        return false
    }
}
