using System;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Gasp.Linux;

namespace Gasp.Audio {
    /// <summary>
    /// Gasp's private Python environment (~/.gasp/engines/venv) for local voice engines (Kokoro, Piper).
    /// Lives entirely in the user's folder, so no root and no system-wide pip installs are needed.
    /// </summary>
    public static class PythonVenv {
        private static readonly ConcurrentDictionary<string, (bool Ok, DateTime At)> _moduleCache = new();
        private static readonly TimeSpan NegativeCacheTtl = TimeSpan.FromSeconds(10);

        public static string VenvDir => Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".gasp", "engines", "venv");

        public static string VenvPython => Path.Combine(VenvDir, "bin", "python");

        public static string VenvBin(string name) => Path.Combine(VenvDir, "bin", name);

        public static string? FindSystemPython() =>
            LinuxAudioBackend.FindTool("python3") ?? LinuxAudioBackend.FindTool("python");

        /// <summary>The venv interpreter if it exists, otherwise a system python3/python, otherwise null.</summary>
        public static string? FindPython() => File.Exists(VenvPython) ? VenvPython : FindSystemPython();

        /// <summary>True if every named module imports with the interpreter returned by <see cref="FindPython"/>.</summary>
        public static bool HasModules(params string[] modules) {
            string? py = FindPython();
            if (py == null) {
                return false;
            }
            string key = py + "|" + string.Join(",", modules);
            if (_moduleCache.TryGetValue(key, out var cached) && (cached.Ok || DateTime.UtcNow - cached.At < NegativeCacheTtl)) {
                return cached.Ok;
            }
            bool ok = false;
            try {
                var psi = new ProcessStartInfo(py) {
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true
                };
                psi.ArgumentList.Add("-c");
                psi.ArgumentList.Add("import " + string.Join(", ", modules));
                using var p = Process.Start(psi);
                if (p != null) {
                    p.StandardOutput.ReadToEnd();
                    p.StandardError.ReadToEnd();
                    ok = p.WaitForExit(20000) && p.ExitCode == 0;
                }
            } catch { }
            // Negatives are cached only briefly (and cleared after an install) so UI re-renders don't keep spawning python.
            _moduleCache[key] = (ok, DateTime.UtcNow);
            return ok;
        }

        public static void InvalidateCache() => _moduleCache.Clear();

        /// <summary>Creates the venv if needed and pip-installs the packages, reporting output lines as status.</summary>
        public static async Task<(bool Success, string Message)> InstallAsync(
            string[] packages, Action<string>? status = null, CancellationToken ct = default) {
            string? sys = FindSystemPython();
            if (sys == null) {
                return (false, "Python 3 was not found. Install it with your package manager (for example: sudo zypper install python3).");
            }

            try {
                if (!File.Exists(VenvPython)) {
                    status?.Invoke("Creating Python environment...");
                    Directory.CreateDirectory(Path.GetDirectoryName(VenvDir)!);
                    var venv = await RunAsync(sys, new[] { "-m", "venv", VenvDir }, null, ct);
                    if (!venv.Ok || !File.Exists(VenvPython)) {
                        return (false, "Could not create a Python environment. On Debian/Ubuntu install python3-venv. Details: " + Tail(venv.Output));
                    }
                }

                status?.Invoke("Installing " + string.Join(", ", packages) + "...");
                var args = new System.Collections.Generic.List<string> { "-m", "pip", "install", "--disable-pip-version-check" };
                args.AddRange(packages);
                var pip = await RunAsync(VenvPython, args.ToArray(), line => {
                    if (!string.IsNullOrWhiteSpace(line)) {
                        status?.Invoke(line.Length > 90 ? line.Substring(0, 90) + "…" : line);
                    }
                }, ct);
                InvalidateCache();
                return pip.Ok
                    ? (true, "Installed.")
                    : (false, "pip install failed: " + Tail(pip.Output));
            } catch (OperationCanceledException) {
                return (false, "Cancelled.");
            } catch (Exception ex) {
                return (false, ex.Message);
            }
        }

        private static string Tail(string output, int lines = 4) {
            var all = output.Split('\n', StringSplitOptions.RemoveEmptyEntries);
            return string.Join(" | ", all[Math.Max(0, all.Length - lines)..]).Trim();
        }

        private static async Task<(bool Ok, string Output)> RunAsync(
            string exe, string[] args, Action<string>? onLine, CancellationToken ct) {
            var psi = new ProcessStartInfo(exe) {
                UseShellExecute = false,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                CreateNoWindow = true
            };
            foreach (var a in args) {
                psi.ArgumentList.Add(a);
            }
            using var p = Process.Start(psi) ?? throw new InvalidOperationException("Could not start " + exe);
            var sb = new System.Text.StringBuilder();
            void Handle(string? line) {
                if (line == null) return;
                lock (sb) sb.AppendLine(line);
                onLine?.Invoke(line);
            }
            p.OutputDataReceived += (_, e) => Handle(e.Data);
            p.ErrorDataReceived += (_, e) => Handle(e.Data);
            p.BeginOutputReadLine();
            p.BeginErrorReadLine();
            await p.WaitForExitAsync(ct);
            return (p.ExitCode == 0, sb.ToString());
        }
    }
}
