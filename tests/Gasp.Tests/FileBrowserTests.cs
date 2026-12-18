using System;
using System.IO;
using System.Linq;
using Gasp.Linux;
using Xunit;

namespace Gasp.Tests {
    public class FileBrowserTests : IDisposable {
        private readonly string _root = Path.Combine(Path.GetTempPath(), "gasp-fb-" + Guid.NewGuid().ToString("N"));

        public FileBrowserTests() {
            Directory.CreateDirectory(Path.Combine(_root, "Albums", "Rock"));
            Directory.CreateDirectory(Path.Combine(_root, ".hidden"));
            File.WriteAllText(Path.Combine(_root, "b.mp3"), "x");
            File.WriteAllText(Path.Combine(_root, "A.FLAC"), "x");
            File.WriteAllText(Path.Combine(_root, "notes.txt"), "x");
            File.WriteAllText(Path.Combine(_root, ".secret.mp3"), "x");
        }
        public void Dispose() { try { Directory.Delete(_root, true); } catch { } }

        [Fact]
        public void Folders_come_first_then_files_alphabetically_and_hidden_entries_are_skipped() {
            var l = DirectoryListing.List(_root, null, showHidden: false, dirsOnly: false);
            Assert.Null(l.Error);
            Assert.Equal(new[] { "Albums", "A.FLAC", "b.mp3", "notes.txt" }, l.Entries.Select(e => e.Name).ToArray());
        }

        [Fact]
        public void Hidden_entries_appear_when_asked() {
            var l = DirectoryListing.List(_root, null, showHidden: true, dirsOnly: false);
            Assert.Contains(l.Entries, e => e.Name == ".hidden");
            Assert.Contains(l.Entries, e => e.Name == ".secret.mp3");
        }

        [Fact]
        public void Filters_apply_to_files_but_never_hide_folders() {
            var l = DirectoryListing.List(_root, new[] { "*.mp3", "*.flac" }, false, false);
            Assert.Equal(new[] { "Albums", "A.FLAC", "b.mp3" }, l.Entries.Select(e => e.Name).ToArray());   // case-insensitive
        }

        [Fact]
        public void Folder_mode_lists_only_folders() {
            var l = DirectoryListing.List(_root, null, false, dirsOnly: true);
            Assert.All(l.Entries, e => Assert.True(e.IsDirectory));
            Assert.Single(l.Entries);
        }

        [Fact]
        public void A_missing_path_falls_back_to_the_nearest_existing_parent_with_a_note() {
            var l = DirectoryListing.List(Path.Combine(_root, "Albums", "gone", "deeper"), null, false, false);
            Assert.Equal(Path.Combine(_root, "Albums"), l.Path);
            Assert.NotNull(l.Error);
            Assert.Contains(l.Entries, e => e.Name == "Rock");
        }

        [Fact]
        public void A_file_path_lists_its_folder_and_parent_navigation_works() {
            var l = DirectoryListing.List(Path.Combine(_root, "b.mp3"), null, false, false);
            Assert.Equal(_root, l.Path);
            var child = DirectoryListing.List(Path.Combine(_root, "Albums"), null, false, false);
            Assert.Equal(_root, child.Parent);
            Assert.Null(DirectoryListing.List("/", null, false, true).Parent);   // nothing above the root
        }

        [Fact]
        public void Tilde_and_blank_resolve_to_home() {
            Assert.Equal(DirectoryListing.Home, DirectoryListing.List("~", null, false, true).Path);
            Assert.Equal(DirectoryListing.Home, DirectoryListing.List("  ", null, false, true).Path);
        }

        [Fact]
        public void Windows_style_filters_parse_and_match() {
            var f = FileFilter.Parse("Audio (*.mp3;*.wav)|*.mp3;*.wav|All Files (*.*)|*.*");
            Assert.Equal(2, f.Count);
            Assert.Equal("Audio (*.mp3;*.wav)", f[0].Label);
            Assert.True(FileFilter.Matches("song.WAV", f[0].Patterns));
            Assert.False(FileFilter.Matches("song.txt", f[0].Patterns));
            Assert.True(FileFilter.Matches("anything.xyz", f[1].Patterns));
            Assert.Empty(FileFilter.Parse(null));
            Assert.True(FileFilter.Matches("x", Array.Empty<string>()));
        }

        [Fact]
        public async System.Threading.Tasks.Task Dialogs_report_cancel_and_pick_through_the_picker() {
            var fake = new FakePicker(new[] { "/music/a.mp3", "/music/b.mp3" });
            var open = new OpenFileDialog { Multiselect = true };
            Assert.True(await open.ShowDialogAsync(fake));
            Assert.Equal(new[] { "/music/a.mp3", "/music/b.mp3" }, open.FileNames);
            Assert.Equal("/music/a.mp3", open.FileName);

            Assert.False(await new OpenFolderDialog().ShowDialogAsync(new FakePicker(null)));   // cancelled
            var folder = new OpenFolderDialog();
            Assert.True(await folder.ShowDialogAsync(new FakePicker(new[] { "/music" })));
            Assert.Equal("/music", folder.FolderName);

            var save = new SaveFileDialog { FileName = "mix.m3u8" };
            Assert.True(await save.ShowDialogAsync(new FakePicker(new[] { "/p/mix.m3u8" })));
            Assert.Equal("/p/mix.m3u8", save.FileName);
        }

        private sealed class FakePicker : IFilePicker {
            private readonly string[]? _r;
            public FakePicker(string[]? r) { _r = r; }
            public System.Threading.Tasks.Task<System.Collections.Generic.IReadOnlyList<string>?> PickAsync(PickRequest request) =>
                System.Threading.Tasks.Task.FromResult<System.Collections.Generic.IReadOnlyList<string>?>(_r);
        }
    }
}
