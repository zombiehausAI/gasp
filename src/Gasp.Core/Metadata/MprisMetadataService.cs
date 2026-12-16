using System;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Gasp.Linux;

namespace Gasp.Metadata {
    /// <summary>
    /// Linux MPRIS2 metadata service querying org.mpris.MediaPlayer2.* over D-Bus
    /// (via playerctl or dbus-send) with iTunes artwork fallback.
    /// </summary>
    public class MprisMetadataService : IMetadataService {
        private static readonly HttpClient _httpClient = new() { Timeout = TimeSpan.FromSeconds(4) };
        private static readonly ConcurrentDictionary<string, (byte[]? ArtBytes, string? ArtUrl)> _artCache =
            new(StringComparer.OrdinalIgnoreCase);

        private CancellationTokenSource? _cts;
        private readonly object _lock = new();
        private uint _targetProcessId;

        public MediaMetadata CurrentMetadata { get; private set; } = new MediaMetadata();
        public event EventHandler<MediaMetadata>? MetadataChanged;

        public MprisMetadataService() {
            StartMonitoring(0);
        }

        public void StartMonitoring(uint targetProcessId) {
            lock (_lock) {
                _targetProcessId = targetProcessId;
                if (_cts != null) {
                    return;
                }
                _cts = new CancellationTokenSource();
            }

            Task.Run(() => PollLoopAsync(_cts.Token));
        }

        public void StopMonitoring() {
            lock (_lock) {
                _cts?.Cancel();
                _cts?.Dispose();
                _cts = null;
            }
        }

        private async Task PollLoopAsync(CancellationToken ct) {
            while (!ct.IsCancellationRequested) {
                try {
                    await RefreshMetadataAsync(ct);
                } catch { }

                try {
                    await Task.Delay(1500, ct);
                } catch (OperationCanceledException) {
                    break;
                }
            }
        }

        private async Task RefreshMetadataAsync(CancellationToken ct) {
            string? playerctl = LinuxAudioBackend.FindTool("playerctl");
            if (string.IsNullOrEmpty(playerctl)) {
                return;
            }

            string format = "{{status}}|{{title}}|{{artist}}|{{album}}|{{mpris:artUrl}}|{{mpris:length}}|{{position}}";
            var (exit, output) = await RunToolAsync(playerctl, $"metadata --format \"{format}\"", ct);
            if (exit != 0 || string.IsNullOrWhiteSpace(output)) {
                return;
            }

            var parts = output.Trim().Split('|');
            if (parts.Length < 4) {
                return;
            }

            string status = parts[0].Trim();
            string title = parts[1].Trim();
            string artist = parts[2].Trim();
            string album = parts[3].Trim();
            string artUrl = parts.Length > 4 ? parts[4].Trim() : string.Empty;

            TimeSpan duration = TimeSpan.Zero;
            if (parts.Length > 5 && long.TryParse(parts[5].Trim(), out long lenUs)) {
                duration = TimeSpan.FromTicks(lenUs * 10);
            }

            TimeSpan position = TimeSpan.Zero;
            if (parts.Length > 6 && long.TryParse(parts[6].Trim(), out long posUs)) {
                position = TimeSpan.FromTicks(posUs * 10);
            }

            bool isPlaying = string.Equals(status, "Playing", StringComparison.OrdinalIgnoreCase);

            bool changed = !string.Equals(CurrentMetadata.Title, title, StringComparison.Ordinal) ||
                           !string.Equals(CurrentMetadata.Artist, artist, StringComparison.Ordinal) ||
                           !string.Equals(CurrentMetadata.Album, album, StringComparison.Ordinal) ||
                           CurrentMetadata.IsPlaying != isPlaying;

            byte[]? artBytes = CurrentMetadata.AlbumArt;
            string? resolvedArtUrl = CurrentMetadata.AlbumArtUrl;

            if (changed && !string.IsNullOrWhiteSpace(title)) {
                (artBytes, resolvedArtUrl) = await ResolveArtworkAsync(artist, title, artUrl, ct);
            }

            var next = new MediaMetadata {
                Title = title,
                Artist = artist,
                Album = album,
                AlbumArt = artBytes,
                AlbumArtUrl = resolvedArtUrl,
                Duration = duration,
                Position = position,
                IsPlaying = isPlaying
            };

            CurrentMetadata = next;
            if (changed) {
                MetadataChanged?.Invoke(this, next);
            }
        }

        private static async Task<(byte[]? Bytes, string? Url)> ResolveArtworkAsync(
            string artist, string title, string mprisArtUrl, CancellationToken ct) {
            string key = $"{artist}|{title}";
            if (_artCache.TryGetValue(key, out var cached)) {
                return cached;
            }

            if (!string.IsNullOrWhiteSpace(mprisArtUrl)) {
                try {
                    if (mprisArtUrl.StartsWith("file://", StringComparison.OrdinalIgnoreCase)) {
                        string localPath = new Uri(mprisArtUrl).LocalPath;
                        if (File.Exists(localPath)) {
                            byte[] bytes = await File.ReadAllBytesAsync(localPath, ct);
                            var res = (bytes, (string?)null);
                            _artCache[key] = res;
                            return res;
                        }
                    } else if (mprisArtUrl.StartsWith("http", StringComparison.OrdinalIgnoreCase)) {
                        byte[] bytes = await _httpClient.GetByteArrayAsync(mprisArtUrl, ct);
                        var res = (bytes, mprisArtUrl);
                        _artCache[key] = res;
                        return res;
                    }
                } catch { }
            }

            try {
                string q = Uri.EscapeDataString($"{artist} {title}".Trim());
                string url = $"https://itunes.apple.com/search?term={q}&entity=song&limit=1";
                string json = await _httpClient.GetStringAsync(url, ct);
                using var doc = JsonDocument.Parse(json);
                var results = doc.RootElement.GetProperty("results");
                if (results.GetArrayLength() > 0) {
                    string? art = results[0].GetProperty("artworkUrl100").GetString();
                    if (!string.IsNullOrEmpty(art)) {
                        string hiRes = art.Replace("100x100bb", "600x600bb");
                        byte[] bytes = await _httpClient.GetByteArrayAsync(hiRes, ct);
                        var res = (bytes, hiRes);
                        _artCache[key] = res;
                        return res;
                    }
                }
            } catch { }

            return (null, null);
        }

        public async Task<bool> TogglePlayPauseAsync() => await RunPlayerctlCommandAsync("play-pause");
        public async Task<bool> SkipNextAsync() => await RunPlayerctlCommandAsync("next");
        public async Task<bool> SkipPreviousAsync() => await RunPlayerctlCommandAsync("previous");

        public async Task<bool> SeekAsync(TimeSpan position) {
            return await RunPlayerctlCommandAsync($"position {position.TotalSeconds.ToString(System.Globalization.CultureInfo.InvariantCulture)}");
        }

        private static async Task<bool> RunPlayerctlCommandAsync(string args) {
            string? playerctl = LinuxAudioBackend.FindTool("playerctl");
            if (string.IsNullOrEmpty(playerctl)) {
                return false;
            }
            var (exit, _) = await RunToolAsync(playerctl, args, CancellationToken.None);
            return exit == 0;
        }

        private static async Task<(int ExitCode, string Output)> RunToolAsync(string exe, string args, CancellationToken ct) {
            try {
                var psi = new ProcessStartInfo {
                    FileName = exe,
                    Arguments = args,
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true
                };
                using var proc = Process.Start(psi);
                if (proc == null) {
                    return (-1, string.Empty);
                }
                string stdout = await proc.StandardOutput.ReadToEndAsync(ct);
                await proc.WaitForExitAsync(ct);
                return (proc.ExitCode, stdout);
            } catch {
                return (-1, string.Empty);
            }
        }

        public void Dispose() {
            StopMonitoring();
        }
    }
}
