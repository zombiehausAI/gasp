using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.DependencyInjection;
using Gasp;
using Gasp.Audio;
using Gasp.Configuration;
using Gasp.Linux;
using Gasp.Plugins;
using Gasp.Server;

namespace Gasp.Daemon {
    /// <summary>
    /// gaspd: Headless background broadcast daemon for gasp.
    /// Runs the HTTP stream server, multi-station audio pipelines, and plugin host.
    /// </summary>
    public static class Program {
        public static async Task<int> Main(string[] args) {
            string gaspDir = GaspServiceRegistration.EnsureUserDataDirectories();
            using var instanceLock = SingleInstanceLock.TryAcquire(gaspDir);
            if (instanceLock == null) {
                Console.Error.WriteLine("[gaspd] gasp or gaspd is already running; only one instance is allowed.");
                return 1;
            }
            Console.WriteLine($"[gaspd] Starting gasp daemon (data dir: {gaspDir})");
            Console.WriteLine($"[gaspd] Audio server: {LinuxAudioBackend.DetectAudioServer()}");

            var services = new ServiceCollection();
            services.AddGaspCoreServices();
            await using var provider = services.BuildServiceProvider();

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

            try {
                stationManager.StartAllStations(micService, localPlayer);
                streamServer.Start(profile.Port);
                Console.WriteLine($"[gaspd] Listening on http://0.0.0.0:{profile.Port}/ (station: {profile.ProfileName})");
            } catch (Exception ex) {
                Console.Error.WriteLine($"[gaspd] Failed to start HTTP server on port {profile.Port}: {ex.Message}");
                return 1;
            }

            try {
                await Task.Delay(Timeout.Infinite, cts.Token);
            } catch (OperationCanceledException) { }

            Console.WriteLine("[gaspd] Shutting down...");
            streamServer.Stop();
            await Task.CompletedTask;
            return 0;
        }
    }
}
