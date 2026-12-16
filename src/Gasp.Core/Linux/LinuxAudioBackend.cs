using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Text.RegularExpressions;

namespace Gasp.Linux {
    public class AudioDeviceInfo {
        public string Id { get; set; } = string.Empty;
        public string Name { get; set; } = string.Empty;
        public string Description { get; set; } = string.Empty;
        public bool IsDefault { get; set; }
    }

    public class SinkInputInfo {
        public uint Index { get; set; }
        public uint SinkIndex { get; set; }
        public uint ProcessId { get; set; }
        public string AppName { get; set; } = string.Empty;
        public string MediaName { get; set; } = string.Empty;
    }

    /// <summary>
    /// Unified Linux audio backend targeting both PipeWire (via pipewire-pulse)
    /// and PulseAudio using standard pulseaudio-utils CLI tools (pactl, parec, pacat).
    /// </summary>
    public static class LinuxAudioBackend {
        public static bool IsPactlAvailable() => !string.IsNullOrEmpty(FindTool("pactl"));
        public static bool IsParecAvailable() => !string.IsNullOrEmpty(FindTool("parec"));
        public static bool IsPacatAvailable() => !string.IsNullOrEmpty(FindTool("pacat"));

        public static string? FindTool(string toolName) {
            string? pathVar = Environment.GetEnvironmentVariable("PATH");
            if (!string.IsNullOrWhiteSpace(pathVar)) {
                foreach (var dir in pathVar.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries)) {
                    string candidate = Path.Combine(dir.Trim(), toolName);
                    if (File.Exists(candidate)) {
                        return candidate;
                    }
                }
            }

            string[] fallbacks = new[] { $"/usr/bin/{toolName}", $"/usr/local/bin/{toolName}" };
            foreach (var f in fallbacks) {
                if (File.Exists(f)) {
                    return f;
                }
            }

            return null;
        }

        public static string DetectAudioServer() {
            var (exit, output) = RunPactl("info");
            if (exit != 0) {
                return "Unavailable (install pulseaudio-utils / pipewire-pulse)";
            }

            foreach (var line in output.Split('\n')) {
                if (line.StartsWith("Server Name:", StringComparison.OrdinalIgnoreCase)) {
                    return line.Substring("Server Name:".Length).Trim();
                }
            }

            return "PulseAudio-compatible";
        }

        public static (int ExitCode, string Output) RunPactl(string arguments) {
            string? pactl = FindTool("pactl");
            if (string.IsNullOrEmpty(pactl)) {
                return (-1, "pactl not found");
            }

            try {
                var psi = new ProcessStartInfo {
                    FileName = pactl,
                    Arguments = arguments,
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true
                };

                using var proc = Process.Start(psi);
                if (proc == null) {
                    return (-1, "Failed to start pactl");
                }

                string stdout = proc.StandardOutput.ReadToEnd();
                string stderr = proc.StandardError.ReadToEnd();
                proc.WaitForExit(3000);
                return (proc.ExitCode, string.IsNullOrEmpty(stdout) ? stderr : stdout);
            } catch (Exception ex) {
                return (-1, ex.Message);
            }
        }

        public static string GetDefaultSink() {
            var (exit, output) = RunPactl("get-default-sink");
            return exit == 0 ? output.Trim() : string.Empty;
        }

        public static bool SetDefaultSink(string sinkName) {
            var (exit, _) = RunPactl($"set-default-sink \"{sinkName}\"");
            return exit == 0;
        }

        public static List<AudioDeviceInfo> ListSinks() {
            var list = new List<AudioDeviceInfo>();
            string defaultSink = GetDefaultSink();
            var (exit, output) = RunPactl("list sinks short");
            if (exit != 0) {
                return list;
            }

            foreach (var raw in output.Split('\n', StringSplitOptions.RemoveEmptyEntries)) {
                var parts = raw.Split('\t');
                if (parts.Length >= 2) {
                    string name = parts[1].Trim();
                    list.Add(new AudioDeviceInfo {
                        Id = name,
                        Name = name,
                        Description = name,
                        IsDefault = string.Equals(name, defaultSink, StringComparison.Ordinal)
                    });
                }
            }

            return list;
        }

        public static List<AudioDeviceInfo> ListSources(bool includeMonitors = false) {
            var list = new List<AudioDeviceInfo>();
            var (exit, defaultSrc) = RunPactl("get-default-source");
            string defName = exit == 0 ? defaultSrc.Trim() : string.Empty;

            var (listExit, output) = RunPactl("list sources short");
            if (listExit != 0) {
                return list;
            }

            foreach (var raw in output.Split('\n', StringSplitOptions.RemoveEmptyEntries)) {
                var parts = raw.Split('\t');
                if (parts.Length >= 2) {
                    string name = parts[1].Trim();
                    if (!includeMonitors && name.EndsWith(".monitor", StringComparison.OrdinalIgnoreCase)) {
                        continue;
                    }

                    list.Add(new AudioDeviceInfo {
                        Id = name,
                        Name = name,
                        Description = name,
                        IsDefault = string.Equals(name, defName, StringComparison.Ordinal)
                    });
                }
            }

            return list;
        }

        public static List<SinkInputInfo> ListSinkInputs() {
            var list = new List<SinkInputInfo>();
            var (exit, output) = RunPactl("list sink-inputs");
            if (exit != 0) {
                return list;
            }

            SinkInputInfo? current = null;
            foreach (var raw in output.Split('\n')) {
                string line = raw.Trim();
                if (line.StartsWith("Sink Input #", StringComparison.Ordinal)) {
                    if (current != null) {
                        list.Add(current);
                    }
                    current = new SinkInputInfo();
                    if (uint.TryParse(line.Substring("Sink Input #".Length), out uint idx)) {
                        current.Index = idx;
                    }
                } else if (current != null) {
                    if (line.StartsWith("Sink:", StringComparison.Ordinal)) {
                        if (uint.TryParse(line.Substring("Sink:".Length).Trim(), out uint sinkIdx)) {
                            current.SinkIndex = sinkIdx;
                        }
                    } else if (line.StartsWith("application.process.id =", StringComparison.Ordinal)) {
                        var m = Regex.Match(line, "\"(\\d+)\"");
                        if (m.Success && uint.TryParse(m.Groups[1].Value, out uint pid)) {
                            current.ProcessId = pid;
                        }
                    } else if (line.StartsWith("application.name =", StringComparison.Ordinal)) {
                        var m = Regex.Match(line, "\"([^\"]*)\"");
                        if (m.Success) {
                            current.AppName = m.Groups[1].Value;
                        }
                    } else if (line.StartsWith("media.name =", StringComparison.Ordinal)) {
                        var m = Regex.Match(line, "\"([^\"]*)\"");
                        if (m.Success) {
                            current.MediaName = m.Groups[1].Value;
                        }
                    }
                }
            }

            if (current != null) {
                list.Add(current);
            }

            return list;
        }

        public static Process? StartParec(string? deviceName, int sampleRate = 44100, int channels = 2) {
            string? parec = FindTool("parec");
            if (string.IsNullOrEmpty(parec)) {
                return null;
            }

            string devArg = string.IsNullOrWhiteSpace(deviceName) ? "" : $"--device=\"{deviceName}\"";
            var psi = new ProcessStartInfo {
                FileName = parec,
                Arguments = $"{devArg} --format=s16le --rate={sampleRate} --channels={channels} --latency-msec=20",
                UseShellExecute = false,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                CreateNoWindow = true
            };

            return StartDrainingStderr(psi);
        }

        /// <summary>
        /// Starts a process whose stderr is redirected and always drained. An unread stderr pipe fills up
        /// (64 KiB) and then blocks the child, which freezes audio capture/playback mid-stream.
        /// </summary>
        private static Process? StartDrainingStderr(ProcessStartInfo psi) {
            var proc = Process.Start(psi);
            if (proc != null && psi.RedirectStandardError) {
                proc.ErrorDataReceived += static (_, _) => { };
                proc.BeginErrorReadLine();
            }
            return proc;
        }

        public static Process? StartPacat(string? deviceName, int sampleRate = 44100, int channels = 2, string streamName = "gasp") {
            string? pacat = FindTool("pacat");
            if (string.IsNullOrEmpty(pacat)) {
                return null;
            }

            string devArg = string.IsNullOrWhiteSpace(deviceName) ? "" : $"--device=\"{deviceName}\"";
            var psi = new ProcessStartInfo {
                FileName = pacat,
                Arguments = $"{devArg} --playback --format=s16le --rate={sampleRate} --channels={channels} --latency-msec=40 --client-name=\"{streamName}\"",
                UseShellExecute = false,
                RedirectStandardInput = true,
                RedirectStandardError = true,
                CreateNoWindow = true
            };

            return StartDrainingStderr(psi);
        }
    }
}