using Gasp.Admin;

namespace Gasp.Daemon.Admin {
    /// <summary>`gaspd key …` and `gaspd admin …`: set up remote management from the machine itself.</summary>
    public static class AdminCli {
        public const string Usage = @"gaspd - gasp headless daemon

Usage:
  gaspd                              run the daemon
  gaspd key add <name>               create an API key (shown once)
  gaspd key list                     list keys
  gaspd key revoke <name|id>         revoke a key
  gaspd admin status                 show remote-console settings
  gaspd admin enable [--bind ADDR] [--port N]
                                     turn on the remote console (default 127.0.0.1:9697;
                                     use --bind 0.0.0.0 to accept other machines)
  gaspd admin disable                turn the remote console off
  gaspd admin tls --cert FILE.pfx [--password PW]
                                     serve the remote console over HTTPS
  gaspd admin tls --off              go back to plain HTTP
Restart the daemon after changing admin settings.";

        /// <summary>Returns an exit code if the arguments were a CLI command, null to run the daemon.</summary>
        public static int? TryRun(string[] args, string dataDir) {
            if (args.Length == 0) return null;
            switch (args[0]) {
                case "-h": case "--help": case "help": Console.WriteLine(Usage); return 0;
                case "--version": Console.WriteLine(typeof(AdminCli).Assembly.GetName().Version?.ToString(3) ?? "?"); return 0;
                case "key": return Key(args, dataDir);
                case "admin": return Admin(args, dataDir);
                default: return null;
            }
        }

        private static int Key(string[] a, string dir) {
            var store = new ApiKeyStore(dir);
            string sub = a.Length > 1 ? a[1] : "";
            switch (sub) {
                case "add": {
                    if (a.Length < 3) return Fail("Usage: gaspd key add <name>");
                    try {
                        var (e, key) = store.Create(string.Join(' ', a.Skip(2)));
                        Console.WriteLine($"Created key '{e.Name}' (id {e.Id}). Copy it now - it cannot be shown again:\n\n  {key}\n");
                        var s = AdminSettings.Load(dir);
                        if (!s.Enabled) Console.WriteLine("The remote console is currently OFF. Turn it on with:  gaspd admin enable --bind 0.0.0.0");
                        return 0;
                    } catch (Exception ex) { return Fail(ex.Message); }
                }
                case "list": {
                    var keys = store.List();
                    if (keys.Count == 0) { Console.WriteLine("No API keys. Create one with:  gaspd key add <name>"); return 0; }
                    Console.WriteLine($"{"ID",-10}{"NAME",-30}{"CREATED",-22}LAST USED");
                    foreach (var k in keys)
                        Console.WriteLine($"{k.Id,-10}{k.Name,-30}{k.CreatedUtc.ToLocalTime().ToString("yyyy-MM-dd HH:mm"),-22}{(k.LastUsedUtc?.ToLocalTime().ToString("yyyy-MM-dd HH:mm") ?? "never")}");
                    return 0;
                }
                case "revoke": {
                    if (a.Length < 3) return Fail("Usage: gaspd key revoke <name|id>");
                    string who = string.Join(' ', a.Skip(2));
                    if (!store.Revoke(who)) return Fail($"No key matches '{who}'.");
                    Console.WriteLine($"Revoked '{who}'. Windows already open keep working until they reconnect.");
                    return 0;
                }
                default: return Fail("Usage: gaspd key add|list|revoke");
            }
        }

        private static int Admin(string[] a, string dir) {
            var s = AdminSettings.Load(dir);
            string sub = a.Length > 1 ? a[1] : "status";
            switch (sub) {
                case "status": Describe(s, new ApiKeyStore(dir).List().Count); return 0;
                case "enable": {
                    for (int i = 2; i < a.Length; i++) {
                        if (a[i] == "--bind" && i + 1 < a.Length) s.Bind = a[++i];
                        else if (a[i] == "--port" && i + 1 < a.Length && int.TryParse(a[++i], out int p) && p is > 0 and < 65536) s.Port = p;
                        else return Fail($"Unrecognised option '{a[i]}'.");
                    }
                    s.Enabled = true; s.Save(dir);
                    Describe(s, new ApiKeyStore(dir).List().Count);
                    if (!s.IsLoopbackOnly && !s.UsesTls)
                        Console.WriteLine("\nNote: this is plain HTTP on a network address. Keys can be read by anyone who can sniff the network.\nUse 'gaspd admin tls --cert FILE.pfx' for HTTPS, or keep it on a trusted LAN/VPN.");
                    return 0;
                }
                case "disable": s.Enabled = false; s.Save(dir); Console.WriteLine("Remote console disabled."); return 0;
                case "tls": {
                    if (a.Contains("--off")) { s.CertPath = null; s.CertPassword = null; s.Save(dir); Console.WriteLine("TLS off."); return 0; }
                    int ci = Array.IndexOf(a, "--cert");
                    if (ci < 0 || ci + 1 >= a.Length) return Fail("Usage: gaspd admin tls --cert FILE.pfx [--password PW]");
                    string cert = Path.GetFullPath(a[ci + 1]);
                    if (!File.Exists(cert)) return Fail($"Certificate not found: {cert}");
                    int pi = Array.IndexOf(a, "--password");
                    s.CertPath = cert; s.CertPassword = pi >= 0 && pi + 1 < a.Length ? a[pi + 1] : null;
                    s.Save(dir); Console.WriteLine($"TLS certificate set: {cert}");
                    return 0;
                }
                default: return Fail("Usage: gaspd admin status|enable|disable|tls");
            }
        }

        private static void Describe(AdminSettings s, int keyCount) {
            Console.WriteLine($"Remote console: {(s.Enabled ? "ENABLED" : "disabled")}");
            Console.WriteLine($"  Address : {(s.UsesTls ? "https" : "http")}://{s.Bind}:{s.Port}/");
            Console.WriteLine($"  TLS     : {(s.UsesTls ? s.CertPath : "off")}");
            Console.WriteLine($"  API keys: {keyCount}");
            if (s.Enabled && keyCount == 0) Console.WriteLine("  (no keys yet - nobody can connect. Create one: gaspd key add <name>)");
        }

        private static int Fail(string m) { Console.Error.WriteLine(m); return 1; }
    }
}
