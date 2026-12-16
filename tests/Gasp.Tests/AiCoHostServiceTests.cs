using System;
using Gasp.Audio;
using Xunit;

namespace Gasp.Tests {
    public class AiCoHostServiceTests {
        [Fact]
        public void FormatScript_ReplacesAllDynamicTokens() {
            var mixer = new AudioDuckingMixer();
            var service = new AiCoHostService(mixer);

            string template = "Welcome to {StationName}! Playing {TrackTitle} by {Artist}. Time is {Time}. Shoutout to {RequesterName}!";
            string result = service.FormatScript(template, "RetroWave 99", "Sunset", "The Midnight", "Alex");

            Assert.Contains("RetroWave 99", result);
            Assert.Contains("Sunset", result);
            Assert.Contains("The Midnight", result);
            Assert.Contains("Alex", result);
            Assert.DoesNotContain("{StationName}", result);
            Assert.DoesNotContain("{TrackTitle}", result);
            Assert.DoesNotContain("{Artist}", result);
            Assert.DoesNotContain("{RequesterName}", result);
        }

        [Theory]
        [InlineData(AiVoicePersona.SultrySmooth)]
        [InlineData(AiVoicePersona.RockJock)]
        [InlineData(AiVoicePersona.HypeTop40)]
        [InlineData(AiVoicePersona.ChillLoFi)]
        [InlineData(AiVoicePersona.Retro80s)]
        public void ApplyPersona_SetsAppropriateSpeechParameters(AiVoicePersona persona) {
            var mixer = new AudioDuckingMixer();
            var service = new AiCoHostService(mixer);

            service.ApplyPersona(persona);

            Assert.Equal(persona, service.SelectedPersona);
            Assert.InRange(service.SpeechRate, -10, 10);
            Assert.InRange(service.SpeechVolume, 0, 100);
        }

        [Fact]
        public void OnTrackStarted_WithPendingLiner_ConsumesPendingLiner() {
            var mixer = new AudioDuckingMixer();
            var service = new AiCoHostService(mixer);

            service.PendingNextTrackLiner = "Special upcoming feature on {StationName}";
            service.OnTrackStarted("Gasp Radio", "Song A", "Artist B");

            // Pending liner should have been consumed
            Assert.Null(service.PendingNextTrackLiner);
        }

        [Fact]
        public void LinuxPcmDecoder_HandlesMissingFileGracefully() {
            byte[] pcm = Gasp.Linux.LinuxPcmDecoder.DecodeFileToPcm44100Stereo("/tmp/nonexistent_gasp_test.mp3");
            Assert.Empty(pcm);
        }
    }
}
