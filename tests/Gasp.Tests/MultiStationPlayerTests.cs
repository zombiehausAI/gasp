using System;
using System.Collections.Generic;
using Gasp.Audio;
using Gasp.Configuration;
using Gasp.Metadata;
using Gasp.Server;
using Xunit;

namespace Gasp.Tests {
    public class MultiStationPlayerTests {
        [Fact]
        public void EachStationHasIsolatedPlayerAndPlaylist() {
            var config1 = new StationConfig {
                Id = "station_1",
                Name = "Rock Station",
                MountPoint = "rock",
                SourceType = AudioSourceType.BuiltInPlayer
            };
            var config2 = new StationConfig {
                Id = "station_2",
                Name = "Jazz Station",
                MountPoint = "jazz",
                SourceType = AudioSourceType.BuiltInPlayer
            };

            using var station1 = new StationPipeline(config1);
            using var station2 = new StationPipeline(config2);

            // Verify isolated player instances
            Assert.NotNull(station1.Player);
            Assert.NotNull(station2.Player);
            Assert.NotSame(station1.Player, station2.Player);

            // Populate playlists independently
            station1.Player.LoadTracksToActive(new List<LocalPlaylistTrack> {
                new() { Title = "Rock Song A", Artist = "Rock Band", FilePath = "C:\\rock_a.mp3" },
                new() { Title = "Rock Song B", Artist = "Rock Band", FilePath = "C:\\rock_b.mp3" }
            });

            station2.Player.LoadTracksToActive(new List<LocalPlaylistTrack> {
                new() { Title = "Smooth Jazz", Artist = "Jazz Quartet", FilePath = "C:\\jazz.mp3" }
            });

            // Verify playlists do not bleed into each other
            Assert.Equal(2, station1.Player.Playlist.Count);
            Assert.Equal("Rock Song A", station1.Player.Playlist[0].Title);

            Assert.Single(station2.Player.Playlist);
            Assert.Equal("Smooth Jazz", station2.Player.Playlist[0].Title);
        }

        [Fact]
        public void LocalMonitorOutputIsDisabledByDefault_ForSilentOperation() {
            using var player = new LocalMusicPlayerService();
            Assert.False(player.EnableLocalMonitor);
        }

        [Fact]
        public void MultiStationManagerResolvesMountPoints() {
            var profile = new GaspProfile();
            profile.Stations.Clear();
            profile.Stations.Add(new StationConfig { Id = "s1", Name = "Main", MountPoint = "stream", IsPrimary = true });
            profile.Stations.Add(new StationConfig { Id = "s2", Name = "Jazz Lounge", MountPoint = "jazz" });
            profile.Stations.Add(new StationConfig { Id = "s3", Name = "Rock Arena", MountPoint = "rock" });

            var mockProfileManager = new InMemoryProfileManager(profile);
            using var manager = new MultiStationManager(mockProfileManager);

            var mainStation = manager.GetStationByMount("stream");
            var jazzStation = manager.GetStationByMount("jazz");
            var rockStation = manager.GetStationByMount("rock.mp3");

            Assert.NotNull(mainStation);
            Assert.Equal("s1", mainStation.Config.Id);

            Assert.NotNull(jazzStation);
            Assert.Equal("s2", jazzStation.Config.Id);

            Assert.NotNull(rockStation);
            Assert.Equal("s3", rockStation.Config.Id);
        }

        private class InMemoryProfileManager : IProfileManager {
            public GaspProfile CurrentProfile { get; }
            public InMemoryProfileManager(GaspProfile profile) {
                CurrentProfile = profile;
            }
            public IEnumerable<string> GetAvailableProfiles() => new[] { "Default" };
            public void LoadProfile(string name) { }
            public void SaveProfile(GaspProfile profile) { }
            public bool ExportProfile(string profileName, string targetFilePath) => true;
            public bool ImportProfile(string sourceFilePath, out string importedName) { importedName = "Default"; return true; }
            public bool DeleteProfile(string name) => true;
            public bool DuplicateProfile(string sourceName, string newName) => true;
            public string? ResolveAssetPath(string? inputPath) => inputPath;
        }
    }
}
