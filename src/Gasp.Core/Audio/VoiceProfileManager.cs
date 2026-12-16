using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Threading.Tasks;

namespace Gasp.Audio {
    public enum VoiceCloningEngineType {
        LocalNeuralCloner,
        CloudClonerApi
    }

    public class CustomVoiceProfile {
        public string Id { get; set; } = Guid.NewGuid().ToString("N");
        public string Name { get; set; } = string.Empty;
        public string ReferenceAudioPath { get; set; } = string.Empty;
        public VoiceCloningEngineType EngineType { get; set; } = VoiceCloningEngineType.LocalNeuralCloner;
        public DateTime CreatedAt { get; set; } = DateTime.UtcNow;
        public string Description { get; set; } = string.Empty;
    }

    /// <summary>
    /// Manages user-created and imported voice cloning profiles.
    /// Strictly stores all user assets, reference recordings, and profile definitions
    /// in the user's personal profile directory (~/.gasp/voices/) to prevent data loss.
    /// </summary>
    public class VoiceProfileManager {
        private readonly string _storageRoot;
        public List<CustomVoiceProfile> Profiles { get; } = new();

        public VoiceProfileManager() {
            // Strictly store user profiles in the user's profile folder (~/.gasp/voices)
            _storageRoot = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),
                ".gasp",
                "voices"
            );

            EnsureDirectoryExists(_storageRoot);
            LoadAllProfiles();
        }

        public string StorageRoot => _storageRoot;

        private static void EnsureDirectoryExists(string path) {
            try {
                if (!Directory.Exists(path)) {
                    Directory.CreateDirectory(path);
                }
            } catch (Exception ex) {
                Console.WriteLine($"[VoiceProfileManager] Failed to create directory '{path}': {ex.Message}");
            }
        }

        public void LoadAllProfiles() {
            Profiles.Clear();
            if (!Directory.Exists(_storageRoot)) return;

            try {
                var dirs = Directory.GetDirectories(_storageRoot);
                foreach (var dir in dirs) {
                    string metaFile = Path.Combine(dir, "profile.json");
                    if (File.Exists(metaFile)) {
                        try {
                            string json = File.ReadAllText(metaFile);
                            var profile = JsonSerializer.Deserialize<CustomVoiceProfile>(json);
                            if (profile != null && !string.IsNullOrWhiteSpace(profile.Name)) {
                                Profiles.Add(profile);
                            }
                        } catch { }
                    }
                }
            } catch (Exception ex) {
                Console.WriteLine($"[VoiceProfileManager] Error loading profiles: {ex.Message}");
            }
        }

        public async Task<CustomVoiceProfile> CreateProfileAsync(string name, string sourceAudioPath, VoiceCloningEngineType engineType, string description = "") {
            if (string.IsNullOrWhiteSpace(name)) throw new ArgumentException("Profile name cannot be empty.", nameof(name));
            if (!File.Exists(sourceAudioPath)) throw new FileNotFoundException("Source reference audio not found.", sourceAudioPath);

            string safeId = Guid.NewGuid().ToString("N");
            string profileDir = Path.Combine(_storageRoot, safeId);
            EnsureDirectoryExists(profileDir);

            string ext = Path.GetExtension(sourceAudioPath).ToLowerInvariant();
            if (string.IsNullOrEmpty(ext)) ext = ".wav";
            string targetAudioPath = Path.Combine(profileDir, $"reference{ext}");

            // Copy audio sample into user's ~/.gasp/voices/ folder
            await Task.Run(() => File.Copy(sourceAudioPath, targetAudioPath, true));

            var profile = new CustomVoiceProfile {
                Id = safeId,
                Name = name.Trim(),
                ReferenceAudioPath = targetAudioPath,
                EngineType = engineType,
                CreatedAt = DateTime.UtcNow,
                Description = description.Trim()
            };

            string json = JsonSerializer.Serialize(profile, new JsonSerializerOptions { WriteIndented = true });
            await File.WriteAllTextAsync(Path.Combine(profileDir, "profile.json"), json);

            Profiles.Add(profile);
            return profile;
        }

        public bool DeleteProfile(string profileId) {
            var existing = Profiles.Find(p => p.Id == profileId);
            if (existing == null) return false;

            string profileDir = Path.Combine(_storageRoot, profileId);
            try {
                if (Directory.Exists(profileDir)) {
                    Directory.Delete(profileDir, true);
                }
                Profiles.Remove(existing);
                return true;
            } catch (Exception ex) {
                Console.WriteLine($"[VoiceProfileManager] Error deleting profile {profileId}: {ex.Message}");
                return false;
            }
        }
    }
}
