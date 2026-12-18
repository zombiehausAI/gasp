using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using Gasp.Linux;

namespace Gasp.Audio {
    public class KokoroVoiceInfo {
        public string Id { get; set; } = string.Empty;
        public string Name { get; set; } = string.Empty;
        public string DisplayName { get; set; } = string.Empty;
        public string Gender { get; set; } = string.Empty;
        public string Description { get; set; } = string.Empty;
    }

    /// <summary>
    /// Service for running the ultra-human Kokoro-82M neural TTS model (Apache 2.0).
    /// All models, voices, and weights reside strictly in %USERPROFILE%\.gasp\models\kokoro\.
    /// Runs on standard CPU with ~85MB quantized weights and sub-second synthesis latency.
    /// </summary>
    public class KokoroVoiceService {
        private static readonly HttpClient _http = new(new HttpClientHandler { AllowAutoRedirect = true }) {
            Timeout = TimeSpan.FromMinutes(10)
        };

        public const string ModelDownloadUrl = "https://github.com/thewh1teagle/kokoro-onnx/releases/download/model-files-v1.0/kokoro-v1.0.int8.onnx";
        public const string VoicesDownloadUrl = "https://github.com/thewh1teagle/kokoro-onnx/releases/download/model-files-v1.0/voices-v1.0.bin";

        public string ModelsDirectory { get; }
        public string OnnxPath => Path.Combine(ModelsDirectory, "kokoro-v1.0.int8.onnx");
        public string VoicesPath => Path.Combine(ModelsDirectory, "voices-v1.0.bin");
        public string ScriptPath => Path.Combine(ModelsDirectory, "run_kokoro.py");

        public bool IsEngineInstalled => File.Exists(OnnxPath) && File.Exists(VoicesPath);
        public bool IsDownloading { get; private set; }
        public int DownloadProgressPct { get; private set; }
        public string StatusMessage { get; private set; } = string.Empty;

        public List<KokoroVoiceInfo> AvailableVoices { get; } = new();

        public event Action? OnStatusChanged;

        public KokoroVoiceService() {
            string userDir = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            ModelsDirectory = Path.Combine(userDir, ".gasp", "models", "kokoro");

            try {
                if (!Directory.Exists(ModelsDirectory)) {
                    Directory.CreateDirectory(ModelsDirectory);
                }
            } catch (Exception ex) {
                Console.WriteLine($"[KokoroVoiceService] Failed creating models directory: {ex.Message}");
            }

            InitializeVoiceRoster();
            EnsureRunnerScript();
        }

        private void InitializeVoiceRoster() {
            AvailableVoices.AddRange(new[] {
                new KokoroVoiceInfo { Id = "af_heart", Name = "Heart", DisplayName = "Heart (Female - Warm Broadcast)", Gender = "Female", Description = "Flagship warm, expressive radio host voice" },
                new KokoroVoiceInfo { Id = "af_bella", Name = "Bella", DisplayName = "Bella (Female - Dynamic & Bright)", Gender = "Female", Description = "High-energy, crisp daytime radio DJ" },
                new KokoroVoiceInfo { Id = "af_nicole", Name = "Nicole", DisplayName = "Nicole (Female - Soft Late-Night)", Gender = "Female", Description = "Velvety, intimate tone for chill & ambient broadcasts" },
                new KokoroVoiceInfo { Id = "am_adam", Name = "Adam", DisplayName = "Adam (Male - Deep FM Announcer)", Gender = "Male", Description = "Resonant baritone with broadcast presence" },
                new KokoroVoiceInfo { Id = "am_michael", Name = "Michael", DisplayName = "Michael (Male - Modern Radio Host)", Gender = "Male", Description = "Friendly, conversational, contemporary male radio personality" },
                new KokoroVoiceInfo { Id = "bf_emma", Name = "Emma", DisplayName = "Emma (British Female - Sophisticated)", Gender = "Female", Description = "Polished British English broadcast delivery" },
                new KokoroVoiceInfo { Id = "bm_george", Name = "George", DisplayName = "George (British Male - Classic FM)", Gender = "Male", Description = "Distinguished BBC-style announcer voice" }
            });
        }

        private void EnsureRunnerScript() {
            try {
                string script = @"import argparse
import sys
import soundfile as sf
from kokoro_onnx import Kokoro

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--model', required=True)
    parser.add_argument('--voices', required=True)
    parser.add_argument('--voice', default='af_heart')
    parser.add_argument('--text-file', required=True)
    parser.add_argument('--out', required=True)
    parser.add_argument('--speed', type=float, default=1.0)
    args = parser.parse_args()

    with open(args.text_file, 'r', encoding='utf-8') as f:
        text = f.read().strip()

    kokoro = Kokoro(args.model, args.voices)
    samples, sample_rate = kokoro.create(text, voice=args.voice, speed=args.speed, lang='en-us')
    sf.write(args.out, samples, sample_rate)

if __name__ == '__main__':
    main()
";
                File.WriteAllText(ScriptPath, script);
            } catch (Exception ex) {
                Console.WriteLine($"[KokoroVoiceService] Failed writing runner script: {ex.Message}");
            }
        }

        public bool IsPythonAvailable() => !string.IsNullOrEmpty(FindPythonPath());

        /// <summary>True only when the model files exist AND the Python packages that run them are importable.</summary>
        public bool IsSynthesisReady => IsEngineInstalled && PythonVenv.HasModules("kokoro_onnx", "soundfile");
        public bool IsInstallingDeps { get; private set; }
        public string DepsStatusMessage { get; private set; } = string.Empty;
        public string? LastError { get; private set; }

        /// <summary>Installs kokoro-onnx + soundfile into gasp's private Python environment (user folder, no root).</summary>
        public async Task<bool> InstallPythonDepsAsync() {
            if (IsInstallingDeps) return false;
            IsInstallingDeps = true;
            DepsStatusMessage = "Starting...";
            OnStatusChanged?.Invoke();
            try {
                var (ok, msg) = await PythonVenv.InstallAsync(new[] { "kokoro-onnx", "soundfile" }, line => {
                    DepsStatusMessage = line;
                    OnStatusChanged?.Invoke();
                });
                DepsStatusMessage = ok ? "Voice engine installed." : msg;
                return ok;
            } finally {
                IsInstallingDeps = false;
                OnStatusChanged?.Invoke();
            }
        }

        public async Task<bool> DownloadEngineAsync() {
            if (IsDownloading) return false;

            IsDownloading = true;
            DownloadProgressPct = 0;
            StatusMessage = "Starting Kokoro engine setup...";
            OnStatusChanged?.Invoke();

            string tempOnnx = OnnxPath + ".tmp";
            string tempVoices = VoicesPath + ".tmp";

            try {
                // 1. Download voice vectors (~28 MB)
                StatusMessage = "Downloading Kokoro voice bank (~28 MB)...";
                OnStatusChanged?.Invoke();
                await DownloadFileWithProgressAsync(VoicesDownloadUrl, tempVoices, 0, 30);

                // 2. Download int8 quantized ONNX weights (~88 MB)
                StatusMessage = "Downloading Kokoro neural weights (~88 MB)...";
                OnStatusChanged?.Invoke();
                await DownloadFileWithProgressAsync(ModelDownloadUrl, tempOnnx, 30, 100);

                if (File.Exists(VoicesPath)) File.Delete(VoicesPath);
                if (File.Exists(OnnxPath)) File.Delete(OnnxPath);

                File.Move(tempVoices, VoicesPath);
                File.Move(tempOnnx, OnnxPath);

                EnsureRunnerScript();

                StatusMessage = "Kokoro Engine Ready";
                DownloadProgressPct = 100;
                OnStatusChanged?.Invoke();
                return true;
            } catch (Exception ex) {
                StatusMessage = $"Download failed: {ex.Message}";
                Console.WriteLine($"[KokoroVoiceService] Download error: {ex.Message}");
                return false;
            } finally {
                IsDownloading = false;
                try { if (File.Exists(tempOnnx)) File.Delete(tempOnnx); } catch { }
                try { if (File.Exists(tempVoices)) File.Delete(tempVoices); } catch { }
                OnStatusChanged?.Invoke();
            }
        }

        private async Task DownloadFileWithProgressAsync(string url, string destinationPath, int startPct, int endPct) {
            using var resp = await _http.GetAsync(url, HttpCompletionOption.ResponseHeadersRead);
            resp.EnsureSuccessStatusCode();

            long? totalBytes = resp.Content.Headers.ContentLength;
            await using var contentStream = await resp.Content.ReadAsStreamAsync();
            await using var fs = new FileStream(destinationPath, FileMode.Create, FileAccess.Write, FileShare.None, 81920, true);

            byte[] buffer = new byte[81920];
            long totalRead = 0;
            int read;

            while ((read = await contentStream.ReadAsync(buffer, 0, buffer.Length)) > 0) {
                await fs.WriteAsync(buffer.AsMemory(0, read));
                totalRead += read;

                if (totalBytes.HasValue && totalBytes.Value > 0) {
                    double progressFrac = (double)totalRead / totalBytes.Value;
                    int currentPct = startPct + (int)(progressFrac * (endPct - startPct));
                    if (currentPct != DownloadProgressPct) {
                        DownloadProgressPct = Math.Clamp(currentPct, 0, 100);
                        StatusMessage = $"Downloading: {DownloadProgressPct}% ({totalRead / (1024 * 1024)} MB)";
                        OnStatusChanged?.Invoke();
                    }
                }
            }
        }

        public bool DeleteEngine() {
            try {
                if (File.Exists(OnnxPath)) File.Delete(OnnxPath);
                if (File.Exists(VoicesPath)) File.Delete(VoicesPath);
                StatusMessage = string.Empty;
                OnStatusChanged?.Invoke();
                return true;
            } catch (Exception ex) {
                Console.WriteLine($"[KokoroVoiceService] Failed deleting engine: {ex.Message}");
                return false;
            }
        }

        /// <summary>
        /// Synthesizes text using Kokoro-82M and decodes into 44.1kHz stereo PCM audio.
        /// </summary>
        public async Task<byte[]?> SynthesizeSpeechAsync(string text, string voiceId, float speed = 1.0f) {
            if (!IsEngineInstalled) return null;

            string? pythonPath = FindPythonPath();
            if (string.IsNullOrEmpty(pythonPath)) {
                LastError = "Python 3 was not found.";
                return null;
            }
            if (!PythonVenv.HasModules("kokoro_onnx", "soundfile")) {
                LastError = "Kokoro's Python packages are not installed.";
                return null;
            }

            string tempTxt = Path.Combine(Path.GetTempPath(), $"kokoro_in_{Guid.NewGuid():N}.txt");
            string tempWav = Path.Combine(Path.GetTempPath(), $"kokoro_out_{Guid.NewGuid():N}.wav");

            try {
                await File.WriteAllTextAsync(tempTxt, text);

                float clampedSpeed = Math.Clamp(speed, 0.7f, 1.4f);

                var psi = new ProcessStartInfo {
                    FileName = pythonPath,
                    Arguments = $"\"{ScriptPath}\" --model \"{OnnxPath}\" --voices \"{VoicesPath}\" --voice \"{voiceId}\" --text-file \"{tempTxt}\" --out \"{tempWav}\" --speed {clampedSpeed:F2}",
                    UseShellExecute = false,
                    CreateNoWindow = true,
                    RedirectStandardError = true,
                    RedirectStandardOutput = true
                };

                using var process = Process.Start(psi);
                if (process == null) return null;

                var stderrTask = process.StandardError.ReadToEndAsync();
                var stdoutTask = process.StandardOutput.ReadToEndAsync();
                using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(25));
                await process.WaitForExitAsync(cts.Token);
                string stderr = await stderrTask;
                await stdoutTask;

                if (process.ExitCode == 0 && File.Exists(tempWav) && new FileInfo(tempWav).Length > 0) {
                    LastError = null;
                    return ResampleWavTo44100StereoPcm16(tempWav);
                }
                LastError = "Kokoro failed: " + (string.IsNullOrWhiteSpace(stderr) ? $"exit code {process.ExitCode}" : stderr.Trim().Split('\n')[^1]);
            } catch (Exception ex) {
                LastError = "Kokoro error: " + ex.Message;
                Console.WriteLine($"[KokoroVoiceService] Synthesis error: {ex.Message}");
            } finally {
                try { if (File.Exists(tempTxt)) File.Delete(tempTxt); } catch { }
                try { if (File.Exists(tempWav)) File.Delete(tempWav); } catch { }
            }

            return null;
        }

        private static string? FindPythonPath() => PythonVenv.FindPython();

        private static byte[] ResampleWavTo44100StereoPcm16(string wavFilePath) {
            return LinuxPcmDecoder.DecodeFileToPcm44100Stereo(wavFilePath);
        }
    }
}
