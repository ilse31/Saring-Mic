using System.IO.Compression;
using System.Net.Http;
using System.Net.Http.Json;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json.Serialization;

namespace SaringMic;

internal sealed record AppUpdate(string Version, Uri Asset, Uri Sums);

internal static class AppUpdater
{
    private const string Repository = "ilse31/Saring-Mic";

    private sealed record Release(
        [property: JsonPropertyName("tag_name")] string TagName,
        [property: JsonPropertyName("assets")] ReleaseAsset[] Assets);

    private sealed record ReleaseAsset(
        [property: JsonPropertyName("name")] string Name,
        [property: JsonPropertyName("browser_download_url")] Uri BrowserDownloadUrl);

    public static string CurrentVersion => Application.ProductVersion.Split('+')[0];

    public static async Task<AppUpdate?> CheckAsync()
    {
        try
        {
            using var http = CreateClient(TimeSpan.FromSeconds(15));
            var release = await http.GetFromJsonAsync<Release>(
                $"https://api.github.com/repos/{Repository}/releases/latest");
            if (release is null)
                return null;

            string version = release.TagName.TrimStart('v');
            if (!IsNewer(version, CurrentVersion))
                return null;

            string arch = RuntimeInformation.OSArchitecture == Architecture.Arm64 ? "arm64" : "x64";
            string assetName = $"Saring-Mic-Windows-{arch}.zip";
            var asset = release.Assets.FirstOrDefault(candidate => candidate.Name == assetName);
            var sums = release.Assets.FirstOrDefault(candidate => candidate.Name == "SHA256SUMS.txt");
            if (asset is null || sums is null)
                return null;
            return new AppUpdate(version, asset.BrowserDownloadUrl, sums.BrowserDownloadUrl);
        }
        catch
        {
            return null;
        }
    }

    public static async Task DownloadAsync(AppUpdate update, string directory)
    {
        Directory.CreateDirectory(directory);
        string zipPath = Path.Combine(directory, "update.zip");
        using var http = CreateClient(TimeSpan.FromMinutes(5));
        await File.WriteAllBytesAsync(zipPath, await http.GetByteArrayAsync(update.Asset));

        string sums = await http.GetStringAsync(update.Sums);
        string assetName = update.Asset.Segments[^1];
        string? expected = sums.Split('\n')
            .Select(line => line.Split(' ', '*', StringSplitOptions.RemoveEmptyEntries))
            .Where(fields => fields.Length == 2 && fields[1] == assetName)
            .Select(fields => fields[0])
            .FirstOrDefault();
        if (expected is null)
            throw new InvalidOperationException("Checksum paket pembaruan tidak ditemukan.");

        await using var stream = File.OpenRead(zipPath);
        string digest = Convert.ToHexString(await SHA256.HashDataAsync(stream)).ToLowerInvariant();
        if (digest != expected)
            throw new InvalidOperationException("Checksum paket pembaruan tidak cocok.");

        string files = Path.Combine(directory, "files");
        ZipFile.ExtractToDirectory(zipPath, files, overwriteFiles: true);
    }

    public static void LaunchUpdater(string stageDirectory, string appDirectory)
    {
        string script = Path.Combine(stageDirectory, "update.ps1");
        string source = Path.Combine(stageDirectory, "files");
        int pid = Environment.ProcessId;
        File.WriteAllText(script, $$"""
            Wait-Process -Id {{pid}} -ErrorAction SilentlyContinue
            Start-Sleep -Milliseconds 500
            Copy-Item -LiteralPath '{{source}}\*' -Destination '{{appDirectory}}' -Recurse -Force
            Start-Process -FilePath (Join-Path '{{appDirectory}}' 'Saring Mic.exe')
            Remove-Item -LiteralPath '{{stageDirectory}}' -Recurse -Force -ErrorAction SilentlyContinue
            """);
        System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("powershell.exe")
        {
            Arguments = $"-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"{script}\"",
            UseShellExecute = false,
            CreateNoWindow = true,
        });
    }

    private static HttpClient CreateClient(TimeSpan timeout)
    {
        var http = new HttpClient { Timeout = timeout };
        http.DefaultRequestHeaders.UserAgent.ParseAdd("Saring-Mic");
        return http;
    }

    private static bool IsNewer(string candidate, string current)
    {
        static int[] Parts(string version) => version.Split('.')
            .Select(part => int.TryParse(part, out int value) ? value : 0).ToArray();
        int[] a = Parts(candidate), b = Parts(current);
        for (int index = 0; index < Math.Max(a.Length, b.Length); index++)
        {
            int left = index < a.Length ? a[index] : 0;
            int right = index < b.Length ? b[index] : 0;
            if (left != right)
                return left > right;
        }
        return false;
    }
}
