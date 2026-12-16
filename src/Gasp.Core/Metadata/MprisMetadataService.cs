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
            string status, title, artist, album, artUrl;
            TimeSpan duration = TimeSpan.Zero;
            TimeSpan position = TimeSpan.Zero;

            string? playerctl = LinuxAudioBackend.FindTool("playerctl");
            if (!string.IsNullOrEmpty(playerctl)) {
                string format = "{{status}}|{{title}}|{{artist}}|{{album}}|{{mpris:artUrl}}|{{mpris:length}}|{{position}}";
                var (exit, output) = await RunToolAsync(playerctl, $"metadata --format \"{format}\"", ct);
                if (exit != 0 || string.IsNullOrWhiteSpace(output)) {
                    return;
                }

                var parts = output.Trim().Split('|');
                if (parts.Length < 4) {
                    return;
                }

                status = parts[0].Trim();
                title = parts[1].Trim();
                artist = parts[2].Trim();
                album = parts[3].Trim();
                artUrl = parts.Length > 4 ? parts[4].Trim() : string.Empty;
                if (parts.Length > 5 && long.TryParse(parts[5].Trim(), out long lenUs)) {
                    duration = TimeSpan.FromTicks(lenUs * 10);
                }
                if (parts.Length > 6 && long.TryParse(parts[6].Trim(), out long posUs)) {
                    position = TimeSpan.FromTicks(posUs * 10);
                }
            } else {
                // No playerctl installed: talk to MPRIS2 players directly over the session bus.
                var info = await QueryBusctlAsync(ct);
                if (info == null) {
                    return;
                }
                (status, title, artist, album, artUrl, duration, position) = info.Value;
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

        // ---- D-Bus (busctl) fallback used when playerctl is not installed ----

        private static string? FindBusctl() => LinuxAudioBackend.FindTool("busctl");

        private string? _activePlayerBusName;

        private async Task<(string Status, string Title, string Artist, string Album, string ArtUrl, TimeSpan Duration, TimeSpan Position)?>
            QueryBusctlAsync(CancellationToken ct) {
            string? busctl = FindBusctl();
            if (string.IsNullOrEmpty(busctl)) {
                return null;
            }

            var (listExit, listOut) = await RunToolAsync(busctl, "--user --no-pager --json=short list", ct);
            if (listExit != 0 || string.IsNullOrWhiteSpace(listOut)) {
                return null;
            }

            var players = new System.Collections.Generic.List<(string Name, uint Pid)>();
            try {
                using var doc = JsonDocument.Parse(listOut);
                foreach (var el in doc.RootElement.EnumerateArray()) {
                    string? name = el.TryGetProperty("name", out var n) ? n.GetString() : null;
                    if (name != null && name.StartsWith("org.mpris.MediaPlayer2.", StringComparison.Ordinal)) {
                        uint pid = el.TryGetProperty("pid", out var pp) && pp.ValueKind == JsonValueKind.Number ? pp.GetUInt32() : 0;
                        players.Add((name, pid));
                    }
                }
            } catch {
                return null;
            }

            if (players.Count == 0) {
                _activePlayerBusName = null;
                return null;
            }

            // Prefer the player that is currently playing; otherwise the target process, otherwise the first one.
            string? chosen = null;
            string chosenStatus = "Stopped";
            foreach (var (name, pid) in players) {
                string st = await GetStringPropertyAsync(busctl, name, "PlaybackStatus", ct) ?? "Stopped";
                bool isTarget = _targetProcessId != 0 && pid == _targetProcessId;
                if (st == "Playing" && (chosen == null || isTarget || chosenStatus != "Playing")) {
                    chosen = name;
                    chosenStatus = st;
                    if (isTarget) break;
                } else if (chosen == null) {
                    chosen = name;
                    chosenStatus = st;
                }
            }
            if (chosen == null) {
                return null;
            }
            _activePlayerBusName = chosen;

            var (metaExit, metaOut) = await RunToolAsync(busctl,
                $"--user --no-pager --json=short get-property {chosen} /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2.Player Metadata", ct);
            if (metaExit != 0 || string.IsNullOrWhiteSpace(metaOut)) {
                return null;
            }

            string title = "", artist = "", album = "", artUrl = "";
            TimeSpan duration = TimeSpan.Zero;
            try {
                using var doc = JsonDocument.Parse(metaOut);
                var data = doc.RootElement.GetProperty("data");

                static string? Str(JsonElement d, string key) =>
                    d.TryGetProperty(key, out var v) && v.TryGetProperty("data", out var x) && x.ValueKind == JsonValueKind.String ? x.GetString() : null;

                title = Str(data, "xesam:title") ?? "";
                album = Str(data, "xesam:album") ?? "";
                artUrl = Str(data, "mpris:artUrl") ?? "";
                if (data.TryGetProperty("xesam:artist", out var art) && art.TryGetProperty("data", out var artData)) {
                    artist = artData.ValueKind == JsonValueKind.Array
                        ? string.Join(", ", System.Linq.Enumerable.Select(artData.EnumerateArray(), x => x.GetString() ?? ""))
                        : (artData.GetString() ?? "");
                }
                if (data.TryGetProperty("mpris:length", out var len) && len.TryGetProperty("data", out var lenData)
                    && lenData.ValueKind == JsonValueKind.Number && lenData.TryGetInt64(out long lenUs)) {
                    duration = TimeSpan.FromTicks(lenUs * 10);
                }
            } catch {
                return null;
            }

            TimeSpan position = TimeSpan.Zero;
            var (posExit, posOut) = await RunToolAsync(busctl,
                $"--user --no-pager --json=short get-property {chosen} /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2.Player Position", ct);
            if (posExit == 0) {
                try {
                    using var pd = JsonDocument.Parse(posOut);
                    if (pd.RootElement.GetProperty("data").TryGetInt64(out long posUs)) {
                        position = TimeSpan.FromTicks(posUs * 10);
                    }
                } catch { }
            }

            return (chosenStatus, title, artist, album, artUrl, duration, position);
        }

        private static async Task<string?> GetStringPropertyAsync(string busctl, string busName, string property, CancellationToken ct) {
            var (exit, output) = await RunToolAsync(busctl,
                $"--user --no-pager --json=short get-property {busName} /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2.Player {property}", ct);
            if (exit != 0 || string.IsNullOrWhiteSpace(output)) {
                return null;
            }
            try {
                using var doc = JsonDocument.Parse(output);
                return doc.RootElement.GetProperty("data").GetString();
            } catch {
                return null;
            }
        }

        private async Task<bool> RunBusctlPlayerCallAsync(string method, string extraSignatureAndArgs = "") {
            string? busctl = FindBusctl();
            if (string.IsNullOrEmpty(busctl) || string.IsNullOrEmpty(_activePlayerBusName)) {
                return false;
            }
            var (exit, _) = await RunToolAsync(busctl,
                $"--user call {_activePlayerBusName} /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2.Player {method} {extraSignatureAndArgs}".TrimEnd(),
                CancellationToken.None);
            return exit == 0;
        }

        private static bool HasPlayerctl => !string.IsNullOrEmpty(LinuxAudioBackend.FindTool("playerctl"));

        public async Task<bool> TogglePlayPauseAsync() =>
            HasPlayerctl ? await RunPlayerctlCommandAsync("play-pause") : await RunBusctlPlayerCallAsync("PlayPause");
        public async Task<bool> SkipNextAsync() =>
            HasPlayerctl ? await RunPlayerctlCommandAsync("next") : await RunBusctlPlayerCallAsync("Next");
        public async Task<bool> SkipPreviousAsync() =>
            HasPlayerctl ? await RunPlayerctlCommandAsync("previous") : await RunBusctlPlayerCallAsync("Previous");

        public async Task<bool> SeekAsync(TimeSpan position) {
            if (HasPlayerctl) {
                return await RunPlayerctlCommandAsync($"position {position.TotalSeconds.ToString(System.Globalization.CultureInfo.InvariantCulture)}");
            }
            // SetPosition needs the current track id; fetch it first.
            string? busctl = FindBusctl();
            if (string.IsNullOrEmpty(busctl) || string.IsNullOrEmpty(_activePlayerBusName)) return false;
            var (exit, output) = await RunToolAsync(busctl,
                $"--user --no-pager --json=short get-property {_activePlayerBusName} /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2.Player Metadata", CancellationToken.None);
            if (exit != 0) return false;
            try {
                using var doc = JsonDocument.Parse(output);
                string? trackId = doc.RootElement.GetProperty("data").GetProperty("mpris:trackid").GetProperty("data").GetString();
                if (string.IsNullOrEmpty(trackId)) return false;
                long us = (long)(position.TotalMilliseconds * 1000);
                return await RunBusctlPlayerCallAsync("SetPosition", $"ox {trackId} {us}");
            } catch {
                return false;
            }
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
