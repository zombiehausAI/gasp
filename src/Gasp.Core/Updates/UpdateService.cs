using System;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Reflection;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace Gasp.Updates {
    public interface IUpdateService {
        Version CurrentVersion { get; }
        Task<UpdateCheckResult> CheckForUpdatesAsync(bool includePrereleases = false, CancellationToken ct = default);
        Task<string?> DownloadUpdateAsync(UpdateResponse release, IProgress<double>? progress = null, CancellationToken ct = default);
    }

    public class UpdateService : IUpdateService {
        private const string GitHubRepo = "zombiehausAI/gasp";
        private static readonly HttpClient _http = new HttpClient {
            Timeout = TimeSpan.FromSeconds(15)
        };

        static UpdateService() {
            _http.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("Gasp", "1.0"));
            _http.DefaultRequestHeaders.Accept.Add(new MediaTypeWithQualityHeaderValue("application/vnd.github+json"));
        }

        public Version CurrentVersion {
            get {
                var ver = Assembly.GetExecutingAssembly().GetName().Version;
                return ver ?? new Version(1, 0, 0);
            }
        }

        public async Task<UpdateCheckResult> CheckForUpdatesAsync(bool includePrereleases = false, CancellationToken ct = default) {
            try {
                string url = $"https://api.github.com/repos/{GitHubRepo}/releases";
                using var response = await _http.GetAsync(url, ct);
                if (!response.IsSuccessStatusCode) {
                    return new UpdateCheckResult {
                        Status = UpdateStatus.Error,
                        ErrorMessage = $"GitHub API returned {(int)response.StatusCode}"
                    };
                }

                string json = await response.Content.ReadAsStringAsync(ct);
                using var doc = JsonDocument.Parse(json);
                foreach (var item in doc.RootElement.EnumerateArray()) {
                    bool isPre = item.TryGetProperty("prerelease", out var preEl) && preEl.GetBoolean();
                    if (isPre && !includePrereleases) {
                        continue;
                    }

                    string tag = item.TryGetProperty("tag_name", out var tagEl) ? tagEl.GetString() ?? "" : "";
                    string cleanTag = tag.TrimStart('v', 'V');
                    if (!Version.TryParse(cleanTag, out var remoteVer)) {
                        continue;
                    }

                    if (remoteVer > CurrentVersion) {
                        var info = new UpdateResponse {
                            SoftwareSlug = "gasp",
                            SoftwareName = "gasp",
                            LatestVersion = cleanTag,
                            CurrentVersion = CurrentVersion.ToString(3),
                            IsUpdateAvailable = true,
                            OsPlatform = "Linux",
                            ChangelogSummary = new List<string> {
                                item.TryGetProperty("body", out var bodyEl) ? bodyEl.GetString() ?? "" : ""
                            }
                        };

                        if (item.TryGetProperty("assets", out var assetsEl)) {
                            foreach (var asset in assetsEl.EnumerateArray()) {
                                string aName = asset.TryGetProperty("name", out var an) ? an.GetString() ?? "" : "";
                                if (aName.EndsWith(".AppImage", StringComparison.OrdinalIgnoreCase) ||
                                    aName.EndsWith(".tar.gz", StringComparison.OrdinalIgnoreCase)) {
                                    info.DownloadUrl = asset.TryGetProperty("browser_download_url", out var dl) ? dl.GetString() ?? "" : "";
                                    info.FileSizeBytes = asset.TryGetProperty("size", out var sz) ? sz.GetInt64() : 0;
                                    break;
                                }
                            }
                        }

                        return UpdateCheckResult.Available(info);
                    }
                    break;
                }

                return new UpdateCheckResult { Status = UpdateStatus.UpToDate };
            } catch (Exception ex) {
                return new UpdateCheckResult {
                    Status = UpdateStatus.Error,
                    ErrorMessage = ex.Message
                };
            }
        }

        public async Task<string?> DownloadUpdateAsync(UpdateResponse release, IProgress<double>? progress = null, CancellationToken ct = default) {
            if (string.IsNullOrWhiteSpace(release.DownloadUrl)) {
                return null;
            }

            string cacheDir = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),
                ".gasp", "updates");
            Directory.CreateDirectory(cacheDir);
            string fileName = Path.GetFileName(new Uri(release.DownloadUrl).LocalPath);
            if (string.IsNullOrWhiteSpace(fileName)) {
                fileName = "gasp-update.AppImage";
            }
            string destPath = Path.Combine(cacheDir, fileName);

            using var response = await _http.GetAsync(release.DownloadUrl, HttpCompletionOption.ResponseHeadersRead, ct);
            response.EnsureSuccessStatusCode();

            long? totalBytes = response.Content.Headers.ContentLength;
            await using var contentStream = await response.Content.ReadAsStreamAsync(ct);
            await using var fileStream = new FileStream(destPath, FileMode.Create, FileAccess.Write, FileShare.None, 81920, true);

            byte[] buffer = new byte[81920];
            long totalRead = 0;
            int read;
            while ((read = await contentStream.ReadAsync(buffer, ct)) > 0) {
                await fileStream.WriteAsync(buffer.AsMemory(0, read), ct);
                totalRead += read;
                if (totalBytes.HasValue && totalBytes.Value > 0) {
                    progress?.Report((double)totalRead / totalBytes.Value * 100.0);
                }
            }

            return destPath;
        }
    }
}
