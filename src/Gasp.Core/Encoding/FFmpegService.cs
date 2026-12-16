using System;
using System.IO;

namespace Gasp.Encoding {
    public interface IFFmpegService {
        bool IsInstalled { get; }
        string GetPackageInstallCommand();
        string? ExecutablePath { get; }
        bool CheckInstallation();
        string GetInstallCommand();
        string GetManualDownloadUrl();
    }

    public class FFmpegService : IFFmpegService {
        private static readonly object _lock = new object();

        public bool IsInstalled { get; private set; }
        public string? ExecutablePath { get; private set; }

        public FFmpegService() {
            CheckInstallation();
        }

        /// <summary>Single install command for the detected distro package manager.</summary>
        public string GetPackageInstallCommand() {
            bool Has(string t) => Gasp.Linux.LinuxAudioBackend.FindTool(t) != null;
            if (Has("zypper")) return "sudo zypper install -y ffmpeg";
            if (Has("apt-get")) return "sudo apt-get update && sudo apt-get install -y ffmpeg";
            if (Has("dnf")) return "sudo dnf install -y ffmpeg";
            if (Has("pacman")) return "sudo pacman -S --needed ffmpeg";
            return "Install ffmpeg with your distribution's package manager";
        }

        public string GetInstallCommand() =>
            "sudo zypper install ffmpeg  # openSUSE | sudo apt install ffmpeg  # Debian/Ubuntu | sudo dnf install ffmpeg  # Fedora | sudo pacman -S ffmpeg  # Arch";

        public string GetManualDownloadUrl() => "https://ffmpeg.org/download.html";

        public bool CheckInstallation() {
            lock (_lock) {
                try {
                    string localPath = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "ffmpeg");
                    if (File.Exists(localPath)) {
                        ExecutablePath = localPath;
                        IsInstalled = true;
                        return true;
                    }
                } catch { }

                if (CheckPath(Environment.GetEnvironmentVariable("PATH"))) {
                    return true;
                }

                string home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
                string[] commonLocations = new[] {
                    "/usr/bin/ffmpeg",
                    "/usr/local/bin/ffmpeg",
                    "/snap/bin/ffmpeg",
                    Path.Combine(home, ".local", "bin", "ffmpeg")
                };

                foreach (var loc in commonLocations) {
                    if (File.Exists(loc)) {
                        ExecutablePath = loc;
                        IsInstalled = true;
                        return true;
                    }
                }

                ExecutablePath = null;
                IsInstalled = false;
                return false;
            }
        }

        private bool CheckPath(string? pathVar) {
            if (string.IsNullOrWhiteSpace(pathVar)) {
                return false;
            }

            foreach (var dir in pathVar.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries)) {
                try {
                    string clean = dir.Trim().Trim('"');
                    string candidate = Path.Combine(clean, "ffmpeg");
                    if (File.Exists(candidate)) {
                        ExecutablePath = candidate;
                        IsInstalled = true;
                        return true;
                    }
                } catch { }
            }

            return false;
        }
    }
}
