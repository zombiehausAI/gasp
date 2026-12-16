using System;
using System.IO;
using Microsoft.Extensions.DependencyInjection;
using MudBlazor.Services;
using Photino.Blazor;
using Gasp;
using Gasp.Configuration;
using Gasp.App.UI;

namespace Gasp.App {
    public static class Program {
        private static FileStream? _instanceLock;

        [STAThread]
        public static void Main(string[] args) {
            string gaspDir = GaspServiceRegistration.EnsureUserDataDirectories();

            // Single-instance lock in ~/.gasp/gasp.lock
            try {
                string lockPath = Path.Combine(gaspDir, "gasp.lock");
                _instanceLock = new FileStream(lockPath, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
            } catch {
                Console.Error.WriteLine("[gasp] Another instance of gasp is already running.");
                return;
            }

            var builder = PhotinoBlazorAppBuilder.CreateDefault(args);
            builder.Services.AddGaspCoreServices();
            builder.Services.AddMudServices();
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
                .SetUseOsDefaultLocation(true);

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
