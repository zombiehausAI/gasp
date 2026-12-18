using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Gasp.Linux;

namespace Gasp.Audio {
    public class PiperModelInfo {
        public string Id { get; set; } = string.Empty;
        public string Name { get; set; } = string.Empty;
        public string DisplayName { get; set; } = string.Empty;
        public string Gender { get; set; } = string.Empty;
        public string Description { get; set; } = string.Empty;
        public string OnnxUrl { get; set; } = string.Empty;
        public string ConfigUrl { get; set; } = string.Empty;
        public string OnnxPath { get; set; } = string.Empty;
        public string ConfigPath { get; set; } = string.Empty;
        public bool IsDownloaded => File.Exists(OnnxPath) && File.Exists(ConfigPath);
        public bool IsDownloading { get; set; }
        public int DownloadProgressPct { get; set; }
        public string StatusMessage { get; set; } = string.Empty;
    }

    public class PiperConfig {
        public bool AutoDownload { get; set; } = false;
        public string PreferredModelId { get; set; } = "en_US-lessac-medium";
    }

    /// <summary>
    /// Manages free, open-source Piper TTS neural models running 100% locally on CPU.
    /// All models, configurations, and weights reside strictly in %USERPROFILE%\.gasp\models\piper\.
    /// </summary>
    public class PiperVoiceService {
        private static readonly HttpClient _http = new(new HttpClientHandler { AllowAutoRedirect = true }) {
            Timeout = TimeSpan.FromMinutes(10)
        };

        public string ModelsDirectory { get; }
        public string ConfigFilePath { get; }
        public List<PiperModelInfo> Models { get; } = new();
        public PiperConfig Config { get; private set; } = new();

        public event Action? OnStatusChanged;

        public PiperVoiceService() {
            string userDir = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            ModelsDirectory = Path.Combine(userDir, ".gasp", "models", "piper");
            ConfigFilePath = Path.Combine(ModelsDirectory, "piper_config.json");

            try {
                if (!Directory.Exists(ModelsDirectory)) {
                    Directory.CreateDirectory(ModelsDirectory);
                }
            } catch (Exception ex) {
                Console.WriteLine($"[PiperVoiceService] Failed creating models directory: {ex.Message}");
            }

            InitializeCatalog();
            LoadConfig();

            if (Config.AutoDownload) {
                _ = AutoDownloadMissingModelsAsync();
            }
        }

        private void InitializeCatalog() {
            var catalog = new List<(string id, string name, string gender, string desc, string onnxName)> {
                ("en_US-lessac-medium", "Lessac", "Female (Warm & Clear)", "Natural broadcast announcer tone with smooth inflection", "en_US-lessac-medium"),
                ("en_US-bryce-medium", "Bryce", "Male (Radio Jock)", "Deep resonant radio presenter timbre for high-energy talkover", "en_US-bryce-medium"),
                ("en_US-amy-medium", "Amy", "Female (Friendly)", "Conversational, bright, and articulate for daytime radio", "en_US-amy-medium"),
                ("en_US-ryan-medium", "Ryan", "Male (Contemporary)", "Youthful, modern rock & alternative voice", "en_US-ryan-medium")
            };

            foreach (var (id, name, gender, desc, onnxBase) in catalog) {
                string onnxPath = Path.Combine(ModelsDirectory, $"{id}.onnx");
                string configPath = Path.Combine(ModelsDirectory, $"{id}.onnx.json");

                // URL format hosted on Hugging Face rhasspy/piper-voices
                string subPath = id switch {
                    "en_US-lessac-medium" => "lessac/medium",
                    "en_US-bryce-medium" => "bryce/medium",
                    "en_US-amy-medium" => "amy/medium",
                    "en_US-ryan-medium" => "ryan/medium",
                    _ => "lessac/medium"
                };

                string onnxUrl = $"https://huggingface.co/rhasspy/piper-voices/resolve/v1.0.0/en/en_US/{subPath}/{id}.onnx";
                string configUrl = $"https://huggingface.co/rhasspy/piper-voices/resolve/v1.0.0/en/en_US/{subPath}/{id}.onnx.json";

                Models.Add(new PiperModelInfo {
                    Id = id,
                    Name = name,
                    DisplayName = $"{name} ({gender} - Offline Neural)",
                    Gender = gender,
                    Description = desc,
                    OnnxUrl = onnxUrl,
                    ConfigUrl = configUrl,
                    OnnxPath = onnxPath,
                    ConfigPath = configPath
                });
            }
        }

        public void LoadConfig() {
            try {
                if (File.Exists(ConfigFilePath)) {
                    string json = File.ReadAllText(ConfigFilePath);
                    var cfg = JsonSerializer.Deserialize<PiperConfig>(json);
                    if (cfg != null) Config = cfg;
                }
            } catch (Exception ex) {
                Console.WriteLine($"[PiperVoiceService] Error loading config: {ex.Message}");
            }
        }

        public void SaveConfig() {
            try {
                string json = JsonSerializer.Serialize(Config, new JsonSerializerOptions { WriteIndented = true });
                File.WriteAllText(ConfigFilePath, json);
                OnStatusChanged?.Invoke();
            } catch (Exception ex) {
                Console.WriteLine($"[PiperVoiceService] Error saving config: {ex.Message}");
            }
        }

        public void SetAutoDownload(bool enabled) {
            Config.AutoDownload = enabled;
            SaveConfig();
            if (enabled) {
                _ = AutoDownloadMissingModelsAsync();
            }
        }

        public async Task AutoDownloadMissingModelsAsync() {
            var firstMissing = Models.FirstOrDefault(m => !m.IsDownloaded && !m.IsDownloading);
            if (firstMissing != null) {
                await DownloadModelAsync(firstMissing.Id);
            }
        }

        public async Task<bool> DownloadModelAsync(string modelId) {
            var model = Models.FirstOrDefault(m => m.Id == modelId);
            if (model == null || model.IsDownloading) return false;

            model.IsDownloading = true;
            model.DownloadProgressPct = 0;
            model.StatusMessage = "Starting download...";
            OnStatusChanged?.Invoke();

            string tempOnnx = model.OnnxPath + ".tmp";
            string tempConfig = model.ConfigPath + ".tmp";

            try {
                // 1. Download model config JSON
                model.StatusMessage = "Fetching voice configuration...";
                OnStatusChanged?.Invoke();

                using (var cfgResp = await _http.GetAsync(model.ConfigUrl)) {
                    cfgResp.EnsureSuccessStatusCode();
                    byte[] cfgBytes = await cfgResp.Content.ReadAsByteArrayAsync();
                    await File.WriteAllBytesAsync(tempConfig, cfgBytes);
                }

                // 2. Download ONNX neural network weights with progress tracking
                model.StatusMessage = "Downloading neural voice weights (~35 MB)...";
                OnStatusChanged?.Invoke();

                using (var onnxResp = await _http.GetAsync(model.OnnxUrl, HttpCompletionOption.ResponseHeadersRead)) {
                    onnxResp.EnsureSuccessStatusCode();
                    long? totalBytes = onnxResp.Content.Headers.ContentLength;

                    await using var contentStream = await onnxResp.Content.ReadAsStreamAsync();
                    await using var fs = new FileStream(tempOnnx, FileMode.Create, FileAccess.Write, FileShare.None, 81920, true);

                    byte[] buffer = new byte[81920];
                    long totalRead = 0;
                    int read;

                    while ((read = await contentStream.ReadAsync(buffer, 0, buffer.Length)) > 0) {
                        await fs.WriteAsync(buffer.AsMemory(0, read));
                        totalRead += read;

                        if (totalBytes.HasValue && totalBytes.Value > 0) {
                            int pct = (int)((totalRead * 100) / totalBytes.Value);
                            if (pct != model.DownloadProgressPct) {
                                model.DownloadProgressPct = pct;
                                model.StatusMessage = $"Downloading: {pct}% ({totalRead / (1024 * 1024)} MB)";
                                OnStatusChanged?.Invoke();
                            }
                        }
                    }
                }

                if (File.Exists(model.ConfigPath)) File.Delete(model.ConfigPath);
                if (File.Exists(model.OnnxPath)) File.Delete(model.OnnxPath);

                File.Move(tempConfig, model.ConfigPath);
                File.Move(tempOnnx, model.OnnxPath);

                model.StatusMessage = "Ready";
                model.DownloadProgressPct = 100;
                OnStatusChanged?.Invoke();
                return true;
            } catch (Exception ex) {
                model.StatusMessage = $"Download failed: {ex.Message}";
                Console.WriteLine($"[PiperVoiceService] Download error for {modelId}: {ex.Message}");
                return false;
            } finally {
                model.IsDownloading = false;
                try { if (File.Exists(tempOnnx)) File.Delete(tempOnnx); } catch { }
                try { if (File.Exists(tempConfig)) File.Delete(tempConfig); } catch { }
                OnStatusChanged?.Invoke();
            }
        }

        public bool DeleteModel(string modelId) {
            var model = Models.FirstOrDefault(m => m.Id == modelId);
            if (model == null) return false;

            try {
                if (File.Exists(model.OnnxPath)) File.Delete(model.OnnxPath);
                if (File.Exists(model.ConfigPath)) File.Delete(model.ConfigPath);
                model.StatusMessage = string.Empty;
                OnStatusChanged?.Invoke();
                return true;
            } catch (Exception ex) {
                Console.WriteLine($"[PiperVoiceService] Failed deleting model: {ex.Message}");
                return false;
            }
        }

        /// <summary>
        /// Synthesizes text to 44.1kHz stereo PCM using the local Piper neural model.
        /// </summary>
        public async Task<byte[]?> SynthesizeSpeechAsync(string text, string modelId, float speed = 1.0f) {
            var model = Models.FirstOrDefault(m => m.Id == modelId && m.IsDownloaded);
            if (model == null) return null;

            string? piperPath = FindPiperExecutable();
            if (string.IsNullOrEmpty(piperPath)) {
                LastError = "Piper is not installed.";
                return null;
            }

            string tempTxt = Path.Combine(Path.GetTempPath(), $"piper_in_{Guid.NewGuid():N}.txt");
            string tempWav = Path.Combine(Path.GetTempPath(), $"piper_out_{Guid.NewGuid():N}.wav");

            try {
                await File.WriteAllTextAsync(tempTxt, text);

                float lengthScale = Math.Clamp(1.0f / Math.Max(0.5f, speed), 0.6f, 1.8f);

                var psi = new ProcessStartInfo {
                    FileName = piperPath,
                    Arguments = $"-m \"{model.OnnxPath}\" -c \"{model.ConfigPath}\" -i \"{tempTxt}\" -f \"{tempWav}\" --length-scale {lengthScale:F2}",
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
                LastError = "Piper failed: " + (string.IsNullOrWhiteSpace(stderr) ? $"exit code {process.ExitCode}" : stderr.Trim().Split('\n')[^1]);
            } catch (Exception ex) {
                LastError = "Piper error: " + ex.Message;
                Console.WriteLine($"[PiperVoiceService] Synthesis error: {ex.Message}");
            } finally {
                try { if (File.Exists(tempTxt)) File.Delete(tempTxt); } catch { }
                try { if (File.Exists(tempWav)) File.Delete(tempWav); } catch { }
            }

            return null;
        }

        /// <summary>Piper from gasp's private venv first, then PATH / ~/.local/bin. Null when not installed.</summary>
        private static string? FindPiperExecutable() {
            string venvPiper = PythonVenv.VenvBin("piper");
            if (File.Exists(venvPiper)) return venvPiper;

            string userBin = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".local", "bin", "piper");
            if (File.Exists(userBin)) return userBin;

            return Gasp.Linux.LinuxAudioBackend.FindTool("piper");
        }

        public bool IsEngineReady => FindPiperExecutable() != null;
        public bool IsInstallingEngine { get; private set; }
        public string EngineStatusMessage { get; private set; } = string.Empty;
        public string? LastError { get; private set; }

        /// <summary>Installs piper-tts into gasp's private Python environment (user folder, no root).</summary>
        public async Task<bool> InstallEngineAsync() {
            if (IsInstallingEngine) return false;
            IsInstallingEngine = true;
            EngineStatusMessage = "Starting...";
            OnStatusChanged?.Invoke();
            try {
                var (ok, msg) = await PythonVenv.InstallAsync(new[] { "piper-tts" }, line => {
                    EngineStatusMessage = line;
                    OnStatusChanged?.Invoke();
                });
                EngineStatusMessage = ok ? "Voice engine installed." : msg;
                return ok;
            } finally {
                IsInstallingEngine = false;
                OnStatusChanged?.Invoke();
            }
        }

        private static byte[] ResampleWavTo44100StereoPcm16(string wavFilePath) {
            return LinuxPcmDecoder.DecodeFileToPcm44100Stereo(wavFilePath);
        }
    }
}
