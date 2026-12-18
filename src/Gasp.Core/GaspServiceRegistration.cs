using Microsoft.Extensions.DependencyInjection.Extensions;
using System;
using System.IO;
using Microsoft.Extensions.DependencyInjection;
using Gasp.Audio;
using Gasp.Configuration;
using Gasp.Encoding;
using Gasp.Linux;
using Gasp.Metadata;
using Gasp.Plugins;
using Gasp.Server;
using Gasp.Updates;

namespace Gasp {
    /// <summary>
    /// Shared dependency injection and ~/.gasp directory bootstrap for both gasp and gaspd.
    /// </summary>
    public static class GaspServiceRegistration {
        public static string EnsureUserDataDirectories() {
            string home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            string gaspDir = Path.Combine(home, ".gasp");
            string[] subdirs = new[] {
                gaspDir,
                Path.Combine(gaspDir, "assets"),
                Path.Combine(gaspDir, "themes"),
                Path.Combine(gaspDir, "voice_effects"),
                Path.Combine(gaspDir, "plugins"),
                Path.Combine(gaspDir, "playlists")
            };

            foreach (var dir in subdirs) {
                if (!Directory.Exists(dir)) {
                    Directory.CreateDirectory(dir);
                }
            }

            return gaspDir;
        }

        public static IServiceCollection AddGaspCoreServices(this IServiceCollection services) {
            services.TryAddSingleton(new Gasp.Admin.ConsoleHostInfo());
            services.TryAddSingleton<Gasp.Linux.IFilePicker, Gasp.Linux.NativeFilePicker>();

            // Configuration
            services.AddSingleton<IProfileManager, ProfileManager>();
            services.AddSingleton<IThemeService, ThemeService>();

            // Audio & Encoding
            services.AddSingleton<IFFmpegService, FFmpegService>();
            services.AddSingleton<VoiceEffectLoader>();
            services.AddSingleton<VoiceChangerProcessor>();
            services.AddSingleton<MultiFormatTranscoder>();
            services.AddSingleton<AudioDuckingMixer>();
            services.AddSingleton<ProcessLoopbackCapture>();
            services.AddSingleton<MicrophoneCaptureService>();
            services.AddSingleton<LocalAudioRoutingService>();
            services.AddSingleton<VirtualAudioDeviceService>();
            services.AddSingleton<DualDeckMixerService>();
            services.AddSingleton<EventSchedulerService>();
            services.AddSingleton<DeadAirRecoveryService>();
            services.AddSingleton<LocalMusicPlayerService>();
            services.AddSingleton<StreamRelayService>();
            services.AddSingleton<ILibraryDatabaseService, LibraryDatabaseService>();
            services.AddSingleton<ILibraryIndexService, LibraryIndexService>();
            services.AddSingleton<AiDjBrainService>();
            services.AddSingleton<VoiceProfileManager>();
            services.AddSingleton<PiperVoiceService>();
            services.AddSingleton<KokoroVoiceService>();
            services.AddSingleton<AiCoHostService>();

            // Linux Window / Metadata
            services.AddSingleton<IWindowEnumerator, PulseAudioWindowEnumerator>();
            services.AddSingleton<IMetadataService>(sp => {
                var profiles = sp.GetRequiredService<IProfileManager>();
                // Our own listener page, when open in a browser, publishes its title over MPRIS; never treat it as a song.
                return new MprisMetadataService(() => {
                    var profile = profiles.CurrentProfile;
                    var titles = new System.Collections.Generic.List<string> { "Gasp - Live Broadcast", profile.PageTitle };
                    if (profile.Stations != null) {
                        titles.AddRange(System.Linq.Enumerable.Select(profile.Stations, st => st.PageTitle));
                    }
                    return titles;
                });
            });

            // Server & Metadata
            services.AddSingleton<INetworkDiscoveryService, NetworkDiscoveryService>();
            services.AddSingleton<BroadcastHub>();
            services.AddSingleton<IMultiStationManager, MultiStationManager>();
            services.AddSingleton<HttpStreamServer>();
            services.AddSingleton<SongRequestController>();
            services.AddSingleton<ILiveChatService, LiveChatService>();
            services.AddSingleton<ISongReactionService, SongReactionService>();
            services.AddSingleton<ISongHistoryService, SongHistoryService>();

            // Updates
            services.AddSingleton<IUpdateService, UpdateService>();
            services.AddSingleton<UpdateCoordinator>();
            services.AddSingleton<AppRestartService>();
            services.AddSingleton(_ => new Gasp.Admin.ConnectionStore(EnsureUserDataDirectories()));

            // Plugins
            services.AddSingleton<PluginLoader>();

            return services;
        }
    }
}
