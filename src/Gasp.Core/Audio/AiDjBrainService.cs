using System;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;

namespace Gasp.Audio {
    public enum DjBrainProvider {
        SmartTemplates,
        OllamaLocal,
        CloudApi
    }

    public enum DjVibe {
        HighEnergyTop40,
        LateNightChill,
        ClassicRock,
        ShortPunchy,
        Custom
    }

    public enum AutoBanterSchedule {
        RandomTracks,     // Randomly every 2 to 4 songs
        RandomTimer,      // Random timer (Every 8 to 15 minutes)
        SmartHybrid,      // Every 2 to 4 songs OR max 12 minutes of silence
        EverySong,        // Every 1 song
        Every2Songs,      // Every 2 songs
        Every3Songs,      // Every 3 songs
        Every5Songs       // Every 5 songs
    }

    public class StationBroadcastContext {
        public string StationName { get; set; } = "Gasp FM";
        public string? CurrentTrack { get; set; }
        public string? CurrentArtist { get; set; }
        public string? NextTrack { get; set; }
        public string? NextArtist { get; set; }
        public string? RequesterName { get; set; }
        public string? CustomNotes { get; set; }
    }

    public class AiDjBrainConfig {
        public DjBrainProvider Provider { get; set; } = DjBrainProvider.SmartTemplates;
        public DjVibe Vibe { get; set; } = DjVibe.HighEnergyTop40;

        // Ollama Settings
        public string OllamaEndpoint { get; set; } = "http://localhost:11434";
        public string OllamaModel { get; set; } = "llama3:latest";

        // Cloud API Settings (OpenAI, Groq, OpenRouter, Together, Gemini)
        public string CloudApiEndpoint { get; set; } = "https://api.openai.com/v1";
        public string CloudApiKey { get; set; } = string.Empty;
        public string CloudModel { get; set; } = "gpt-4o-mini";

        public int MaxWords { get; set; } = 30; // 1-2 broadcast sentences (~10-15s talkover)

        // Autonomous DJ Introductions Automation
        public bool AutoAnnounceEnabled { get; set; } = false;
        public int AutoAnnounceInterval { get; set; } = 3;
        public AutoBanterSchedule BanterSchedule { get; set; } = AutoBanterSchedule.RandomTracks;
    }

    /// <summary>
    /// Autonomous AI Radio DJ Content Brain.
    /// Determines witty, natural on-air commentary and song introductions
    /// using Local Ollama, Cloud APIs, or Rule-Based Broadcast Presets.
    /// </summary>
    public class AiDjBrainService {
        private static readonly HttpClient _httpClient = new() {
            Timeout = TimeSpan.FromSeconds(60)
        };

        private readonly string _configPath;
        public AiDjBrainConfig Config { get; private set; } = new();

        public List<string> DetectedOllamaModels { get; } = new();
        public bool IsGenerating { get; private set; } = false;
        public string LastGeneratedLiner { get; private set; } = string.Empty;

        /// <summary>Why the last generation fell back to a template (null if the chosen provider answered).</summary>
        public string? LastFallbackReason { get; private set; }

        public AiDjBrainService() {
            string baseDir = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),
                ".gasp",
                "ai_dj"
            );

            if (!Directory.Exists(baseDir)) {
                try {
                    Directory.CreateDirectory(baseDir);
                } catch { }
            }

            _configPath = Path.Combine(baseDir, "brain_config.json");
            LoadConfig();
            _ = RefreshOllamaModelsAsync();
        }

        public void LoadConfig() {
            try {
                if (File.Exists(_configPath)) {
                    string json = File.ReadAllText(_configPath);
                    var loaded = JsonSerializer.Deserialize<AiDjBrainConfig>(json);
                    if (loaded != null) {
                        Config = loaded;
                    }
                }
            } catch (Exception ex) {
                Console.WriteLine($"[AiDjBrainService] Error loading config: {ex.Message}");
            }
        }

        public void SaveConfig() {
            try {
                string json = JsonSerializer.Serialize(Config, new JsonSerializerOptions { WriteIndented = true });
                File.WriteAllText(_configPath, json);
            } catch (Exception ex) {
                Console.WriteLine($"[AiDjBrainService] Error saving config: {ex.Message}");
            }
        }

        public async Task<List<string>> RefreshOllamaModelsAsync() {
            DetectedOllamaModels.Clear();
            try {
                string url = $"{Config.OllamaEndpoint.TrimEnd('/')}/api/tags";
                using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(3));
                var response = await _httpClient.GetAsync(url, cts.Token);
                if (response.IsSuccessStatusCode) {
                    var doc = await response.Content.ReadFromJsonAsync<JsonDocument>(cancellationToken: cts.Token);
                    if (doc != null && doc.RootElement.TryGetProperty("models", out var modelsArray)) {
                        foreach (var elem in modelsArray.EnumerateArray()) {
                            if (elem.TryGetProperty("name", out var nameProp)) {
                                string? name = nameProp.GetString();
                                if (!string.IsNullOrEmpty(name)) {
                                    DetectedOllamaModels.Add(name);
                                }
                            }
                        }
                    }
                }
            } catch { }

            return DetectedOllamaModels;
        }

        /// <summary>
        /// Generates a natural, professional radio DJ liner based on current queue and station context.
        /// Automatically falls back to Smart Templates if local or cloud AI is unreachable.
        /// </summary>
        public async Task<string> GenerateLinerAsync(StationBroadcastContext context) {
            IsGenerating = true;
            string liner = string.Empty;
            LastFallbackReason = null;

            try {
                switch (Config.Provider) {
                    case DjBrainProvider.OllamaLocal:
                        liner = await GenerateWithOllamaAsync(context);
                        break;

                    case DjBrainProvider.CloudApi:
                        liner = await GenerateWithCloudAsync(context);
                        break;
                }

                liner = SanitizeScript(liner);
                if (string.IsNullOrWhiteSpace(liner)) {
                    if (Config.Provider != DjBrainProvider.SmartTemplates) {
                        LastFallbackReason = Config.Provider == DjBrainProvider.OllamaLocal
                            ? $"Ollama ({Config.OllamaModel}) gave no usable answer; used a template."
                            : "Cloud AI gave no usable answer (check API key/endpoint); used a template.";
                    }
                    liner = GenerateSmartTemplate(context);
                }
            } catch (Exception ex) {
                Console.WriteLine($"[AiDjBrainService] AI generation fallback: {ex.Message}");
                LastFallbackReason = $"AI provider error ({ex.Message}); used a template.";
                liner = GenerateSmartTemplate(context);
            } finally {
                IsGenerating = false;
            }

            LastGeneratedLiner = SanitizeScript(liner);
            return LastGeneratedLiner;
        }

        private async Task<string> GenerateWithOllamaAsync(StationBroadcastContext context) {
            string prompt = BuildPrompt(context);
            string url = $"{Config.OllamaEndpoint.TrimEnd('/')}/api/generate";

            var payload = new {
                model = string.IsNullOrWhiteSpace(Config.OllamaModel) ? "llama3:latest" : Config.OllamaModel,
                prompt = prompt,
                stream = false,
                // Reasoning models (qwen3, deepseek-r1, ...) otherwise spend the whole token budget "thinking"
                // and return their chain of thought as the answer, which would then be read out on air.
                think = false,
                options = new {
                    temperature = 0.7,
                    num_predict = 60
                }
            };

            using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(45));
            var response = await _httpClient.PostAsJsonAsync(url, payload, cts.Token);
            if (!response.IsSuccessStatusCode) return string.Empty;

            var doc = await response.Content.ReadFromJsonAsync<JsonDocument>(cancellationToken: cts.Token);
            if (doc != null && doc.RootElement.TryGetProperty("response", out var respProp)) {
                return respProp.GetString() ?? string.Empty;
            }

            return string.Empty;
        }

        private async Task<string> GenerateWithCloudAsync(StationBroadcastContext context) {
            if (string.IsNullOrWhiteSpace(Config.CloudApiKey)) return string.Empty;

            string prompt = BuildPrompt(context);
            string url = $"{Config.CloudApiEndpoint.TrimEnd('/')}/chat/completions";

            using var req = new HttpRequestMessage(HttpMethod.Post, url);
            req.Headers.Authorization = new AuthenticationHeaderValue("Bearer", Config.CloudApiKey);

            var payload = new {
                model = string.IsNullOrWhiteSpace(Config.CloudModel) ? "gpt-4o-mini" : Config.CloudModel,
                messages = new[] {
                    new {
                        role = "system",
                        content = "You are a professional FM radio co-host and DJ. Write only the exact words you will say on air. Never use quotes, stage directions, asterisks, or introductory commentary."
                    },
                    new {
                        role = "user",
                        content = prompt
                    }
                },
                max_tokens = 60,
                temperature = 0.7
            };

            req.Content = JsonContent.Create(payload);
            using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(8));
            var response = await _httpClient.SendAsync(req, cts.Token);
            if (!response.IsSuccessStatusCode) return string.Empty;

            var doc = await response.Content.ReadFromJsonAsync<JsonDocument>(cancellationToken: cts.Token);
            if (doc != null && doc.RootElement.TryGetProperty("choices", out var choices) && choices.GetArrayLength() > 0) {
                var message = choices[0].GetProperty("message");
                if (message.TryGetProperty("content", out var contentProp)) {
                    return contentProp.GetString() ?? string.Empty;
                }
            }

            return string.Empty;
        }

        private string BuildPrompt(StationBroadcastContext context) {
            string vibeDesc = Config.Vibe switch {
                DjVibe.HighEnergyTop40 => "High energy, punchy, exciting commercial radio style.",
                DjVibe.LateNightChill => "Late-night, sultry, relaxed, smooth and intimate FM tone.",
                DjVibe.ClassicRock => "Edgy, passionate, authentic rock radio DJ vibe.",
                DjVibe.ShortPunchy => "Ultra short, punchy (under 10 words), straight to the song.",
                _ => "Friendly, engaging, professional radio personality."
            };

            string? activeSong = !string.IsNullOrWhiteSpace(context.NextTrack) ? context.NextTrack : context.CurrentTrack;
            string? activeArtist = !string.IsNullOrWhiteSpace(context.NextArtist) ? context.NextArtist : context.CurrentArtist;

            var sb = new System.Text.StringBuilder();
            sb.AppendLine($"Role: Live broadcast radio DJ for station '{context.StationName}'.");
            sb.AppendLine($"Vibe: {vibeDesc}");
            sb.AppendLine($"Current Time: {DateTime.Now:h:mm tt}.");

            if (!string.IsNullOrWhiteSpace(activeSong)) {
                sb.AppendLine($"Featured Track: '{activeSong}' by {activeArtist ?? "featured artist"}.");
            }

            if (!string.IsNullOrWhiteSpace(context.CurrentTrack) && !string.IsNullOrWhiteSpace(context.NextTrack) && context.CurrentTrack != context.NextTrack) {
                sb.AppendLine($"Just spun: '{context.CurrentTrack}' by {context.CurrentArtist ?? "the artist"}.");
                sb.AppendLine($"Playing right now: '{context.NextTrack}' by {context.NextArtist ?? "the artist"}.");
            }

            if (!string.IsNullOrWhiteSpace(context.RequesterName)) {
                sb.AppendLine($"Listener request shoutout: {context.RequesterName}.");
            }

            sb.AppendLine($"Task: Announce the music on air. You MUST explicitly name the track '{activeSong}' and artist '{activeArtist}'. Keep it under 25 words. Output ONLY the exact words to speak on air.");

            return sb.ToString();
        }

        private string GenerateSmartTemplate(StationBroadcastContext context) {
            string station = string.IsNullOrWhiteSpace(context.StationName) ? "Gasp FM" : context.StationName;
            string song = !string.IsNullOrWhiteSpace(context.NextTrack) ? context.NextTrack : (!string.IsNullOrWhiteSpace(context.CurrentTrack) ? context.CurrentTrack : "this track");
            string artist = !string.IsNullOrWhiteSpace(context.NextArtist) ? context.NextArtist : (!string.IsNullOrWhiteSpace(context.CurrentArtist) ? context.CurrentArtist : "featured artist");
            string timeStr = DateTime.Now.ToString("h:mm tt");

            if (!string.IsNullOrWhiteSpace(context.RequesterName)) {
                return $"Going out to {context.RequesterName}, this is {song} by {artist}, right here on {station}!";
            }

            if (!string.IsNullOrWhiteSpace(context.CurrentTrack) && !string.IsNullOrWhiteSpace(context.NextTrack) && context.CurrentTrack != context.NextTrack) {
                return $"That was {context.CurrentTrack} by {context.CurrentArtist}. Right now on {station}, here comes {context.NextTrack} from {context.NextArtist}!";
            }

            return Config.Vibe switch {
                DjVibe.HighEnergyTop40 =>
                    $"Turn it up! It's {timeStr} on {station}, and here is {song} by {artist}!",
                DjVibe.LateNightChill =>
                    $"Settling in with {station} at {timeStr}. Enjoy {song} from {artist}.",
                DjVibe.ClassicRock =>
                    $"Crank it up! You're locked into {station}, and this is {song} by {artist}!",
                DjVibe.ShortPunchy =>
                    $"{station}, {timeStr}. Next up: {song} by {artist}.",
                _ =>
                    $"You're listening to {station}. Here is {song} by {artist}."
            };
        }

        public static string SanitizeScript(string raw) {
            if (string.IsNullOrWhiteSpace(raw)) return string.Empty;

            string cleaned = raw.Trim();
            // Reasoning models may leak their chain of thought: drop <think> blocks, and reject answers that are
            // clearly reasoning dumps rather than a line to speak.
            cleaned = Regex.Replace(cleaned, @"<think>.*?</think>", "", RegexOptions.Singleline | RegexOptions.IgnoreCase).Trim();
            if (Regex.IsMatch(cleaned, @"^\s*(Thinking Process|Thinking|Reasoning|Analysis|Okay, (let me|the user)|Let me)", RegexOptions.IgnoreCase) ||
                cleaned.Contains("<think>", StringComparison.OrdinalIgnoreCase)) {
                return string.Empty;
            }
            // Remove markdown code blocks and asterisks
            cleaned = Regex.Replace(cleaned, @"```.*?```", "", RegexOptions.Singleline);
            cleaned = cleaned.Replace("**", "").Replace("*", "");
            // Remove quote marks
            cleaned = cleaned.Trim('"', '\'', '`', ' ');
            // Remove parenthetical stage cues like (upbeat music fades) or [cheerful tone]
            cleaned = Regex.Replace(cleaned, @"\([^\)]*\)", "").Trim();
            cleaned = Regex.Replace(cleaned, @"\[[^\]]*\]", "").Trim();
            // Remove meta prefixes like "DJ:", "Announcer:", "Script:"
            cleaned = Regex.Replace(cleaned, @"^(DJ|Host|Announcer|Script|Voice):\s*", "", RegexOptions.IgnoreCase).Trim();

            return cleaned;
        }
    }
}
