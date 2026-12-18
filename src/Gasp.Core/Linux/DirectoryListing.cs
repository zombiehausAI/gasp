using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace Gasp.Linux {
    public sealed record DirEntry(string Name, string FullPath, bool IsDirectory, long Size);

    public sealed record DirListing(string Path, string? Parent, IReadOnlyList<DirEntry> Entries, string? Error, bool Truncated);

    /// <summary>Lists a directory for the in-UI file browser used by daemon-hosted consoles.</summary>
    public static class DirectoryListing {
        public const int MaxEntries = 3000;

        public static string Home => Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);

        /// <summary>
        /// Lists <paramref name="path"/>. Unreadable or missing paths fall back to the nearest existing
        /// parent (or home) with an explanatory Error, so the browser never dead-ends.
        /// </summary>
        public static DirListing List(string? path, string[]? filePatterns, bool showHidden, bool dirsOnly) {
            string resolved = Resolve(path, out string? note);
            try {
                var entries = new List<DirEntry>();
                bool truncated = false;
                foreach (var e in new DirectoryInfo(resolved).EnumerateFileSystemInfos()) {
                    if (!showHidden && e.Name.StartsWith('.')) continue;
                    bool isDir = e.Attributes.HasFlag(FileAttributes.Directory);
                    if (!isDir && (dirsOnly || (filePatterns != null && !FileFilter.Matches(e.Name, filePatterns)))) continue;
                    if (entries.Count >= MaxEntries) { truncated = true; break; }
                    entries.Add(new DirEntry(e.Name, e.FullName, isDir, isDir ? 0 : (e is FileInfo f ? f.Length : 0)));
                }
                entries = entries.OrderByDescending(x => x.IsDirectory)
                                 .ThenBy(x => x.Name, StringComparer.OrdinalIgnoreCase).ToList();
                return new DirListing(resolved, ParentOf(resolved), entries, note, truncated);
            } catch (Exception ex) when (ex is UnauthorizedAccessException or IOException) {
                string? parent = ParentOf(resolved);
                return new DirListing(resolved, parent, Array.Empty<DirEntry>(), $"Cannot read this folder: {ex.Message}", false);
            }
        }

        /// <summary>Places worth jumping to: home, root, and mounted drives.</summary>
        public static IReadOnlyList<(string Label, string Path)> QuickPlaces() {
            var places = new List<(string, string)> { ("Home", Home), ("/", "/") };
            string user = Environment.UserName;
            foreach (var root in new[] { "/mnt", "/media/" + user, "/run/media/" + user }) {
                try {
                    if (!Directory.Exists(root)) continue;
                    foreach (var d in Directory.EnumerateDirectories(root).OrderBy(x => x, StringComparer.OrdinalIgnoreCase).Take(12))
                        places.Add((System.IO.Path.GetFileName(d), d));
                } catch { }
            }
            return places;
        }

        private static string Resolve(string? path, out string? note) {
            note = null;
            if (string.IsNullOrWhiteSpace(path)) return Home;
            path = path.Trim();
            if (path == "~") path = Home;
            else if (path.StartsWith("~/")) path = System.IO.Path.Combine(Home, path.Substring(2));
            string full;
            try { full = System.IO.Path.GetFullPath(path); } catch { note = $"'{path}' is not a valid path."; return Home; }
            if (Directory.Exists(full)) return full;

            if (File.Exists(full)) return System.IO.Path.GetDirectoryName(full) ?? Home;
            // Walk up to the closest folder that exists so a stale path still lands somewhere sensible.
            string? up = System.IO.Path.GetDirectoryName(full);
            while (!string.IsNullOrEmpty(up) && !Directory.Exists(up)) up = System.IO.Path.GetDirectoryName(up);
            note = $"'{full}' does not exist here.";
            return string.IsNullOrEmpty(up) ? Home : up;
        }

        private static string? ParentOf(string p) {
            var parent = System.IO.Path.GetDirectoryName(p.TrimEnd('/'));
            return string.IsNullOrEmpty(parent) ? (p == "/" ? null : "/") : parent;
        }
    }
}
