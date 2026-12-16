using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;

namespace Gasp.Configuration {
    public class ProfileManager : IProfileManager {
        private readonly string _configDir;
        
        public GaspProfile CurrentProfile { get; private set; } = new GaspProfile();

        public ProfileManager() {
            var appData = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            _configDir = Path.Combine(appData, ".gasp");
            if (!Directory.Exists(_configDir)) {
                Directory.CreateDirectory(_configDir);
            }
            string assetsDir = Path.Combine(_configDir, "assets");
            if (!Directory.Exists(assetsDir)) {
                try {
                    Directory.CreateDirectory(assetsDir);
                } catch { }
            }
            LoadActiveOrInitialProfile();
        }

        private static readonly HashSet<string> ReservedNonProfileNames = new(StringComparer.OrdinalIgnoreCase) {
            "plugins_state",
            "song_reactions",
            "active_profile",
            "settings",
            "crash"
        };

        private static bool IsValidProfileFile(string filePath) {
            try {
                if (!File.Exists(filePath)) return false;
                string name = Path.GetFileNameWithoutExtension(filePath);
                if (ReservedNonProfileNames.Contains(name)) {
                    return false;
                }
                if (name.StartsWith("plugins_", StringComparison.OrdinalIgnoreCase) ||
                    name.StartsWith("song_", StringComparison.OrdinalIgnoreCase)) {
                    return false;
                }

                // Check JSON structure
                using var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
                using var reader = new StreamReader(fs);
                int ch;
                while ((ch = reader.Read()) != -1) {
                    if (!char.IsWhiteSpace((char)ch)) break;
                }
                if (ch != '{') {
                    // Not a JSON object (e.g. plugins_state.json is a JSON array starting with '[')
                    return false;
                }

                fs.Seek(0, SeekOrigin.Begin);
                using var doc = JsonDocument.Parse(fs);
                if (doc.RootElement.ValueKind != JsonValueKind.Object) {
                    return false;
                }

                // Validate profile properties
                return doc.RootElement.TryGetProperty("ProfileName", out _) ||
                       doc.RootElement.TryGetProperty("Stations", out _) ||
                       doc.RootElement.TryGetProperty("StreamPort", out _) ||
                       doc.RootElement.TryGetProperty("LeftColumnCards", out _);
            } catch {
                return false;
            }
        }

        private void LoadActiveOrInitialProfile() {
            string activeFile = Path.Combine(_configDir, "active_profile.txt");
            string profileToLoad = "Default";

            if (File.Exists(activeFile)) {
                try {
                    string activeName = File.ReadAllText(activeFile).Trim();
                    string target = Path.Combine(_configDir, $"{activeName}.json");
                    if (!string.IsNullOrEmpty(activeName) && 
                        !ReservedNonProfileNames.Contains(activeName) && 
                        File.Exists(target) && 
                        IsValidProfileFile(target)) {
                        profileToLoad = activeName;
                    }
                } catch { }
            }

            string targetJson = Path.Combine(_configDir, $"{profileToLoad}.json");
            if (File.Exists(targetJson) && IsValidProfileFile(targetJson)) {
                try {
                    string json = File.ReadAllText(targetJson);
                    CurrentProfile = JsonSerializer.Deserialize<GaspProfile>(json) ?? new GaspProfile();
                } catch {
                    CurrentProfile = new GaspProfile();
                }
            } else {
                CurrentProfile = new GaspProfile();
                SaveProfile(CurrentProfile);
            }
        }

        public void SaveProfile(GaspProfile profile) {
            string file = Path.Combine(_configDir, $"{profile.ProfileName}.json");
            string json = JsonSerializer.Serialize(profile, new JsonSerializerOptions { WriteIndented = true });
            File.WriteAllText(file, json);
            CurrentProfile = profile;

            try {
                File.WriteAllText(Path.Combine(_configDir, "active_profile.txt"), profile.ProfileName);
            } catch { }
        }

        public IEnumerable<string> GetAvailableProfiles() {
            if (!Directory.Exists(_configDir)) {
                return new[] { "Default" };
            }
            var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var files = Directory.GetFiles(_configDir, "*.json");
            foreach (var file in files) {
                if (IsValidProfileFile(file)) {
                    string name = Path.GetFileNameWithoutExtension(file);
                    if (!string.IsNullOrWhiteSpace(name)) {
                        names.Add(name);
                    }
                }
            }

            if (!names.Contains("Default")) {
                names.Add("Default");
            }

            return names.OrderBy(n => n.Equals("Default", StringComparison.OrdinalIgnoreCase) ? "" : n).ToList();
        }

        public void LoadProfile(string name) {
            if (string.IsNullOrWhiteSpace(name) || ReservedNonProfileNames.Contains(name)) {
                return;
            }

            string file = Path.Combine(_configDir, $"{name}.json");
            if (File.Exists(file)) {
                try {
                    if (!IsValidProfileFile(file)) {
                        Console.WriteLine($"[ProfileManager] Ignored invalid or non-profile file '{name}.json'.");
                        return;
                    }

                    string json = File.ReadAllText(file);
                    var loaded = JsonSerializer.Deserialize<GaspProfile>(json);
                    if (loaded != null) {
                        CurrentProfile = loaded;
                        try {
                            File.WriteAllText(Path.Combine(_configDir, "active_profile.txt"), name);
                        } catch { }
                    }
                } catch (Exception ex) {
                    Console.WriteLine($"[ProfileManager] Error loading profile '{name}': {ex.Message}");
                }
            }
        }

        public bool ExportProfile(string profileName, string targetFilePath) {
            try {
                if (ReservedNonProfileNames.Contains(profileName)) return false;
                string sourceFile = Path.Combine(_configDir, $"{profileName}.json");
                if (!File.Exists(sourceFile)) {
                    if (string.Equals(profileName, CurrentProfile.ProfileName, StringComparison.OrdinalIgnoreCase)) {
                        SaveProfile(CurrentProfile);
                    } else {
                        return false;
                    }
                }
                string json = File.ReadAllText(sourceFile);
                File.WriteAllText(targetFilePath, json);
                return true;
            } catch {
                return false;
            }
        }

        public bool ImportProfile(string sourceFilePath, out string importedName) {
            importedName = "";
            try {
                if (!File.Exists(sourceFilePath)) return false;
                if (!IsValidProfileFile(sourceFilePath)) return false;
                string json = File.ReadAllText(sourceFilePath);
                var profile = JsonSerializer.Deserialize<GaspProfile>(json);
                if (profile == null) return false;

                string baseName = !string.IsNullOrWhiteSpace(profile.ProfileName) 
                    ? profile.ProfileName 
                    : Path.GetFileNameWithoutExtension(sourceFilePath);

                string safeName = string.Join("_", baseName.Split(Path.GetInvalidFileNameChars())).Trim();
                if (string.IsNullOrEmpty(safeName) || ReservedNonProfileNames.Contains(safeName)) {
                    safeName = "ImportedProfile";
                }

                profile.ProfileName = safeName;
                SaveProfile(profile);
                importedName = safeName;
                return true;
            } catch {
                return false;
            }
        }

        public bool DeleteProfile(string name) {
            try {
                if (string.Equals(name, "Default", StringComparison.OrdinalIgnoreCase) || ReservedNonProfileNames.Contains(name)) {
                    return false;
                }
                string file = Path.Combine(_configDir, $"{name}.json");
                if (File.Exists(file)) {
                    File.Delete(file);
                    if (string.Equals(CurrentProfile.ProfileName, name, StringComparison.OrdinalIgnoreCase)) {
                        LoadProfile("Default");
                    }
                    return true;
                }
                return false;
            } catch {
                return false;
            }
        }

        public bool DuplicateProfile(string sourceName, string newName) {
            try {
                if (string.IsNullOrWhiteSpace(newName) || ReservedNonProfileNames.Contains(newName)) {
                    return false;
                }

                string sourceFile = Path.Combine(_configDir, $"{sourceName}.json");
                GaspProfile sourceProfile;
                if (File.Exists(sourceFile)) {
                    string json = File.ReadAllText(sourceFile);
                    sourceProfile = JsonSerializer.Deserialize<GaspProfile>(json) ?? new GaspProfile();
                } else if (string.Equals(sourceName, CurrentProfile.ProfileName, StringComparison.OrdinalIgnoreCase)) {
                    sourceProfile = CurrentProfile;
                } else {
                    return false;
                }

                string safeNewName = string.Join("_", newName.Split(Path.GetInvalidFileNameChars())).Trim();
                if (string.IsNullOrEmpty(safeNewName)) return false;

                string clonedJson = JsonSerializer.Serialize(sourceProfile);
                var cloned = JsonSerializer.Deserialize<GaspProfile>(clonedJson) ?? new GaspProfile();
                cloned.ProfileName = safeNewName;
                SaveProfile(cloned);
                return true;
            } catch {
                return false;
            }
        }

        public string? ResolveAssetPath(string? inputPath) {
            if (string.IsNullOrWhiteSpace(inputPath)) return null;

            string trimmed = inputPath.Trim();
            if (trimmed.StartsWith("http://", StringComparison.OrdinalIgnoreCase) ||
                trimmed.StartsWith("https://", StringComparison.OrdinalIgnoreCase) ||
                trimmed.StartsWith("data:", StringComparison.OrdinalIgnoreCase)) {
                return null;
            }

            string assetsDir = Path.Combine(_configDir, "assets");
            if (!Directory.Exists(assetsDir)) {
                try {
                    Directory.CreateDirectory(assetsDir);
                } catch { }
            }

            string[] extensions = { "", ".jpg", ".jpeg", ".png", ".webp", ".gif", ".svg" };

            // 1. Direct path check (if absolute or relative to working directory)
            foreach (var ext in extensions) {
                string candidate = trimmed + ext;
                if (File.Exists(candidate)) {
                    return Path.GetFullPath(candidate);
                }
            }

            // Normalize path separators and remove leading .\ or ./ or / or \
            string clean = trimmed.Replace('/', '\\');
            if (clean.StartsWith(".\\")) {
                clean = clean.Substring(2);
            }
            clean = clean.TrimStart('\\');

            string subName = clean;
            if (clean.StartsWith("assets\\", StringComparison.OrdinalIgnoreCase)) {
                subName = clean.Substring(7).TrimStart('\\');
            }

            // 2. Check in ~/.gasp/assets/ (with priority: subName then clean)
            foreach (var ext in extensions) {
                string candidate = Path.Combine(assetsDir, subName + ext);
                if (File.Exists(candidate)) {
                    return Path.GetFullPath(candidate);
                }
            }
            foreach (var ext in extensions) {
                string candidate = Path.Combine(assetsDir, clean + ext);
                if (File.Exists(candidate)) {
                    return Path.GetFullPath(candidate);
                }
            }

            // 3. Check in ~/.gasp/
            foreach (var ext in extensions) {
                string candidate = Path.Combine(_configDir, clean + ext);
                if (File.Exists(candidate)) {
                    return Path.GetFullPath(candidate);
                }
            }

            // 4. Check in App BaseDirectory Web/Assets/ and development directories
            string[] assetDirs = {
                Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "Web", "Assets"),
                Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "..", "..", "..", "..", "src", "Web", "Assets"),
                Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "..", "..", "..", "src", "Web", "Assets")
            };
            foreach (var dir in assetDirs) {
                if (Directory.Exists(dir)) {
                    foreach (var ext in extensions) {
                        string candidate = Path.Combine(dir, subName + ext);
                        if (File.Exists(candidate)) {
                            return Path.GetFullPath(candidate);
                        }
                    }
                }
            }

            return null;
        }
    }
}
