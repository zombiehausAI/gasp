using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Threading.Tasks;
using Gasp.Encoding;
using Gasp.Linux;

namespace Gasp.Audio {
    /// <summary>
    /// Private headphone cue player for the studio library. Decodes with FFmpeg and plays through
    /// pacat to the default sink. Pause/seek/volume restart the pipeline at the tracked position.
    /// </summary>
    public sealed class AuditionPlayer : IDisposable {
        private readonly object _lock = new();
        private Process? _ffmpeg;
        private Process? _pacat;
        private readonly Stopwatch _clock = new();
        private TimeSpan _offset = TimeSpan.Zero;
        private string? _path;
        private float _volume = 0.8f;

        public TimeSpan Duration { get; private set; } = TimeSpan.Zero;
        public bool IsPlaying { get; private set; }
        public bool HasTrack => _path != null;

        public TimeSpan Position {
            get {
                lock (_lock) {
                    var pos = _offset + (IsPlaying ? _clock.Elapsed : TimeSpan.Zero);
                    return Duration > TimeSpan.Zero && pos > Duration ? Duration : pos;
                }
            }
        }

        public float Volume {
            get => _volume;
            set {
                _volume = Math.Clamp(value, 0f, 1f);
                if (IsPlaying) Restart(Position);
            }
        }

        public bool Load(string filePath) {
            Stop();
            if (!File.Exists(filePath)) return false;
            _path = filePath;
            Duration = ProbeDuration(filePath);
            Restart(TimeSpan.Zero);
            return IsPlaying;
        }

        public void Pause() {
            lock (_lock) {
                if (!IsPlaying) return;
                _offset += _clock.Elapsed;
                _clock.Reset();
                IsPlaying = false;
                KillProcesses();
            }
        }

        public void Resume() {
            if (_path == null || IsPlaying) return;
            Restart(_offset);
        }

        public void Seek(TimeSpan target) {
            if (_path == null) return;
            if (target < TimeSpan.Zero) target = TimeSpan.Zero;
            if (Duration > TimeSpan.Zero && target > Duration) target = Duration;
            if (IsPlaying) {
                Restart(target);
            } else {
                lock (_lock) _offset = target;
            }
        }

        public void Stop() {
            lock (_lock) {
                IsPlaying = false;
                _clock.Reset();
                _offset = TimeSpan.Zero;
                _path = null;
                Duration = TimeSpan.Zero;
                KillProcesses();
            }
        }

        private void Restart(TimeSpan from) {
            lock (_lock) {
                KillProcesses();
                if (_path == null) return;

                string? pacatPath = LinuxAudioBackend.FindTool("pacat");
                string ffmpegPath = new FFmpegService().ExecutablePath ?? "ffmpeg";
                if (pacatPath == null) { IsPlaying = false; return; }

                try {
                    string ss = from > TimeSpan.Zero
                        ? $"-ss {from.TotalSeconds.ToString("F3", CultureInfo.InvariantCulture)} " : string.Empty;
                    string vol = _volume.ToString("F3", CultureInfo.InvariantCulture);
                    _ffmpeg = Process.Start(new ProcessStartInfo {
                        FileName = ffmpegPath,
                        Arguments = $"-v error {ss}-i \"{_path}\" -af volume={vol} -f s16le -ar 44100 -ac 2 -",
                        UseShellExecute = false,
                        RedirectStandardOutput = true,
                        RedirectStandardError = true,
                        CreateNoWindow = true
                    });
                    _pacat = Process.Start(new ProcessStartInfo {
                        FileName = pacatPath,
                        Arguments = "--playback --raw --format=s16le --rate=44100 --channels=2 --latency-msec=100",
                        UseShellExecute = false,
                        RedirectStandardInput = true,
                        CreateNoWindow = true
                    });
                    if (_ffmpeg == null || _pacat == null) { KillProcesses(); IsPlaying = false; return; }

                    var src = _ffmpeg.StandardOutput.BaseStream;
                    var dst = _pacat.StandardInput.BaseStream;
                    var ffRef = _ffmpeg;
                    _ = Task.Run(async () => {
                        try { await src.CopyToAsync(dst); await dst.FlushAsync(); } catch { }
                        try { dst.Close(); } catch { }
                        lock (_lock) {
                            if (ReferenceEquals(_ffmpeg, ffRef) && IsPlaying) {
                                _offset = Duration > TimeSpan.Zero ? Duration : _offset + _clock.Elapsed;
                                _clock.Reset();
                                IsPlaying = false;
                            }
                        }
                    });

                    _offset = from;
                    _clock.Restart();
                    IsPlaying = true;
                } catch {
                    KillProcesses();
                    IsPlaying = false;
                }
            }
        }

        private void KillProcesses() {
            foreach (var p in new[] { _ffmpeg, _pacat }) {
                try { if (p != null && !p.HasExited) p.Kill(); } catch { }
                try { p?.Dispose(); } catch { }
            }
            _ffmpeg = null;
            _pacat = null;
        }

        private static TimeSpan ProbeDuration(string path) {
            try {
                string ff = new FFmpegService().ExecutablePath ?? "ffmpeg";
                string dir = Path.GetDirectoryName(ff) ?? string.Empty;
                string probe = !string.IsNullOrEmpty(dir) && File.Exists(Path.Combine(dir, "ffprobe"))
                    ? Path.Combine(dir, "ffprobe") : "ffprobe";
                using var p = Process.Start(new ProcessStartInfo {
                    FileName = probe,
                    Arguments = $"-v error -show_entries format=duration -of csv=p=0 \"{path}\"",
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true
                });
                if (p == null) return TimeSpan.Zero;
                string outp = p.StandardOutput.ReadToEnd().Trim();
                p.WaitForExit(5000);
                return double.TryParse(outp, NumberStyles.Float, CultureInfo.InvariantCulture, out double s)
                    ? TimeSpan.FromSeconds(s) : TimeSpan.Zero;
            } catch {
                return TimeSpan.Zero;
            }
        }

        public void Dispose() => Stop();
    }
}
