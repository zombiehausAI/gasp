using System;
using Gasp.Audio;
using Xunit;

namespace Gasp.Tests {
    public class BroadcastSoundProcessorTests {
        [Fact]
        public void ProcessSample_WhenDisabled_PassesAudioUnchanged() {
            var proc = new BroadcastSoundProcessor {
                IsEnabled = false
            };

            float inL = 0.5f;
            float inR = -0.5f;
            var (outL, outR) = proc.ProcessSample(inL, inR);

            Assert.Equal(inL, outL);
            Assert.Equal(inR, outR);
            Assert.Equal(0.0f, proc.GainReductionDb);
        }

        [Fact]
        public void ProcessSample_WhenEnabled_CapsOvershootsToCeiling() {
            var proc = new BroadcastSoundProcessor {
                IsEnabled = true
            };
            proc.ApplyPreset(BroadcastProcessorPreset.ClubPunchBass);
            proc.CeilingDb = -6.0f; // -6.0 dBFS (~0.5 linear)

            // Feed normal audio first
            for (int i = 0; i < 100; i++) {
                proc.ProcessSample(0.1f, 0.1f);
            }

            // Loud burst of 150 samples
            float spike = 3.5f;
            float maxOut = 0f;
            for (int i = 0; i < 150; i++) {
                var (l, r) = proc.ProcessSample(spike, spike);
                maxOut = MathF.Max(maxOut, MathF.Max(MathF.Abs(l), MathF.Abs(r)));
            }

            // Ceiling -6.0 dB = ~0.501 linear
            float maxAllowed = MathF.Pow(10.0f, -6.0f / 20.0f) * 1.05f; // allow small analog margin
            Assert.True(maxOut <= maxAllowed, $"Output {maxOut} exceeded ceiling {maxAllowed}");
            Assert.True(proc.GainReductionDb < 0.0f || proc.LowBandGrDb < 0.0f, "Expected compression or limiting on loud signal");
        }

        [Theory]
        [InlineData(BroadcastProcessorPreset.WarmFmRadio)]
        [InlineData(BroadcastProcessorPreset.ClubPunchBass)]
        [InlineData(BroadcastProcessorPreset.CrispTalkRadio)]
        [InlineData(BroadcastProcessorPreset.LateNightSmooth)]
        [InlineData(BroadcastProcessorPreset.PristineDigital)]
        public void ApplyPreset_ConfiguresTargetAndDrive(BroadcastProcessorPreset preset) {
            var proc = new BroadcastSoundProcessor();
            proc.ApplyPreset(preset);

            Assert.Equal(preset, proc.Preset);
            Assert.True(proc.DriveDb >= 0.0f);
            Assert.True(proc.TargetLufs <= -10.0f);
        }

        [Fact]
        public void ProcessSample_LevelsQuietAudioOverTime() {
            var proc = new BroadcastSoundProcessor {
                IsEnabled = true,
                TargetLufs = -14.0f
            };

            // Feed constant quiet signal for 1 second of audio
            float quietSample = 0.05f;
            for (int i = 0; i < 44100; i++) {
                proc.ProcessSample(quietSample, quietSample);
            }

            // AGC should have boosted the quiet signal
            Assert.True(proc.AgcGainDb > 0.0f, $"Expected positive AGC gain boost, but got {proc.AgcGainDb} dB");
        }
    }
}
