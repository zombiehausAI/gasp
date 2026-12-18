using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;

using System.Text.Json;

namespace Gasp.Admin {
    public sealed class ApiKeyEntry {
        public string Id { get; set; } = "";
        public string Name { get; set; } = "";
        /// <summary>Lower-case hex SHA-256 of the key. The key itself is never stored.</summary>
        public string Hash { get; set; } = "";
        public DateTime CreatedUtc { get; set; }
        public DateTime? LastUsedUtc { get; set; }
    }

    /// <summary>
    /// Admin API keys for a daemon (~/.gasp/api_keys.json). Keys are random 256-bit values,
    /// shown once at creation and stored only as a SHA-256 hash. Any number can exist at once.
    /// </summary>
    public sealed class ApiKeyStore {
        public const string KeyPrefix = "gasp_";
        private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };
        private readonly object _lock = new();
        private readonly string _path;
        private List<ApiKeyEntry> _keys = new();
        private DateTime _lastWrite = DateTime.MinValue;

        public ApiKeyStore(string dataDir) {
            _path = Path.Combine(dataDir, "api_keys.json");
            Load();
        }

        public static string Hash(string key) =>
            Convert.ToHexString(SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(key))).ToLowerInvariant();

        public IReadOnlyList<ApiKeyEntry> List() {
            lock (_lock) { Load(); return _keys.Select(Clone).ToList(); }
        }

        /// <summary>Creates a key and returns it. This is the only time the plain key exists.</summary>
        public (ApiKeyEntry Entry, string Key) Create(string name) {
            name = (name ?? "").Trim();
            if (name.Length == 0) throw new ArgumentException("A key needs a name.", nameof(name));
            lock (_lock) {
                Load();
                if (_keys.Any(k => string.Equals(k.Name, name, StringComparison.OrdinalIgnoreCase)))
                    throw new InvalidOperationException($"A key named '{name}' already exists.");
                string key = KeyPrefix + Base64Url(RandomNumberGenerator.GetBytes(32));
                var entry = new ApiKeyEntry {
                    Id = Convert.ToHexString(RandomNumberGenerator.GetBytes(4)).ToLowerInvariant(),
                    Name = name,
                    Hash = Hash(key),
                    CreatedUtc = DateTime.UtcNow
                };
                _keys.Add(entry);
                Save();
                return (Clone(entry), key);
            }
        }

        /// <summary>Revokes by id or name. Returns false when nothing matched.</summary>
        public bool Revoke(string idOrName) {
            lock (_lock) {
                Load();
                int n = _keys.RemoveAll(k =>
                    string.Equals(k.Id, idOrName, StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(k.Name, idOrName, StringComparison.OrdinalIgnoreCase));
                if (n > 0) Save();
                return n > 0;
            }
        }

        public bool HasKeys { get { lock (_lock) { Load(); return _keys.Count > 0; } } }

        /// <summary>Checks a presented key in constant time against every stored hash.</summary>
        public ApiKeyEntry? Validate(string? presented) {
            if (string.IsNullOrEmpty(presented) || !presented.StartsWith(KeyPrefix, StringComparison.Ordinal) || presented.Length > 200)
                return null;
            byte[] want = System.Text.Encoding.ASCII.GetBytes(Hash(presented));
            lock (_lock) {
                Load();
                ApiKeyEntry? hit = null;
                foreach (var k in _keys) {
                    if (CryptographicOperations.FixedTimeEquals(want, System.Text.Encoding.ASCII.GetBytes(k.Hash))) hit = k;
                }
                if (hit == null) return null;
                // Record usage at most once a minute so a busy UI doesn't rewrite the file constantly.
                if (hit.LastUsedUtc == null || (DateTime.UtcNow - hit.LastUsedUtc.Value).TotalSeconds > 60) {
                    hit.LastUsedUtc = DateTime.UtcNow;
                    try { Save(); } catch { }
                }
                return Clone(hit);
            }
        }

        private void Load() {
            try {
                if (!File.Exists(_path)) { _keys = new(); return; }
                var stamp = File.GetLastWriteTimeUtc(_path);
                if (stamp == _lastWrite) return;   // unchanged since we last read or wrote it
                _keys = JsonSerializer.Deserialize<List<ApiKeyEntry>>(File.ReadAllText(_path)) ?? new();
                _lastWrite = stamp;
            } catch { _keys = new(); }
        }

        private void Save() {
            string tmp = _path + ".tmp";
            File.WriteAllText(tmp, JsonSerializer.Serialize(_keys, Json));
            try { File.SetUnixFileMode(tmp, UnixFileMode.UserRead | UnixFileMode.UserWrite); } catch { }
            File.Move(tmp, _path, overwrite: true);
            _lastWrite = File.GetLastWriteTimeUtc(_path);
        }

        private static ApiKeyEntry Clone(ApiKeyEntry e) => new() {
            Id = e.Id, Name = e.Name, Hash = e.Hash, CreatedUtc = e.CreatedUtc, LastUsedUtc = e.LastUsedUtc
        };

        private static string Base64Url(byte[] b) =>
            Convert.ToBase64String(b).TrimEnd('=').Replace('+', '-').Replace('/', '_');
    }
}
