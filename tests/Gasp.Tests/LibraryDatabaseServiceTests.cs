using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Gasp.Audio;
using Xunit;

namespace Gasp.Tests {
    public class LibraryDatabaseServiceTests : IDisposable {
        private readonly string _tempDir;
        private readonly LibraryDatabaseService _db;

        public LibraryDatabaseServiceTests() {
            _tempDir = Path.Combine(Path.GetTempPath(), "GaspTest_" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(_tempDir);
            _db = new LibraryDatabaseService(Path.Combine(_tempDir, "test_library.db"));
        }

        public void Dispose() {
            _db.Dispose();
            try {
                if (Directory.Exists(_tempDir)) {
                    Directory.Delete(_tempDir, true);
                }
            } catch { }
        }

        [Fact]
        public async Task Database_InitializesAndSetsUpPragmasAndTables() {
            await _db.InitializeAsync();
            Assert.True(File.Exists(_db.DatabasePath));

            int count = await _db.GetTotalTrackCountAsync();
            Assert.True(count >= 0);
        }

        [Fact]
        public async Task UpsertBatch_AndQueryTracks_SupportsFilteringAndPagination() {
            await _db.InitializeAsync();

            string testFolder = Path.Combine(_tempDir, "Rock");
            Directory.CreateDirectory(testFolder);

            var records = new List<LibraryTrackRecord>();
            for (int i = 1; i <= 25; i++) {
                records.Add(new LibraryTrackRecord {
                    Id = Guid.NewGuid().ToString(),
                    FilePath = Path.Combine(testFolder, $"Track_{i:D2}.mp3"),
                    DirectoryPath = testFolder,
                    FileName = $"Track_{i:D2}.mp3",
                    Title = $"Awesome Song {i}",
                    Artist = i % 2 == 0 ? "Artist Alpha" : "Artist Beta",
                    Album = "Test Album",
                    DurationMs = 180000 + (i * 1000),
                    Format = "MP3",
                    FileSize = 4096000,
                    LastModifiedTicks = DateTime.UtcNow.Ticks
                });
            }

            await _db.UpsertBatchAsync(records);

            // Test query all
            var (tracks, total) = await _db.QueryTracksAsync(directoryPath: testFolder, recursive: false, pageSize: 10, page: 1);
            Assert.Equal(25, total);
            Assert.Equal(10, tracks.Count);

            // Test search
            var (searchResults, searchTotal) = await _db.QueryTracksAsync(searchQuery: "Song 12");
            Assert.True(searchTotal >= 1);
            Assert.Contains(searchResults, t => t.Title.Contains("12"));

            // Test artist filter query
            var (alphaTracks, alphaTotal) = await _db.QueryTracksAsync(searchQuery: "Alpha");
            Assert.True(alphaTotal >= 12);
        }

        [Fact]
        public async Task CachedIndexMap_AllowsInstantTimestampVerification() {
            await _db.InitializeAsync();

            string testFile = Path.Combine(_tempDir, "SongA.mp3");
            long ticks = DateTime.UtcNow.Ticks;

            var rec = new LibraryTrackRecord {
                Id = Guid.NewGuid().ToString(),
                FilePath = testFile,
                DirectoryPath = _tempDir,
                FileName = "SongA.mp3",
                Title = "Song A",
                Artist = "Band",
                DurationMs = 210000,
                Format = "MP3",
                FileSize = 5000000,
                LastModifiedTicks = ticks
            };

            await _db.UpsertBatchAsync(new[] { rec });

            var map = await _db.GetCachedIndexMapAsync();
            Assert.True(map.ContainsKey(testFile));
            Assert.Equal(ticks, map[testFile].LastModifiedTicks);
            Assert.Equal(5000000, map[testFile].FileSize);
            Assert.Equal("Song A", map[testFile].Title);
        }

        [Fact]
        public async Task FolderTree_CorrectlyCalculatesHierarchyAndCounts() {
            await _db.InitializeAsync();

            string rootDir = Path.Combine(_tempDir, "Music");
            string subA = Path.Combine(rootDir, "Rock");
            string subB = Path.Combine(rootDir, "Jazz");
            string subSub = Path.Combine(subA, "90s");

            Directory.CreateDirectory(subSub);
            Directory.CreateDirectory(subB);

            var rec1 = new LibraryTrackRecord {
                Id = Guid.NewGuid().ToString(),
                FilePath = Path.Combine(subA, "Song1.flac"),
                DirectoryPath = subA,
                FileName = "Song1.flac",
                Title = "Rock Song",
                Artist = "Rocker",
                DurationMs = 200000,
                Format = "FLAC",
                FileSize = 10000000,
                LastModifiedTicks = DateTime.UtcNow.Ticks
            };

            var rec2 = new LibraryTrackRecord {
                Id = Guid.NewGuid().ToString(),
                FilePath = Path.Combine(subSub, "Song2.mp3"),
                DirectoryPath = subSub,
                FileName = "Song2.mp3",
                Title = "90s Hit",
                Artist = "90s Band",
                DurationMs = 190000,
                Format = "MP3",
                FileSize = 4000000,
                LastModifiedTicks = DateTime.UtcNow.Ticks
            };

            await _db.UpsertBatchAsync(new[] { rec1, rec2 });

            var tree = await _db.GetFolderTreeAsync(new[] { rootDir });
            Assert.Single(tree);

            var rootNode = tree[0];
            Assert.Equal(2, rootNode.TotalTrackCount);

            var rockNode = rootNode.Children.FirstOrDefault(c => c.Name.Equals("Rock", StringComparison.OrdinalIgnoreCase));
            Assert.NotNull(rockNode);
            Assert.Equal(2, rockNode.TotalTrackCount);
            Assert.Equal(1, rockNode.DirectTrackCount);
        }

        [Fact]
        public async Task LibraryScanner_RunsInBackgroundAndReportsProgress() {
            var scanner = new LibraryIndexService(_db);

            string scanDir = Path.Combine(_tempDir, "ScannerTest");
            Directory.CreateDirectory(scanDir);

            // Create fake audio file
            string fakeAudio = Path.Combine(scanDir, "Sample Track - Test Artist.mp3");
            File.WriteAllBytes(fakeAudio, new byte[1024]);

            var tcs = new TaskCompletionSource<bool>();
            scanner.ScanCompleted += (s, e) => {
                tcs.TrySetResult(true);
            };

            await scanner.StartScanAsync(scanDir, recursive: true);

            var completed = await Task.WhenAny(tcs.Task, Task.Delay(5000));
            Assert.Equal(tcs.Task, completed);

            // Verify track in database
            var (tracks, count) = await _db.QueryTracksAsync(directoryPath: scanDir);
            Assert.True(count >= 1);
            Assert.Contains(tracks, t => t.FilePath == fakeAudio);
        }

        [Fact]
        public async Task ImportM3U_CorrectlyParsesExtinfAndFilePaths() {
            var scanner = new LibraryIndexService(_db);

            string m3uDir = Path.Combine(_tempDir, "M3UTest");
            Directory.CreateDirectory(m3uDir);

            string audio1 = Path.Combine(m3uDir, "Song1.mp3");
            string audio2 = Path.Combine(m3uDir, "Song2.mp3");
            File.WriteAllBytes(audio1, new byte[512]);
            File.WriteAllBytes(audio2, new byte[512]);

            string m3uFile = Path.Combine(m3uDir, "playlist.m3u8");
            string m3uContent = $@"#EXTM3U
#EXTINF:240,Queen - Bohemian Rhapsody
{audio1}
#EXTINF:180,Daft Punk - One More Time
{audio2}
";
            await File.WriteAllTextAsync(m3uFile, m3uContent);

            int imported = await scanner.ImportM3UPlaylistAsync(m3uFile);
            Assert.Equal(2, imported);

            var (tracks, total) = await _db.QueryTracksAsync(directoryPath: m3uDir);
            Assert.Equal(2, total);
            Assert.Contains(tracks, t => t.Title == "Bohemian Rhapsody" && t.Artist == "Queen");
            Assert.Contains(tracks, t => t.Title == "One More Time" && t.Artist == "Daft Punk");
        }

        [Fact]
        public async Task ImportiTunesLibrary_CorrectlyParsesPlistXml() {
            var scanner = new LibraryIndexService(_db);

            string itunesDir = Path.Combine(_tempDir, "iTunesTest");
            Directory.CreateDirectory(itunesDir);

            string songFile = Path.Combine(itunesDir, "TestSong.mp3");
            File.WriteAllBytes(songFile, new byte[512]);

            string itunesXml = Path.Combine(itunesDir, "iTunes Library.xml");
            string fileUri = new Uri(songFile).AbsoluteUri;

            string xmlContent = $@"<?xml version=""1.0"" encoding=""UTF-8""?>
<!DOCTYPE plist PUBLIC ""-//Apple Computer//DTD PLIST 1.0//EN"" ""http://www.apple.com/DTDs/PropertyList-1.0.dtd"">
<plist version=""1.0"">
<dict>
    <key>Tracks</key>
    <dict>
        <key>1001</key>
        <dict>
            <key>Track ID</key><integer>1001</integer>
            <key>Name</key><string>Midnight City</string>
            <key>Artist</key><string>M83</string>
            <key>Album</key><string>Hurry Up, We're Dreaming</string>
            <key>Total Time</key><integer>244000</integer>
            <key>Location</key><string>{fileUri}</string>
        </dict>
    </dict>
</dict>
</plist>";
            await File.WriteAllTextAsync(itunesXml, xmlContent);

            int imported = await scanner.ImportiTunesLibraryAsync(itunesXml);
            Assert.Equal(1, imported);

            var (tracks, total) = await _db.QueryTracksAsync(searchQuery: "Midnight City");
            Assert.Equal(1, total);
            var track = tracks[0];
            Assert.Equal("Midnight City", track.Title);
            Assert.Equal("M83", track.Artist);
            Assert.Equal("Hurry Up, We're Dreaming", track.Album);
            Assert.Equal(244000, track.DurationMs);
        }
    }
}
