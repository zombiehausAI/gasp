using System;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using Gasp.Encoding;
using Xunit;

namespace Gasp.Tests {
    public class TranscoderStallTests {
        private class SilentEncoder : IAudioEncoder {
            private readonly Channel<byte[]> _out = Channel.CreateUnbounded<byte[]>();
            public AudioFormat Format => AudioFormat.Mp3;
            public int Bitrate => 128;
            public ChannelReader<byte[]> EncodedStream => _out.Reader;
            public void StartEncoding(ChannelReader<byte[]> pcmStream) { }
            public void StopEncoding() { }
            public void Dispose() { }
        }

        private class WorkingEncoder : SilentEncoder, IAudioEncoder {
            private readonly Channel<byte[]> _out = Channel.CreateUnbounded<byte[]>();
            public new ChannelReader<byte[]> EncodedStream => _out.Reader;
            public new void StartEncoding(ChannelReader<byte[]> pcm) {
                _ = Task.Run(async () => {
                    try { while (true) { await pcm.ReadAsync(); _out.Writer.TryWrite(new byte[] { 1 }); } } catch { }
                });
            }
        }

        [Fact]
        public async Task StalledEncoder_IsRestarted_WhilePcmIsFlowing_AndAudioResumes() {
            int created = 0;
            var transcoder = new MultiFormatTranscoder {
                StallTimeout = TimeSpan.FromSeconds(1.5),
                // first encoder never produces output (a dead ffmpeg); the replacement works
                EncoderFactory = (_, _) => Interlocked.Increment(ref created) == 1 ? new SilentEncoder() : new WorkingEncoder()
            };
            var pcm = Channel.CreateUnbounded<byte[]>();
            transcoder.StartTranscoding(pcm.Reader);

            var feed = Task.Run(async () => { for (int i = 0; i < 400; i++) { pcm.Writer.TryWrite(new byte[64]); await Task.Delay(20); } });

            var read = transcoder.OutputStream.ReadAsync().AsTask();
            var done = await Task.WhenAny(read, Task.Delay(8000));
            Assert.Same(read, done);
            Assert.True(transcoder.StallRestarts >= 1);
            Assert.True(created >= 2);

            transcoder.StopTranscoding();
            await feed;
        }

        [Fact]
        public async Task HealthyEncoder_IsNotRestarted() {
            var transcoder = new MultiFormatTranscoder {
                StallTimeout = TimeSpan.FromSeconds(1.5),
                EncoderFactory = (_, _) => new WorkingEncoder()
            };
            var pcm = Channel.CreateUnbounded<byte[]>();
            transcoder.StartTranscoding(pcm.Reader);
            for (int i = 0; i < 150; i++) { pcm.Writer.TryWrite(new byte[64]); await Task.Delay(20); }
            Assert.Equal(0, transcoder.StallRestarts);
            transcoder.StopTranscoding();
        }
    }
}
