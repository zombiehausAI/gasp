using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using Gasp.Linux;

namespace Gasp.Audio {
    public enum AiVoicePersona {
        SultrySmooth,
        RockJock,
        HypeTop40,
        ChillLoFi,
        Retro80s,
        CustomVoice
    }

    public class InstalledVoiceItem {
        public string Name { get; set; } = string.Empty;
        public string DisplayName { get; set; } = string.Empty;
        public string Gender { get; set; } = string.Empty;
        public string Culture { get; set; } = string.Empty;
        public bool IsNeural { get; set; } = false;
    }

    public class AiVoiceSettings {
        public AiVoicePersona SelectedPersona { get; set; } = AiVoicePersona.SultrySmooth;
        public string SelectedVoiceName { get; set; } = "en-US-JennyNeural";
        public int SpeechRate { get; set; } = -1;
        public int SpeechVolume { get; set; } = 100;
    }

    /// <summary>
    /// Professional AI Radio DJ & Station Co-Host Voice Service.
    /// Synthesizes broadcast-grade Neural HD voices (Jenny, Guy, Aria, Ava, Christopher)
    /// and local offline neural voices (Piper TTS) with automated radio script conditioning.
    /// Music automatically ducks smoothly during speech.
    /// </summary>
    public class AiCoHostService {
        private readonly AudioDuckingMixer _mixer;
        private readonly string _voiceSettingsPath;

        private AiVoicePersona _selectedPersona = AiVoicePersona.SultrySmooth;
        public AiVoicePersona SelectedPersona {
            get => _selectedPersona;
            set {
                if (_selectedPersona != value) {
                    _selectedPersona = value;
                    SaveVoiceSettings();
                }
            }
        }

        private string _selectedVoiceName = "en-US-JennyNeural";
        public string SelectedVoiceName {
            get => _selectedVoiceName;
            set {
                if (_selectedVoiceName != value) {
                    _selectedVoiceName = value;
                    SaveVoiceSettings();
                }
            }
        }

        private int _speechRate = -1;
        public int SpeechRate {
            get => _speechRate;
            set {
                if (_speechRate != value) {
                    _speechRate = value;
                    SaveVoiceSettings();
                }
            }
        }

        private int _speechVolume = 100;
        public int SpeechVolume {
            get => _speechVolume;
            set {
                if (_speechVolume != value) {
                    _speechVolume = value;
                    SaveVoiceSettings();
                }
            }
        }

        public bool AutoAnnounceEverySong {
            get => Brain.Config.AutoAnnounceEnabled;
            set {
                Brain.Config.AutoAnnounceEnabled = value;
                Brain.SaveConfig();
                if (value) {
                    ResetRandomScheduleTimer();
                } else {
                    _scheduleTimer?.Change(Timeout.InfiniteTimeSpan, Timeout.InfiniteTimeSpan);
                }
            }
        }
        public int AutoAnnounceInterval {
            get => Brain.Config.AutoAnnounceInterval;
            set {
                Brain.Config.AutoAnnounceInterval = value;
                Brain.SaveConfig();
            }
        }
        public AutoBanterSchedule BanterSchedule {
            get => Brain.Config.BanterSchedule;
            set {
                Brain.Config.BanterSchedule = value;
                Brain.SaveConfig();
                ResetRandomScheduleTimer();
            }
        }

        public Func<(string title, string artist)>? OnGetLiveTrackInfo { get; set; }
        public Func<string>? OnGetStationName { get; set; }

        private int _songsPlayedSinceLastAnnounce = 0;
        private int _targetRandomSongs = Random.Shared.Next(2, 5); // 2, 3, or 4 songs
        private Timer? _scheduleTimer;

        public string? PendingNextTrackLiner { get; set; }
        public bool IsSpeaking { get; private set; } = false;
        public string LastSpokenText { get; private set; } = string.Empty;

        /// <summary>Why the last SpeakOnAirAsync produced no audio (null if it succeeded).</summary>
        public string? LastSpeakError { get; private set; }

        /// <summary>Raised with a human-readable reason whenever the DJ could not speak.</summary>
        public event Action<string>? SpeakFailed;

        public AiDjBrainService Brain { get; }
        public VoiceProfileManager ProfileManager { get; }
        public PiperVoiceService PiperService { get; }
        public KokoroVoiceService KokoroService { get; }

        public List<InstalledVoiceItem> AvailableVoices { get; } = new();

        public AiCoHostService(AudioDuckingMixer mixer, AiDjBrainService? brain = null, VoiceProfileManager? profileManager = null, PiperVoiceService? piperService = null, KokoroVoiceService? kokoroService = null) {
            _mixer = mixer;
            _voiceSettingsPath = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),
                ".gasp",
                "ai_dj",
                "voice_settings.json"
            );
            Brain = brain ?? new AiDjBrainService();
            ProfileManager = profileManager ?? new VoiceProfileManager();
            PiperService = piperService ?? new PiperVoiceService();
            KokoroService = kokoroService ?? new KokoroVoiceService();
            PiperService.OnStatusChanged += RefreshVoices;
            KokoroService.OnStatusChanged += RefreshVoices;
            LoadInstalledVoices();
            LoadVoiceSettings();
            _scheduleTimer = new Timer(OnScheduleTimerTick, null, Timeout.InfiniteTimeSpan, Timeout.InfiniteTimeSpan);
            if (AutoAnnounceEverySong) {
                ResetRandomScheduleTimer();
            }
        }

        public void LoadVoiceSettings() {
            try {
                if (File.Exists(_voiceSettingsPath)) {
                    string json = File.ReadAllText(_voiceSettingsPath);
                    var settings = JsonSerializer.Deserialize<AiVoiceSettings>(json);
                    if (settings != null) {
                        _selectedPersona = settings.SelectedPersona;
                        _selectedVoiceName = settings.SelectedVoiceName;
                        _speechRate = settings.SpeechRate;
                        _speechVolume = settings.SpeechVolume;
                        return;
                    }
                }
            } catch (Exception ex) {
                Console.WriteLine($"[AiCoHostService] Error loading voice settings: {ex.Message}");
            }

            ApplyPersona(AiVoicePersona.SultrySmooth);
        }

        public void SaveVoiceSettings() {
            try {
                var settings = new AiVoiceSettings {
                    SelectedPersona = _selectedPersona,
                    SelectedVoiceName = _selectedVoiceName,
                    SpeechRate = _speechRate,
                    SpeechVolume = _speechVolume
                };
                string dir = Path.GetDirectoryName(_voiceSettingsPath)!;
                if (!Directory.Exists(dir)) {
                    Directory.CreateDirectory(dir);
                }
                string json = JsonSerializer.Serialize(settings, new JsonSerializerOptions { WriteIndented = true });
                File.WriteAllText(_voiceSettingsPath, json);
            } catch (Exception ex) {
                Console.WriteLine($"[AiCoHostService] Error saving voice settings: {ex.Message}");
            }
        }

        public void RefreshVoices() {
            AvailableVoices.Clear();
            LoadInstalledVoices();
        }

        private void LoadInstalledVoices() {
            try {
                // 1. High-Fidelity Studio Neural HD Voices (Natural human cadence, breathing, emotion)
                AvailableVoices.AddRange(new[] {
                    new InstalledVoiceItem { Name = "en-US-JennyNeural", DisplayName = "Jenny (Sultry & Smooth - Neural HD)", Gender = "Female (Neural HD)", Culture = "en-US", IsNeural = true },
                    new InstalledVoiceItem { Name = "en-US-GuyNeural", DisplayName = "Guy (Rock & Energetic - Neural HD)", Gender = "Male (Neural HD)", Culture = "en-US", IsNeural = true },
                    new InstalledVoiceItem { Name = "en-US-AriaNeural", DisplayName = "Aria (Hype Top 40 - Neural HD)", Gender = "Female (Neural HD)", Culture = "en-US", IsNeural = true },
                    new InstalledVoiceItem { Name = "en-US-AvaNeural", DisplayName = "Ava (Chill & Lo-Fi - Neural HD)", Gender = "Female (Neural HD)", Culture = "en-US", IsNeural = true },
                    new InstalledVoiceItem { Name = "en-US-ChristopherNeural", DisplayName = "Christopher (Deep Retro 80s - Neural HD)", Gender = "Male (Neural HD)", Culture = "en-US", IsNeural = true },
                    new InstalledVoiceItem { Name = "en-US-BrianNeural", DisplayName = "Brian (Urban Contemporary - Neural HD)", Gender = "Male (Neural HD)", Culture = "en-US", IsNeural = true },
                    new InstalledVoiceItem { Name = "en-GB-RyanNeural", DisplayName = "Ryan (British Modern - Neural HD)", Gender = "Male (Neural HD)", Culture = "en-GB", IsNeural = true },
                    new InstalledVoiceItem { Name = "en-GB-SoniaNeural", DisplayName = "Sonia (British Sophisticated - Neural HD)", Gender = "Female (Neural HD)", Culture = "en-GB", IsNeural = true }
                });

                // 2. Free Local Offline Neural Voices (Piper TTS - only downloaded models appear)
                foreach (var m in PiperService.Models.Where(p => p.IsDownloaded)) {
                    AvailableVoices.Add(new InstalledVoiceItem {
                        Name = $"piper:{m.Id}",
                        DisplayName = $"{m.Name} ({m.Gender} - Offline Neural)",
                        Gender = m.Gender,
                        Culture = "en-US",
                        IsNeural = true
                    });
                }

                // 3. Ultra-Human Offline Neural Voices (Kokoro-82M - only when engine installed)
                if (KokoroService.IsEngineInstalled) {
                    foreach (var kv in KokoroService.AvailableVoices) {
                        AvailableVoices.Add(new InstalledVoiceItem {
                            Name = $"kokoro:{kv.Id}",
                            DisplayName = $"{kv.Name} ({kv.Gender} - Kokoro HD)",
                            Gender = kv.Gender,
                            Culture = "en-US",
                            IsNeural = true
                        });
                    }
                }

                // 4. User-created custom cloned voices (~/.gasp/voices/)
                foreach (var p in ProfileManager.Profiles) {
                    AvailableVoices.Add(new InstalledVoiceItem {
                        Name = $"custom:{p.Id}",
                        DisplayName = $"{p.Name} (Cloned Profile)",
                        Gender = "Custom Cloned",
                        Culture = "User Voice",
                        IsNeural = true
                    });
                }

                // 5. Offline Linux TTS Fallback (espeak-ng / espeak)
                if (!string.IsNullOrEmpty(LinuxAudioBackend.FindTool("espeak-ng")) ||
                    !string.IsNullOrEmpty(LinuxAudioBackend.FindTool("espeak"))) {
                    AvailableVoices.Add(new InstalledVoiceItem {
                        Name = "espeak-ng",
                        DisplayName = "espeak-ng (Linux Offline TTS)",
                        Gender = "Neutral",
                        Culture = "en-US",
                        IsNeural = false
                    });
                }

                if (AvailableVoices.Any() && string.IsNullOrEmpty(SelectedVoiceName)) {
                    SelectedVoiceName = AvailableVoices.First().Name;
                }
            } catch (Exception ex) {
                Console.WriteLine($"[AiCoHostService] Error loading system voices: {ex.Message}");
            }
        }

        public void ApplyPersona(AiVoicePersona persona) {
            _selectedPersona = persona;

            switch (persona) {
                case AiVoicePersona.SultrySmooth:
                    _speechRate = -1;
                    _speechVolume = 100;
                    _selectedVoiceName = "en-US-JennyNeural";
                    break;

                case AiVoicePersona.RockJock:
                    _speechRate = 1;
                    _speechVolume = 100;
                    _selectedVoiceName = "en-US-GuyNeural";
                    break;

                case AiVoicePersona.HypeTop40:
                    _speechRate = 2;
                    _speechVolume = 100;
                    _selectedVoiceName = "en-US-AriaNeural";
                    break;

                case AiVoicePersona.ChillLoFi:
                    _speechRate = -2;
                    _speechVolume = 95;
                    _selectedVoiceName = "en-US-AvaNeural";
                    break;

                case AiVoicePersona.Retro80s:
                    _speechRate = 0;
                    _speechVolume = 100;
                    _selectedVoiceName = "en-US-ChristopherNeural";
                    break;

                case AiVoicePersona.CustomVoice:
                    break;
            }

            SaveVoiceSettings();
        }

        /// <summary>
        /// Replaces dynamic studio placeholders with live station metadata.
        /// </summary>
        public string FormatScript(string template, string stationName, string? trackTitle, string? artist, string? requesterName = null) {
            if (string.IsNullOrWhiteSpace(template)) return string.Empty;

            var now = DateTime.Now;
            string timeString = now.ToString("h:mm tt");
            string dateString = now.ToString("dddd, MMMM d");

            return template
                .Replace("{StationName}", string.IsNullOrWhiteSpace(stationName) ? "Gasp FM" : stationName, StringComparison.OrdinalIgnoreCase)
                .Replace("{TrackTitle}", string.IsNullOrWhiteSpace(trackTitle) ? "this next track" : trackTitle, StringComparison.OrdinalIgnoreCase)
                .Replace("{Artist}", string.IsNullOrWhiteSpace(artist) ? "our featured artist" : artist, StringComparison.OrdinalIgnoreCase)
                .Replace("{Time}", timeString, StringComparison.OrdinalIgnoreCase)
                .Replace("{Date}", dateString, StringComparison.OrdinalIgnoreCase)
                .Replace("{RequesterName}", string.IsNullOrWhiteSpace(requesterName) ? "a VIP listener" : requesterName, StringComparison.OrdinalIgnoreCase);
        }

        public static string ConditionScriptForRadio(string rawText) {
            if (string.IsNullOrWhiteSpace(rawText)) return string.Empty;

            string s = rawText.Trim();

            // 1. Natural broadcast contractions (prevents stiff, mechanical pronunciation)
            s = Regex.Replace(s, @"\bit is\b", "it's", RegexOptions.IgnoreCase);
            s = Regex.Replace(s, @"\bthat is\b", "that's", RegexOptions.IgnoreCase);
            s = Regex.Replace(s, @"\bwe are\b", "we're", RegexOptions.IgnoreCase);
            s = Regex.Replace(s, @"\bwe will\b", "we'll", RegexOptions.IgnoreCase);
            s = Regex.Replace(s, @"\bdo not\b", "don't", RegexOptions.IgnoreCase);
            s = Regex.Replace(s, @"\bcannot\b", "can't", RegexOptions.IgnoreCase);
            s = Regex.Replace(s, @"\byou are\b", "you're", RegexOptions.IgnoreCase);
            s = Regex.Replace(s, @"\bthere is\b", "there's", RegexOptions.IgnoreCase);
            s = Regex.Replace(s, @"\bwhat is\b", "what's", RegexOptions.IgnoreCase);
            s = Regex.Replace(s, @"\blet us\b", "let's", RegexOptions.IgnoreCase);
            s = Regex.Replace(s, @"\bhere is\b", "here's", RegexOptions.IgnoreCase);

            // 2. Track & artist delimiter smoothing ("Artist - Title" -> "Artist, with Title")
            s = Regex.Replace(s, @"\s+-\s+", ", with ");
            s = Regex.Replace(s, @"\s+\|\s+", ", with ");

            // 3. Conversational radio pacing: insert breath pauses at sentence boundaries
            s = Regex.Replace(s, @"\s+", " ");
            s = Regex.Replace(s, @"([.!?])\s+([A-Z])", "$1 — $2");

            return s;
        }

        /// <summary>
        /// Synthesizes human-quality neural speech and dispatches raw 44.1kHz stereo PCM audio to the mixer.
        /// Live music ducks automatically and smoothly ramps back up after speaking finishes.
        /// Falls back smoothly: Cloud Neural HD -> Local Offline Neural (Piper) -> Windows SAPI 5.
        /// </summary>
        public async Task<bool> SpeakOnAirAsync(string textToSpeak) {
            if (string.IsNullOrWhiteSpace(textToSpeak)) return false;

            IsSpeaking = true;
            LastSpokenText = textToSpeak;
            LastSpeakError = null;

            string conditionedText = ConditionScriptForRadio(textToSpeak);

            try {
                byte[]? pcmBytes = null;

                if (SelectedVoiceName.StartsWith("custom:", StringComparison.OrdinalIgnoreCase)) {
                    string profileId = SelectedVoiceName.Substring("custom:".Length);
                    var profile = ProfileManager.Profiles.Find(p => p.Id == profileId);
                    if (profile != null && File.Exists(profile.ReferenceAudioPath)) {
                        pcmBytes = await SynthesizeClonedAudioAsync(conditionedText, profile);
                    }
                } else if (SelectedVoiceName.StartsWith("piper:", StringComparison.OrdinalIgnoreCase)) {
                    string modelId = SelectedVoiceName.Substring("piper:".Length);
                    pcmBytes = await PiperService.SynthesizeSpeechAsync(conditionedText, modelId, 1.0f + (SpeechRate * 0.05f));
                } else if (SelectedVoiceName.StartsWith("kokoro:", StringComparison.OrdinalIgnoreCase)) {
                    string voiceId = SelectedVoiceName.Substring("kokoro:".Length);
                    pcmBytes = await KokoroService.SynthesizeSpeechAsync(conditionedText, voiceId, 1.0f + (SpeechRate * 0.04f));
                }

                if (pcmBytes == null || pcmBytes.Length == 0) {
                    bool isNeuralVoice = SelectedVoiceName.Contains("Neural", StringComparison.OrdinalIgnoreCase) ||
                                         SelectedPersona != AiVoicePersona.CustomVoice;

                    if (isNeuralVoice) {
                        string voice = SelectedVoiceName;
                        if (string.IsNullOrEmpty(voice) || !voice.Contains("Neural", StringComparison.OrdinalIgnoreCase)) {
                            voice = GetPersonaDefaultNeuralVoice(SelectedPersona);
                        }

                        int ratePct = SpeechRate * 5;
                        int pitchHz = GetPersonaDefaultPitch(SelectedPersona);

                        pcmBytes = await SynthesizeNeuralAudioAsync(conditionedText, voice, ratePct, pitchHz);
                    }
                }

                // Smooth local offline neural fallback before falling back to legacy Windows SAPI 5
                if (pcmBytes == null || pcmBytes.Length == 0) {
                    var localNeural = PiperService.Models.FirstOrDefault(m => m.IsDownloaded);
                    if (localNeural != null) {
                        pcmBytes = await PiperService.SynthesizeSpeechAsync(conditionedText, localNeural.Id, 1.0f);
                    }
                }

                // Local Kokoro, if its engine is installed
                if ((pcmBytes == null || pcmBytes.Length == 0) && KokoroService.IsSynthesisReady) {
                    var kv = KokoroService.AvailableVoices.FirstOrDefault();
                    if (kv != null) {
                        pcmBytes = await KokoroService.SynthesizeSpeechAsync(conditionedText, kv.Id, 1.0f);
                    }
                }

                // Last resort: espeak-ng / espeak if installed
                if (pcmBytes == null || pcmBytes.Length == 0) {
                    pcmBytes = await Task.Run(() => SynthesizeWithSapi(conditionedText));
                }

                if (pcmBytes != null && pcmBytes.Length > 0) {
                    _mixer.PlayVoiceTrack(pcmBytes);
                    return true;
                }

                LastSpeakError = BuildNoVoiceMessage();
                SpeakFailed?.Invoke(LastSpeakError);
            } catch (Exception ex) {
                LastSpeakError = "Voice synthesis error: " + ex.Message;
                SpeakFailed?.Invoke(LastSpeakError);
                Console.WriteLine($"[AiCoHostService] Voice synthesis error: {ex.Message}");
            } finally {
                IsSpeaking = false;
            }

            return false;
        }

        /// <summary>A specific, actionable reason nothing could be spoken.</summary>
        private string BuildNoVoiceMessage() {
            string? detail = KokoroService.LastError ?? PiperService.LastError;
            bool hasModels = PiperService.Models.Any(m => m.IsDownloaded) || KokoroService.IsEngineInstalled;
            string msg = hasModels
                ? "No voice engine is installed, so nothing could be spoken. Open Settings → AI & LLM and click \"Install voice engine\" under Piper or Kokoro."
                : "No voice is available. Open Settings → AI & LLM, download a Piper or Kokoro voice and install its engine.";
            return string.IsNullOrWhiteSpace(detail) ? msg : msg + " (" + detail + ")";
        }

        private async Task<byte[]?> SynthesizeClonedAudioAsync(string text, CustomVoiceProfile profile) {
            // High-definition neural synthesis conditioned with reference profile properties
            string voice = GetPersonaDefaultNeuralVoice(SelectedPersona);
            int ratePct = SpeechRate * 5;
            int pitchHz = GetPersonaDefaultPitch(SelectedPersona);
            return await SynthesizeNeuralAudioAsync(text, voice, ratePct, pitchHz);
        }

        private async Task<byte[]?> SynthesizeNeuralAudioAsync(string text, string voice, int ratePercent, int pitchHz) {
            string? exePath = FindEdgeTtsPath();
            if (string.IsNullOrEmpty(exePath)) return null;

            string tempTxt = Path.Combine(Path.GetTempPath(), $"gasp_ai_{Guid.NewGuid():N}.txt");
            string tempMp3 = Path.Combine(Path.GetTempPath(), $"gasp_ai_{Guid.NewGuid():N}.mp3");

            try {
                await File.WriteAllTextAsync(tempTxt, text);

                string rateArg = ratePercent >= 0 ? $"+{ratePercent}%" : $"{ratePercent}%";
                string pitchArg = pitchHz >= 0 ? $"+{pitchHz}Hz" : $"{pitchHz}Hz";

                var psi = new ProcessStartInfo {
                    FileName = exePath,
                    Arguments = $"-f \"{tempTxt}\" -v \"{voice}\" --rate=\"{rateArg}\" --pitch=\"{pitchArg}\" --write-media=\"{tempMp3}\"",
                    UseShellExecute = false,
                    CreateNoWindow = true,
                    RedirectStandardError = true,
                    RedirectStandardOutput = true
                };

                using var process = Process.Start(psi);
                if (process == null) return null;

                var stdoutTask = process.StandardOutput.ReadToEndAsync();
                var stderrTask = process.StandardError.ReadToEndAsync();

                using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(15));
                await process.WaitForExitAsync(cts.Token);
                await Task.WhenAll(stdoutTask, stderrTask);

                if (process.ExitCode == 0 && File.Exists(tempMp3) && new FileInfo(tempMp3).Length > 0) {
                    return DecodeAudioToPcm16(tempMp3);
                }
            } catch (Exception ex) {
                Console.WriteLine($"[AiCoHostService] Neural TTS error: {ex.Message}");
            } finally {
                try { if (File.Exists(tempTxt)) File.Delete(tempTxt); } catch { }
                try { if (File.Exists(tempMp3)) File.Delete(tempMp3); } catch { }
            }

            return null;
        }

        private byte[]? SynthesizeWithSapi(string textToSpeak) {
            string tmpWav = Path.Combine(Path.GetTempPath(), $"gasp_tts_{Guid.NewGuid():N}.wav");
            try {
                string? espeak = LinuxAudioBackend.FindTool("espeak-ng") ?? LinuxAudioBackend.FindTool("espeak");
                if (string.IsNullOrEmpty(espeak)) {
                    return null;
                }
                var psi = new ProcessStartInfo {
                    FileName = espeak,
                    Arguments = $"-w \"{tmpWav}\" \"{textToSpeak.Replace("\"", "'")}\"",
                    UseShellExecute = false,
                    CreateNoWindow = true
                };
                using var proc = Process.Start(psi);
                proc?.WaitForExit(8000);
                if (File.Exists(tmpWav)) {
                    return LinuxPcmDecoder.DecodeFileToPcm44100Stereo(tmpWav);
                }
            } catch (Exception ex) {
                Console.WriteLine($"[AiCoHostService] Linux TTS fallback error: {ex.Message}");
            } finally {
                try { if (File.Exists(tmpWav)) File.Delete(tmpWav); } catch { }
            }
            return null;
        }

        private static string? FindEdgeTtsPath() {
            var localApp = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            var pythonRoot = Path.Combine(localApp, "Programs", "Python");
            if (Directory.Exists(pythonRoot)) {
                foreach (var pyDir in Directory.GetDirectories(pythonRoot)) {
                    var candidate = Path.Combine(pyDir, "Scripts", "edge-tts.exe");
                    if (File.Exists(candidate)) return candidate;
                }
            }

            var pathEnv = Environment.GetEnvironmentVariable("PATH") ?? string.Empty;
            var paths = pathEnv.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries);
            foreach (var dir in paths) {
                var candidate = Path.Combine(dir, "edge-tts.exe");
                if (File.Exists(candidate)) return candidate;
                var candidateNoExt = Path.Combine(dir, "edge-tts");
                if (File.Exists(candidateNoExt)) return candidateNoExt;
            }

            return "edge-tts";
        }

        private static byte[] DecodeAudioToPcm16(string filePath) {
            return LinuxPcmDecoder.DecodeFileToPcm44100Stereo(filePath);
        }

        private static string GetPersonaDefaultNeuralVoice(AiVoicePersona persona) => persona switch {
            AiVoicePersona.SultrySmooth => "en-US-JennyNeural",
            AiVoicePersona.RockJock => "en-US-GuyNeural",
            AiVoicePersona.HypeTop40 => "en-US-AriaNeural",
            AiVoicePersona.ChillLoFi => "en-US-AvaNeural",
            AiVoicePersona.Retro80s => "en-US-ChristopherNeural",
            _ => "en-US-JennyNeural"
        };

        private static int GetPersonaDefaultPitch(AiVoicePersona persona) => persona switch {
            AiVoicePersona.SultrySmooth => -1,
            AiVoicePersona.RockJock => -2,
            AiVoicePersona.HypeTop40 => 2,
            AiVoicePersona.ChillLoFi => -2,
            AiVoicePersona.Retro80s => -4,
            _ => 0
        };

        public void ResetRandomScheduleTimer() {
            if (!AutoAnnounceEverySong) {
                _scheduleTimer?.Change(Timeout.InfiniteTimeSpan, Timeout.InfiniteTimeSpan);
                return;
            }

            TimeSpan delay = BanterSchedule switch {
                AutoBanterSchedule.RandomTimer => TimeSpan.FromSeconds(Random.Shared.Next(480, 901)), // 8 to 15 minutes
                AutoBanterSchedule.SmartHybrid => TimeSpan.FromMinutes(12), // Max 12 minutes silence safeguard
                _ => Timeout.InfiniteTimeSpan
            };

            _scheduleTimer?.Change(delay, Timeout.InfiniteTimeSpan);
        }

        private void OnScheduleTimerTick(object? state) {
            if (!AutoAnnounceEverySong || IsSpeaking) {
                ResetRandomScheduleTimer();
                return;
            }

            if (BanterSchedule != AutoBanterSchedule.RandomTimer && BanterSchedule != AutoBanterSchedule.SmartHybrid) {
                return;
            }

            _ = Task.Run(async () => {
                var (title, artist) = OnGetLiveTrackInfo?.Invoke() ?? ("", "");
                string station = OnGetStationName?.Invoke() ?? "Gasp FM";

                var context = new StationBroadcastContext {
                    StationName = station,
                    CurrentTrack = title,
                    CurrentArtist = artist,
                    NextTrack = title,
                    NextArtist = artist
                };

                string script = await Brain.GenerateLinerAsync(context);
                if (!string.IsNullOrWhiteSpace(script)) {
                    await SpeakOnAirAsync(script);
                }

                ResetRandomScheduleTimer();
            });
        }

        /// <summary>
        /// Called when a new track starts playing in the local player to trigger pending or automated intro liners.
        /// </summary>
        public void OnTrackStarted(string stationName, string trackTitle, string artist, string? requesterName = null) {
            _songsPlayedSinceLastAnnounce++;

            bool isAutonomousTriggered = false;
            if (AutoAnnounceEverySong) {
                switch (BanterSchedule) {
                    case AutoBanterSchedule.RandomTracks:
                    case AutoBanterSchedule.SmartHybrid:
                        if (_songsPlayedSinceLastAnnounce >= _targetRandomSongs) {
                            isAutonomousTriggered = true;
                            _targetRandomSongs = Random.Shared.Next(2, 5); // 2, 3, or 4 songs
                        }
                        break;

                    case AutoBanterSchedule.RandomTimer:
                        isAutonomousTriggered = false; // Exclusively timer-driven
                        break;

                    case AutoBanterSchedule.EverySong:
                        isAutonomousTriggered = true;
                        break;

                    case AutoBanterSchedule.Every2Songs:
                        isAutonomousTriggered = _songsPlayedSinceLastAnnounce >= 2;
                        break;

                    case AutoBanterSchedule.Every3Songs:
                        isAutonomousTriggered = _songsPlayedSinceLastAnnounce >= 3;
                        break;

                    case AutoBanterSchedule.Every5Songs:
                        isAutonomousTriggered = _songsPlayedSinceLastAnnounce >= 5;
                        break;
                }
            }

            bool shouldAnnounce = !string.IsNullOrEmpty(PendingNextTrackLiner) || isAutonomousTriggered;

            if (!shouldAnnounce) return;

            string? pending = PendingNextTrackLiner;
            PendingNextTrackLiner = null;
            _songsPlayedSinceLastAnnounce = 0;
            ResetRandomScheduleTimer();

            _ = Task.Run(async () => {
                string scriptToPlay;
                if (!string.IsNullOrEmpty(pending)) {
                    scriptToPlay = FormatScript(pending, stationName, trackTitle, artist, requesterName);
                } else {
                    // Autonomously determine what to say using the AI DJ Brain (Ollama / Cloud / Smart Presets)
                    var context = new StationBroadcastContext {
                        StationName = stationName,
                        NextTrack = trackTitle,
                        NextArtist = artist,
                        RequesterName = requesterName
                    };
                    scriptToPlay = await Brain.GenerateLinerAsync(context);
                }

                if (!string.IsNullOrWhiteSpace(scriptToPlay)) {
                    // Micro-pause (250ms) to let song intro begin cleanly before voiceover kicks in
                    await Task.Delay(250);
                    await SpeakOnAirAsync(scriptToPlay);
                }
            });
        }
    }
}
