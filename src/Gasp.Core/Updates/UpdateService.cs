using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Reflection;
using System.Security.Cryptography;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace Gasp.Updates {
    public interface IUpdateService {
        Version CurrentVersion { get; }
        Task<UpdateCheckResult> CheckForUpdatesAsync(bool includePrereleases = false, CancellationToken ct = default);
        Task<string?> DownloadUpdateAsync(UpdateResponse release, IProgress<double>? progress = null, CancellationToken ct = default);
        Task<(bool Success, string Output)> InstallUpdateAsync(string tarballPath, CancellationToken ct = default);
    }

    public class UpdateService : IUpdateService {
        private const string GitHubRepo = "zombiehausAI/gasp";
        private const string AssetSuffix = "-linux-x64.tar.gz";
        private readonly HttpClient _http;
        private readonly Version? _currentOverride;

        public UpdateService(HttpClient? http = null, Version? currentVersion = null) {
            _http = http ?? new HttpClient { Timeout = TimeSpan.FromMinutes(10) };
            _currentOverride = currentVersion;
            if (!_http.DefaultRequestHeaders.UserAgent.Any()) {
                _http.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("Gasp", "1.0"));
            }
        }

        public Version CurrentVersion {
            get {
                if (_currentOverride != null) {
                    return _currentOverride;
                }
                var ver = Assembly.GetExecutingAssembly().GetName().Version;
                return ver == null ? new Version(1, 0, 0) : Normalize(ver);
            }
        }

        /// <summary>Normalizes to three components so 1.0.0 and 1.0.0.0 compare equal.</summary>
        public static Version Normalize(Version v) => new Version(v.Major, Math.Max(v.Minor, 0), Math.Max(v.Build, 0));

        /// <summary>Picks the newest release newer than <paramref name="current"/> from a GitHub releases JSON array.</summary>
        public static UpdateResponse? SelectUpdate(string releasesJson, Version current, bool includePrereleases) {
            using var doc = JsonDocument.Parse(releasesJson);
            Version? bestVer = null;
            JsonElement best = default;
            foreach (var item in doc.RootElement.EnumerateArray()) {
                if (item.TryGetProperty("draft", out var d) && d.GetBoolean()) {
                    continue;
                }
                if (!includePrereleases && item.TryGetProperty("prerelease", out var p) && p.GetBoolean()) {
                    continue;
                }
                string tag = item.TryGetProperty("tag_name", out var t) ? t.GetString() ?? "" : "";
                if (!Version.TryParse(tag.TrimStart('v', 'V'), out var v)) {
                    continue;
                }
                v = Normalize(v);
                if (v > current && (bestVer == null || v > bestVer)) {
                    bestVer = v;
                    best = item;
                }
            }
            if (bestVer == null) {
                return null;
            }

            var info = new UpdateResponse {
                SoftwareSlug = "gasp",
                SoftwareName = "gasp",
                LatestVersion = bestVer.ToString(3),
                CurrentVersion = current.ToString(3),
                IsUpdateAvailable = true,
                OsPlatform = "Linux",
                ChangelogSummary = new List<string> {
                    best.TryGetProperty("body", out var b) ? b.GetString() ?? "" : ""
                }
            };
            if (best.TryGetProperty("published_at", out var pub) && pub.ValueKind == JsonValueKind.String
                && DateTime.TryParse(pub.GetString(), out var when)) {
                info.ReleaseDateUtc = when.ToUniversalTime();
            }
            if (best.TryGetProperty("assets", out var assets)) {
                foreach (var asset in assets.EnumerateArray()) {
                    string name = asset.TryGetProperty("name", out var n) ? n.GetString() ?? "" : "";
                    string url = asset.TryGetProperty("browser_download_url", out var u) ? u.GetString() ?? "" : "";
                    if (name.EndsWith(AssetSuffix, StringComparison.OrdinalIgnoreCase)) {
                        info.DownloadUrl = url;
                        info.FileSizeBytes = asset.TryGetProperty("size", out var sz) ? sz.GetInt64() : 0;
                    } else if (name.EndsWith(AssetSuffix + ".sha256", StringComparison.OrdinalIgnoreCase)) {
                        info.ChecksumUrl = url;
                    }
                }
            }
            return info;
        }

        public async Task<UpdateCheckResult> CheckForUpdatesAsync(bool includePrereleases = false, CancellationToken ct = default) {
            try {
                using var response = await _http.GetAsync($"https://api.github.com/repos/{GitHubRepo}/releases?per_page=30", ct);
                if (!response.IsSuccessStatusCode) {
                    return UpdateCheckResult.Failed($"GitHub API returned {(int)response.StatusCode}");
                }
                var info = SelectUpdate(await response.Content.ReadAsStringAsync(ct), CurrentVersion, includePrereleases);
                return info == null ? UpdateCheckResult.NotAvailable() : UpdateCheckResult.Available(info);
            } catch (Exception ex) {
                return UpdateCheckResult.Failed(ex.Message);
            }
        }

        public static string UpdatesDirectory => Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".gasp", "updates");

        public async Task<string?> DownloadUpdateAsync(UpdateResponse release, IProgress<double>? progress = null, CancellationToken ct = default) {
            if (string.IsNullOrWhiteSpace(release.DownloadUrl)) {
                return null;
            }
            Directory.CreateDirectory(UpdatesDirectory);
            string fileName = Path.GetFileName(new Uri(release.DownloadUrl).LocalPath);
            if (string.IsNullOrWhiteSpace(fileName)) {
                fileName = $"gasp-v{release.LatestVersion}{AssetSuffix}";
            }
            string destPath = Path.Combine(UpdatesDirectory, fileName);
            string partPath = destPath + ".part";

            try {
                using (var response = await _http.GetAsync(release.DownloadUrl, HttpCompletionOption.ResponseHeadersRead, ct)) {
                    response.EnsureSuccessStatusCode();
                    long total = response.Content.Headers.ContentLength ?? release.FileSizeBytes;
                    await using var content = await response.Content.ReadAsStreamAsync(ct);
                    await using var file = new FileStream(partPath, FileMode.Create, FileAccess.Write, FileShare.None, 81920, true);
                    byte[] buffer = new byte[81920];
                    long read = 0;
                    int n;
                    while ((n = await content.ReadAsync(buffer, ct)) > 0) {
                        await file.WriteAsync(buffer.AsMemory(0, n), ct);
                        read += n;
                        if (total > 0) {
                            progress?.Report(Math.Min(100.0, read * 100.0 / total));
                        }
                    }
                }

                if (!string.IsNullOrWhiteSpace(release.ChecksumUrl)) {
                    string sums = await _http.GetStringAsync(release.ChecksumUrl, ct);
                    string expected = sums.Trim().Split(' ', '\t', '\n')[0].ToLowerInvariant();
                    await using var check = File.OpenRead(partPath);
                    string actual = Convert.ToHexString(await SHA256.HashDataAsync(check, ct)).ToLowerInvariant();
                    if (actual != expected) {
                        throw new InvalidDataException("Downloaded update failed its SHA-256 check; it was discarded.");
                    }
                }

                File.Move(partPath, destPath, overwrite: true);
                progress?.Report(100.0);
                return destPath;
            } catch {
                try { File.Delete(partPath); } catch { }
                throw;
            }
        }

        /// <summary>Extracts the tarball and runs the bundled install.sh (user-level, no root).</summary>
        public async Task<(bool Success, string Output)> InstallUpdateAsync(string tarballPath, CancellationToken ct = default) {
            string extractDir = Path.Combine(UpdatesDirectory, "extract");
            try {
                if (Directory.Exists(extractDir)) {
                    Directory.Delete(extractDir, true);
                }
                Directory.CreateDirectory(extractDir);

                var tar = await RunAsync("tar", new[] { "-xzf", tarballPath, "-C", extractDir, "--strip-components=1" }, ct);
                if (!tar.Success) {
                    return (false, "Could not extract update: " + tar.Output);
                }
                string script = Path.Combine(extractDir, "install.sh");
                if (!File.Exists(script)) {
                    return (false, "Update package has no install.sh.");
                }
                return await RunAsync("bash", new[] { script, "install" }, ct, ("GASP_UPDATE", "1"));
            } finally {
                try { Directory.Delete(extractDir, true); } catch { }
                try { File.Delete(tarballPath); } catch { }
            }
        }

        private static async Task<(bool Success, string Output)> RunAsync(string exe, string[] args, CancellationToken ct, (string, string)? env = null) {
            var psi = new ProcessStartInfo(exe) {
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                UseShellExecute = false
            };
            foreach (var a in args) {
                psi.ArgumentList.Add(a);
            }
            if (env != null) {
                psi.Environment[env.Value.Item1] = env.Value.Item2;
            }
            using var proc = Process.Start(psi) ?? throw new InvalidOperationException($"Could not start {exe}");
            var stdout = proc.StandardOutput.ReadToEndAsync(ct);
            var stderr = proc.StandardError.ReadToEndAsync(ct);
            await proc.WaitForExitAsync(ct);
            string output = (await stdout + await stderr).Trim();
            return (proc.ExitCode == 0, output);
        }
    }
}
