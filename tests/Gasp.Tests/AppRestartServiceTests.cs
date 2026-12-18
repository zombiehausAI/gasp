using System;
using System.Diagnostics;
using System.IO;
using System.Threading.Tasks;
using Gasp.Updates;
using Xunit;

namespace Gasp.Tests {
    public class AppRestartServiceTests {
        [Fact]
        public async Task Launcher_StartsNewBinary_OnlyAfterOldProcessExits() {
            if (!OperatingSystem.IsLinux()) return;

            string dir = Path.Combine(Path.GetTempPath(), "gasp-restart-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(dir);
            string marker = Path.Combine(dir, "started");
            string fakeGasp = Path.Combine(dir, "fake-gasp");
            File.WriteAllText(fakeGasp, $"#!/bin/sh\ntouch \"{marker}\"\n");
            File.SetUnixFileMode(fakeGasp, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);

            // Stand-in for the running gasp: holds "the lock" for ~2s.
            using var old = Process.Start(new ProcessStartInfo("sleep", "2") { UseShellExecute = false });
            Assert.NotNull(old);

            using var helper = Process.Start(AppRestartService.BuildLauncher(old!.Id, fakeGasp));
            Assert.NotNull(helper);

            await Task.Delay(800);
            Assert.False(File.Exists(marker), "new instance must not start while the old one is still running");

            await old.WaitForExitAsync();
            for (int i = 0; i < 40 && !File.Exists(marker); i++) await Task.Delay(100);
            Assert.True(File.Exists(marker), "new instance should start once the old process has exited");

            Directory.Delete(dir, true);
        }
    }
}
