using System;
using System.IO;
using System.Net;
using System.Security.Cryptography.X509Certificates;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Server.Kestrel.Core;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Gasp;
using Gasp.Admin;
using Gasp.Audio;
using Gasp.Configuration;
using Gasp.Daemon.Admin;
using Gasp.Linux;
using Gasp.Plugins;
using Gasp.Server;

namespace Gasp.Daemon {
    /// <summary>
    /// gaspd: headless background broadcast daemon for gasp.
    /// Runs the HTTP stream server, multi-station audio pipelines and plugin host, and (when
    /// enabled with `gaspd admin enable`) hosts the console UI for authenticated remote windows.
    /// </summary>
    public static class Program {
        /// <summary>Restart gaspd after an update: through systemd when it owns us, otherwise relaunch ourselves.</summary>
        private static string? RestartSelf(CancellationTokenSource cts) {
            try {
                if (Environment.GetEnvironmentVariable("INVOCATION_ID") != null && LinuxAudioBackend.FindTool("systemctl") is { } sc) {
                    // systemd stops this process and starts the new binary.
                    System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(sc) {
                        UseShellExecute = false, ArgumentList = { "--user", "restart", "gaspd.service" }
                    });
                    return null;
                }
                string? exe = Gasp.Updates.AppRestartService.ResolveExecutable("gaspd");
                if (exe == null) return "Could not find gaspd to restart it. Restart it manually.";
                System.Diagnostics.Process.Start(Gasp.Updates.AppRestartService.BuildLauncher(Environment.ProcessId, exe));
                cts.Cancel();      // exit; the helper starts the new binary once this process is gone
                return null;
            } catch (Exception ex) {
                return "Could not restart gaspd: " + ex.Message;
            }
        }

        public static async Task<int> Main(string[] args) {
            string gaspDir = GaspServiceRegistration.EnsureUserDataDirectories();

            int? cli = AdminCli.TryRun(args, gaspDir);
            if (cli.HasValue) return cli.Value;

            using var instanceLock = SingleInstanceLock.TryAcquire(gaspDir);
            if (instanceLock == null) {
                Console.Error.WriteLine("[gaspd] gasp or gaspd is already running; only one instance is allowed.");
                return 1;
            }
            Console.WriteLine($"[gaspd] Starting gasp daemon (data dir: {gaspDir})");
            Console.WriteLine($"[gaspd] Audio server: {LinuxAudioBackend.DetectAudioServer()}");

            var admin = AdminSettings.Load(gaspDir);
            var builder = WebApplication.CreateBuilder(new WebApplicationOptions {
                Args = args,
                ContentRootPath = AppContext.BaseDirectory,
                WebRootPath = Path.Combine(AppContext.BaseDirectory, "wwwroot")
            });
            builder.Logging.SetMinimumLevel(LogLevel.Warning);
            // Un-published runs (./gasp.sh daemon) keep framework assets in the NuGet cache and list
            // them in a runtime manifest; published builds copy them into wwwroot instead.
            if (File.Exists(Path.Combine(AppContext.BaseDirectory, "gaspd.staticwebassets.runtime.json")))
                builder.WebHost.UseStaticWebAssets();

            // Registered before the core services so the UI knows it is a view onto this daemon.
            builder.Services.AddSingleton(new ConsoleHostInfo { IsDaemonHosted = true });
            // Native dialogs would open on this machine, not in front of the remote user: browse in the UI instead.
            builder.Services.AddScoped<Gasp.Linux.IFilePicker, Gasp.App.UI.Components.RemoteFilePicker>();
            builder.Services.AddGaspCoreServices();

            ApiKeyStore? keys = null;
            if (admin.Enabled) {
                keys = new ApiKeyStore(gaspDir);
                builder.Services.AddSingleton(keys);
                builder.Services.AddRazorPages();
                builder.Services.AddServerSideBlazor(o => o.DetailedErrors = false);
                builder.WebHost.ConfigureKestrel(k => {
                    var ip = admin.Bind == "localhost" ? IPAddress.Loopback
                        : IPAddress.TryParse(admin.Bind, out var parsed) ? parsed : IPAddress.Loopback;
                    k.Listen(ip, admin.Port, lo => {
                        if (admin.UsesTls)
                            lo.UseHttps(X509CertificateLoader.LoadPkcs12FromFile(admin.CertPath!, admin.CertPassword));
                    });
                });
            }

            await using var app = builder.Build();
            var provider = app.Services;

            var profileManager = provider.GetRequiredService<IProfileManager>();
            var profile = profileManager.CurrentProfile;

            var streamServer = provider.GetRequiredService<HttpStreamServer>();
            var stationManager = provider.GetRequiredService<IMultiStationManager>();
            var micService = provider.GetRequiredService<MicrophoneCaptureService>();
            var localPlayer = provider.GetRequiredService<LocalMusicPlayerService>();
            var pluginLoader = provider.GetRequiredService<PluginLoader>();

            using var cts = new CancellationTokenSource();
            Console.CancelKeyPress += (_, e) => {
                e.Cancel = true;
                cts.Cancel();
            };
            AppDomain.CurrentDomain.ProcessExit += (_, _) => cts.Cancel();
            // The web host installs its own SIGTERM handler (so the process would not exit on
            // `systemctl stop`); route its stop signal into our shutdown instead.
            app.Lifetime.ApplicationStopping.Register(() => cts.Cancel());

            // In-app updates run install.sh as our child. Don't let it restart us mid-script (that would
            // kill the script too); the console's "Restart now" does it once the install has finished.
            Environment.SetEnvironmentVariable("GASP_NO_DAEMON_RESTART", "1");
            provider.GetRequiredService<Gasp.Updates.AppRestartService>().CustomRestart = () => RestartSelf(cts);

            try {
                stationManager.StartAllStations(micService);   // each station plays through its own player, the one the console shows
                streamServer.Start(profile.Port);
                Console.WriteLine($"[gaspd] Listening on http://0.0.0.0:{profile.Port}/ (station: {profile.ProfileName})");
            } catch (Exception ex) {
                Console.Error.WriteLine($"[gaspd] Failed to start HTTP server on port {profile.Port}: {ex.Message}");
                return 1;
            }

            if (admin.Enabled && keys != null) {
                try {
                    AdminAuth.Use(app, keys, admin.UsesTls);
                    app.UseStaticFiles();
                    app.UseRouting();
                    app.MapStaticAssets();   // framework scripts such as _framework/blazor.server.js
                    app.MapBlazorHub();
                    app.MapFallbackToPage("/_Host");
                    await app.StartAsync(cts.Token);
                    Console.WriteLine($"[gaspd] Remote console on {(admin.UsesTls ? "https" : "http")}://{admin.Bind}:{admin.Port}/ ({keys.List().Count} API key(s))");
                    if (!keys.HasKeys) Console.WriteLine("[gaspd] No API keys yet - create one with: gaspd key add <name>");
                    if (!admin.IsLoopbackOnly && !admin.UsesTls)
                        Console.WriteLine("[gaspd] Warning: remote console is plain HTTP on a network address; API keys travel unencrypted.");
                } catch (Exception ex) {
                    // The broadcast must keep running even if the management port can't be opened.
                    Console.Error.WriteLine($"[gaspd] Remote console failed to start on {admin.Bind}:{admin.Port}: {ex.Message}");
                }
            }

            try {
                await Task.Delay(Timeout.Infinite, cts.Token);
            } catch (OperationCanceledException) { }

            Console.WriteLine("[gaspd] Shutting down...");
            streamServer.Stop();
            try { await app.StopAsync(); } catch { }
            return 0;
        }
    }
}
