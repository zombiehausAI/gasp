using System;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using Xunit;
using Gasp.Audio;

namespace Gasp.Tests {
    public class AudioDuckingMixerTests {
        [Fact]
        public async Task StartMixing_WithPushToTalk_DucksAppAudio() {
            var mixer = new AudioDuckingMixer();
            var appChannel = Channel.CreateUnbounded<byte[]>();
            var micChannel = Channel.CreateUnbounded<byte[]>();
            var cts = new CancellationTokenSource();
            
            mixer.PushToTalkActive = true;
            mixer.StartMixing(appChannel.Reader, micChannel.Reader, cts.Token);
            
            // Create a loud app signal (e.g. constant max value)
            byte[] appFrame = new byte[26460]; // 300ms of audio
            for (int i = 0; i < appFrame.Length; i += 2) {
                var bytes = BitConverter.GetBytes((short)10000);
                appFrame[i] = bytes[0];
                appFrame[i + 1] = bytes[1];
            }
            
            await appChannel.Writer.WriteAsync(appFrame);
            var mixedFrame = await mixer.MixedStream.ReadAsync();
            
            // The first few samples will be 10000, but by the end of 100ms the attack curve 
            // should have reduced the amplitude significantly towards -14dB (approx 1995)
            short lastSample = BitConverter.ToInt16(mixedFrame, mixedFrame.Length - 2);
            
            Assert.True(lastSample < 5000, $"Expected ducking to reduce volume, but got {lastSample}");
            
            cts.Cancel();
        }

        [Fact]
        public async Task StartMixing_WithLoudMic_DucksAppAudio() {
            var mixer = new AudioDuckingMixer();
            var appChannel = Channel.CreateUnbounded<byte[]>();
            var micChannel = Channel.CreateUnbounded<byte[]>();
            var cts = new CancellationTokenSource();
            
            mixer.StartMixing(appChannel.Reader, micChannel.Reader, cts.Token);
            
            byte[] appFrame = new byte[26460]; // 300ms
            for (int i = 0; i < appFrame.Length; i += 2) {
                var bytes = BitConverter.GetBytes((short)10000);
                appFrame[i] = bytes[0];
                appFrame[i + 1] = bytes[1];
            }

            byte[] micFrame = new byte[26460]; // 300ms loud mic
            for (int i = 0; i < micFrame.Length; i += 2) {
                var bytes = BitConverter.GetBytes((short)20000);
                micFrame[i] = bytes[0];
                micFrame[i + 1] = bytes[1];
            }
            
            await micChannel.Writer.WriteAsync(micFrame);
            await appChannel.Writer.WriteAsync(appFrame);
            
            var mixedFrame = await mixer.MixedStream.ReadAsync();
            
            // App audio is 10000. Mic is 20000. Sum = 30000 initially.
            // Ducking should reduce the app to ~2000. Sum = ~22000.
            short lastSample = BitConverter.ToInt16(mixedFrame, mixedFrame.Length - 2);
            
            Assert.True(lastSample < 25000, $"Expected ducking to reduce mixed volume, but got {lastSample}");
            
            cts.Cancel();
        }

        [Fact]
        public void MicControlMode_PushToMute_TogglesMuteState() {
            var mixer = new AudioDuckingMixer();
            mixer.ControlMode = MicControlMode.PushToMute;
            
            // In PushToMute, mic is open by default
            Assert.True(mixer.IsMicLive);
            
            // Toggle mute
            mixer.IsToggleMuted = true;
            Assert.False(mixer.IsMicLive);
            
            // Push to mute active
            mixer.IsToggleMuted = false;
            mixer.PushToMuteActive = true;
            Assert.False(mixer.IsMicLive);
        }

        [Fact]
        public void MicControlMode_PushToTalk_TogglesTalkState() {
            var mixer = new AudioDuckingMixer();
            mixer.ControlMode = MicControlMode.PushToTalk;
            
            // In PushToTalk, mic is muted by default
            Assert.False(mixer.IsMicLive);
            
            // Latch / toggle live
            mixer.LatchActive = true;
            Assert.True(mixer.IsMicLive);
            
            // Push to talk active
            mixer.LatchActive = false;
            mixer.PushToTalkActive = true;
            Assert.True(mixer.IsMicLive);
        }

        [Fact]
        public async Task StartMixing_WithAppVolumeZero_MutesAppOnStream() {
            var mixer = new AudioDuckingMixer { AppVolume = 0.0f };
            var appChannel = Channel.CreateUnbounded<byte[]>();
            var micChannel = Channel.CreateUnbounded<byte[]>();
            var cts = new CancellationTokenSource();

            mixer.StartMixing(appChannel.Reader, micChannel.Reader, cts.Token);

            byte[] appFrame = new byte[3528];
            for (int i = 0; i < appFrame.Length; i += 2) {
                var bytes = BitConverter.GetBytes((short)10000);
                appFrame[i] = bytes[0];
                appFrame[i + 1] = bytes[1];
            }

            await appChannel.Writer.WriteAsync(appFrame);
            var mixedFrame = await mixer.MixedStream.ReadAsync();

            short sample = BitConverter.ToInt16(mixedFrame, 100);
            Assert.Equal(0, sample);

            cts.Cancel();
        }

        [Fact]
        public async Task StartMixing_WithAppVolumeFiftyPercent_ScalesAppAudioOnStream() {
            var mixer = new AudioDuckingMixer { AppVolume = 0.5f };
            var appChannel = Channel.CreateUnbounded<byte[]>();
            var micChannel = Channel.CreateUnbounded<byte[]>();
            var cts = new CancellationTokenSource();

            mixer.StartMixing(appChannel.Reader, micChannel.Reader, cts.Token);

            byte[] appFrame = new byte[3528];
            for (int i = 0; i < appFrame.Length; i += 2) {
                var bytes = BitConverter.GetBytes((short)10000);
                appFrame[i] = bytes[0];
                appFrame[i + 1] = bytes[1];
            }

            await appChannel.Writer.WriteAsync(appFrame);
            var mixedFrame = await mixer.MixedStream.ReadAsync();

            short sample = BitConverter.ToInt16(mixedFrame, 100);
            Assert.InRange(sample, 4800, 5200);

            cts.Cancel();
        }

        [Fact]
        public async Task StartMixing_WithSoundEffect_MixesIntoStream() {
            var mixer = new AudioDuckingMixer { AppVolume = 0.0f };
            var appChannel = Channel.CreateUnbounded<byte[]>();
            var micChannel = Channel.CreateUnbounded<byte[]>();
            var cts = new CancellationTokenSource();

            mixer.StartMixing(appChannel.Reader, micChannel.Reader, cts.Token);

            byte[] sfx = new byte[3528];
            for (int i = 0; i < sfx.Length; i += 2) {
                var bytes = BitConverter.GetBytes((short)12000);
                sfx[i] = bytes[0];
                sfx[i + 1] = bytes[1];
            }

            mixer.PlaySoundEffect(sfx);

            byte[] silentApp = new byte[3528];
            await appChannel.Writer.WriteAsync(silentApp);

            var mixedFrame = await mixer.MixedStream.ReadAsync();

            short sample = BitConverter.ToInt16(mixedFrame, 100);
            Assert.InRange(sample, 11000, 13000);

            cts.Cancel();
        }

        [Fact]
        public async Task StartMixing_WithTalkbackActive_MutesMicFromMaster() {
            var mixer = new AudioDuckingMixer {
                AppVolume = 0.0f,
                PushToTalkActive = true,
                TalkbackActive = true
            };
            var appChannel = Channel.CreateUnbounded<byte[]>();
            var micChannel = Channel.CreateUnbounded<byte[]>();
            var cts = new CancellationTokenSource();

            mixer.StartMixing(appChannel.Reader, micChannel.Reader, cts.Token);

            byte[] micFrame = new byte[3528];
            for (int i = 0; i < micFrame.Length; i += 2) {
                var bytes = BitConverter.GetBytes((short)20000);
                micFrame[i] = bytes[0];
                micFrame[i + 1] = bytes[1];
            }

            await micChannel.Writer.WriteAsync(micFrame);
            byte[] silentApp = new byte[3528];
            await appChannel.Writer.WriteAsync(silentApp);

            var mixedFrame = await mixer.MixedStream.ReadAsync();

            short sample = BitConverter.ToInt16(mixedFrame, 100);
            Assert.Equal(0, sample);

            cts.Cancel();
        }

        [Fact]
        public async Task StartB2bCrossfade_InterpolatesVolumes() {
            var mixer = new AudioDuckingMixer {
                AppVolume = 1.0f,
                RelayVolume = 0.0f
            };

            mixer.StartB2bCrossfade(targetRelayVol: 1.0f, targetAppVol: 0.0f, durationMs: 100);

            var sw = System.Diagnostics.Stopwatch.StartNew();
            while (sw.ElapsedMilliseconds < 1500 && (mixer.RelayVolume < 0.95f || mixer.AppVolume > 0.05f)) {
                await Task.Delay(25);
            }

            Assert.InRange(mixer.RelayVolume, 0.95f, 1.0f);
            Assert.InRange(mixer.AppVolume, 0.0f, 0.05f);
        }

        [Fact]
        public async Task StartMixing_WithLocalMusicOnly_DeliversFramesWithoutStalling() {
            var mixer = new AudioDuckingMixer { AppVolume = 1.0f };
            var appChannel = Channel.CreateUnbounded<byte[]>();
            var micChannel = Channel.CreateUnbounded<byte[]>();
            var localMusicChannel = Channel.CreateUnbounded<byte[]>();
            var cts = new CancellationTokenSource();

            mixer.LocalMusicAudioStream = localMusicChannel.Reader;
            mixer.StartMixing(appChannel.Reader, micChannel.Reader, cts.Token);

            // Provide 1 frame of local music (3528 bytes = 20ms of audio)
            byte[] lmFrame = new byte[3528];
            for (int i = 0; i < lmFrame.Length; i += 2) {
                var bytes = BitConverter.GetBytes((short)8000);
                lmFrame[i] = bytes[0];
                lmFrame[i + 1] = bytes[1];
            }

            var sw = System.Diagnostics.Stopwatch.StartNew();
            await localMusicChannel.Writer.WriteAsync(lmFrame);

            using var timeoutCts = new CancellationTokenSource(250);
            var mixedFrame = await mixer.MixedStream.ReadAsync(timeoutCts.Token);
            sw.Stop();

            // Must arrive promptly without waiting on 350ms appAudio timeout
            Assert.True(sw.ElapsedMilliseconds < 250, $"Mixed frame took {sw.ElapsedMilliseconds}ms, should be < 250ms");
            short sample = BitConverter.ToInt16(mixedFrame, 500);
            Assert.InRange(sample, 7000, 9000);

            cts.Cancel();
        }

        [Fact]
        public async Task StartMixing_SequentialCalls_CleanlyReplacesPreviousLoop() {
            var mixer = new AudioDuckingMixer();
            var appChannel = Channel.CreateBounded<byte[]>(new BoundedChannelOptions(10) { SingleReader = true });
            var micChannel = Channel.CreateUnbounded<byte[]>();
            
            // First call (e.g. monitoring)
            mixer.StartMixing(appChannel.Reader, micChannel.Reader, CancellationToken.None);
            Assert.True(mixer.IsMixing);

            // Second call (e.g. broadcast start) - should cleanly cancel previous loop and succeed on single-reader channel
            using var cts = new CancellationTokenSource();
            mixer.StartMixing(appChannel.Reader, micChannel.Reader, cts.Token);
            Assert.True(mixer.IsMixing);

            byte[] frame = new byte[3528];
            await appChannel.Writer.WriteAsync(frame);

            using var readTimeout = new CancellationTokenSource(1000);
            var mixedFrame = await mixer.MixedStream.ReadAsync(readTimeout.Token);
            Assert.NotNull(mixedFrame);

            mixer.StopMixing();
            Assert.False(mixer.IsMixing);
        }

        [Fact]
        public async Task StartMixing_WithAutoTakeover_ReplacesAppAudioWithLocalMusic() {
            var mixer = new AudioDuckingMixer {
                AutoTakeoverLocalPlayback = true
            };
            var appChannel = Channel.CreateUnbounded<byte[]>();
            var micChannel = Channel.CreateUnbounded<byte[]>();
            var localMusicChannel = Channel.CreateUnbounded<byte[]>();
            mixer.LocalMusicAudioStream = localMusicChannel.Reader;

            using var cts = new CancellationTokenSource();
            mixer.StartMixing(appChannel.Reader, micChannel.Reader, cts.Token);

            // Write 3528 bytes of app audio at amplitude 8000
            byte[] appFrame = new byte[3528];
            for (int i = 0; i < appFrame.Length; i += 2) {
                var bytes = BitConverter.GetBytes((short)8000);
                appFrame[i] = bytes[0];
                appFrame[i + 1] = bytes[1];
            }

            // Write 3528 bytes of local music at amplitude 3000
            byte[] lmFrame = new byte[3528];
            for (int i = 0; i < lmFrame.Length; i += 2) {
                var bytes = BitConverter.GetBytes((short)3000);
                lmFrame[i] = bytes[0];
                lmFrame[i + 1] = bytes[1];
            }

            await localMusicChannel.Writer.WriteAsync(lmFrame);
            await appChannel.Writer.WriteAsync(appFrame);

            using var readTimeout = new CancellationTokenSource(1000);
            var mixedFrame = await mixer.MixedStream.ReadAsync(readTimeout.Token);
            Assert.NotNull(mixedFrame);

            // In AutoTakeover mode, app audio is replaced by local music (sample should be ~3000, NOT 11000)
            short sample = BitConverter.ToInt16(mixedFrame, 500);
            Assert.InRange(sample, 2500, 3500);

            mixer.StopMixing();
        }

        [Fact]
        public async Task StartMixing_WithoutAutoTakeover_MixesBothStreamsSimultaneously() {
            var mixer = new AudioDuckingMixer {
                AutoTakeoverLocalPlayback = false // Allow both streams
            };
            var appChannel = Channel.CreateUnbounded<byte[]>();
            var micChannel = Channel.CreateUnbounded<byte[]>();
            var localMusicChannel = Channel.CreateUnbounded<byte[]>();
            mixer.LocalMusicAudioStream = localMusicChannel.Reader;

            using var cts = new CancellationTokenSource();
            mixer.StartMixing(appChannel.Reader, micChannel.Reader, cts.Token);

            byte[] appFrame = new byte[3528];
            for (int i = 0; i < appFrame.Length; i += 2) {
                var bytes = BitConverter.GetBytes((short)5000);
                appFrame[i] = bytes[0];
                appFrame[i + 1] = bytes[1];
            }

            byte[] lmFrame = new byte[3528];
            for (int i = 0; i < lmFrame.Length; i += 2) {
                var bytes = BitConverter.GetBytes((short)3000);
                lmFrame[i] = bytes[0];
                lmFrame[i + 1] = bytes[1];
            }

            await localMusicChannel.Writer.WriteAsync(lmFrame);
            await appChannel.Writer.WriteAsync(appFrame);

            using var readTimeout = new CancellationTokenSource(1000);
            var mixedFrame = await mixer.MixedStream.ReadAsync(readTimeout.Token);
            Assert.NotNull(mixedFrame);

            // When simultaneous mixing is allowed, samples are summed (5000 + 3000 = ~8000)
            short sample = BitConverter.ToInt16(mixedFrame, 500);
            Assert.InRange(sample, 7000, 9000);

            mixer.StopMixing();
        }
    }
}
