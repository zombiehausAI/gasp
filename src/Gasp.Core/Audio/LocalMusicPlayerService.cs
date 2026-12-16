using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using System.Diagnostics;
using Gasp.Linux;

namespace Gasp.Audio {
    public enum LocalPlayerRepeatMode {
        Off,
        All,
        One
    }

    public class LocalPlaylistTrack {
        public string Id { get; set; } = Guid.NewGuid().ToString();
        public string FilePath { get; set; } = "";
        public string Title { get; set; } = "Unknown Title";
        public string Artist { get; set; } = "Unknown Artist";
        public string Album { get; set; } = "";
        public TimeSpan Duration { get; set; } = TimeSpan.Zero;
        public string FormattedDuration => Duration.TotalHours >= 1 
            ? Duration.ToString(@"h\:mm\:ss") 
            : Duration.ToString(@"mm\:ss");

        public string? CoverArtPath { get; set; }
        private byte[]? _coverArtBytes;
        public byte[]? CoverArtBytes {
            get {
                if (_coverArtBytes != null && _coverArtBytes.Length > 0) {
                    return _coverArtBytes;
                }
                if (!string.IsNullOrEmpty(CoverArtPath) && File.Exists(CoverArtPath)) {
                    try {
                        _coverArtBytes = File.ReadAllBytes(CoverArtPath);
                    } catch { }
                }
                return _coverArtBytes;
            }
            set => _coverArtBytes = value;
        }

        public bool HasCoverArt => (_coverArtBytes != null && _coverArtBytes.Length > 0) || 
                                   (!string.IsNullOrEmpty(CoverArtPath) && File.Exists(CoverArtPath));

        public string? CoverArtBase64 {
            get {
                var bytes = GetCoverArtBytes();
                if (bytes != null && bytes.Length > 0) {
                    string mime = (bytes.Length > 8 && bytes[0] == 0x89 && bytes[1] == 0x50) 
                        ? "image/png" 
                        : "image/jpeg";
                    return $"data:{mime};base64,{Convert.ToBase64String(bytes)}";
                }
                return null;
            }
        }

        public byte[]? GetCoverArtBytes() {
            return CoverArtBytes;
        }
    }

    internal sealed class LinuxTrackReader : IDisposable {
        private Process? _ffmpeg;
        private readonly string _filePath;
        private TimeSpan _basePosition = TimeSpan.Zero;
        private long _bytesRead = 0;

        public TimeSpan TotalTime { get; }
        public TimeSpan CurrentTime => _basePosition + TimeSpan.FromSeconds(_bytesRead / (44100.0 * 4.0));

        public LinuxTrackReader(string filePath, TimeSpan? knownDuration = null) {
            _filePath = filePath;
            TotalTime = (knownDuration.HasValue && knownDuration.Value > TimeSpan.Zero)
                ? knownDuration.Value
                : LinuxPcmDecoder.ProbeDuration(filePath);
            StartAt(TimeSpan.Zero);
        }

        private void StartAt(TimeSpan pos) {
            StopProcess();
            _basePosition = pos;
            _bytesRead = 0;
            _ffmpeg = LinuxPcmDecoder.StartFileStreamDecoder(_filePath, pos);
        }

        public void Seek(TimeSpan pos) {
            StartAt(pos < TimeSpan.Zero ? TimeSpan.Zero : pos);
        }

        public int Read(float[] buffer, int offset, int count) {
            if (_ffmpeg == null || _ffmpeg.HasExited) {
                return 0;
            }

            int bytesNeeded = count * 2;
            byte[] raw = new byte[bytesNeeded];
            int totalRead = 0;
            var stream = _ffmpeg.StandardOutput.BaseStream;

            while (totalRead < bytesNeeded) {
                int r = stream.Read(raw, totalRead, bytesNeeded - totalRead);
                if (r <= 0) {
                    break;
                }
                totalRead += r;
            }

            _bytesRead += totalRead;
            int samples = totalRead / 2;
            for (int i = 0; i < samples; i++) {
                short s = (short)(raw[i * 2] | (raw[i * 2 + 1] << 8));
                buffer[offset + i] = s / 32768f;
            }
            return samples;
        }

        private void StopProcess() {
            if (_ffmpeg != null) {
                try {
                    if (!_ffmpeg.HasExited) {
                        _ffmpeg.Kill(true);
                    }
                    _ffmpeg.Dispose();
                } catch { }
                _ffmpeg = null;
            }
        }

        public void Dispose() => StopProcess();
    }

    public class LocalMusicPlayerService : IDisposable {
        private readonly List<LocalPlaylistTrack> _playlist = new();
        private readonly object _lock = new();
        private readonly Random _random = new();

        private readonly Channel<byte[]> _musicChannel;
        private CancellationTokenSource? _playbackCts;
        private Task? _playbackTask;

        private LinuxTrackReader? _currentReader;
private Process? _localPacat;

        public ChannelReader<byte[]> MusicStream => _musicChannel.Reader;

        public IReadOnlyList<LocalPlaylistTrack> Playlist {
            get {
                lock (_lock) {
                    return _playlist.ToList();
                }
            }
        }

        public int CurrentIndex { get; private set; } = -1;
        public LocalPlaylistTrack? CurrentTrack => (CurrentIndex >= 0 && CurrentIndex < _playlist.Count) ? _playlist[CurrentIndex] : null;

        public bool IsPlaying { get; private set; } = false;
        public bool IsPaused { get; private set; } = false;
        public TimeSpan Position { get; private set; } = TimeSpan.Zero;
        public TimeSpan Duration => CurrentTrack?.Duration ?? TimeSpan.Zero;
        public float Volume { get; set; } = 1.0f;
        public bool IsMuted { get; set; } = false;

        public bool IsShuffle { get; set; } = false;
        public LocalPlayerRepeatMode RepeatMode { get; set; } = LocalPlayerRepeatMode.Off;

        // Fading and Crossfade Settings
        public bool EnableCrossfade { get; set; } = true;
        public float CrossfadeDurationSeconds { get; set; } = 3.5f;
        public bool EnableFadeInOut { get; set; } = true;
        public float FadeInDurationSeconds { get; set; } = 1.5f;
        public float FadeOutDurationSeconds { get; set; } = 1.5f;

        private volatile int _manualCrossfadeIndex = -1;
        private volatile bool _triggerFadeOutStop = false;
        private volatile bool _triggerFadeOutPause = false;

        private bool _enableLocalMonitor = false;
        public bool EnableLocalMonitor {
            get => _enableLocalMonitor;
            set {
                if (_enableLocalMonitor != value) {
                    _enableLocalMonitor = value;
                    if (_enableLocalMonitor) {
                        InitLocalMonitorOutput();
                    } else {
                        StopLocalMonitorOutput();
                    }
                }
            }
        }

        public event EventHandler? TrackChanged;
        public event EventHandler? PlaybackStateChanged;
        public event EventHandler? PositionChanged;
        public event EventHandler? PlaylistUpdated;

        public LocalMusicPlayerService() {
            _musicChannel = Channel.CreateUnbounded<byte[]>(new UnboundedChannelOptions {
                SingleReader = false,
                SingleWriter = true
            });
        }

        private void InitLocalMonitorOutput() {
            try {
                if (_localPacat == null || _localPacat.HasExited) {
                    _localPacat = LinuxAudioBackend.StartPacat(null, 44100, 2, "gasp-local-monitor");
                }
            } catch { }
        }

        private void StopLocalMonitorOutput() {
            try {
                if (_localPacat != null && !_localPacat.HasExited) {
                    _localPacat.Kill(true);
                }
                _localPacat?.Dispose();
                _localPacat = null;
            } catch { }
        }

        public void AddTrack(string filePath) {
            if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath)) {
                return;
            }

            var track = ExtractTrackMetadata(filePath);
            lock (_lock) {
                _playlist.Add(track);
            }
            PlaylistUpdated?.Invoke(this, EventArgs.Empty);
        }

        public void AddTracks(IEnumerable<string> filePaths) {
            bool added = false;
            foreach (var path in filePaths) {
                if (!string.IsNullOrWhiteSpace(path) && File.Exists(path)) {
                    var track = ExtractTrackMetadata(path);
                    lock (_lock) {
                        _playlist.Add(track);
                    }
                    added = true;
                }
            }
            if (added) {
                PlaylistUpdated?.Invoke(this, EventArgs.Empty);
            }
        }

        public void AddDirectory(string directoryPath, bool recursive = false) {
            var files = EnumerateAudioFilesSafely(directoryPath, recursive);
            AddTracks(files);
        }

        public void LoadTracksToActive(IEnumerable<LocalPlaylistTrack> tracks, bool startPlaying = false) {
            if (tracks == null) return;
            var list = tracks.ToList();
            lock (_lock) {
                _playlist.Clear();
                _playlist.AddRange(list);
                CurrentIndex = list.Count > 0 ? 0 : -1;
            }
            PlaylistUpdated?.Invoke(this, EventArgs.Empty);
            if (startPlaying && list.Count > 0) {
                PlayTrack(0);
            }
        }

        public void EnqueueTracks(IEnumerable<LocalPlaylistTrack> tracks) {
            if (tracks == null) return;
            var list = tracks.ToList();
            if (list.Count == 0) return;
            bool wasEmpty;
            lock (_lock) {
                wasEmpty = _playlist.Count == 0;
                _playlist.AddRange(list);
            }
            PlaylistUpdated?.Invoke(this, EventArgs.Empty);
            if (wasEmpty && !IsPlaying) {
                PlayTrack(0);
            }
        }

        public async Task<int> AddTracksAsync(IEnumerable<string> filePaths, IProgress<(int scanned, int total, string currentFile)>? progress = null, CancellationToken ct = default) {
            if (filePaths == null) return 0;
            var pathList = filePaths.Where(p => !string.IsNullOrWhiteSpace(p) && File.Exists(p)).ToList();
            if (pathList.Count == 0) return 0;

            var newTracks = new List<LocalPlaylistTrack>();
            int total = pathList.Count;

            await Task.Run(() => {
                var reportTimer = System.Diagnostics.Stopwatch.StartNew();
                for (int i = 0; i < total; i++) {
                    ct.ThrowIfCancellationRequested();
                    var p = pathList[i];
                    try {
                        var track = ExtractTrackMetadata(p);
                        newTracks.Add(track);
                    } catch { }

                    if (reportTimer.ElapsedMilliseconds > 120 || i == total - 1) {
                        progress?.Report((i + 1, total, Path.GetFileName(p)));
                        reportTimer.Restart();
                    }
                }
            }, ct);

            if (newTracks.Count > 0) {
                lock (_lock) {
                    _playlist.AddRange(newTracks);
                }
                PlaylistUpdated?.Invoke(this, EventArgs.Empty);
            }

            return newTracks.Count;
        }

        public async Task<int> AddDirectoryAsync(string directoryPath, bool recursive = false, IProgress<(int scanned, int total, string currentFile)>? progress = null, CancellationToken ct = default) {
            if (!Directory.Exists(directoryPath)) return 0;

            List<string> files = await Task.Run(() => EnumerateAudioFilesSafely(directoryPath, recursive, ct), ct);
            return await AddTracksAsync(files, progress, ct);
        }

        private static List<string> EnumerateAudioFilesSafely(string directoryPath, bool recursive, CancellationToken ct = default) {
            var files = new List<string>();
            if (string.IsNullOrWhiteSpace(directoryPath) || !Directory.Exists(directoryPath)) {
                return files;
            }

            var extensions = new HashSet<string>(StringComparer.OrdinalIgnoreCase) {
                ".mp3", ".wav", ".m4a", ".aac", ".flac", ".wma", ".aiff", ".ogg"
            };

            var dirQueue = new Queue<string>();
            var visitedDirs = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

            dirQueue.Enqueue(directoryPath);
            try {
                visitedDirs.Add(Path.GetFullPath(directoryPath).TrimEnd('\\', '/'));
            } catch {
                visitedDirs.Add(directoryPath);
            }

            while (dirQueue.Count > 0 && !ct.IsCancellationRequested) {
                string currentDir = dirQueue.Dequeue();

                try {
                    foreach (var f in Directory.EnumerateFiles(currentDir, "*.*", SearchOption.TopDirectoryOnly)) {
                        if (ct.IsCancellationRequested) break;
                        if (extensions.Contains(Path.GetExtension(f))) {
                            files.Add(f);
                        }
                    }
                } catch { }

                if (recursive) {
                    try {
                        foreach (var subDir in Directory.EnumerateDirectories(currentDir, "*", SearchOption.TopDirectoryOnly)) {
                            if (ct.IsCancellationRequested) break;
                            try {
                                string fullSub = Path.GetFullPath(subDir).TrimEnd('\\', '/');
                                if (visitedDirs.Add(fullSub)) {
                                    dirQueue.Enqueue(subDir);
                                }
                            } catch {
                                if (visitedDirs.Add(subDir)) {
                                    dirQueue.Enqueue(subDir);
                                }
                            }
                        }
                    } catch { }
                }
            }

            return files;
        }

        public static string GetPlaylistsDirectory() {
            string basePath = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".gasp", "playlists");
            if (!Directory.Exists(basePath)) {
                Directory.CreateDirectory(basePath);
            }
            return basePath;
        }

        public static List<string> ListSavedPlaylists() {
            var dir = GetPlaylistsDirectory();
            if (!Directory.Exists(dir)) return new List<string>();
            return Directory.EnumerateFiles(dir, "*.*")
                .Where(f => f.EndsWith(".m3u", StringComparison.OrdinalIgnoreCase) || 
                            f.EndsWith(".m3u8", StringComparison.OrdinalIgnoreCase) || 
                            f.EndsWith(".json", StringComparison.OrdinalIgnoreCase))
                .Select(Path.GetFileName)
                .Where(n => !string.IsNullOrEmpty(n))
                .ToList()!;
        }

        public void RemoveTrack(LocalPlaylistTrack track) {
            lock (_lock) {
                int index = _playlist.IndexOf(track);
                if (index < 0) return;

                if (index == CurrentIndex) {
                    Stop();
                    CurrentIndex = -1;
                } else if (index < CurrentIndex) {
                    CurrentIndex--;
                }
                _playlist.RemoveAt(index);
            }
            PlaylistUpdated?.Invoke(this, EventArgs.Empty);
        }

        public void MoveTrack(int fromIndex, int toIndex) {
            lock (_lock) {
                if (fromIndex < 0 || fromIndex >= _playlist.Count || toIndex < 0 || toIndex >= _playlist.Count || fromIndex == toIndex) {
                    return;
                }

                var track = _playlist[fromIndex];
                _playlist.RemoveAt(fromIndex);
                _playlist.Insert(toIndex, track);

                if (CurrentIndex == fromIndex) {
                    CurrentIndex = toIndex;
                } else if (fromIndex < CurrentIndex && toIndex >= CurrentIndex) {
                    CurrentIndex--;
                } else if (fromIndex > CurrentIndex && toIndex <= CurrentIndex) {
                    CurrentIndex++;
                }
            }
            PlaylistUpdated?.Invoke(this, EventArgs.Empty);
        }

        public void ClearPlaylist() {
            Stop();
            lock (_lock) {
                _playlist.Clear();
                CurrentIndex = -1;
            }
            PlaylistUpdated?.Invoke(this, EventArgs.Empty);
        }

        public void PlayTrack(int index) {
            lock (_lock) {
                if (index < 0 || index >= _playlist.Count) {
                    return;
                }
                if (IsPlaying && EnableCrossfade && index != CurrentIndex) {
                    _manualCrossfadeIndex = index;
                    return;
                }
                CurrentIndex = index;
            }
            StartCurrentTrack();
        }

        public void PlayTrack(LocalPlaylistTrack track) {
            int idx;
            lock (_lock) {
                idx = _playlist.IndexOf(track);
            }
            if (idx >= 0) {
                PlayTrack(idx);
            }
        }

        public void Play() {
            if (IsPaused) {
                IsPaused = false;
                IsPlaying = true;
                PlaybackStateChanged?.Invoke(this, EventArgs.Empty);
                return;
            }

            if (CurrentIndex >= 0 && CurrentIndex < _playlist.Count) {
                StartCurrentTrack();
            } else if (_playlist.Count > 0) {
                PlayTrack(0);
            }
        }

        public void Pause() {
            if (IsPlaying) {
                if (EnableFadeInOut && _playbackTask != null && !_playbackTask.IsCompleted) {
                    _triggerFadeOutPause = true;
                } else {
                    IsPlaying = false;
                    IsPaused = true;
                    PlaybackStateChanged?.Invoke(this, EventArgs.Empty);
                }
            }
        }

        public void TogglePlayPause() {
            if (IsPlaying) {
                Pause();
            } else {
                Play();
            }
        }

        public void Stop() {
            if (EnableFadeInOut && IsPlaying && _playbackTask != null && !_playbackTask.IsCompleted && !_triggerFadeOutStop) {
                _triggerFadeOutStop = true;
                try {
                    _playbackTask.Wait(400);
                } catch { }
            }

            _playbackCts?.Cancel();
            try {
                _playbackTask?.Wait(200);
            } catch { }
            _playbackCts?.Dispose();
            _playbackCts = null;
            _playbackTask = null;

            lock (_lock) {
                _currentReader?.Dispose();
                _currentReader = null;
            }

            _triggerFadeOutStop = false;
            _triggerFadeOutPause = false;
            _manualCrossfadeIndex = -1;
            IsPlaying = false;
            IsPaused = false;
            Position = TimeSpan.Zero;
            PlaybackStateChanged?.Invoke(this, EventArgs.Empty);
            PositionChanged?.Invoke(this, EventArgs.Empty);
        }

        private int GetNextIndex() {
            lock (_lock) {
                if (_playlist.Count == 0) return -1;

                if (IsShuffle) {
                    if (_playlist.Count == 1) return 0;
                    int next;
                    do {
                        next = _random.Next(_playlist.Count);
                    } while (next == CurrentIndex && _playlist.Count > 1);
                    return next;
                } else {
                    int next = CurrentIndex + 1;
                    if (next >= _playlist.Count) {
                        return (RepeatMode == LocalPlayerRepeatMode.All) ? 0 : -1;
                    }
                    return next;
                }
            }
        }

        public void Next() {
            int next = GetNextIndex();
            if (next < 0) {
                Stop();
                return;
            }

            if (IsPlaying && EnableCrossfade) {
                _manualCrossfadeIndex = next;
                return;
            }

            lock (_lock) {
                CurrentIndex = next;
            }
            StartCurrentTrack();
        }

        public void Previous() {
            // If more than 3 seconds in, restart track
            if (Position.TotalSeconds > 3.0) {
                Seek(TimeSpan.Zero);
                return;
            }

            int prev;
            lock (_lock) {
                if (_playlist.Count == 0) return;

                prev = CurrentIndex - 1;
                if (prev < 0) {
                    prev = _playlist.Count - 1;
                }
            }

            if (IsPlaying && EnableCrossfade) {
                _manualCrossfadeIndex = prev;
                return;
            }

            lock (_lock) {
                CurrentIndex = prev;
            }
            StartCurrentTrack();
        }

        public void Seek(TimeSpan target) {
            lock (_lock) {
                if (_currentReader != null) {
                    try {
                        _currentReader.Seek(target);
                        Position = target;
                        PositionChanged?.Invoke(this, EventArgs.Empty);
                    } catch { }
                }
            }
        }

        private static LinuxTrackReader CreateReader(string filePath, TimeSpan? dur = null) => new LinuxTrackReader(filePath, dur);

        private void StartCurrentTrack() {
            Stop();

            LocalPlaylistTrack? track;
            lock (_lock) {
                if (CurrentIndex < 0 || CurrentIndex >= _playlist.Count) {
                    return;
                }
                track = _playlist[CurrentIndex];
            }

            if (track == null || !File.Exists(track.FilePath)) {
                Next();
                return;
            }

            try {
                var reader = CreateReader(track.FilePath);

                lock (_lock) {
                    _currentReader = reader;
                }

                _playbackCts = new CancellationTokenSource();
                var token = _playbackCts.Token;

                IsPlaying = true;
                IsPaused = false;
                Position = TimeSpan.Zero;
                _triggerFadeOutStop = false;
                _triggerFadeOutPause = false;
                _manualCrossfadeIndex = -1;

                TrackChanged?.Invoke(this, EventArgs.Empty);
                PlaybackStateChanged?.Invoke(this, EventArgs.Empty);

                _playbackTask = Task.Run(() => PlaybackWorker(reader, token), token);
            } catch (Exception ex) {
                System.Diagnostics.Debug.WriteLine($"[LocalMusicPlayer] Failed to play {track.FilePath}: {ex.Message}");
                Next();
            }
        }

        private void PlaybackWorker(LinuxTrackReader initialReader, CancellationToken token) {
            
            LinuxTrackReader currentReader = initialReader;

            LinuxTrackReader? nextReader = null;
            int crossfadeTargetIndex = -1;
            bool isCrossfading = false;
            float crossfadeProgress = 0.0f;

            float fadeInFactor = EnableFadeInOut ? 0.0f : 1.0f;
            float fadeOutFactor = 1.0f;

            try {
                // 20ms of audio at 44.1kHz stereo = 882 stereo pairs = 1764 float samples
                const int SamplesPer20Ms = 882 * 2;
                float[] sampleBufferA = new float[SamplesPer20Ms];
                float[] sampleBufferB = new float[SamplesPer20Ms];
                float[] mixedBuffer = new float[SamplesPer20Ms];
                byte[] pcm16Stereo = new byte[SamplesPer20Ms * 2]; // 3528 bytes

                var sw = System.Diagnostics.Stopwatch.StartNew();
                long totalStereoFrames = 0;
                long positionReportTicks = 0;

                while (!token.IsCancellationRequested) {
                    if (IsPaused) {
                        Thread.Sleep(20);
                        sw.Restart();
                        totalStereoFrames = 0;
                        continue;
                    }

                    // 1. Check for manual crossfade requested by Next()/Previous()/PlayTrack()
                    if (_manualCrossfadeIndex >= 0 && !isCrossfading) {
                        int reqIdx = _manualCrossfadeIndex;
                        _manualCrossfadeIndex = -1;

                        LocalPlaylistTrack? nextTrack = null;
                        lock (_lock) {
                            if (reqIdx >= 0 && reqIdx < _playlist.Count) {
                                nextTrack = _playlist[reqIdx];
                            }
                        }

                        if (nextTrack != null && File.Exists(nextTrack.FilePath)) {
                            try {
                                nextReader = CreateReader(nextTrack.FilePath);
                                                                crossfadeTargetIndex = reqIdx;
                                isCrossfading = true;
                                crossfadeProgress = 0.0f;
                            } catch { }
                        }
                    }

                    // 2. Check for auto-crossfade near end of current track
                    if (EnableCrossfade && !isCrossfading && nextReader == null && currentReader.TotalTime > TimeSpan.Zero) {
                        TimeSpan remaining = currentReader.TotalTime - currentReader.CurrentTime;
                        if (remaining.TotalSeconds <= CrossfadeDurationSeconds && remaining.TotalSeconds > 0) {
                            int nIdx = GetNextIndex();
                            if (nIdx >= 0 && nIdx != CurrentIndex) {
                                LocalPlaylistTrack? nextTrack = null;
                                lock (_lock) {
                                    if (nIdx < _playlist.Count) {
                                        nextTrack = _playlist[nIdx];
                                    }
                                }
                                if (nextTrack != null && File.Exists(nextTrack.FilePath)) {
                                    try {
                                        nextReader = CreateReader(nextTrack.FilePath);
                                                                                crossfadeTargetIndex = nIdx;
                                        isCrossfading = true;
                                        crossfadeProgress = 0.0f;
                                    } catch { }
                                }
                            }
                        }
                    }

                    // 3. Handle smooth Fade-In
                    if (fadeInFactor < 1.0f) {
                        float step = (float)(20.0 / (Math.Max(0.1, FadeInDurationSeconds) * 1000.0));
                        fadeInFactor = Math.Min(1.0f, fadeInFactor + step);
                    }

                    // 4. Handle smooth Fade-Out on Stop / Pause
                    if (_triggerFadeOutStop || _triggerFadeOutPause) {
                        float step = (float)(20.0 / (Math.Max(0.1, FadeOutDurationSeconds) * 1000.0));
                        fadeOutFactor = Math.Max(0.0f, fadeOutFactor - step);

                        if (fadeOutFactor <= 0.0f) {
                            if (_triggerFadeOutPause) {
                                _triggerFadeOutPause = false;
                                fadeInFactor = 0.0f;
                                fadeOutFactor = 1.0f;
                                IsPlaying = false;
                                IsPaused = true;
                                PlaybackStateChanged?.Invoke(this, EventArgs.Empty);
                                continue;
                            }
                            if (_triggerFadeOutStop) {
                                break;
                            }
                        }
                    }

                    // 5. Read Audio Samples
                    int samplesRead;
                    if (isCrossfading && nextReader != null) {
                        int readA = currentReader.Read(sampleBufferA, 0, sampleBufferA.Length);
                        int readB = nextReader.Read(sampleBufferB, 0, sampleBufferB.Length);

                        float crossfadeDuration = Math.Max(0.5f, CrossfadeDurationSeconds);
                        float step = (float)(20.0 / (crossfadeDuration * 1000.0));
                        crossfadeProgress = Math.Min(1.0f, crossfadeProgress + step);

                        // Constant power crossfade curve
                        float angle = crossfadeProgress * 0.5f * MathF.PI;
                        float gainA = MathF.Cos(angle);
                        float gainB = MathF.Sin(angle);

                        samplesRead = Math.Max(readA, readB);
                        for (int s = 0; s < samplesRead; s++) {
                            float sA = s < readA ? sampleBufferA[s] : 0.0f;
                            float sB = s < readB ? sampleBufferB[s] : 0.0f;
                            mixedBuffer[s] = sA * gainA + sB * gainB;
                        }

                        // Check if crossfade completed
                        if (crossfadeProgress >= 1.0f || (readA <= 0 && readB > 0)) {
                            currentReader.Dispose();
                            currentReader = nextReader;
                            lock (_lock) {
                                _currentReader = currentReader;
                                CurrentIndex = crossfadeTargetIndex;
                            }
                            nextReader = null;
                                                        isCrossfading = false;
                            crossfadeProgress = 0.0f;
                            crossfadeTargetIndex = -1;
                            TrackChanged?.Invoke(this, EventArgs.Empty);
                        }
                    } else {
                        samplesRead = currentReader.Read(mixedBuffer, 0, mixedBuffer.Length);
                        if (samplesRead <= 0) {
                            // Current track natural EOF
                            break;
                        }
                    }

                    float effectiveVol = (IsMuted ? 0.0f : Math.Clamp(Volume, 0.0f, 1.0f)) * fadeInFactor * fadeOutFactor;
                    int bytesOut = samplesRead * 2;
                    byte[] outBuffer = (bytesOut == pcm16Stereo.Length) ? pcm16Stereo : new byte[bytesOut];

                    for (int s = 0; s < samplesRead; s++) {
                        short val = (short)Math.Clamp((int)(mixedBuffer[s] * effectiveVol * 32767.0f), short.MinValue, short.MaxValue);
                        outBuffer[s * 2] = (byte)(val & 0xFF);
                        outBuffer[s * 2 + 1] = (byte)((val >> 8) & 0xFF);
                    }

                    // Feed to local output monitor if enabled
                    if (_enableLocalMonitor && _localPacat != null && !_localPacat.HasExited) {
                        try { _localPacat.StandardInput.BaseStream.Write(outBuffer, 0, outBuffer.Length); } catch { }
                    }

                    // Feed to broadcast audio mixer channel
                    _musicChannel.Writer.TryWrite(outBuffer);

                    // Update track playback position
                    Position = currentReader.CurrentTime;
                    if (sw.ElapsedMilliseconds - positionReportTicks > 250) {
                        positionReportTicks = sw.ElapsedMilliseconds;
                        PositionChanged?.Invoke(this, EventArgs.Empty);
                    }

                    // Pace audio delivery smoothly to real-time audio clock
                    totalStereoFrames += (samplesRead / 2);
                    double targetMs = (totalStereoFrames * 1000.0) / 44100.0;
                    double elapsedMs = sw.Elapsed.TotalMilliseconds;
                    double aheadMs = targetMs - elapsedMs;

                    if (aheadMs > 2.0) {
                        Thread.Sleep((int)(aheadMs - 1.0));
                    } else if (aheadMs < -100.0) {
                        sw.Restart();
                        totalStereoFrames = 0;
                    }
                }
            } catch (OperationCanceledException) {
            } catch (Exception ex) {
                System.Diagnostics.Debug.WriteLine($"[LocalMusicPlayer] Playback loop exception: {ex.Message}");
            } finally {
                                try {
                    nextReader?.Dispose();
                } catch { }
            }

            if (!token.IsCancellationRequested && !_triggerFadeOutStop && !_triggerFadeOutPause) {
                // Auto-advance logic
                if (RepeatMode == LocalPlayerRepeatMode.One) {
                    Seek(TimeSpan.Zero);
                    StartCurrentTrack();
                } else {
                    Next();
                }
            }
        }

        private static readonly System.Collections.Concurrent.ConcurrentDictionary<string, string?> _folderArtCache = new(StringComparer.OrdinalIgnoreCase);

        public static string? FindFolderCoverArt(string filePath) {
            try {
                string? dir = Path.GetDirectoryName(filePath);
                if (string.IsNullOrEmpty(dir) || !Directory.Exists(dir)) return null;

                if (_folderArtCache.TryGetValue(dir, out var cached)) {
                    return cached;
                }

                string baseName = Path.GetFileNameWithoutExtension(filePath);
                string[] commonNames = new[] {
                    baseName,
                    "cover", "folder", "album", "front", "art", "albumart", "artwork", "default"
                };
                string[] extensions = new[] { ".jpg", ".jpeg", ".png", ".webp" };

                // 1. Check exact matches for common filenames
                foreach (var name in commonNames) {
                    foreach (var ext in extensions) {
                        string candidate = Path.Combine(dir, name + ext);
                        if (File.Exists(candidate)) {
                            _folderArtCache[dir] = candidate;
                            return candidate;
                        }
                    }
                }

                // 2. Check any image matching AlbumArt* (e.g. AlbumArtSmall.jpg, AlbumArt_{...}_Large.jpg)
                var wmpArt = Directory.EnumerateFiles(dir, "*AlbumArt*.jpg", SearchOption.TopDirectoryOnly).FirstOrDefault();
                if (wmpArt != null) {
                    _folderArtCache[dir] = wmpArt;
                    return wmpArt;
                }

                // 3. Fallback: Any valid image file in the directory
                var anyImage = Directory.EnumerateFiles(dir, "*.*", SearchOption.TopDirectoryOnly)
                    .FirstOrDefault(f => {
                        string ext = Path.GetExtension(f);
                        return ext.Equals(".jpg", StringComparison.OrdinalIgnoreCase) ||
                               ext.Equals(".jpeg", StringComparison.OrdinalIgnoreCase) ||
                               ext.Equals(".png", StringComparison.OrdinalIgnoreCase) ||
                               ext.Equals(".webp", StringComparison.OrdinalIgnoreCase);
                    });

                _folderArtCache[dir] = anyImage;
                return anyImage;
            } catch { }
            return null;
        }

        public static LocalPlaylistTrack ExtractTrackMetadata(string filePath) {
            var track = new LocalPlaylistTrack {
                FilePath = filePath
            };

            // Derive fallback artist and title from filename
            string filename = Path.GetFileNameWithoutExtension(filePath);
            if (filename.Contains(" - ")) {
                var parts = filename.Split(" - ", 2);
                track.Artist = parts[0].Trim();
                track.Title = parts[1].Trim();
            } else {
                track.Title = filename.Trim();
                track.Artist = "Local Artist";
            }

            if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath)) {
                return track;
            }

            // Inspect audio file for duration and tags
            bool canReadAudio = false;
            try {
                var fi = new FileInfo(filePath);
                canReadAudio = fi.Length >= 128;
            } catch { }

            if (canReadAudio) {
                track.Duration = LinuxPcmDecoder.ProbeDuration(filePath);
                if (track.Duration <= TimeSpan.Zero) {
                    track.Duration = TimeSpan.FromMinutes(3.5);
                }
            } else {
                track.Duration = TimeSpan.FromMinutes(3.5);
            }

            // Attempt ID3 tag read for MP3 files (including embedded APIC artwork)
            if (filePath.EndsWith(".mp3", StringComparison.OrdinalIgnoreCase)) {
                try {
                    using var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.Read);
                    byte[] id3Header = new byte[10];
                    if (fs.Read(id3Header, 0, 10) == 10 && id3Header[0] == 'I' && id3Header[1] == 'D' && id3Header[2] == '3') {
                        int tagSize = ((id3Header[6] & 0x7F) << 21) |
                                      ((id3Header[7] & 0x7F) << 14) |
                                      ((id3Header[8] & 0x7F) << 7) |
                                      (id3Header[9] & 0x7F);

                        if (tagSize > 0 && tagSize < 15 * 1024 * 1024) {
                            byte[] tagData = new byte[tagSize];
                            if (fs.Read(tagData, 0, tagSize) == tagSize) {
                                ParseId3v2Frames(tagData, track);
                            }
                        }
                    }
                } catch { }
            }

            // Record cover art path from directory without eagerly reading bytes into memory
            string? folderArt = FindFolderCoverArt(filePath);
            if (folderArt != null) {
                track.CoverArtPath = folderArt;
            }

            return track;
        }

        private static void ParseId3v2Frames(byte[] data, LocalPlaylistTrack track) {
            int pos = 0;
            while (pos + 10 <= data.Length) {
                string frameId = System.Text.Encoding.ASCII.GetString(data, pos, 4);
                if (string.IsNullOrWhiteSpace(frameId) || frameId[0] == '\0') break;

                int frameSize = (data[pos + 4] << 24) | (data[pos + 5] << 16) | (data[pos + 6] << 8) | data[pos + 7];
                pos += 10;

                if (frameSize <= 0 || pos + frameSize > data.Length) break;

                if (frameSize > 1) {
                    if (frameId == "TIT2") {
                        byte encoding = data[pos];
                        string text = DecodeId3Text(data, pos + 1, frameSize - 1, encoding);
                        if (!string.IsNullOrWhiteSpace(text)) track.Title = text.Trim().TrimEnd('\0');
                    } else if (frameId == "TPE1") {
                        byte encoding = data[pos];
                        string text = DecodeId3Text(data, pos + 1, frameSize - 1, encoding);
                        if (!string.IsNullOrWhiteSpace(text)) track.Artist = text.Trim().TrimEnd('\0');
                    } else if (frameId == "TALB") {
                        byte encoding = data[pos];
                        string text = DecodeId3Text(data, pos + 1, frameSize - 1, encoding);
                        if (!string.IsNullOrWhiteSpace(text)) track.Album = text.Trim().TrimEnd('\0');
                    } else if (frameId == "APIC") {
                        // Attached Picture frame
                        try {
                            byte enc = data[pos];
                            int p = pos + 1;
                            // Find null-terminated MIME type string
                            int mimeStart = p;
                            while (p < pos + frameSize && data[p] != 0) p++;
                            p++; // Skip null terminator
                            if (p < pos + frameSize) {
                                byte picType = data[p++];
                                // Skip description string based on encoding
                                if (enc == 1 || enc == 2) {
                                    while (p + 1 < pos + frameSize && !(data[p] == 0 && data[p + 1] == 0)) p += 2;
                                    p += 2;
                                } else {
                                    while (p < pos + frameSize && data[p] != 0) p++;
                                    p++;
                                }
                                int artLength = (pos + frameSize) - p;
                                if (artLength > 100 && p < data.Length) {
                                    byte[] art = new byte[artLength];
                                    Buffer.BlockCopy(data, p, art, 0, artLength);
                                    track.CoverArtBytes = art;
                                }
                            }
                        } catch { }
                    }
                }
                pos += frameSize;
            }
        }

        private static string DecodeId3Text(byte[] data, int offset, int length, byte encoding) {
            try {
                return encoding switch {
                    1 => System.Text.Encoding.Unicode.GetString(data, offset, length),
                    2 => System.Text.Encoding.BigEndianUnicode.GetString(data, offset, length),
                    3 => System.Text.Encoding.UTF8.GetString(data, offset, length),
                    _ => System.Text.Encoding.Latin1.GetString(data, offset, length)
                };
            } catch {
                return "";
            }
        }

        public void SavePlaylist(string filePath) {
            if (string.IsNullOrWhiteSpace(filePath)) return;

            if (filePath.EndsWith(".m3u", StringComparison.OrdinalIgnoreCase) || filePath.EndsWith(".m3u8", StringComparison.OrdinalIgnoreCase)) {
                var sb = new System.Text.StringBuilder();
                sb.AppendLine("#EXTM3U");
                lock (_lock) {
                    foreach (var track in _playlist) {
                        int seconds = (int)track.Duration.TotalSeconds;
                        sb.AppendLine($"#EXTINF:{seconds},{track.Artist} - {track.Title}");
                        sb.AppendLine(track.FilePath);
                    }
                }
                File.WriteAllText(filePath, sb.ToString(), System.Text.Encoding.UTF8);
            } else {
                // Save JSON
                string json;
                lock (_lock) {
                    json = JsonSerializer.Serialize(_playlist, new JsonSerializerOptions { WriteIndented = true });
                }
                File.WriteAllText(filePath, json, System.Text.Encoding.UTF8);
            }
        }

        public void LoadPlaylist(string filePath) {
            if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath)) return;

            var newTracks = new List<LocalPlaylistTrack>();

            if (filePath.EndsWith(".m3u", StringComparison.OrdinalIgnoreCase) || filePath.EndsWith(".m3u8", StringComparison.OrdinalIgnoreCase)) {
                var lines = File.ReadAllLines(filePath, System.Text.Encoding.UTF8);
                string currentExtInf = "";
                string baseDir = Path.GetDirectoryName(filePath) ?? "";

                foreach (var rawLine in lines) {
                    string line = rawLine.Trim();
                    if (string.IsNullOrWhiteSpace(line)) continue;

                    if (line.StartsWith("#EXTINF:", StringComparison.OrdinalIgnoreCase)) {
                        currentExtInf = line.Substring(8);
                    } else if (!line.StartsWith("#")) {
                        string resolvedPath = Path.IsPathRooted(line) ? line : Path.Combine(baseDir, line);
                        if (File.Exists(resolvedPath)) {
                            var track = ExtractTrackMetadata(resolvedPath);
                            if (!string.IsNullOrEmpty(currentExtInf) && currentExtInf.Contains(",")) {
                                var titlePart = currentExtInf.Substring(currentExtInf.IndexOf(',') + 1).Trim();
                                if (titlePart.Contains(" - ")) {
                                    var parts = titlePart.Split(" - ", 2);
                                    track.Artist = parts[0].Trim();
                                    track.Title = parts[1].Trim();
                                } else {
                                    track.Title = titlePart;
                                }
                            }
                            newTracks.Add(track);
                        }
                        currentExtInf = "";
                    }
                }
            } else {
                // JSON format
                try {
                    string json = File.ReadAllText(filePath, System.Text.Encoding.UTF8);
                    var loaded = JsonSerializer.Deserialize<List<LocalPlaylistTrack>>(json);
                    if (loaded != null) {
                        foreach (var item in loaded) {
                            if (File.Exists(item.FilePath)) {
                                newTracks.Add(item);
                            }
                        }
                    }
                } catch { }
            }

            if (newTracks.Count > 0) {
                Stop();
                lock (_lock) {
                    _playlist.Clear();
                    _playlist.AddRange(newTracks);
                    CurrentIndex = -1;
                }
                PlaylistUpdated?.Invoke(this, EventArgs.Empty);
            }
        }

        public void Dispose() {
            Stop();
            StopLocalMonitorOutput();
        }
    }
}
