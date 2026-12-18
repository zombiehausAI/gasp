using System;
using Gasp.Metadata;
using Xunit;

namespace Gasp.Tests {
    public class MediaMetadataTests {
        [Fact]
        public void MediaMetadata_AlbumArtBase64_FormatsCorrectDataUriWhenBytesPresent() {
            var sampleBytes = new byte[] { 0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10 };
            var meta = new MediaMetadata {
                Title = "Test Song",
                Artist = "Test Artist",
                Album = "Test Album",
                AlbumArt = sampleBytes
            };

            var base64 = meta.AlbumArtBase64;

            Assert.NotNull(base64);
            Assert.StartsWith("data:image/jpeg;base64,", base64);
            Assert.Contains(Convert.ToBase64String(sampleBytes), base64);
        }

        [Fact]
        public void MediaMetadata_AlbumArtBase64_ReturnsNullWhenBytesAreNullOrEmpty() {
            var metaNull = new MediaMetadata {
                Title = "Song Without Art",
                AlbumArt = null
            };

            var metaEmpty = new MediaMetadata {
                Title = "Song With Empty Art",
                AlbumArt = Array.Empty<byte>()
            };

            Assert.Null(metaNull.AlbumArtBase64);
            Assert.Null(metaEmpty.AlbumArtBase64);
        }

        [Fact]
        public void MediaMetadata_AlbumArtUrl_StoresAndRetrievesValue() {
            string expectedUrl = "https://is1-ssl.mzstatic.com/image/thumb/Music115/test.jpg";
            var meta = new MediaMetadata {
                Title = "Song",
                AlbumArtUrl = expectedUrl
            };

            Assert.Equal(expectedUrl, meta.AlbumArtUrl);
        }

        [Fact]
        public void MediaMetadata_DurationAndPosition_StoreAndRetrieveValues() {
            var meta = new MediaMetadata {
                Title = "Song with Timeline",
                Duration = TimeSpan.FromMinutes(3.5),
                Position = TimeSpan.FromMinutes(1.5),
                IsPlaying = true
            };

            Assert.Equal(TimeSpan.FromMinutes(3.5), meta.Duration);
            Assert.Equal(TimeSpan.FromMinutes(1.5), meta.Position);
            Assert.True(meta.IsPlaying);
        }

        [Fact]
        public void MediaMetadata_Defaults_AreZeroOrFalse() {
            var meta = new MediaMetadata();

            Assert.Equal(TimeSpan.Zero, meta.Duration);
            Assert.Equal(TimeSpan.Zero, meta.Position);
            Assert.False(meta.IsPlaying);
        }
    
        private static MprisMetadataService.PlayerSnapshot P(string id, string status, string title, uint pid = 0) =>
            new(id, status, title, "", "", "", TimeSpan.Zero, TimeSpan.Zero, pid);

        private static readonly string[] Own = { "Gasp - Live Broadcast" };

        [Fact]
        public void SelectPlayer_IgnoresBrowserTabPlayingOwnStream_AndPicksRealSource() {
            var players = new[] {
                P("org.mpris.MediaPlayer2.chromium.instance1", "Playing", "Gasp - Live Broadcast"),
                P("org.mpris.MediaPlayer2.plasma-browser-integration", "Playing", "Gasp - Live Broadcast"),
                P("org.mpris.MediaPlayer2.spotify", "Playing", "Section")
            };
            var chosen = MprisMetadataService.SelectPlayer(players, Own, 0, null);
            Assert.Equal("org.mpris.MediaPlayer2.spotify", chosen!.Id);
        }

        [Fact]
        public void SelectPlayer_ReturnsNull_WhenOnlyOwnStreamIsPlaying() {
            var players = new[] { P("org.mpris.MediaPlayer2.chromium.instance1", "Playing", "gasp - live broadcast") };
            Assert.Null(MprisMetadataService.SelectPlayer(players, Own, 0, null));
        }

        [Fact]
        public void SelectPlayer_PrefersPlayingOverPaused_AndNonBrowserOverBrowser() {
            var players = new[] {
                P("org.mpris.MediaPlayer2.spotify", "Paused", "Old"),
                P("org.mpris.MediaPlayer2.firefox.instance2", "Playing", "YouTube video"),
                P("org.mpris.MediaPlayer2.vlc", "Playing", "Local file")
            };
            Assert.Equal("org.mpris.MediaPlayer2.vlc", MprisMetadataService.SelectPlayer(players, Own, 0, null)!.Id);
        }

        [Fact]
        public void SelectPlayer_PrefersCaptureTarget_ThenStaysOnPreviousChoice() {
            var players = new[] {
                P("org.mpris.MediaPlayer2.a", "Playing", "A", pid: 10),
                P("org.mpris.MediaPlayer2.b", "Playing", "B", pid: 20)
            };
            Assert.Equal("org.mpris.MediaPlayer2.b", MprisMetadataService.SelectPlayer(players, Own, 20, null)!.Id);
            Assert.Equal("org.mpris.MediaPlayer2.b", MprisMetadataService.SelectPlayer(players, Own, 0, "org.mpris.MediaPlayer2.b")!.Id);
        }
}
}
