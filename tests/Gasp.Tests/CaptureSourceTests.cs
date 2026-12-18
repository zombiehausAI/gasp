using System;
using Gasp.Configuration;
using Gasp.Server;
using Xunit;

namespace Gasp.Tests {
    public class CaptureSourceTests {
        private static uint Finder(string name) =>
            string.Equals(name, "Spotify", StringComparison.OrdinalIgnoreCase) ? 4242u : 0u;

        [Fact]
        public void Primary_station_with_no_source_of_its_own_follows_the_profile_like_the_console_does() {
            // The reported setup: station left on defaults, profile targets Spotify and records gasp_sink.
            var station = new StationConfig { SourceType = AudioSourceType.ProcessLoopback };
            var (pid, device) = StationPipeline.ResolveCaptureSource(station, new CaptureSource("Spotify", "gasp_sink"), Finder);
            Assert.Equal("gasp_sink", device);   // the virtual sink, not the desktop mix
            Assert.Equal(4242u, pid);
        }

        [Fact]
        public void Device_alone_in_the_profile_is_enough() {
            var (pid, device) = StationPipeline.ResolveCaptureSource(
                new StationConfig { SourceType = AudioSourceType.ProcessLoopback }, new CaptureSource("System Audio", "gasp_sink"), Finder);
            Assert.Equal((0u, "gasp_sink"), (pid, device));
        }

        [Fact]
        public void An_unfindable_app_still_records_the_profile_device() {
            var (pid, device) = StationPipeline.ResolveCaptureSource(
                new StationConfig(), new CaptureSource("NotRunning", "gasp_sink"), Finder);
            Assert.Equal((0u, "gasp_sink"), (pid, device));
        }

        [Theory]
        [InlineData(null, null)]
        [InlineData("", "")]
        [InlineData("System Audio", "  ")]
        public void A_profile_with_nothing_selected_records_the_desktop_mix(string? app, string? dev) {
            var r = StationPipeline.ResolveCaptureSource(new StationConfig(), new CaptureSource(app, dev), Finder);
            Assert.Equal((0u, (string?)null), r);
            Assert.Equal((0u, (string?)null), StationPipeline.ResolveCaptureSource(new StationConfig(), null, Finder));
        }

        [Fact]
        public void A_station_that_names_its_own_device_or_app_is_not_overridden_by_the_profile() {
            var profile = new CaptureSource("Spotify", "gasp_sink");

            var dev = StationPipeline.ResolveCaptureSource(
                new StationConfig { SourceType = AudioSourceType.AudioDevice, CaptureDeviceId = "alsa_output.x" }, profile, Finder);
            Assert.Equal((0u, "alsa_output.x"), (dev.ProcessId, dev.DeviceId));

            var app = StationPipeline.ResolveCaptureSource(
                new StationConfig { SourceType = AudioSourceType.ProcessLoopback, TargetProcessName = "spotify" }, profile, Finder);
            Assert.Equal((4242u, (string?)null), (app.ProcessId, app.DeviceId));
        }

        [Fact]
        public void Process_names_match_regardless_of_case() {
            string name = System.Diagnostics.Process.GetCurrentProcess().ProcessName;
            uint found = StationPipeline.FindProcessId(name.ToUpperInvariant());   // several processes may share the name
            Assert.NotEqual(0u, found);
            Assert.Equal(name, System.Diagnostics.Process.GetProcessById((int)found).ProcessName, ignoreCase: true);
            Assert.Equal(0u, StationPipeline.FindProcessId("definitely-not-a-process-" + Guid.NewGuid().ToString("N")));
        }
    }
}
