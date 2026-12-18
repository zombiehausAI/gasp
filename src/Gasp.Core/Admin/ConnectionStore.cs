using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace Gasp.Admin {
    /// <summary>A daemon this console can manage remotely.</summary>
    public sealed class RemoteConnection {
        public string Id { get; set; } = "";
        public string Name { get; set; } = "";
        /// <summary>Base address of the daemon's remote console, e.g. https://studio.lan:9697</summary>
        public string Url { get; set; } = "";
        /// <summary>The API key. Must be kept (it is sent on every connect); the file is user-only (0600).</summary>
        public string Key { get; set; } = "";
        public bool IsLocal { get; set; }
        /// <summary>
        /// SHA-256 of a certificate the user chose to trust for this daemon (self-signed LAN certs).
        /// The connection then only proceeds while the daemon still presents exactly that certificate.
        /// </summary>
        public string? TrustedCertSha256 { get; set; }
    }

    /// <param name="CertUntrusted">The address speaks TLS but its certificate is not trusted; <paramref name="CertFingerprint"/> is what it presented.</param>
    public sealed record ConnectionTestResult(bool Reachable, bool KeyAccepted, string Message, string? KeyName = null,
                                              string? DaemonVersion = null, bool CertUntrusted = false, string? CertFingerprint = null);

    /// <summary>The list of remote daemons (~/.gasp/connections.json). Any number can be kept at once.</summary>
    public sealed class ConnectionStore {
        private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };
        private readonly object _lock = new();
        private readonly string _path;

        public ConnectionStore(string dataDir) { _path = Path.Combine(dataDir, "connections.json"); }

        public IReadOnlyList<RemoteConnection> List() { lock (_lock) return Read().Select(Clone).ToList(); }

        public RemoteConnection? Find(string idOrName) {
            lock (_lock) {
                var all = Read();
                var c = all.FirstOrDefault(x => string.Equals(x.Id, idOrName, StringComparison.OrdinalIgnoreCase))
                     ?? all.FirstOrDefault(x => string.Equals(x.Name, idOrName, StringComparison.OrdinalIgnoreCase));
                return c == null ? null : Clone(c);
            }
        }

        /// <summary>Adds a connection, or updates the one with the same id.</summary>
        public RemoteConnection Save(RemoteConnection c) {
            c.Name = (c.Name ?? "").Trim();
            c.Key = (c.Key ?? "").Trim();
            if (c.Name.Length == 0) throw new ArgumentException("Give the connection a name.");
            if (c.Key.Length == 0) throw new ArgumentException("Enter the API key.");
            c.Url = NormalizeUrl(c.Url);
            lock (_lock) {
                var all = Read();
                if (all.Any(x => x.Id != c.Id && string.Equals(x.Name, c.Name, StringComparison.OrdinalIgnoreCase)))
                    throw new InvalidOperationException($"There is already a connection named '{c.Name}'.");
                var existing = string.IsNullOrEmpty(c.Id) ? null : all.FirstOrDefault(x => x.Id == c.Id);
                if (existing == null) {
                    c.Id = Convert.ToHexString(RandomNumberGenerator.GetBytes(4)).ToLowerInvariant();
                    all.Add(Clone(c));
                } else {
                    // A trusted certificate belongs to one address: judge that before the address is overwritten.
                    bool sameAddress = string.Equals(existing.Url, c.Url, StringComparison.OrdinalIgnoreCase);
                    existing.Name = c.Name; existing.Url = c.Url; existing.Key = c.Key; existing.IsLocal = c.IsLocal;
                    existing.TrustedCertSha256 = sameAddress ? c.TrustedCertSha256 : null;
                }
                Write(all);
                return Clone(c);
            }
        }

        public bool Remove(string idOrName) {
            lock (_lock) {
                var all = Read();
                int n = all.RemoveAll(x =>
                    string.Equals(x.Id, idOrName, StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(x.Name, idOrName, StringComparison.OrdinalIgnoreCase));
                if (n > 0) Write(all);
                return n > 0;
            }
        }

        /// <summary>Accepts "host", "host:port" or a full URL; returns scheme://host:port with no path.</summary>
        public static string NormalizeUrl(string? raw) {
            raw = (raw ?? "").Trim();
            if (raw.Length == 0) throw new ArgumentException("Enter the daemon's address.");
            if (!raw.Contains("://")) raw = "http://" + raw;
            if (!Uri.TryCreate(raw, UriKind.Absolute, out var u) || (u.Scheme != "http" && u.Scheme != "https") || string.IsNullOrEmpty(u.Host))
                throw new ArgumentException($"'{raw}' is not a valid http(s) address.");
            string authority = raw.Substring(raw.IndexOf("://", StringComparison.Ordinal) + 3).Split('/', '?', '#')[0];
            bool hasPort = authority.StartsWith('[') ? authority.Contains("]:") : authority.Contains(':');
            int port = hasPort ? u.Port : AdminSettings.DefaultPort;
            return $"{u.Scheme}://{u.Host}:{port}";
        }

        /// <summary>The address the remote window opens: it signs in with the key, then lands on the console.</summary>
        public static string LoginUrl(RemoteConnection c) => $"{c.Url}/_gasp/login?key={Uri.EscapeDataString(c.Key)}";

        public static bool IsPlainHttpOverNetwork(RemoteConnection c) {
            if (!Uri.TryCreate(c.Url, UriKind.Absolute, out var u)) return false;
            return u.Scheme == "http" && !(u.IsLoopback || u.Host == "localhost");
        }

        /// <summary>"AB:CD:…" form of a SHA-256 fingerprint, for showing to people.</summary>
        public static string FormatFingerprint(string hex) =>
            string.Join(':', Enumerable.Range(0, hex.Length / 2).Select(i => hex.Substring(i * 2, 2))).ToUpperInvariant();

        /// <summary>Accepts "AB:CD:…", "abcd…" or spaced forms.</summary>
        public static string NormalizeFingerprint(string? fp) =>
            new string((fp ?? "").Where(Uri.IsHexDigit).ToArray()).ToLowerInvariant();

        /// <summary>
        /// Checks the daemon is reachable and the key is accepted, without opening the UI. A certificate
        /// that is not publicly trusted is accepted only if it matches the pinned
        /// <see cref="RemoteConnection.TrustedCertSha256"/>.
        /// </summary>
        public static async Task<ConnectionTestResult> TestAsync(RemoteConnection c, CancellationToken ct = default) {
            string? seen = null;
            string pinned = NormalizeFingerprint(c.TrustedCertSha256);
            try {
                using var handler = new HttpClientHandler {
                    ServerCertificateCustomValidationCallback = (_, cert, _, errors) => {
                        if (cert != null) seen = Convert.ToHexString(cert.GetCertHash(System.Security.Cryptography.HashAlgorithmName.SHA256)).ToLowerInvariant();
                        if (errors == System.Net.Security.SslPolicyErrors.None) return true;
                        return pinned.Length > 0 && seen == pinned;
                    }
                };
                using var http = new HttpClient(handler) { Timeout = TimeSpan.FromSeconds(6) };
                http.DefaultRequestHeaders.Add("X-Gasp-Key", c.Key);
                using var res = await http.GetAsync($"{c.Url}/_gasp/whoami", ct);
                if (res.StatusCode == System.Net.HttpStatusCode.Unauthorized)
                    return new(true, false, "The daemon is reachable, but it did not accept that API key.", CertFingerprint: seen);
                if (!res.IsSuccessStatusCode)
                    return new(false, false, $"The address answered {(int)res.StatusCode}, which does not look like a gasp daemon.");
                using var doc = JsonDocument.Parse(await res.Content.ReadAsStringAsync(ct));
                var root = doc.RootElement;
                if (!root.TryGetProperty("gasp", out _))
                    return new(false, false, "That address answered, but it is not a gasp daemon.");
                return new(true, true, "Connected.",
                    root.TryGetProperty("key", out var k) ? k.GetString() : null,
                    root.TryGetProperty("version", out var v) ? v.GetString() : null,
                    CertFingerprint: seen);
            } catch (TaskCanceledException) {
                return new(false, false, "Timed out. Check the address, that the daemon is running, and that the port is reachable.");
            } catch (HttpRequestException ex) when (IsCertError(ex)) {
                string msg = pinned.Length > 0
                    ? "The daemon's certificate is not the one you trusted. It may have been replaced, or someone may be intercepting the connection."
                    : "The daemon's certificate is not trusted (it is probably self-signed).";
                return new(true, false, msg, CertUntrusted: true, CertFingerprint: seen);
            } catch (HttpRequestException ex) {
                return new(false, false, "Could not connect: " + (ex.InnerException?.Message ?? ex.Message));
            } catch (Exception ex) {
                return new(false, false, ex.Message);
            }
        }

        private static bool IsCertError(Exception ex) {
            for (var e = ex; e != null; e = e.InnerException)
                if (e is System.Security.Authentication.AuthenticationException) return true;
            return false;
        }

        private List<RemoteConnection> Read() {
            try {
                if (File.Exists(_path))
                    return JsonSerializer.Deserialize<List<RemoteConnection>>(File.ReadAllText(_path)) ?? new();
            } catch { }
            return new();
        }

        private void Write(List<RemoteConnection> all) {
            string tmp = _path + ".tmp";
            File.WriteAllText(tmp, JsonSerializer.Serialize(all, Json));
            try { File.SetUnixFileMode(tmp, UnixFileMode.UserRead | UnixFileMode.UserWrite); } catch { }
            File.Move(tmp, _path, overwrite: true);
        }

        private static RemoteConnection Clone(RemoteConnection c) =>
            new() { Id = c.Id, Name = c.Name, Url = c.Url, Key = c.Key, IsLocal = c.IsLocal, TrustedCertSha256 = c.TrustedCertSha256 };
    }

    /// <summary>Opens a connection in its own window by starting `gasp connect &lt;id&gt;` as a separate process.</summary>
    public static class RemoteConsoleLauncher {
        /// <returns>null on success, otherwise why it could not open.</returns>
        public static string? Open(RemoteConnection c) {
            string? exe = Gasp.Updates.AppRestartService.ResolveExecutable();
            if (exe == null) return "Could not find the gasp executable to open a window.";
            try {
                var psi = new ProcessStartInfo(exe) { UseShellExecute = false };
                psi.ArgumentList.Add("connect");
                psi.ArgumentList.Add(c.Id);
                Process.Start(psi);
                return null;
            } catch (Exception ex) {
                return "Could not open a window: " + ex.Message;
            }
        }
    }
}
