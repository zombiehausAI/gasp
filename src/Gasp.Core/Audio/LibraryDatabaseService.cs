using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Data.Sqlite;

namespace Gasp.Audio {
    public class LibraryTrackRecord {
        public string Id { get; set; } = Guid.NewGuid().ToString();
        public string FilePath { get; set; } = string.Empty;
        public string DirectoryPath { get; set; } = string.Empty;
        public string FileName { get; set; } = string.Empty;
        public string Title { get; set; } = "Unknown Title";
        public string Artist { get; set; } = "Unknown Artist";
        public string Album { get; set; } = string.Empty;
        public long DurationMs { get; set; }
        public string Format { get; set; } = string.Empty;
        public long FileSize { get; set; }
        public long LastModifiedTicks { get; set; }
        public DateTime IndexedAtUtc { get; set; } = DateTime.UtcNow;

        public TimeSpan Duration => TimeSpan.FromMilliseconds(DurationMs);

        public LocalPlaylistTrack ToPlaylistTrack() {
            return new LocalPlaylistTrack {
                Id = Id,
                FilePath = FilePath,
                Title = Title,
                Artist = Artist,
                Album = Album,
                Duration = Duration
            };
        }

        public static LibraryTrackRecord FromPlaylistTrack(LocalPlaylistTrack track, FileInfo fi) {
            string dir = Path.GetDirectoryName(track.FilePath) ?? string.Empty;
            string fn = Path.GetFileName(track.FilePath);
            string ext = Path.GetExtension(track.FilePath).TrimStart('.').ToUpperInvariant();
            return new LibraryTrackRecord {
                Id = track.Id,
                FilePath = track.FilePath,
                DirectoryPath = dir,
                FileName = fn,
                Title = string.IsNullOrWhiteSpace(track.Title) ? Path.GetFileNameWithoutExtension(track.FilePath) : track.Title,
                Artist = string.IsNullOrWhiteSpace(track.Artist) ? "Unknown Artist" : track.Artist,
                Album = track.Album ?? string.Empty,
                DurationMs = (long)track.Duration.TotalMilliseconds,
                Format = ext,
                FileSize = fi.Exists ? fi.Length : 0,
                LastModifiedTicks = fi.Exists ? fi.LastWriteTimeUtc.Ticks : 0,
                IndexedAtUtc = DateTime.UtcNow
            };
        }
    }

    public class SubfolderNode {
        public string FullPath { get; set; } = string.Empty;
        public string Name { get; set; } = string.Empty;
        public int DirectTrackCount { get; set; }
        public int TotalTrackCount { get; set; }
        public List<SubfolderNode> Children { get; set; } = new();
    }

    public interface ILibraryDatabaseService {
        string DatabasePath { get; }
        Task InitializeAsync();
        Task<Dictionary<string, (long LastModifiedTicks, long FileSize, string Id, string Title, string Artist, string Album, long DurationMs)>> GetCachedIndexMapAsync(CancellationToken ct = default);
        Task UpsertBatchAsync(IEnumerable<LibraryTrackRecord> tracks, CancellationToken ct = default);
        Task RemoveMissingTracksAsync(IEnumerable<string> filePaths, CancellationToken ct = default);
        Task RemoveTracksUnderDirectoryAsync(string directoryPath, CancellationToken ct = default);
        Task<(List<LibraryTrackRecord> Tracks, int TotalCount)> QueryTracksAsync(
            string? directoryPath = null,
            bool recursive = true,
            string? searchQuery = null,
            string? formatFilter = null,
            string? sourceFilter = null,
            string? sortColumn = "Title",
            bool sortDescending = false,
            int page = 1,
            int pageSize = 100,
            CancellationToken ct = default);
        Task<List<LibraryTrackRecord>> GetTracksForFolderAsync(string directoryPath, bool recursive = true, CancellationToken ct = default);
        Task<List<SubfolderNode>> GetFolderTreeAsync(IEnumerable<string> rootFolders, CancellationToken ct = default);
        Task<int> GetTotalTrackCountAsync(CancellationToken ct = default);
    }

    public class LibraryDatabaseService : ILibraryDatabaseService, IDisposable {
        private readonly string _dbPath;
        private readonly string _connectionString;
        private readonly SemaphoreSlim _writeLock = new(1, 1);
        private bool _isInitialized;

        public string DatabasePath => _dbPath;

        public LibraryDatabaseService(string? customDbPath = null) {
            if (!string.IsNullOrWhiteSpace(customDbPath)) {
                _dbPath = customDbPath;
                string? parent = Path.GetDirectoryName(_dbPath);
                if (!string.IsNullOrEmpty(parent) && !Directory.Exists(parent)) {
                    Directory.CreateDirectory(parent);
                }
            } else {
                string userProfile = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
                string gaspDir = Path.Combine(userProfile, ".gasp");
                if (!Directory.Exists(gaspDir)) {
                    Directory.CreateDirectory(gaspDir);
                }
                _dbPath = Path.Combine(gaspDir, "library.db");
            }

            var csb = new SqliteConnectionStringBuilder {
                DataSource = _dbPath,
                Mode = SqliteOpenMode.ReadWriteCreate,
                Cache = SqliteCacheMode.Shared,
                Pooling = true,
                DefaultTimeout = 30
            };
            _connectionString = csb.ToString();
        }

        public async Task InitializeAsync() {
            if (_isInitialized) return;

            await _writeLock.WaitAsync();
            try {
                if (_isInitialized) return;

                using var conn = new SqliteConnection(_connectionString);
                await conn.OpenAsync();

                // Apply high-performance SQLite PRAGMAs
                using (var pragmaCmd = conn.CreateCommand()) {
                    pragmaCmd.CommandText = @"
                        PRAGMA journal_mode = WAL;
                        PRAGMA synchronous = NORMAL;
                        PRAGMA cache_size = -64000;
                        PRAGMA temp_store = MEMORY;
                        PRAGMA mmap_size = 268435456;
                    ";
                    await pragmaCmd.ExecuteNonQueryAsync();
                }

                // Create optimized tables and indexes
                using (var cmd = conn.CreateCommand()) {
                    cmd.CommandText = @"
                        CREATE TABLE IF NOT EXISTS tracks (
                            id TEXT PRIMARY KEY,
                            file_path TEXT NOT NULL UNIQUE,
                            directory_path TEXT NOT NULL,
                            file_name TEXT NOT NULL,
                            title TEXT NOT NULL,
                            artist TEXT NOT NULL,
                            album TEXT,
                            duration_ms INTEGER NOT NULL,
                            format TEXT NOT NULL,
                            file_size INTEGER NOT NULL,
                            last_modified_ticks INTEGER NOT NULL,
                            indexed_at_utc TEXT NOT NULL
                        );

                        CREATE UNIQUE INDEX IF NOT EXISTS idx_tracks_file_path ON tracks(file_path);
                        CREATE INDEX IF NOT EXISTS idx_tracks_directory ON tracks(directory_path);
                        CREATE INDEX IF NOT EXISTS idx_tracks_artist ON tracks(artist);
                        CREATE INDEX IF NOT EXISTS idx_tracks_title ON tracks(title);
                        CREATE INDEX IF NOT EXISTS idx_tracks_format ON tracks(format);
                    ";
                    await cmd.ExecuteNonQueryAsync();
                }

                _isInitialized = true;
            } finally {
                _writeLock.Release();
            }
        }

        public async Task<Dictionary<string, (long LastModifiedTicks, long FileSize, string Id, string Title, string Artist, string Album, long DurationMs)>> GetCachedIndexMapAsync(CancellationToken ct = default) {
            await EnsureInitializedAsync();

            var map = new Dictionary<string, (long LastModifiedTicks, long FileSize, string Id, string Title, string Artist, string Album, long DurationMs)>(StringComparer.OrdinalIgnoreCase);

            using var conn = new SqliteConnection(_connectionString);
            await conn.OpenAsync(ct);

            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT file_path, last_modified_ticks, file_size, id, title, artist, album, duration_ms FROM tracks;";

            using var reader = await cmd.ExecuteReaderAsync(ct);
            while (await reader.ReadAsync(ct)) {
                string path = reader.GetString(0);
                long ticks = reader.GetInt64(1);
                long size = reader.GetInt64(2);
                string id = reader.GetString(3);
                string title = reader.GetString(4);
                string artist = reader.GetString(5);
                string album = reader.IsDBNull(6) ? string.Empty : reader.GetString(6);
                long duration = reader.GetInt64(7);

                map[path] = (ticks, size, id, title, artist, album, duration);
            }

            return map;
        }

        public async Task UpsertBatchAsync(IEnumerable<LibraryTrackRecord> tracks, CancellationToken ct = default) {
            await EnsureInitializedAsync();

            await _writeLock.WaitAsync(ct);
            try {
                using var conn = new SqliteConnection(_connectionString);
                await conn.OpenAsync(ct);

                using var tx = conn.BeginTransaction();
                using var cmd = conn.CreateCommand();
                cmd.Transaction = tx;
                cmd.CommandText = @"
                    INSERT INTO tracks (
                        id, file_path, directory_path, file_name, title, artist, album,
                        duration_ms, format, file_size, last_modified_ticks, indexed_at_utc
                    ) VALUES (
                        $id, $file_path, $directory_path, $file_name, $title, $artist, $album,
                        $duration_ms, $format, $file_size, $last_modified_ticks, $indexed_at_utc
                    )
                    ON CONFLICT(file_path) DO UPDATE SET
                        directory_path = excluded.directory_path,
                        file_name = excluded.file_name,
                        title = excluded.title,
                        artist = excluded.artist,
                        album = excluded.album,
                        duration_ms = excluded.duration_ms,
                        format = excluded.format,
                        file_size = excluded.file_size,
                        last_modified_ticks = excluded.last_modified_ticks,
                        indexed_at_utc = excluded.indexed_at_utc;
                ";

                var pId = cmd.Parameters.Add("$id", SqliteType.Text);
                var pPath = cmd.Parameters.Add("$file_path", SqliteType.Text);
                var pDir = cmd.Parameters.Add("$directory_path", SqliteType.Text);
                var pName = cmd.Parameters.Add("$file_name", SqliteType.Text);
                var pTitle = cmd.Parameters.Add("$title", SqliteType.Text);
                var pArtist = cmd.Parameters.Add("$artist", SqliteType.Text);
                var pAlbum = cmd.Parameters.Add("$album", SqliteType.Text);
                var pDur = cmd.Parameters.Add("$duration_ms", SqliteType.Integer);
                var pFmt = cmd.Parameters.Add("$format", SqliteType.Text);
                var pSize = cmd.Parameters.Add("$file_size", SqliteType.Integer);
                var pTicks = cmd.Parameters.Add("$last_modified_ticks", SqliteType.Integer);
                var pIdx = cmd.Parameters.Add("$indexed_at_utc", SqliteType.Text);

                foreach (var t in tracks) {
                    if (ct.IsCancellationRequested) break;

                    pId.Value = t.Id;
                    pPath.Value = t.FilePath;
                    pDir.Value = t.DirectoryPath;
                    pName.Value = t.FileName;
                    pTitle.Value = t.Title;
                    pArtist.Value = t.Artist;
                    pAlbum.Value = (object?)t.Album ?? DBNull.Value;
                    pDur.Value = t.DurationMs;
                    pFmt.Value = t.Format;
                    pSize.Value = t.FileSize;
                    pTicks.Value = t.LastModifiedTicks;
                    pIdx.Value = t.IndexedAtUtc.ToString("o");

                    await cmd.ExecuteNonQueryAsync(ct);
                }

                await tx.CommitAsync(ct);
            } finally {
                _writeLock.Release();
            }
        }

        public async Task RemoveMissingTracksAsync(IEnumerable<string> filePaths, CancellationToken ct = default) {
            await EnsureInitializedAsync();

            await _writeLock.WaitAsync(ct);
            try {
                using var conn = new SqliteConnection(_connectionString);
                await conn.OpenAsync(ct);

                using var tx = conn.BeginTransaction();
                using var cmd = conn.CreateCommand();
                cmd.Transaction = tx;
                cmd.CommandText = "DELETE FROM tracks WHERE file_path = $path;";
                var pPath = cmd.Parameters.Add("$path", SqliteType.Text);

                foreach (var path in filePaths) {
                    pPath.Value = path;
                    await cmd.ExecuteNonQueryAsync(ct);
                }

                await tx.CommitAsync(ct);
            } finally {
                _writeLock.Release();
            }
        }

        public async Task RemoveTracksUnderDirectoryAsync(string directoryPath, CancellationToken ct = default) {
            await EnsureInitializedAsync();

            await _writeLock.WaitAsync(ct);
            try {
                using var conn = new SqliteConnection(_connectionString);
                await conn.OpenAsync(ct);

                using var cmd = conn.CreateCommand();
                cmd.CommandText = "DELETE FROM tracks WHERE directory_path = $dir OR directory_path LIKE $dirPrefix;";
                cmd.Parameters.AddWithValue("$dir", directoryPath);
                cmd.Parameters.AddWithValue("$dirPrefix", directoryPath.TrimEnd('\\', '/') + "%");

                await cmd.ExecuteNonQueryAsync(ct);
            } finally {
                _writeLock.Release();
            }
        }

        public async Task<(List<LibraryTrackRecord> Tracks, int TotalCount)> QueryTracksAsync(
            string? directoryPath = null,
            bool recursive = true,
            string? searchQuery = null,
            string? formatFilter = null,
            string? sourceFilter = null,
            string? sortColumn = "Title",
            bool sortDescending = false,
            int page = 1,
            int pageSize = 100,
            CancellationToken ct = default) {
            await EnsureInitializedAsync();

            var tracks = new List<LibraryTrackRecord>();
            int totalCount = 0;

            using var conn = new SqliteConnection(_connectionString);
            await conn.OpenAsync(ct);

            var sbWhere = new StringBuilder(" WHERE 1=1 ");
            var cmd = conn.CreateCommand();

            if (!string.IsNullOrWhiteSpace(directoryPath)) {
                if (recursive) {
                    sbWhere.Append(" AND (directory_path = $dir OR directory_path LIKE $dirPrefix) ");
                    cmd.Parameters.AddWithValue("$dir", directoryPath);
                    cmd.Parameters.AddWithValue("$dirPrefix", directoryPath.TrimEnd('\\', '/') + "\\%");
                } else {
                    sbWhere.Append(" AND directory_path = $dir ");
                    cmd.Parameters.AddWithValue("$dir", directoryPath);
                }
            }

            if (!string.IsNullOrWhiteSpace(searchQuery)) {
                sbWhere.Append(" AND (title LIKE $q OR artist LIKE $q OR album LIKE $q OR file_name LIKE $q) ");
                cmd.Parameters.AddWithValue("$q", $"%{searchQuery.Trim()}%");
            }

            if (!string.IsNullOrWhiteSpace(formatFilter) && !formatFilter.Equals("ALL", StringComparison.OrdinalIgnoreCase)) {
                sbWhere.Append(" AND format = $fmt ");
                cmd.Parameters.AddWithValue("$fmt", formatFilter.Trim().ToUpperInvariant());
            }

            if (!string.IsNullOrWhiteSpace(sourceFilter) && !sourceFilter.Equals("ALL", StringComparison.OrdinalIgnoreCase)) {
                if (sourceFilter.Equals("CLOUD", StringComparison.OrdinalIgnoreCase)) {
                    sbWhere.Append(" AND (file_path LIKE 'G:%' OR file_path LIKE 'P:%' OR file_path LIKE 'D:\\GoogleDrive%' OR file_path LIKE 'C:\\Users%\\OneDrive%') ");
                } else if (sourceFilter.Equals("LOCAL", StringComparison.OrdinalIgnoreCase)) {
                    sbWhere.Append(" AND NOT (file_path LIKE 'G:%' OR file_path LIKE 'P:%' OR file_path LIKE 'D:\\GoogleDrive%' OR file_path LIKE 'C:\\Users%\\OneDrive%') ");
                }
            }

            // Count Query
            cmd.CommandText = $"SELECT COUNT(*) FROM tracks {sbWhere};";
            var countResult = await cmd.ExecuteScalarAsync(ct);
            totalCount = Convert.ToInt32(countResult);

            if (totalCount == 0) {
                return (tracks, 0);
            }

            // Sanitized Sort Column
            string safeSort = sortColumn?.ToLowerInvariant() switch {
                "artist" => "artist",
                "album" => "album",
                "duration" => "duration_ms",
                "type" or "format" => "format",
                "file_name" or "filename" => "file_name",
                _ => "title"
            };
            string sortDir = sortDescending ? "DESC" : "ASC";

            int offset = Math.Max(0, (page - 1) * pageSize);
            cmd.CommandText = $@"
                SELECT id, file_path, directory_path, file_name, title, artist, album,
                       duration_ms, format, file_size, last_modified_ticks, indexed_at_utc
                FROM tracks
                {sbWhere}
                ORDER BY {safeSort} {sortDir}
                LIMIT $limit OFFSET $offset;
            ";
            cmd.Parameters.AddWithValue("$limit", pageSize);
            cmd.Parameters.AddWithValue("$offset", offset);

            using var reader = await cmd.ExecuteReaderAsync(ct);
            while (await reader.ReadAsync(ct)) {
                tracks.Add(ReadTrackRecord(reader));
            }

            return (tracks, totalCount);
        }

        public async Task<List<LibraryTrackRecord>> GetTracksForFolderAsync(string directoryPath, bool recursive = true, CancellationToken ct = default) {
            await EnsureInitializedAsync();

            var tracks = new List<LibraryTrackRecord>();
            using var conn = new SqliteConnection(_connectionString);
            await conn.OpenAsync(ct);

            using var cmd = conn.CreateCommand();
            if (recursive) {
                cmd.CommandText = @"
                    SELECT id, file_path, directory_path, file_name, title, artist, album,
                           duration_ms, format, file_size, last_modified_ticks, indexed_at_utc
                    FROM tracks
                    WHERE directory_path = $dir OR directory_path LIKE $dirPrefix
                    ORDER BY artist ASC, title ASC;
                ";
                cmd.Parameters.AddWithValue("$dir", directoryPath);
                cmd.Parameters.AddWithValue("$dirPrefix", directoryPath.TrimEnd('\\', '/') + "\\%");
            } else {
                cmd.CommandText = @"
                    SELECT id, file_path, directory_path, file_name, title, artist, album,
                           duration_ms, format, file_size, last_modified_ticks, indexed_at_utc
                    FROM tracks
                    WHERE directory_path = $dir
                    ORDER BY artist ASC, title ASC;
                ";
                cmd.Parameters.AddWithValue("$dir", directoryPath);
            }

            using var reader = await cmd.ExecuteReaderAsync(ct);
            while (await reader.ReadAsync(ct)) {
                tracks.Add(ReadTrackRecord(reader));
            }

            return tracks;
        }

        public async Task<List<SubfolderNode>> GetFolderTreeAsync(IEnumerable<string> rootFolders, CancellationToken ct = default) {
            await EnsureInitializedAsync();

            using var conn = new SqliteConnection(_connectionString);
            await conn.OpenAsync(ct);

            // Group direct track counts by directory_path
            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT directory_path, COUNT(*) FROM tracks GROUP BY directory_path;";

            var dirCounts = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
            using (var reader = await cmd.ExecuteReaderAsync(ct)) {
                while (await reader.ReadAsync(ct)) {
                    dirCounts[reader.GetString(0)] = reader.GetInt32(1);
                }
            }

            var result = new List<SubfolderNode>();

            foreach (var root in rootFolders) {
                if (string.IsNullOrWhiteSpace(root)) continue;
                string cleanRoot = root.TrimEnd('\\', '/');

                var rootNode = new SubfolderNode {
                    FullPath = cleanRoot,
                    Name = Path.GetFileName(cleanRoot) is { Length: > 0 } fn ? fn : cleanRoot,
                    DirectTrackCount = dirCounts.TryGetValue(cleanRoot, out int direct) ? direct : 0
                };

                // Find all tracked directories that start with this root
                var subDirs = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                foreach (var d in dirCounts.Keys) {
                    if (d.StartsWith(cleanRoot, StringComparison.OrdinalIgnoreCase)) {
                        subDirs.Add(d);
                    }
                }

                // Ensure all intermediate ancestor directories between cleanRoot and tracked subdirectories are present
                var ancestorsToAdd = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                foreach (var d in subDirs) {
                    string? current = Path.GetDirectoryName(d);
                    while (!string.IsNullOrEmpty(current) && current.StartsWith(cleanRoot, StringComparison.OrdinalIgnoreCase) && !current.Equals(cleanRoot, StringComparison.OrdinalIgnoreCase)) {
                        if (!subDirs.Contains(current)) {
                            ancestorsToAdd.Add(current);
                        }
                        current = Path.GetDirectoryName(current);
                    }
                }
                foreach (var anc in ancestorsToAdd) {
                    subDirs.Add(anc);
                }

                // Build tree hierarchy
                var nodeMap = new Dictionary<string, SubfolderNode>(StringComparer.OrdinalIgnoreCase) {
                    [cleanRoot] = rootNode
                };

                var sortedDirs = new List<string>(subDirs);
                sortedDirs.Sort(StringComparer.OrdinalIgnoreCase);

                foreach (var dir in sortedDirs) {
                    if (dir.Equals(cleanRoot, StringComparison.OrdinalIgnoreCase)) continue;

                    string name = Path.GetFileName(dir);
                    if (string.IsNullOrEmpty(name)) name = dir;

                    var node = new SubfolderNode {
                        FullPath = dir,
                        Name = name,
                        DirectTrackCount = dirCounts.TryGetValue(dir, out int count) ? count : 0
                    };
                    nodeMap[dir] = node;

                    string parent = Path.GetDirectoryName(dir) ?? string.Empty;
                    if (nodeMap.TryGetValue(parent, out var parentNode)) {
                        parentNode.Children.Add(node);
                    } else if (dir.StartsWith(cleanRoot, StringComparison.OrdinalIgnoreCase)) {
                        rootNode.Children.Add(node);
                    }
                }

                // Calculate cumulative total track counts with cycle safety
                ComputeTotalTrackCounts(rootNode);
                result.Add(rootNode);
            }

            return result;
        }

        private static int ComputeTotalTrackCounts(SubfolderNode node, HashSet<SubfolderNode>? visited = null) {
            visited ??= new HashSet<SubfolderNode>();
            if (!visited.Add(node)) return 0;

            int total = node.DirectTrackCount;
            foreach (var child in node.Children) {
                total += ComputeTotalTrackCounts(child, visited);
            }
            node.TotalTrackCount = total;
            return total;
        }

        public async Task<int> GetTotalTrackCountAsync(CancellationToken ct = default) {
            await EnsureInitializedAsync();

            using var conn = new SqliteConnection(_connectionString);
            await conn.OpenAsync(ct);

            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT COUNT(*) FROM tracks;";
            var res = await cmd.ExecuteScalarAsync(ct);
            return Convert.ToInt32(res);
        }

        private static LibraryTrackRecord ReadTrackRecord(SqliteDataReader reader) {
            return new LibraryTrackRecord {
                Id = reader.GetString(0),
                FilePath = reader.GetString(1),
                DirectoryPath = reader.GetString(2),
                FileName = reader.GetString(3),
                Title = reader.GetString(4),
                Artist = reader.GetString(5),
                Album = reader.IsDBNull(6) ? string.Empty : reader.GetString(6),
                DurationMs = reader.GetInt64(7),
                Format = reader.GetString(8),
                FileSize = reader.GetInt64(9),
                LastModifiedTicks = reader.GetInt64(10),
                IndexedAtUtc = DateTime.TryParse(reader.GetString(11), out var dt) ? dt : DateTime.UtcNow
            };
        }

        private async Task EnsureInitializedAsync() {
            if (!_isInitialized) {
                await InitializeAsync();
            }
        }

        public void Dispose() {
            _writeLock.Dispose();
        }
    }
}
