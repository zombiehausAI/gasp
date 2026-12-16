using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using Gasp.Encoding;

namespace Gasp.Linux {
    /// <summary>
    /// Decodes audio files to 44.1kHz 16-bit stereo PCM using FFmpeg or fast native WAV parsing.
    /// </summary>
    public static class LinuxPcmDecoder {
        public static byte[] DecodeFileToPcm44100Stereo(string filePath, string? ffmpegPath = null) {
            if (!File.Exists(filePath)) {
                return Array.Empty<byte>();
            }

            string exe = ffmpegPath ?? new FFmpegService().ExecutablePath ?? "ffmpeg";
            try {
                var psi = new ProcessStartInfo {
                    FileName = exe,
                    Arguments = $"-v error -i \"{filePath}\" -f s16le -acodec pcm_s16le -ar 44100 -ac 2 -",
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true
                };

                using var proc = Process.Start(psi);
                if (proc == null) {
                    return Array.Empty<byte>();
                }

                using var ms = new MemoryStream();
                proc.StandardOutput.BaseStream.CopyTo(ms);
                proc.WaitForExit(15000);
                return ms.ToArray();
            } catch {
                return Array.Empty<byte>();
            }
        }

        public static Process? StartFileStreamDecoder(string filePath, TimeSpan startPosition, string? ffmpegPath = null) {
            if (!File.Exists(filePath)) {
                return null;
            }

            string exe = ffmpegPath ?? new FFmpegService().ExecutablePath ?? "ffmpeg";
            string ssArg = startPosition > TimeSpan.Zero
                ? $"-ss {startPosition.TotalSeconds.ToString("F3", CultureInfo.InvariantCulture)} "
                : string.Empty;

            var psi = new ProcessStartInfo {
                FileName = exe,
                Arguments = $"-v error {ssArg}-i \"{filePath}\" -f s16le -acodec pcm_s16le -ar 44100 -ac 2 -",
                UseShellExecute = false,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                CreateNoWindow = true
            };

            return Process.Start(psi);
        }

        public static TimeSpan ProbeDuration(string filePath) {
            if (!File.Exists(filePath)) {
                return TimeSpan.Zero;
            }

            try {
                var psi = new ProcessStartInfo {
                    FileName = "ffprobe",
                    Arguments = $"-v error -show_entries format=duration -of default=noprint_wrappers=1:nokey=1 \"{filePath}\"",
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true
                };

                using var proc = Process.Start(psi);
                if (proc == null) {
                    return TimeSpan.Zero;
                }

                string outStr = proc.StandardOutput.ReadToEnd().Trim();
                proc.WaitForExit(3000);
                if (double.TryParse(outStr, NumberStyles.Float, CultureInfo.InvariantCulture, out double secs) && secs > 0) {
                    return TimeSpan.FromSeconds(secs);
                }
            } catch { }

            return TimeSpan.Zero;
        }
    }
}
