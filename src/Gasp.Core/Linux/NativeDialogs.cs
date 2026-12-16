using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;

namespace Gasp.Linux {
    internal static class DialogRunner {
        public static string? Which(string tool) => LinuxAudioBackend.FindTool(tool);

        public static (int Code, string Output) Run(string exe, IEnumerable<string> args) {
            try {
                var psi = new ProcessStartInfo {
                    FileName = exe,
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true
                };
                foreach (var a in args) psi.ArgumentList.Add(a);
                using var p = Process.Start(psi);
                if (p == null) return (-1, string.Empty);
                string output = p.StandardOutput.ReadToEnd();
                p.WaitForExit();
                return (p.ExitCode, output.TrimEnd('\n', '\r'));
            } catch {
                return (-1, string.Empty);
            }
        }

        /// <summary>Parses a WPF-style filter ("Desc|*.a;*.b|Desc2|*.*") into (description, patterns) pairs.</summary>
        public static List<(string Desc, string[] Patterns)> ParseFilter(string? filter) {
            var result = new List<(string, string[])>();
            if (string.IsNullOrWhiteSpace(filter)) return result;
            var parts = filter.Split('|');
            for (int i = 0; i + 1 < parts.Length; i += 2) {
                var pats = parts[i + 1].Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
                result.Add((parts[i].Trim(), pats));
            }
            return result;
        }

        public static (int Code, string Output) Pick(
            string mode, string? title, string? initialDir, string? fileName, string? filter, bool multi, string separator) {
            var zenity = Which("zenity");
            var kdialog = Which("kdialog");
            string start = !string.IsNullOrEmpty(initialDir) && Directory.Exists(initialDir)
                ? initialDir : Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            var filters = ParseFilter(filter);

            if (zenity != null) {
                var args = new List<string> { "--file-selection", $"--separator={separator}" };
                if (!string.IsNullOrEmpty(title)) args.Add($"--title={title}");
                if (mode == "folder") args.Add("--directory");
                if (mode == "save") { args.Add("--save"); args.Add("--confirm-overwrite"); }
                if (multi) args.Add("--multiple");
                string initial = Path.Combine(start, fileName ?? string.Empty);
                args.Add($"--filename={(mode == "folder" ? start + "/" : initial)}");
                foreach (var (desc, pats) in filters) {
                    args.Add($"--file-filter={desc} | {string.Join(' ', pats)}");
                }
                return Run(zenity, args);
            }

            if (kdialog != null) {
                var args = new List<string>();
                string startPath = Path.Combine(start, fileName ?? string.Empty);
                switch (mode) {
                    case "folder": args.AddRange(new[] { "--getexistingdirectory", start }); break;
                    case "save": args.AddRange(new[] { "--getsavefilename", startPath }); break;
                    default:
                        args.Add("--getopenfilename");
                        args.Add(start);
                        break;
                }
                if (mode != "folder" && filters.Count > 0) {
                    args.Add(string.Join("\n", filters.Select(f => $"{string.Join(' ', f.Patterns)}|{f.Desc}")));
                }
                if (multi && mode == "open") { args.Add("--multiple"); args.Add("--separate-output"); }
                if (!string.IsNullOrEmpty(title)) { args.Add("--title"); args.Add(title); }
                var r = Run(kdialog, args);
                if (multi) r = (r.Code, r.Output.Replace("\n", separator));
                return r;
            }

            Console.Error.WriteLine("[gasp] No file dialog available. Install zenity or kdialog.");
            return (-1, string.Empty);
        }
    }

    /// <summary>Linux stand-in for Microsoft.Win32.OpenFileDialog (zenity / kdialog).</summary>
    public class OpenFileDialog {
        public string? Title { get; set; }
        public string? Filter { get; set; }
        public string? InitialDirectory { get; set; }
        public string FileName { get; set; } = string.Empty;
        public string[] FileNames { get; private set; } = Array.Empty<string>();
        public bool Multiselect { get; set; }

        public bool? ShowDialog() {
            const string sep = "\u001f";
            var (code, output) = DialogRunner.Pick("open", Title, InitialDirectory, null, Filter, Multiselect, sep);
            if (code != 0 || string.IsNullOrWhiteSpace(output)) return false;
            FileNames = output.Split(sep, StringSplitOptions.RemoveEmptyEntries);
            FileName = FileNames.FirstOrDefault() ?? string.Empty;
            return true;
        }
    }

    /// <summary>Linux stand-in for Microsoft.Win32.SaveFileDialog.</summary>
    public class SaveFileDialog {
        public string? Title { get; set; }
        public string? Filter { get; set; }
        public string? InitialDirectory { get; set; }
        public string? DefaultExt { get; set; }
        public string FileName { get; set; } = string.Empty;

        public bool? ShowDialog() {
            var (code, output) = DialogRunner.Pick("save", Title, InitialDirectory, FileName, Filter, false, "\u001f");
            if (code != 0 || string.IsNullOrWhiteSpace(output)) return false;
            string path = output;
            if (!string.IsNullOrEmpty(DefaultExt) && string.IsNullOrEmpty(Path.GetExtension(path))) {
                path += DefaultExt.StartsWith('.') ? DefaultExt : "." + DefaultExt;
            }
            FileName = path;
            return true;
        }
    }

    /// <summary>Linux stand-in for Microsoft.Win32.OpenFolderDialog.</summary>
    public class OpenFolderDialog {
        public string? Title { get; set; }
        public string? InitialDirectory { get; set; }
        public string FolderName { get; set; } = string.Empty;

        public bool? ShowDialog() {
            var (code, output) = DialogRunner.Pick("folder", Title, InitialDirectory, null, null, false, "\u001f");
            if (code != 0 || string.IsNullOrWhiteSpace(output)) return false;
            FolderName = output;
            return true;
        }
    }

    /// <summary>Linux stand-in for System.Media.SoundPlayer (plays through paplay / ffplay).</summary>
    public sealed class SoundPlayer : IDisposable {
        private readonly string? _path;
        private string? _tempPath;

        public SoundPlayer(string path) { _path = path; }

        public SoundPlayer(Stream stream) {
            _tempPath = Path.Combine(Path.GetTempPath(), $"gasp-snd-{Guid.NewGuid():N}.wav");
            using var fs = File.Create(_tempPath);
            stream.CopyTo(fs);
            _path = _tempPath;
        }

        public void PlaySync() {
            if (_path == null || !File.Exists(_path)) return;
            var paplay = DialogRunner.Which("paplay");
            if (paplay != null) { DialogRunner.Run(paplay, new[] { _path }); return; }
            var ffplay = DialogRunner.Which("ffplay");
            if (ffplay != null) DialogRunner.Run(ffplay, new[] { "-nodisp", "-autoexit", "-loglevel", "quiet", _path });
        }

        public void Dispose() {
            if (_tempPath != null) { try { File.Delete(_tempPath); } catch { } _tempPath = null; }
        }
    }

    /// <summary>Linux stand-in for System.Windows.Clipboard (wl-copy / xclip / xsel).</summary>
    public static class Clipboard {
        public static void SetText(string text) {
            foreach (var (tool, args) in new[] {
                ("wl-copy", Array.Empty<string>()),
                ("xclip", new[] { "-selection", "clipboard" }),
                ("xsel", new[] { "--clipboard", "--input" }) }) {
                var exe = DialogRunner.Which(tool);
                if (exe == null) continue;
                try {
                    var psi = new ProcessStartInfo { FileName = exe, UseShellExecute = false, RedirectStandardInput = true, CreateNoWindow = true };
                    foreach (var a in args) psi.ArgumentList.Add(a);
                    using var p = Process.Start(psi);
                    if (p == null) continue;
                    p.StandardInput.Write(text);
                    p.StandardInput.Close();
                    p.WaitForExit(2000);
                    return;
                } catch { }
            }
        }
    }
}
