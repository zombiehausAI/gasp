using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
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
        private readonly Func<IEnumerable<string>>? _ownTitles;
        private string? _stickyPlayerId;
        private int _emptyPolls;
        private DateTime _lastArtAttemptUtc = DateTime.MinValue;
        private const int EmptyPollsBeforeClear = 3;
        private static readonly TimeSpan ArtRetryInterval = TimeSpan.FromSeconds(20);

        public MediaMetadata CurrentMetadata { get; private set; } = new MediaMetadata();
        public event EventHandler<MediaMetadata>? MetadataChanged;

        /// <param name="ownTitles">
        /// Titles that identify gasp's own listener page (e.g. the station page title). A browser tab playing
        /// our own stream publishes that title over MPRIS; reading it back would make the station "play itself".
        /// </param>
        public MprisMetadataService(Func<IEnumerable<string>>? ownTitles = null) {
            _ownTitles = ownTitles;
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

        /// <summary>One MPRIS player as seen on the session bus.</summary>
        public record PlayerSnapshot(
            string Id, string Status, string Title, string Artist, string Album,
            string ArtUrl, TimeSpan Duration, TimeSpan Position, uint Pid = 0) {
            public bool IsPlaying => string.Equals(Status, "Playing", StringComparison.OrdinalIgnoreCase);
        }

        private static readonly string[] BrowserMarkers = {
            "chromium", "chrome", "firefox", "brave", "vivaldi", "opera", "edge", "plasma-browser-integration"
        };

        public static bool IsBrowserPlayer(string id) =>
            BrowserMarkers.Any(m => id.Contains(m, StringComparison.OrdinalIgnoreCase));

        /// <summary>
        /// Picks which player represents "what is on air". Players showing gasp's own page title are ignored.
        /// Preference: playing > paused, then the capture target, then non-browser over browser,
        /// then the player chosen last time (so two playing sources don't flip-flop), then bus order.
        /// </summary>
        public static PlayerSnapshot? SelectPlayer(
            IReadOnlyList<PlayerSnapshot> players, IEnumerable<string>? ownTitles, uint targetPid, string? stickyId) {
            var own = new HashSet<string>(
                (ownTitles ?? Enumerable.Empty<string>()).Where(t => !string.IsNullOrWhiteSpace(t)).Select(t => t.Trim()),
                StringComparer.OrdinalIgnoreCase);

            var candidates = players
                .Where(p => !string.IsNullOrWhiteSpace(p.Title) && !own.Contains(p.Title.Trim()))
                .ToList();
            if (candidates.Count == 0) {
                return null;
            }

            return candidates
                .Select((p, index) => (p, index))
                .OrderByDescending(x => x.p.IsPlaying)
                .ThenByDescending(x => targetPid != 0 && x.p.Pid == targetPid)
                .ThenByDescending(x => !IsBrowserPlayer(x.p.Id))
                .ThenByDescending(x => stickyId != null && x.p.Id == stickyId)
                .ThenBy(x => x.index)
                .First().p;
        }

        private async Task RefreshMetadataAsync(CancellationToken ct) {
            var players = await ListPlayersAsync(ct);
            if (players == null) {
                return; // tooling unavailable or transient failure: keep what we have
            }

            var chosen = SelectPlayer(players, _ownTitles?.Invoke(), _targetProcessId, _stickyPlayerId);
            if (chosen == null) {
                _activePlayerBusName = null;
                // Nothing valid is playing. Clear after a few consecutive polls so a flaky poll doesn't blank the page.
                if (++_emptyPolls >= EmptyPollsBeforeClear && HasContent(CurrentMetadata)) {
                    var cleared = new MediaMetadata();
                    CurrentMetadata = cleared;
                    MetadataChanged?.Invoke(this, cleared);
                }
                return;
            }
            _emptyPolls = 0;
            _stickyPlayerId = chosen.Id;
            _activePlayerBusName = chosen.Id;

            string title = chosen.Title.Trim(), artist = chosen.Artist.Trim(), album = chosen.Album.Trim();
            bool isPlaying = chosen.IsPlaying;

            bool trackChanged = !string.Equals(CurrentMetadata.Title, title, StringComparison.Ordinal) ||
                                !string.Equals(CurrentMetadata.Artist, artist, StringComparison.Ordinal) ||
                                !string.Equals(CurrentMetadata.Album, album, StringComparison.Ordinal);
            bool changed = trackChanged || CurrentMetadata.IsPlaying != isPlaying;

            byte[]? artBytes = trackChanged ? null : CurrentMetadata.AlbumArt;
            string? resolvedArtUrl = trackChanged ? null : CurrentMetadata.AlbumArtUrl;

            // Resolve art for a new track, and retry (rate-limited) if an earlier lookup came back empty.
            bool missingArt = artBytes == null && string.IsNullOrEmpty(resolvedArtUrl);
            if (!string.IsNullOrWhiteSpace(title) &&
                (trackChanged || (missingArt && DateTime.UtcNow - _lastArtAttemptUtc > ArtRetryInterval))) {
                _lastArtAttemptUtc = DateTime.UtcNow;
                (artBytes, resolvedArtUrl) = await ResolveArtworkAsync(artist, title, chosen.ArtUrl, ct);
            }

            var next = new MediaMetadata {
                Title = title,
                Artist = artist,
                Album = album,
                AlbumArt = artBytes,
                AlbumArtUrl = resolvedArtUrl,
                Duration = chosen.Duration,
                Position = chosen.Position,
                IsPlaying = isPlaying
            };

            CurrentMetadata = next;
            if (changed) {
                MetadataChanged?.Invoke(this, next);
            }
        }

        private static bool HasContent(MediaMetadata m) =>
            !string.IsNullOrEmpty(m.Title) || !string.IsNullOrEmpty(m.Artist) || m.AlbumArt != null;

        /// <summary>Lists every MPRIS player. Returns null only if the tooling failed (so callers keep stale state).</summary>
        private async Task<List<PlayerSnapshot>?> ListPlayersAsync(CancellationToken ct) {
            string? busctl = FindBusctl();
            if (!string.IsNullOrEmpty(busctl)) {
                return await QueryBusctlAsync(busctl, ct);
            }
            return await QueryPlayerctlAsync(ct);
        }

        // ---- playerctl fallback, only used when busctl (systemd) is missing ----

        private async Task<List<PlayerSnapshot>?> QueryPlayerctlAsync(CancellationToken ct) {
            string? playerctl = LinuxAudioBackend.FindTool("playerctl");
            if (string.IsNullOrEmpty(playerctl)) {
                return null;
            }
            const char Sep = '\u001f';
            string format = string.Join(Sep, "{{playerInstance}}", "{{status}}", "{{title}}", "{{artist}}", "{{album}}", "{{mpris:artUrl}}", "{{mpris:length}}", "{{position}}");
            var (exit, output) = await RunToolAsync(playerctl, $"--all-players metadata --format \"{format}\"", ct);
            var list = new List<PlayerSnapshot>();
            if (exit != 0 || string.IsNullOrWhiteSpace(output)) {
                return list; // playerctl exits non-zero when there are no players
            }
            foreach (var line in output.Split('\n', StringSplitOptions.RemoveEmptyEntries)) {
                var f = line.TrimEnd('\r').Split(Sep);
                if (f.Length < 6) {
                    continue;
                }
                long.TryParse(f.ElementAtOrDefault(6), out long lenUs);
                long.TryParse(f.ElementAtOrDefault(7), out long posUs);
                list.Add(new PlayerSnapshot(f[0], f[1], f[2], f[3], f[4], f[5],
                    TimeSpan.FromTicks(lenUs * 10), TimeSpan.FromTicks(posUs * 10)));
            }
            return list;
        }

        // ---- D-Bus (busctl): preferred, ships with systemd ----

        private static string? FindBusctl() => LinuxAudioBackend.FindTool("busctl");

        private string? _activePlayerBusName;

        private async Task<List<PlayerSnapshot>?> QueryBusctlAsync(string busctl, CancellationToken ct) {
            var (listExit, listOut) = await RunToolAsync(busctl, "--user --no-pager --json=short list", ct);
            if (listExit != 0 || string.IsNullOrWhiteSpace(listOut)) {
                return null;
            }

            var names = new List<(string Name, uint Pid)>();
            try {
                using var doc = JsonDocument.Parse(listOut);
                foreach (var el in doc.RootElement.EnumerateArray()) {
                    string? name = el.TryGetProperty("name", out var n) ? n.GetString() : null;
                    if (name != null && name.StartsWith("org.mpris.MediaPlayer2.", StringComparison.Ordinal)) {
                        uint pid = el.TryGetProperty("pid", out var pp) && pp.ValueKind == JsonValueKind.Number ? pp.GetUInt32() : 0;
                        names.Add((name, pid));
                    }
                }
            } catch {
                return null;
            }

            var players = new List<PlayerSnapshot>();
            foreach (var (name, pid) in names) {
                string status = await GetStringPropertyAsync(busctl, name, "PlaybackStatus", ct) ?? "Stopped";
                var snap = await ReadPlayerAsync(busctl, name, status, pid, ct);
                if (snap != null) {
                    players.Add(snap);
                }
            }
            return players;
        }

        private static async Task<PlayerSnapshot?> ReadPlayerAsync(string busctl, string name, string status, uint pid, CancellationToken ct) {
            var (metaExit, metaOut) = await RunToolAsync(busctl,
                $"--user --no-pager --json=short get-property {name} /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2.Player Metadata", ct);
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
                        ? string.Join(", ", artData.EnumerateArray().Select(x => x.GetString() ?? "").Where(x => x.Length > 0))
                        : (artData.GetString() ?? "");
                }
                // Browsers report an "unknown" length of Int64.MaxValue for live streams; ignore absurd values.
                if (data.TryGetProperty("mpris:length", out var len) && len.TryGetProperty("data", out var lenData)
                    && lenData.ValueKind == JsonValueKind.Number && lenData.TryGetInt64(out long lenUs)
                    && lenUs > 0 && lenUs < TimeSpan.FromDays(2).TotalMilliseconds * 1000) {
                    duration = TimeSpan.FromTicks(lenUs * 10);
                }
            } catch {
                return null;
            }

            TimeSpan position = TimeSpan.Zero;
            var (posExit, posOut) = await RunToolAsync(busctl,
                $"--user --no-pager --json=short get-property {name} /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2.Player Position", ct);
            if (posExit == 0) {
                try {
                    using var pd = JsonDocument.Parse(posOut);
                    if (pd.RootElement.GetProperty("data").TryGetInt64(out long posUs)) {
                        position = TimeSpan.FromTicks(posUs * 10);
                    }
                } catch { }
            }

            return new PlayerSnapshot(name, status, title, artist, album, artUrl, duration, position, pid);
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

        private async Task<bool> RunPlayerctlCommandAsync(string args) {
            string? playerctl = LinuxAudioBackend.FindTool("playerctl");
            if (string.IsNullOrEmpty(playerctl)) {
                return false;
            }
            // Control the player we're reporting, not whichever one playerctl would pick by default.
            string? player = _activePlayerBusName;
            const string prefix = "org.mpris.MediaPlayer2.";
            if (player != null && player.StartsWith(prefix, StringComparison.Ordinal)) {
                player = player.Substring(prefix.Length);
            }
            string target = string.IsNullOrEmpty(player) ? "" : $"--player={player} ";
            var (exit, _) = await RunToolAsync(playerctl, target + args, CancellationToken.None);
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
