using System;
using System.IO;
using System.Text.Json;

namespace Gasp.Admin {
    /// <summary>
    /// Whether and where a daemon exposes its remote console (~/.gasp/admin.json).
    /// Off by default; loopback-only by default once enabled.
    /// </summary>
    public sealed class AdminSettings {
        public const int DefaultPort = 9697;
        private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

        public bool Enabled { get; set; }
        public string Bind { get; set; } = "127.0.0.1";
        public int Port { get; set; } = DefaultPort;
        public string? CertPath { get; set; }
        public string? CertPassword { get; set; }

        public bool UsesTls => !string.IsNullOrWhiteSpace(CertPath);
        public bool IsLoopbackOnly => Bind is "127.0.0.1" or "::1" or "localhost";

        public static string PathFor(string dataDir) => System.IO.Path.Combine(dataDir, "admin.json");

        public static AdminSettings Load(string dataDir) {
            try {
                string p = PathFor(dataDir);
                if (File.Exists(p))
                    return JsonSerializer.Deserialize<AdminSettings>(File.ReadAllText(p)) ?? new AdminSettings();
            } catch { }
            return new AdminSettings();
        }

        public void Save(string dataDir) {
            string p = PathFor(dataDir), tmp = p + ".tmp";
            File.WriteAllText(tmp, JsonSerializer.Serialize(this, Json));
            try { File.SetUnixFileMode(tmp, UnixFileMode.UserRead | UnixFileMode.UserWrite); } catch { }
            File.Move(tmp, p, overwrite: true);
        }
    }

    /// <summary>
    /// Tells the shared console UI where it is running. A daemon-hosted console is a remote
    /// window onto an engine that must outlive it, so closing the window must not stop anything.
    /// </summary>
    public sealed class ConsoleHostInfo {
        public bool IsDaemonHosted { get; init; }
    }
}
