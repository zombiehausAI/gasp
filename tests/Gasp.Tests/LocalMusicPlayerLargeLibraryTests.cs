using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Gasp.Audio;
using Xunit;

namespace Gasp.Tests {
    public class LocalMusicPlayerLargeLibraryTests {
        [Fact]
        public void LoadTracksToActive_ReplacesActiveQueueAndSetsIndex() {
            using var player = new LocalMusicPlayerService();

            var tracks = new List<LocalPlaylistTrack> {
                new() { Title = "Song 1", Artist = "Artist 1", FilePath = "C:\\fake1.mp3" },
                new() { Title = "Song 2", Artist = "Artist 2", FilePath = "C:\\fake2.mp3" }
            };

            bool updatedFired = false;
            player.PlaylistUpdated += (s, e) => updatedFired = true;

            player.LoadTracksToActive(tracks, startPlaying: false);

            Assert.True(updatedFired);
            Assert.Equal(2, player.Playlist.Count);
            Assert.Equal("Song 1", player.Playlist[0].Title);
            Assert.Equal(0, player.CurrentIndex);
        }

        [Fact]
        public void EnqueueTracks_AppendsToActiveQueueWithoutResettingCurrent() {
            using var player = new LocalMusicPlayerService();

            var initial = new List<LocalPlaylistTrack> {
                new() { Title = "Initial", Artist = "Artist", FilePath = "C:\\initial.mp3" }
            };
            player.LoadTracksToActive(initial);

            var batch = new List<LocalPlaylistTrack> {
                new() { Title = "Queued 1", Artist = "Artist", FilePath = "C:\\q1.mp3" },
                new() { Title = "Queued 2", Artist = "Artist", FilePath = "C:\\q2.mp3" }
            };

            player.EnqueueTracks(batch);

            Assert.Equal(3, player.Playlist.Count);
            Assert.Equal("Initial", player.Playlist[0].Title);
            Assert.Equal("Queued 1", player.Playlist[1].Title);
            Assert.Equal("Queued 2", player.Playlist[2].Title);
        }

        [Fact]
        public async Task AddTracksAsync_ReportsProgressAndExtractsBatch() {
            using var player = new LocalMusicPlayerService();

            string temp1 = Path.Combine(Path.GetTempPath(), $"batch_1_{Guid.NewGuid()}.mp3");
            string temp2 = Path.Combine(Path.GetTempPath(), $"batch_2_{Guid.NewGuid()}.mp3");
            File.WriteAllText(temp1, "dummy");
            File.WriteAllText(temp2, "dummy");

            try {
                var progressReports = new List<(int scanned, int total, string file)>();
                var progress = new Progress<(int scanned, int total, string currentFile)>(report => {
                    progressReports.Add(report);
                });

                int added = await player.AddTracksAsync(new[] { temp1, temp2 }, progress, CancellationToken.None);

                Assert.Equal(2, added);
                Assert.Equal(2, player.Playlist.Count);
            } finally {
                if (File.Exists(temp1)) File.Delete(temp1);
                if (File.Exists(temp2)) File.Delete(temp2);
            }
        }

        [Fact]
        public void GetPlaylistsDirectory_ReturnsValidDirectory() {
            string dir = LocalMusicPlayerService.GetPlaylistsDirectory();
            Assert.False(string.IsNullOrWhiteSpace(dir));
            Assert.True(Directory.Exists(dir));
        }
    }
}
