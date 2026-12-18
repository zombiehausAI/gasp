using System;
using System.IO;
using Microsoft.Extensions.DependencyInjection;
using Photino.Blazor;
using Gasp;
using Gasp.Configuration;
using Gasp.Linux;
using Gasp.App.UI;

namespace Gasp.App {
    public static class Program {
        private static SingleInstanceLock? _instanceLock;

        [STAThread]
        public static void Main(string[] args) {
            string gaspDir = GaspServiceRegistration.EnsureUserDataDirectories();

            // `gasp connect <daemon>` and friends: a window onto a remote daemon, no local engine.
            int? remote = RemoteConsole.TryRun(args, gaspDir);
            if (remote.HasValue) { Environment.ExitCode = remote.Value; return; }

            // One gasp/gaspd per user (multiple stations live inside one instance).
            _instanceLock = SingleInstanceLock.TryAcquire(gaspDir);
            if (_instanceLock == null) {
                // A daemon already owns this machine's engine: manage it from this console instead.
                if (RemoteConsole.TryAttachToLocalDaemon(gaspDir)) return;
                Console.Error.WriteLine("[gasp] gasp or gaspd is already running; only one instance is allowed.");
                Console.Error.WriteLine("[gasp] To manage a running daemon from here: gaspd admin enable, restart gaspd, then start gasp again.");
                return;
            }

            var builder = PhotinoBlazorAppBuilder.CreateDefault(args);
            builder.Services.AddGaspCoreServices();
            builder.RootComponents.Add<UI.App>("#app");

            var app = builder.Build();

            var profileManager = app.Services.GetRequiredService<IProfileManager>();
            var profile = profileManager.CurrentProfile;

            int width = profile.WindowWidth >= 400 ? (int)profile.WindowWidth : 1440;
            int height = profile.WindowHeight >= 300 ? (int)profile.WindowHeight : 900;

            string iconPath = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "app.png");
            if (File.Exists(iconPath)) {
                app.MainWindow.SetIconFile(iconPath);
            }

            app.MainWindow
                .SetTitle($"gasp Console - {profile.ProfileName} (:{profile.Port})")
                .SetSize(width, height)
                .SetMinSize(900, 600)
                .SetLogVerbosity(0)
                .SetUseOsDefaultLocation(true);

            app.Services.GetRequiredService<Gasp.Updates.AppRestartService>().QuitAction = () => {
                try {
                    app.MainWindow.Close();
                } catch { }
            };

            using var tray = new LinuxTrayService();
            tray.ShowRequested += () => {
                try {
                    app.MainWindow.SetMinimized(false);
                } catch { }
            };
            tray.QuitRequested += () => {
                try {
                    app.MainWindow.Close();
                } catch { }
            };
            tray.Start(iconPath, $"gasp Console - {profile.ProfileName}");

            if (profile.WindowMaximized) {
                app.MainWindow.SetMaximized(true);
            }

            app.MainWindow.WindowSizeChanged += (_, size) => {
                try {
                    var p = profileManager.CurrentProfile;
                    if (!app.MainWindow.Maximized && size.Width >= 400 && size.Height >= 300) {
                        p.WindowWidth = size.Width;
                        p.WindowHeight = size.Height;
                    }
                    p.WindowMaximized = app.MainWindow.Maximized;
                } catch { }
            };

            app.MainWindow.WindowClosing += (_, _) => {
                try {
                    var p = profileManager.CurrentProfile;
                    p.WindowMaximized = app.MainWindow.Maximized;
                    if (!app.MainWindow.Maximized && app.MainWindow.Size.Width >= 400 && app.MainWindow.Size.Height >= 300) {
                        p.WindowWidth = app.MainWindow.Size.Width;
                        p.WindowHeight = app.MainWindow.Size.Height;
                    }
                    profileManager.SaveProfile(p);
                } catch { }
                return false;
            };

            AppDomain.CurrentDomain.UnhandledException += (_, e) => {
                if (e.ExceptionObject is Exception ex) {
                    try {
                        File.AppendAllText(
                            Path.Combine(gaspDir, "crash.log"),
                            $"[{DateTime.UtcNow:O}] {ex}\n\n");
                    } catch { }
                }
            };

            app.Run();
            _instanceLock?.Dispose();
        }
    }
}
