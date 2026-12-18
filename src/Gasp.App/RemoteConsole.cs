using System;
using System.IO;
using System.Linq;
using System.Net;
using System.Threading.Tasks;
using Photino.NET;
using Gasp.Admin;
using Gasp.Configuration;

namespace Gasp.App {
    /// <summary>
    /// Opens the console for a daemon running elsewhere. This is only a window: the UI is served
    /// by the daemon itself (so it is identical to the local console), and no engine or
    /// single-instance lock is involved, which lets several remote windows be open at once.
    /// </summary>
    public static class RemoteConsole {
        public const string Usage = @"gasp - broadcast console

  gasp                                   open the console (runs its own engine)
  gasp connect <name|id>                 open a remote daemon's console in a window
  gasp connections                       list saved remote daemons
  gasp connections add <name> <address> <api-key>
  gasp connections trust <name|id> [fingerprint]   (pin a self-signed https certificate)
  gasp connections remove <name|id>
  gasp --version | --help";

        /// <summary>Handles `connect` / `connections`. Returns an exit code, or null if args are not for us.</summary>
        public static int? TryRun(string[] args, string gaspDir) {
            if (args.Length == 0) return null;
            var store = new ConnectionStore(gaspDir);
            switch (args[0]) {
                case "-h": case "--help": case "help": Console.WriteLine(Usage); return 0;
                case "--version": Console.WriteLine(typeof(RemoteConsole).Assembly.GetName().Version?.ToString(3) ?? "?"); return 0;
                case "connect": {
                    if (args.Length < 2) return Fail("Usage: gasp connect <name|id>");
                    string who = string.Join(' ', args.Skip(1));
                    var c = store.Find(who);
                    if (c == null) return Fail($"No saved connection '{who}'. See: gasp connections");
                    return OpenWindow(c);
                }
                case "connections": return Connections(args, store);
                default: return null;
            }
        }

        private static int Connections(string[] a, ConnectionStore store) {
            string sub = a.Length > 1 ? a[1] : "list";
            switch (sub) {
                case "list": {
                    var all = store.List();
                    if (all.Count == 0) { Console.WriteLine("No saved connections. Add one: gasp connections add <name> <address> <api-key>"); return 0; }
                    foreach (var c in all) Console.WriteLine($"{c.Id,-10}{c.Name,-24}{c.Url}{(c.IsLocal ? "  (this computer)" : "")}");
                    return 0;
                }
                case "add": {
                    if (a.Length < 5) return Fail("Usage: gasp connections add <name> <address> <api-key>");
                    try {
                        var c = store.Save(new RemoteConnection { Name = a[2], Url = a[3], Key = a[4] });
                        Console.WriteLine($"Saved '{c.Name}' ({c.Url}).");
                        var r = ConnectionStore.TestAsync(c).GetAwaiter().GetResult();
                        Console.WriteLine(r.KeyAccepted ? $"Connected to gasp {r.DaemonVersion} as key '{r.KeyName}'." : "Warning: " + r.Message);
                        if (r.CertUntrusted && r.CertFingerprint != null)
                            Console.WriteLine($"Certificate SHA-256: {ConnectionStore.FormatFingerprint(r.CertFingerprint)}\nIf that matches your daemon, trust it with:  gasp connections trust {c.Name}");
                        if (ConnectionStore.IsPlainHttpOverNetwork(c)) Console.WriteLine("Note: plain HTTP over a network - the key can be sniffed. Prefer https.");
                        return 0;
                    } catch (Exception ex) { return Fail(ex.Message); }
                }
                case "trust": {
                    if (a.Length < 3) return Fail("Usage: gasp connections trust <name|id> [fingerprint]");
                    string who = a[2];
                    var c = store.Find(who);
                    if (c == null) return Fail($"No saved connection '{who}'.");
                    var r = ConnectionStore.TestAsync(new RemoteConnection { Url = c.Url, Key = c.Key }).GetAwaiter().GetResult();
                    if (r.CertFingerprint == null) return Fail(r.Reachable ? "That address is not using TLS, so there is no certificate to trust." : r.Message);
                    string seen = ConnectionStore.FormatFingerprint(r.CertFingerprint);
                    string? expect = a.Length > 3 ? ConnectionStore.NormalizeFingerprint(a[3]) : null;
                    if (expect != null) {
                        if (expect != r.CertFingerprint) return Fail($"Fingerprint mismatch. The daemon presented {seen}.");
                    } else {
                        Console.WriteLine($"{c.Url} presents certificate SHA-256:\n  {seen}\nCompare it with the daemon's certificate. Trust it? [y/N] ");
                        if (!string.Equals(Console.ReadLine()?.Trim(), "y", StringComparison.OrdinalIgnoreCase)) return Fail("Not trusted.");
                    }
                    c.TrustedCertSha256 = r.CertFingerprint;
                    store.Save(c);
                    return Report($"Trusted. '{c.Name}' will now only connect while the daemon presents that certificate.");
                }
                case "remove": {
                    if (a.Length < 3) return Fail("Usage: gasp connections remove <name|id>");
                    string who = string.Join(' ', a.Skip(2));
                    return store.Remove(who) ? Report($"Removed '{who}'.") : Fail($"No saved connection '{who}'.");
                }
                default: return Fail("Usage: gasp connections [list|add|remove]");
            }
        }

        /// <summary>
        /// If a daemon already owns this machine's engine, open its console instead of just exiting.
        /// The console and daemon share one user, so the console can mint its own key for it.
        /// </summary>
        public static bool TryAttachToLocalDaemon(string gaspDir) {
            var admin = AdminSettings.Load(gaspDir);
            if (!admin.Enabled) return false;
            string host = admin.Bind is "0.0.0.0" or "::" or "" ? "127.0.0.1" : admin.Bind;
            string url = $"{(admin.UsesTls ? "https" : "http")}://{host}:{admin.Port}";
            var store = new ConnectionStore(gaspDir);
            var conn = store.List().FirstOrDefault(c => c.IsLocal && c.Url == url);
            if (conn != null && !ConnectionStore.TestAsync(conn).GetAwaiter().GetResult().KeyAccepted) conn = null;
            if (conn == null) {
                // The daemon reads api_keys.json on every check, so a fresh key works immediately.
                var keys = new ApiKeyStore(gaspDir);
                string name = "gasp console (this computer)";
                keys.Revoke(name);
                var (_, key) = keys.Create(name);
                var old = store.List().FirstOrDefault(c => c.IsLocal);
                conn = store.Save(new RemoteConnection { Id = old?.Id ?? "", Name = "This computer (daemon)", Url = url, Key = key, IsLocal = true });
                if (!ConnectionStore.TestAsync(conn).GetAwaiter().GetResult().KeyAccepted) return false;
            }
            Console.WriteLine($"[gasp] gaspd is already running here; opening its console ({url}).");
            OpenWindow(conn);
            return true;
        }

        public static int OpenWindow(RemoteConnection c) {
            string icon = Path.Combine(AppContext.BaseDirectory, "app.png");
            var win = new PhotinoWindow()
                .SetTitle($"gasp Console - {c.Name} (remote)")
                .SetSize(1440, 900)
                .SetMinSize(900, 600)
                .SetLogVerbosity(0)
                .SetUseOsDefaultLocation(true);
            if (File.Exists(icon)) win.SetIconFile(icon);
            // Links the daemon's UI asks to open belong in this machine's browser.
            var windowStore = new ConnectionStore(GaspServiceRegistration.EnsureUserDataDirectories());
            win.RegisterWebMessageReceivedHandler((_, message) => HandleWebMessage(message, windowStore));

            var test = ConnectionStore.TestAsync(c).GetAwaiter().GetResult();
            // The window cannot do certificate pinning itself. We just verified the daemon presents the
            // pinned certificate, so only then let this one window accept it.
            if (test.KeyAccepted && !string.IsNullOrEmpty(c.TrustedCertSha256) && c.Url.StartsWith("https://"))
                win.SetIgnoreCertificateErrorsEnabled(true);
            if (test.KeyAccepted) win.Load(new Uri(ConnectionStore.LoginUrl(c)));
            else win.LoadRawString(ErrorPage(c, test.Message));
            win.WaitForClose();
            return 0;
        }

        /// <summary>
        /// Messages the daemon's UI can send to the window that shows it. Deliberately narrow: only http(s)
        /// links, and only ids of connections already saved on THIS machine, so a page can never make this
        /// computer run anything else.
        /// </summary>
        public static void HandleWebMessage(string? message, ConnectionStore store) {
            if (message == null) return;
            const string open = "gasp-open:", connect = "gasp-connect:";
            if (message.StartsWith(open, StringComparison.Ordinal)) {
                if (!Uri.TryCreate(message.Substring(open.Length), UriKind.Absolute, out var u) || (u.Scheme != "http" && u.Scheme != "https")) return;
                try {
                    var psi = new System.Diagnostics.ProcessStartInfo("xdg-open") { UseShellExecute = false };
                    psi.ArgumentList.Add(u.AbsoluteUri);
                    System.Diagnostics.Process.Start(psi);
                } catch { }
            } else if (message.StartsWith(connect, StringComparison.Ordinal)) {
                string id = message.Substring(connect.Length);
                if (id.Length is 0 or > 16 || !id.All(Uri.IsHexDigit)) return;
                var c = store.Find(id);
                if (c != null) RemoteConsoleLauncher.Open(c);
            }
        }

        private static string ErrorPage(RemoteConnection c, string message) => $@"<!DOCTYPE html><html><body style='background:#121212;color:#ddd;font-family:sans-serif;display:grid;place-items:center;height:100vh;margin:0'>
<div style='max-width:460px'><h2 style='margin:0 0 6px'>Can&#39;t reach {WebUtility.HtmlEncode(c.Name)}</h2>
<p style='color:#aaa'>{WebUtility.HtmlEncode(c.Url)}</p><p style='color:#ff7a7a'>{WebUtility.HtmlEncode(message)}</p>
<p style='color:#888;font-size:13px'>Check that gaspd is running with the remote console enabled (<code>gaspd admin status</code>), that the address is reachable, and that the key is still valid (<code>gaspd key list</code>). Then close this window and open the connection again.</p></div></body></html>";

        private static int Fail(string m) { Console.Error.WriteLine(m); return 1; }
        private static int Report(string m) { Console.WriteLine(m); return 0; }
    }
}
