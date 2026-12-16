using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using Xunit;
using Gasp.Audio;

namespace Gasp.Tests {
    public class PcmAudioResamplerTests {
        [Fact]
        public async Task StartResampling_PassesDataToOutputChannel() {
            var resampler = new PcmAudioResampler();
            var inputChannel = Channel.CreateUnbounded<byte[]>();
            var cts = new CancellationTokenSource();

            resampler.StartResampling(inputChannel.Reader, cts.Token);

            var testFrame = new byte[] { 1, 2, 3, 4 };
            await inputChannel.Writer.WriteAsync(testFrame);

            var outputFrame = await resampler.ResampledStream.ReadAsync();
            Assert.Equal(testFrame, outputFrame);

            cts.Cancel();
        }

        [Fact]
        public void ContinuousAudioResampler_Resamples48kHzFloatTo44100StereoPcm() {
            using var resampler = new ContinuousAudioResampler(48000, 2, isFloat: true, targetSampleRate: 44100);
            var outputChunks = new List<byte[]>();

            for (int packet = 0; packet < 20; packet++) {
                int inFrames = 480;
                byte[] rawBytes = new byte[inFrames * 8];
                for (int i = 0; i < inFrames; i++) {
                    int sampleIndex = packet * inFrames + i;
                    float val = (float)Math.Sin(2.0 * Math.PI * 440.0 * sampleIndex / 48000.0) * 0.7f;
                    byte[] b = BitConverter.GetBytes(val);
                    Array.Copy(b, 0, rawBytes, i * 8, 4);
                    Array.Copy(b, 0, rawBytes, i * 8 + 4, 4);
                }

                byte[]? pcm = resampler.Process(rawBytes);
                if (pcm != null) {
                    outputChunks.Add(pcm);
                }
            }

            Assert.NotEmpty(outputChunks);
            int totalBytes = 0;
            short maxSample = 0;

            foreach (var chunk in outputChunks) {
                totalBytes += chunk.Length;
                Assert.Equal(0, chunk.Length % 4);

                for (int i = 0; i < chunk.Length; i += 2) {
                    short s = BitConverter.ToInt16(chunk, i);
                    if (Math.Abs(s) > maxSample) maxSample = Math.Abs(s);
                }
            }

            Assert.True(totalBytes >= 30000, $"Expected >= 30000 bytes, got {totalBytes}");
            Assert.True(maxSample > 15000, $"Expected peak audio amplitude > 15000, got {maxSample}");
        }

        [Fact]
        public void ContinuousAudioResampler_PassesThroughExact16Bit44100Stereo() {
            using var resampler = new ContinuousAudioResampler(44100, 2, isFloat: false, targetSampleRate: 44100);
            byte[] input = new byte[] { 10, 20, 30, 40, 50, 60, 70, 80 };
            byte[]? output = resampler.Process(input);

            Assert.NotNull(output);
            Assert.Equal(input, output);
        }
    }
}
