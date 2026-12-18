using System;
using System.Diagnostics;
using System.IO;

namespace Gasp.Updates {
    /// <summary>
    /// Restarts the console after an update: starts a detached helper that waits for this process to exit
    /// (gasp holds a single-instance lock) and then launches the freshly installed binary, then asks the host to quit.
    /// </summary>
    public class AppRestartService {
        /// <summary>Set by the host (Program) to close the main window / exit cleanly.</summary>
        public Action? QuitAction { get; set; }

        /// <summary>Prefer the stable launcher symlink; the real binary path may have been swapped by the update.</summary>
        /// <summary>Replaces the default close-and-relaunch (used by gaspd). Returns null on success, else why not.</summary>
        public Func<string?>? CustomRestart { get; set; }

        public static string? ResolveExecutable(string launcherName = "gasp") {
            string launcher = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".local", "bin", launcherName);
            if (File.Exists(launcher)) {
                return launcher;
            }
            string? self = Environment.ProcessPath;
            if (!string.IsNullOrEmpty(self)) {
                const string deleted = " (deleted)";
                if (self.EndsWith(deleted, StringComparison.Ordinal)) {
                    self = self.Substring(0, self.Length - deleted.Length);
                }
                if (File.Exists(self)) {
                    return self;
                }
            }
            return null;
        }

        public static ProcessStartInfo BuildLauncher(int waitForPid, string executable) {
            var psi = new ProcessStartInfo("sh") {
                UseShellExecute = false,
                RedirectStandardInput = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                CreateNoWindow = true
            };
            psi.ArgumentList.Add("-c");
            // Wait for the old process to be gone (releases the instance lock), then start the new one fully detached.
            psi.ArgumentList.Add("while kill -0 \"$1\" 2>/dev/null; do sleep 0.3; done; if command -v setsid >/dev/null 2>&1; then exec setsid \"$2\" >/dev/null 2>&1 </dev/null; else exec \"$2\" >/dev/null 2>&1 </dev/null; fi");
            psi.ArgumentList.Add("gasp-restart");
            psi.ArgumentList.Add(waitForPid.ToString());
            psi.ArgumentList.Add(executable);
            return psi;
        }

        /// <returns>null on success, otherwise a message explaining why it couldn't restart.</returns>
        public string? Restart() {
            // The daemon has no window to close; it supplies its own way to restart.
            if (CustomRestart != null) return CustomRestart();
            string? exe = ResolveExecutable();
            if (exe == null) {
                return "Could not find the gasp executable to restart. Please start gasp again manually.";
            }
            try {
                var psi = BuildLauncher(Environment.ProcessId, exe);
                Process.Start(psi);
            } catch (Exception ex) {
                return "Could not start the restart helper: " + ex.Message;
            }
            if (QuitAction == null) {
                return "Restart helper started, but gasp could not close itself. Please close gasp manually.";
            }
            QuitAction();
            return null;
        }
    }
}
