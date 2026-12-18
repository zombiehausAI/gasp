using System;
using System.Linq;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using Gasp.Audio;
using Gasp.Configuration;
using Gasp.Encoding;
using Gasp.Metadata;

namespace Gasp.Server {
    public class StationPipeline : IDisposable {
        private readonly object _stateLock = new();
        private CancellationTokenSource? _broadcastCts;
        private readonly StationMetadataService? _stationMetadataService;

        public StationConfig Config { get; private set; }
        public BroadcastHub Hub { get; }
        public AudioDuckingMixer Mixer { get; }
        public MultiFormatTranscoder Transcoder { get; }
        public ProcessLoopbackCapture? Capture { get; private set; }
        public SongRequestController RequestController { get; }
        public ILiveChatService ChatService { get; }
        public ISongReactionService ReactionService { get; }
        public ISongHistoryService HistoryService { get; }
        public IMetadataService? MetadataService { get; private set; }
        public LocalMusicPlayerService Player { get; }

        // The primary station records through the same capture object the console window controls, and falls
        // back to the profile's capture settings, exactly like the console does when it owns the broadcast.
        private readonly ProcessLoopbackCapture? _sharedCapture;
        private readonly Func<CaptureSource?>? _profileSource;

        public bool IsPrimary { get; }
        private bool _isLive = false;
        public bool IsLive => IsPrimary ? Hub.IsBroadcasting : _isLive;
        public bool IsDjConnected { get; private set; } = false;
        public string? ConnectedDjName { get; private set; }

        public event EventHandler<bool>? BroadcastingStateChanged;
        public event Action? StationUpdated;

        public StationPipeline(
            StationConfig config,
            IMetadataService? metadataService = null,
            BroadcastHub? primaryHub = null,
            AudioDuckingMixer? primaryMixer = null,
            MultiFormatTranscoder? primaryTranscoder = null,
            ILiveChatService? primaryChatService = null,
            SongRequestController? primaryRequestController = null,
            ISongReactionService? primaryReactionService = null,
            ISongHistoryService? primaryHistoryService = null,
            ProcessLoopbackCapture? primaryCapture = null,
            Func<CaptureSource?>? profileSource = null) {
            Config = config ?? throw new ArgumentNullException(nameof(config));
            IsPrimary = (primaryHub != null);
            if (IsPrimary) { _sharedCapture = primaryCapture; _profileSource = profileSource; }
            Hub = primaryHub ?? new BroadcastHub();
            Mixer = (IsPrimary && primaryMixer != null) ? primaryMixer : new AudioDuckingMixer();
            Transcoder = (IsPrimary && primaryTranscoder != null) ? primaryTranscoder : new MultiFormatTranscoder();
            RequestController = (IsPrimary && primaryRequestController != null) ? primaryRequestController : new SongRequestController { IsEnabled = config.EnableSongRequests };
            ChatService = (IsPrimary && primaryChatService != null) ? primaryChatService : new LiveChatService();
            ChatService.NotifyStatusChanged(config.EnableChat);

            if (metadataService != null) {
                _stationMetadataService = new StationMetadataService(metadataService);
                MetadataService = _stationMetadataService;
            } else {
                MetadataService = null;
            }

            ReactionService = (IsPrimary && primaryReactionService != null) ? primaryReactionService : new SongReactionService(MetadataService);
            HistoryService = (IsPrimary && primaryHistoryService != null) ? primaryHistoryService : new SongHistoryService(MetadataService);

            Player = new LocalMusicPlayerService();
            Player.TrackChanged += (sender, args) => {
                var cur = Player.CurrentTrack;
                if (cur != null && _stationMetadataService != null) {
                    var artBytes = cur.GetCoverArtBytes();
                    _stationMetadataService.UpdateMetadata(cur.Title, cur.Artist, cur.Album, artBytes, cur.Duration, Player.Position);
                } else if (cur == null && _stationMetadataService != null) {
                    _stationMetadataService.ResetToFallback();
                }
            };
            Player.PositionChanged += (sender, args) => {
                if (_stationMetadataService != null && _stationMetadataService.HasExplicitMetadata) {
                    _stationMetadataService.UpdatePlaybackProgress(Player.Position, Player.Duration, Player.IsPlaying);
                }
            };
            Player.PlaybackStateChanged += (sender, args) => {
                if (_stationMetadataService != null) {
                    if (Player.IsPlaying) {
                        if (_stationMetadataService.HasExplicitMetadata) {
                            _stationMetadataService.UpdatePlaybackProgress(Player.Position, Player.Duration, Player.IsPlaying);
                        } else if (Player.CurrentTrack != null) {
                            var cur = Player.CurrentTrack;
                            var artBytes = cur.GetCoverArtBytes();
                            _stationMetadataService.UpdateMetadata(cur.Title, cur.Artist, cur.Album, artBytes, cur.Duration, Player.Position);
                        }
                    } else {
                        _stationMetadataService.ResetToFallback();
                    }
                }
            };

            Mixer.AppVolume = (float)config.AppStreamVolume / 100.0f;

            if (IsPrimary) {
                Hub.BroadcastingStateChanged += (sender, isLive) => {
                    BroadcastingStateChanged?.Invoke(this, isLive);
                };
            }
        }

        public void ApplyConfig(StationConfig newConfig) {
            lock (_stateLock) {
                Config = newConfig;
                RequestController.IsEnabled = newConfig.EnableSongRequests;
                ChatService.NotifyStatusChanged(newConfig.EnableChat);
                Mixer.AppVolume = (float)newConfig.AppStreamVolume / 100.0f;

                if (IsLive && Config.SourceType != AudioSourceType.IcecastIngest) {
                    var format = Enum.TryParse<AudioFormat>(newConfig.AudioFormat, true, out var parsed)
                        ? parsed
                        : AudioFormat.Mp3;
                    Transcoder.SetFormat(format, newConfig.Bitrate);
                }

                StationUpdated?.Invoke();
            }
        }

        /// <summary>
        /// Chooses what to record for a station. A station with its own target or device uses that; otherwise the
        /// primary station follows the profile's selection (the app and capture device chosen in the console),
        /// which is what the console itself records when it runs the broadcast.
        /// </summary>
        public static (uint ProcessId, string? DeviceId) ResolveCaptureSource(
            StationConfig config, CaptureSource? profile, Func<string, uint> findProcessId) {

            if (config.SourceType == AudioSourceType.AudioDevice && !string.IsNullOrEmpty(config.CaptureDeviceId))
                return (0, config.CaptureDeviceId);

            uint pid = (uint)Math.Max(0, config.TargetProcessId);
            if (pid == 0 && !string.IsNullOrWhiteSpace(config.TargetProcessName))
                pid = findProcessId(config.TargetProcessName);
            if (config.SourceType == AudioSourceType.ProcessLoopback && (pid != 0 || !string.IsNullOrWhiteSpace(config.TargetProcessName)))
                return (pid, null);

            // The station names no source of its own.
            if (profile != null) {
                string? device = string.IsNullOrWhiteSpace(profile.DeviceId) ? null : profile.DeviceId;
                string? app = profile.ProcessName?.Trim();
                bool hasApp = !string.IsNullOrEmpty(app) && !string.Equals(app, "System Audio", StringComparison.OrdinalIgnoreCase);
                uint appPid = hasApp ? findProcessId(app!) : 0;
                if (device != null || appPid != 0) return (appPid, device);
            }
            return (0, null);
        }

        /// <summary>Linux process names are case-sensitive to the OS but not to people: "Spotify" must find "spotify".</summary>
        public static uint FindProcessId(string name) {
            string clean = name.Replace(".exe", "", StringComparison.OrdinalIgnoreCase).Trim();
            try {
                foreach (var p in System.Diagnostics.Process.GetProcesses()) {
                    try { if (string.Equals(p.ProcessName, clean, StringComparison.OrdinalIgnoreCase)) return (uint)p.Id; } catch { }
                    finally { p.Dispose(); }
                }
            } catch { }
            return 0;
        }

        public void StartBroadcast(MicrophoneCaptureService? sharedMic = null, LocalMusicPlayerService? localPlayer = null) {
            lock (_stateLock) {
                if (IsLive) return;

                if (Config.SourceType == AudioSourceType.IcecastIngest) {
                    // For external DJ ingest, broadcast is driven by incoming DJ connection
                    return;
                }

                _broadcastCts = new CancellationTokenSource();
                var token = _broadcastCts.Token;

                try {
                    ChannelReader<byte[]>? appAudioStream = null;

                    // The local player (CH3) is always part of the mix; the built-in-player source also starts it.
                    var activePlayer = localPlayer ?? Player;
                    Mixer.LocalMusicAudioStream = activePlayer.MusicStream;

                    if (Config.SourceType == AudioSourceType.BuiltInPlayer) {
                        if (!activePlayer.IsPlaying && activePlayer.Playlist.Count > 0) {
                            activePlayer.Play();
                        }
                    } else {
                        Capture = _sharedCapture ?? new ProcessLoopbackCapture();
                        var (targetPid, deviceId) = ResolveCaptureSource(Config, IsPrimary ? _profileSource?.Invoke() : null, FindProcessId);
                        Capture.StartCapture(targetPid, deviceId);
                        appAudioStream = Capture.AudioStream;
                    }

                    var emptyChannel = Channel.CreateBounded<byte[]>(1);
                    emptyChannel.Writer.Complete();

                    ChannelReader<byte[]> finalAppStream = appAudioStream ?? emptyChannel.Reader;
                    ChannelReader<byte[]> finalMicStream = sharedMic?.MicrophoneStream ?? emptyChannel.Reader;

                    Mixer.StartMixing(finalAppStream, finalMicStream, token);

                    var format = Enum.TryParse<AudioFormat>(Config.AudioFormat, true, out var parsed)
                        ? parsed
                        : AudioFormat.Mp3;
                    Transcoder.SetFormat(format, Config.Bitrate);
                    Transcoder.StartTranscoding(Mixer.MixedStream);

                    Hub.StartBroadcasting(Transcoder.OutputStream);
                    _isLive = true;
                    BroadcastingStateChanged?.Invoke(this, true);
                } catch (Exception) {
                    StopBroadcast();
                    throw;
                }
            }
        }

        public void StartIngestBroadcast(ChannelReader<byte[]> incomingAudioStream, string? djName = null) {
            lock (_stateLock) {
                StopBroadcast();
                IsDjConnected = true;
                ConnectedDjName = string.IsNullOrWhiteSpace(djName) ? "Guest DJ" : djName;
                _isLive = true;

                if (!string.IsNullOrWhiteSpace(djName) && _stationMetadataService != null) {
                    _stationMetadataService.UpdateMetadata("Live Guest Set", djName);
                }

                Hub.StartBroadcasting(incomingAudioStream);
                BroadcastingStateChanged?.Invoke(this, true);
            }
        }

        public void StopIngestBroadcast() {
            lock (_stateLock) {
                if (!IsDjConnected && !_isLive) return;
                IsDjConnected = false;
                ConnectedDjName = null;
                _isLive = false;

                try {
                    Hub.StopBroadcasting();
                } catch { }

                _stationMetadataService?.ResetToFallback();
                BroadcastingStateChanged?.Invoke(this, false);
            }
        }

        public void UpdateIngestMetadata(string songTitle, string? artist = null) {
            if (_stationMetadataService != null) {
                _stationMetadataService.UpdateMetadata(songTitle, artist ?? ConnectedDjName ?? "Guest DJ");
            }
        }

        public void StopBroadcast() {
            lock (_stateLock) {
                if (IsDjConnected) {
                    StopIngestBroadcast();
                    return;
                }
                if (!_isLive && !Hub.IsBroadcasting) return;

                _isLive = false;
                try {
                    _broadcastCts?.Cancel();
                    _broadcastCts?.Dispose();
                    _broadcastCts = null;
                } catch { }

                try {
                    Hub.StopBroadcasting();
                    Transcoder.StopTranscoding();
                    Mixer.StopMixing();
                    // A shared capture keeps running: the console window uses it for its meters and a later restart.
                    if (!ReferenceEquals(Capture, _sharedCapture)) Capture?.StopCapture();
                    Capture = null;
                } catch { }

                BroadcastingStateChanged?.Invoke(this, false);
            }
        }

        public void Dispose() {
            StopBroadcast();
            StopIngestBroadcast();
            try {
                Player.Dispose();
                _stationMetadataService?.Dispose();
                HistoryService.Dispose();
            } catch { }
        }
    }

    public class StationMetadataService : IMetadataService {
        private readonly IMetadataService? _fallbackService;
        public MediaMetadata CurrentMetadata { get; private set; } = new MediaMetadata();
        public event EventHandler<MediaMetadata>? MetadataChanged;
        public bool HasExplicitMetadata { get; private set; } = false;

        public StationMetadataService(IMetadataService? fallbackService = null) {
            _fallbackService = fallbackService;
            if (_fallbackService != null) {
                _fallbackService.MetadataChanged += OnFallbackMetadataChanged;
                CurrentMetadata = _fallbackService.CurrentMetadata;
            }
        }

        private void OnFallbackMetadataChanged(object? sender, MediaMetadata meta) {
            if (!HasExplicitMetadata) {
                CurrentMetadata = meta;
                MetadataChanged?.Invoke(this, meta);
            }
        }

        public void UpdateMetadata(string title, string artist, string album = "", byte[]? albumArt = null, TimeSpan? duration = null, TimeSpan? position = null) {
            HasExplicitMetadata = true;
            var meta = new MediaMetadata {
                Title = title,
                Artist = artist,
                Album = album,
                AlbumArt = albumArt,
                Duration = duration ?? TimeSpan.Zero,
                Position = position ?? TimeSpan.Zero,
                IsPlaying = true
            };
            CurrentMetadata = meta;
            MetadataChanged?.Invoke(this, meta);
        }

        public void UpdatePlaybackProgress(TimeSpan position, TimeSpan? duration = null, bool? isPlaying = null) {
            if (!HasExplicitMetadata) return;
            CurrentMetadata.Position = position;
            if (duration.HasValue && duration.Value > TimeSpan.Zero) {
                CurrentMetadata.Duration = duration.Value;
            }
            if (isPlaying.HasValue) {
                CurrentMetadata.IsPlaying = isPlaying.Value;
            }
            MetadataChanged?.Invoke(this, CurrentMetadata);
        }

        public void ResetToFallback() {
            HasExplicitMetadata = false;
            if (_fallbackService != null) {
                CurrentMetadata = _fallbackService.CurrentMetadata;
                MetadataChanged?.Invoke(this, CurrentMetadata);
            }
        }

        public void StartMonitoring(uint targetProcessId) => _fallbackService?.StartMonitoring(targetProcessId);
        public void StopMonitoring() => _fallbackService?.StopMonitoring();
        public Task<bool> TogglePlayPauseAsync() => _fallbackService?.TogglePlayPauseAsync() ?? Task.FromResult(false);
        public Task<bool> SkipNextAsync() => _fallbackService?.SkipNextAsync() ?? Task.FromResult(false);
        public Task<bool> SkipPreviousAsync() => _fallbackService?.SkipPreviousAsync() ?? Task.FromResult(false);
        public Task<bool> SeekAsync(TimeSpan position) => _fallbackService?.SeekAsync(position) ?? Task.FromResult(false);

        public void Dispose() {
            if (_fallbackService != null) {
                _fallbackService.MetadataChanged -= OnFallbackMetadataChanged;
            }
        }
    }

    /// <summary>The app and capture device a profile selects for its primary station.</summary>
    public sealed record CaptureSource(string? ProcessName, string? DeviceId);
}
