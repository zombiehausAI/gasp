using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Text.Json;
using System.Xml.Linq;

namespace Gasp.Audio {
    public class LibraryScanProgressEventArgs : EventArgs {
        public int ScannedCount { get; init; }
        public int TotalCount { get; init; }
        public string CurrentFile { get; init; } = string.Empty;
        public string FolderPath { get; init; } = string.Empty;
        public double Percentage => TotalCount > 0 ? (double)ScannedCount / TotalCount * 100.0 : 0;
    }

    public class LibraryScanCompletedEventArgs : EventArgs {
        public string FolderPath { get; init; } = string.Empty;
        public int TotalIndexed { get; init; }
        public int NewlyIndexed { get; init; }
        public int CacheHits { get; init; }
        public bool WasCancelled { get; init; }
        public TimeSpan Elapsed { get; init; }
    }

    public interface ILibraryIndexService {
        bool IsScanning { get; }
        int ScannedCount { get; }
        int TotalCount { get; }
        string CurrentFile { get; }
        string CurrentFolderPath { get; }

        event EventHandler<LibraryScanProgressEventArgs>? ProgressChanged;
        event EventHandler<LibraryScanCompletedEventArgs>? ScanCompleted;

        Task StartScanAsync(string folderPath, bool recursive = true, Action<List<LocalPlaylistTrack>>? onBatchEnqueued = null);
        void CancelScan();
        Task<int> AutoDetectAndMigrateExistingDataAsync(CancellationToken ct = default);
        Task<int> ImportM3UPlaylistAsync(string m3uPath, CancellationToken ct = default);
        Task<int> ImportiTunesLibraryAsync(string itunesXmlPath, CancellationToken ct = default);
    }

    public class LibraryIndexService : ILibraryIndexService, IDisposable {
        private readonly ILibraryDatabaseService _db;
        private CancellationTokenSource? _scanCts;
        private readonly SemaphoreSlim _scanLock = new(1, 1);

        public bool IsScanning { get; private set; }
        public int ScannedCount { get; private set; }
        public int TotalCount { get; private set; }
        public string CurrentFile { get; private set; } = string.Empty;
        public string CurrentFolderPath { get; private set; } = string.Empty;

        public event EventHandler<LibraryScanProgressEventArgs>? ProgressChanged;
        public event EventHandler<LibraryScanCompletedEventArgs>? ScanCompleted;

        private static readonly HashSet<string> SupportedExtensions = new(StringComparer.OrdinalIgnoreCase) {
            ".mp3", ".wav", ".m4a", ".aac", ".flac", ".wma", ".aiff", ".ogg"
        };

        public LibraryIndexService(ILibraryDatabaseService db) {
            _db = db;
        }

        public async Task StartScanAsync(string folderPath, bool recursive = true, Action<List<LocalPlaylistTrack>>? onBatchEnqueued = null) {
            if (string.IsNullOrWhiteSpace(folderPath) || !Directory.Exists(folderPath)) {
                return;
            }

            await _scanLock.WaitAsync();
            try {
                if (IsScanning) {
                    return;
                }

                _scanCts?.Dispose();
                _scanCts = new CancellationTokenSource();
                IsScanning = true;
                ScannedCount = 0;
                TotalCount = 0;
                CurrentFile = string.Empty;
                CurrentFolderPath = folderPath;
            } finally {
                _scanLock.Release();
            }

            var token = _scanCts.Token;

            // Run detached on thread pool so the caller and UI return immediately
            _ = Task.Run(async () => {
                var sw = System.Diagnostics.Stopwatch.StartNew();
                int newlyIndexed = 0;
                int cacheHits = 0;
                int totalProcessed = 0;
                bool cancelled = false;

                try {
                    await _db.InitializeAsync();

                    // Pre-fetch existing SQLite index map for instant O(1) differential diffing
                    var cachedMap = await _db.GetCachedIndexMapAsync(token);

                    var filePaths = new List<string>();
                    var dirQueue = new Queue<string>();
                    var visitedDirs = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

                    dirQueue.Enqueue(folderPath);
                    try {
                        visitedDirs.Add(Path.GetFullPath(folderPath).TrimEnd('\\', '/'));
                    } catch {
                        visitedDirs.Add(folderPath);
                    }

                    while (dirQueue.Count > 0 && !token.IsCancellationRequested) {
                        string currentDir = dirQueue.Dequeue();

                        try {
                            foreach (var f in Directory.EnumerateFiles(currentDir, "*.*", SearchOption.TopDirectoryOnly)) {
                                if (token.IsCancellationRequested) break;
                                if (SupportedExtensions.Contains(Path.GetExtension(f))) {
                                    filePaths.Add(f);
                                }
                            }
                        } catch (Exception ex) {
                            Console.WriteLine($"[LibraryScanner] Error enumerating files in {currentDir}: {ex.Message}");
                        }

                        if (recursive) {
                            try {
                                foreach (var subDir in Directory.EnumerateDirectories(currentDir, "*", SearchOption.TopDirectoryOnly)) {
                                    if (token.IsCancellationRequested) break;
                                    try {
                                        string fullSub = Path.GetFullPath(subDir).TrimEnd('\\', '/');
                                        if (visitedDirs.Add(fullSub)) {
                                            dirQueue.Enqueue(subDir);
                                        }
                                    } catch {
                                        if (visitedDirs.Add(subDir)) {
                                            dirQueue.Enqueue(subDir);
                                        }
                                    }
                                }
                            } catch (Exception ex) {
                                Console.WriteLine($"[LibraryScanner] Error enumerating subdirs in {currentDir}: {ex.Message}");
                            }
                        }
                    }

                    TotalCount = filePaths.Count;
                    NotifyProgress();

                    var dbBatch = new List<LibraryTrackRecord>(200);
                    var playerBatch = new List<LocalPlaylistTrack>(200);
                    var notifyTimer = System.Diagnostics.Stopwatch.StartNew();

                    for (int i = 0; i < filePaths.Count; i++) {
                        if (token.IsCancellationRequested) {
                            cancelled = true;
                            break;
                        }

                        string filePath = filePaths[i];
                        CurrentFile = Path.GetFileName(filePath);
                        totalProcessed++;
                        ScannedCount = i + 1;

                        try {
                            var fi = new FileInfo(filePath);
                            if (fi.Exists) {
                                long currentTicks = fi.LastWriteTimeUtc.Ticks;
                                long currentSize = fi.Length;

                                if (cachedMap.TryGetValue(filePath, out var cached) &&
                                    cached.LastModifiedTicks == currentTicks &&
                                    cached.FileSize == currentSize) {
                                    // Ultra-fast Cache Hit: Zero audio file opening needed!
                                    cacheHits++;

                                    if (onBatchEnqueued != null) {
                                        playerBatch.Add(new LocalPlaylistTrack {
                                            Id = cached.Id,
                                            FilePath = filePath,
                                            Title = cached.Title,
                                            Artist = cached.Artist,
                                            Album = cached.Album,
                                            Duration = TimeSpan.FromMilliseconds(cached.DurationMs)
                                        });
                                    }
                                } else {
                                    // New or Modified: Extract tags & duration
                                    var track = LocalMusicPlayerService.ExtractTrackMetadata(filePath);
                                    var record = LibraryTrackRecord.FromPlaylistTrack(track, fi);
                                    dbBatch.Add(record);
                                    newlyIndexed++;

                                    if (onBatchEnqueued != null) {
                                        playerBatch.Add(track);
                                    }
                                }
                            }
                        } catch (Exception ex) {
                            Console.WriteLine($"[LibraryScanner] Error indexing {filePath}: {ex.Message}");
                        }

                        // Flush DB batch when ready
                        if (dbBatch.Count >= 200 || (i == filePaths.Count - 1 && dbBatch.Count > 0)) {
                            await _db.UpsertBatchAsync(dbBatch, token);
                            dbBatch.Clear();
                        }

                        // Flush player batch if streaming tracks into active playlist
                        if (playerBatch.Count >= 100 || (i == filePaths.Count - 1 && playerBatch.Count > 0)) {
                            onBatchEnqueued?.Invoke(new List<LocalPlaylistTrack>(playerBatch));
                            playerBatch.Clear();
                        }

                        // Throttle UI progress notifications to avoid dispatch flood
                        if (notifyTimer.ElapsedMilliseconds > 120 || i == filePaths.Count - 1) {
                            NotifyProgress();
                            notifyTimer.Restart();
                        }
                    }

                    // Flush any remaining DB records
                    if (dbBatch.Count > 0) {
                        await _db.UpsertBatchAsync(dbBatch, token);
                        dbBatch.Clear();
                    }
                    if (playerBatch.Count > 0) {
                        onBatchEnqueued?.Invoke(new List<LocalPlaylistTrack>(playerBatch));
                        playerBatch.Clear();
                    }
                } catch (OperationCanceledException) {
                    cancelled = true;
                } catch (Exception ex) {
                    Console.WriteLine($"[LibraryScanner] Scan failure: {ex.Message}");
                } finally {
                    sw.Stop();
                    IsScanning = false;

                    ScanCompleted?.Invoke(this, new LibraryScanCompletedEventArgs {
                        FolderPath = folderPath,
                        TotalIndexed = totalProcessed,
                        NewlyIndexed = newlyIndexed,
                        CacheHits = cacheHits,
                        WasCancelled = cancelled,
                        Elapsed = sw.Elapsed
                    });

                    NotifyProgress();
                }
            }, token);
        }

        public void CancelScan() {
            _scanCts?.Cancel();
        }

        private void NotifyProgress() {
            ProgressChanged?.Invoke(this, new LibraryScanProgressEventArgs {
                ScannedCount = ScannedCount,
                TotalCount = TotalCount,
                CurrentFile = CurrentFile,
                FolderPath = CurrentFolderPath
            });
        }

        public void Dispose() {
            _scanCts?.Dispose();
            _scanLock.Dispose();
        }

        public async Task<int> AutoDetectAndMigrateExistingDataAsync(CancellationToken ct = default) {
            try {
                await _db.InitializeAsync();
                int existingCount = await _db.GetTotalTrackCountAsync(ct);
                if (existingCount > 0) {
                    return 0;
                }

                int totalMigrated = 0;
                string userProfile = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
                string gaspDir = Path.Combine(userProfile, ".gasp");

                // 1. Migrate saved playlists (~/.gasp/playlists)
                string playlistsDir = Path.Combine(gaspDir, "playlists");
                if (Directory.Exists(playlistsDir)) {
                    var jsonFiles = Directory.EnumerateFiles(playlistsDir, "*.json", SearchOption.TopDirectoryOnly);
                    var batch = new List<LibraryTrackRecord>();

                    foreach (var jf in jsonFiles) {
                        if (ct.IsCancellationRequested) break;
                        try {
                            string content = await File.ReadAllTextAsync(jf, ct);
                            var tracks = JsonSerializer.Deserialize<List<LocalPlaylistTrack>>(content);
                            if (tracks != null) {
                                foreach (var t in tracks) {
                                    if (File.Exists(t.FilePath)) {
                                        var fi = new FileInfo(t.FilePath);
                                        batch.Add(LibraryTrackRecord.FromPlaylistTrack(t, fi));
                                    }
                                }
                            }
                        } catch { }
                    }

                    if (batch.Count > 0) {
                        await _db.UpsertBatchAsync(batch, ct);
                        totalMigrated += batch.Count;
                    }

                    // Also check for M3U playlists
                    var m3uFiles = Directory.EnumerateFiles(playlistsDir, "*.m3u*", SearchOption.TopDirectoryOnly);
                    foreach (var m3u in m3uFiles) {
                        if (ct.IsCancellationRequested) break;
                        totalMigrated += await ImportM3UPlaylistAsync(m3u, ct);
                    }
                }

                // 2. Check iTunes library XML in standard location
                string itunesPath = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyMusic), "iTunes", "iTunes Music Library.xml");
                if (!File.Exists(itunesPath)) {
                    itunesPath = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyMusic), "iTunes", "iTunes Library.xml");
                }
                if (File.Exists(itunesPath)) {
                    totalMigrated += await ImportiTunesLibraryAsync(itunesPath, ct);
                }

                // 3. Configured folders (~/.gasp/music_folders.json) are preserved
                // for the user to browse or scan on-demand via the Studio Library modal,
                // but are never automatically scanned on startup to prevent boot crash loops.

                return totalMigrated;
            } catch (Exception ex) {
                Console.WriteLine($"[LibraryScanner] Auto-migration error: {ex.Message}");
                return 0;
            }
        }

        public async Task<int> ImportM3UPlaylistAsync(string m3uPath, CancellationToken ct = default) {
            if (!File.Exists(m3uPath)) return 0;

            try {
                await _db.InitializeAsync();
                var lines = await File.ReadAllLinesAsync(m3uPath, ct);
                var records = new List<LibraryTrackRecord>();
                string baseDir = Path.GetDirectoryName(m3uPath) ?? string.Empty;

                string currentTitle = string.Empty;
                string currentArtist = string.Empty;
                long currentDurationMs = 0;

                foreach (var rawLine in lines) {
                    if (ct.IsCancellationRequested) break;
                    string line = rawLine.Trim();
                    if (string.IsNullOrWhiteSpace(line)) continue;

                    if (line.StartsWith("#EXTINF:", StringComparison.OrdinalIgnoreCase)) {
                        string info = line.Substring(8).Trim();
                        int commaIdx = info.IndexOf(',');
                        if (commaIdx >= 0) {
                            string secStr = info.Substring(0, commaIdx).Trim();
                            if (int.TryParse(secStr, out int sec) && sec > 0) {
                                currentDurationMs = sec * 1000L;
                            }
                            string titleArtist = info.Substring(commaIdx + 1).Trim();
                            if (titleArtist.Contains(" - ")) {
                                var parts = titleArtist.Split(" - ", 2);
                                currentArtist = parts[0].Trim();
                                currentTitle = parts[1].Trim();
                            } else {
                                currentTitle = titleArtist;
                                currentArtist = "Unknown Artist";
                            }
                        }
                    } else if (!line.StartsWith("#")) {
                        string resolvedPath = Path.IsPathRooted(line) ? line : Path.GetFullPath(Path.Combine(baseDir, line));
                        if (File.Exists(resolvedPath)) {
                            var fi = new FileInfo(resolvedPath);
                            records.Add(new LibraryTrackRecord {
                                Id = Guid.NewGuid().ToString(),
                                FilePath = resolvedPath,
                                DirectoryPath = Path.GetDirectoryName(resolvedPath) ?? string.Empty,
                                FileName = Path.GetFileName(resolvedPath),
                                Title = string.IsNullOrWhiteSpace(currentTitle) ? Path.GetFileNameWithoutExtension(resolvedPath) : currentTitle,
                                Artist = string.IsNullOrWhiteSpace(currentArtist) ? "Unknown Artist" : currentArtist,
                                Album = string.Empty,
                                DurationMs = currentDurationMs,
                                Format = Path.GetExtension(resolvedPath).TrimStart('.').ToUpperInvariant(),
                                FileSize = fi.Length,
                                LastModifiedTicks = fi.LastWriteTimeUtc.Ticks,
                                IndexedAtUtc = DateTime.UtcNow
                            });
                        }

                        currentTitle = string.Empty;
                        currentArtist = string.Empty;
                        currentDurationMs = 0;
                    }
                }

                if (records.Count > 0) {
                    await _db.UpsertBatchAsync(records, ct);
                }

                return records.Count;
            } catch (Exception ex) {
                Console.WriteLine($"[LibraryScanner] Error importing M3U: {ex.Message}");
                return 0;
            }
        }

        public async Task<int> ImportiTunesLibraryAsync(string itunesXmlPath, CancellationToken ct = default) {
            if (!File.Exists(itunesXmlPath)) return 0;

            try {
                await _db.InitializeAsync();
                var doc = XDocument.Load(itunesXmlPath);
                var records = new List<LibraryTrackRecord>();

                var tracksDict = doc.Descendants("key")
                    .FirstOrDefault(k => k.Value == "Tracks")
                    ?.ElementsAfterSelf("dict")
                    .FirstOrDefault();

                if (tracksDict == null) return 0;

                foreach (var trackElem in tracksDict.Elements("dict")) {
                    if (ct.IsCancellationRequested) break;

                    string? location = null;
                    string name = string.Empty;
                    string artist = "Unknown Artist";
                    string album = string.Empty;
                    long totalTimeMs = 0;

                    var elements = trackElem.Elements().ToList();
                    for (int i = 0; i < elements.Count - 1; i++) {
                        if (elements[i].Name.LocalName == "key") {
                            string key = elements[i].Value;
                            var valElem = elements[i + 1];

                            switch (key) {
                                case "Location":
                                    location = valElem.Value;
                                    break;
                                case "Name":
                                    name = valElem.Value;
                                    break;
                                case "Artist":
                                    artist = valElem.Value;
                                    break;
                                case "Album":
                                    album = valElem.Value;
                                    break;
                                case "Total Time":
                                    if (long.TryParse(valElem.Value, out long ms)) {
                                        totalTimeMs = ms;
                                    }
                                    break;
                            }
                        }
                    }

                    if (!string.IsNullOrEmpty(location)) {
                        try {
                            string fileUri = location.Replace("file://localhost/", "file:///");
                            if (Uri.TryCreate(fileUri, UriKind.Absolute, out var uri)) {
                                string localPath = uri.LocalPath;
                                if (File.Exists(localPath)) {
                                    var fi = new FileInfo(localPath);
                                    records.Add(new LibraryTrackRecord {
                                        Id = Guid.NewGuid().ToString(),
                                        FilePath = localPath,
                                        DirectoryPath = Path.GetDirectoryName(localPath) ?? string.Empty,
                                        FileName = Path.GetFileName(localPath),
                                        Title = string.IsNullOrWhiteSpace(name) ? Path.GetFileNameWithoutExtension(localPath) : name,
                                        Artist = artist,
                                        Album = album,
                                        DurationMs = totalTimeMs,
                                        Format = Path.GetExtension(localPath).TrimStart('.').ToUpperInvariant(),
                                        FileSize = fi.Length,
                                        LastModifiedTicks = fi.LastWriteTimeUtc.Ticks,
                                        IndexedAtUtc = DateTime.UtcNow
                                    });
                                }
                            }
                        } catch { }
                    }

                    if (records.Count >= 500) {
                        await _db.UpsertBatchAsync(records, ct);
                        records.Clear();
                    }
                }

                if (records.Count > 0) {
                    await _db.UpsertBatchAsync(records, ct);
                }

                return records.Count;
            } catch (Exception ex) {
                Console.WriteLine($"[LibraryScanner] Error importing iTunes XML: {ex.Message}");
                return 0;
            }
        }
    }
}
