using System;
using System.IO;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Moq;
using Gasp.Audio;
using Gasp.Configuration;
using Gasp.Metadata;
using Gasp.Plugins;
using Gasp.Server;
using Xunit;

namespace Gasp.Tests {
    public class PythonPluginTests {
        [Fact]
        public void PythonPlugin_FromDirectory_ParsesManifestCorrectly() {
            string tempDir = Path.Combine(Path.GetTempPath(), "gasp_test_plugin_" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(tempDir);

            try {
                var manifest = new {
                    id = "test-py-plugin",
                    name = "Test Python Plugin",
                    version = "2.1.0",
                    author = "Gasp DJ",
                    entry = "run.py",
                    description = "A unit test python plugin"
                };

                File.WriteAllText(Path.Combine(tempDir, "plugin.json"), JsonSerializer.Serialize(manifest));
                File.WriteAllText(Path.Combine(tempDir, "run.py"), "# sample python script\n");

                var plugin = PythonPlugin.FromDirectory(tempDir);
                Assert.NotNull(plugin);
                Assert.Equal("test-py-plugin", plugin.Id);
                Assert.Equal("Test Python Plugin", plugin.Name);
                Assert.Equal("2.1.0", plugin.Version);
                Assert.Equal("Gasp DJ", plugin.Author);
                Assert.Equal(Path.Combine(tempDir, "run.py"), plugin.ScriptPath);
            } finally {
                if (Directory.Exists(tempDir)) {
                    Directory.Delete(tempDir, true);
                }
            }
        }

        [Fact]
        public void PythonPlugin_FromScript_DerivesDefaultMetadata() {
            string tempScript = Path.Combine(Path.GetTempPath(), "cool_notifier_" + Guid.NewGuid().ToString("N") + ".py");
            File.WriteAllText(tempScript, "# standalone python script\n");

            try {
                var plugin = PythonPlugin.FromScript(tempScript);
                Assert.NotNull(plugin);
                Assert.StartsWith("cool_notifier_", plugin.Name);
                Assert.Equal("1.0.0", plugin.Version);
                Assert.Equal("Community", plugin.Author);
            } finally {
                if (File.Exists(tempScript)) {
                    File.Delete(tempScript);
                }
            }
        }

        [Fact]
        public void PythonPlugin_ResolvePythonExecutable_FindsPythonIfInstalled() {
            string? python = PythonPlugin.ResolvePythonExecutable(AppDomain.CurrentDomain.BaseDirectory);
            if (python == null) {
                // Skip gracefully if Python is not installed on this host
                return;
            }
            Assert.Contains("python", python.ToLowerInvariant());
        }

        [Fact]
        public async Task PythonPlugin_ExecutesAndReceivesEvents_Cleanly() {
            string tempDir = Path.Combine(Path.GetTempPath(), "gasp_e2e_py_" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(tempDir);

            string logFile = Path.Combine(tempDir, "output.log");
            string scriptFile = Path.Combine(tempDir, "main.py");

            // Simple self-contained python test script that responds to stdin JSON events
            string pythonCode = $@"
import sys
import json

log_path = r""{logFile}""

def log(msg):
    with open(log_path, ""a"", encoding=""utf-8"") as f:
        f.write(msg + ""\n"")
        f.flush()

log(""STARTED"")
for line in sys.stdin:
    line = line.strip()
    if not line:
        continue
    try:
        data = json.loads(line)
        msg_type = data.get(""type"")
        if msg_type == ""init"":
            station = data.get(""station"", {{}}).get(""station_name"", """")
            log(f""INIT:{{station}}"")
        elif msg_type == ""event"":
            evt = data.get(""event"")
            if evt == ""metadata_changed"":
                track = data.get(""data"", {{}}).get(""title"", """")
                log(f""TRACK:{{track}}"")
            elif evt == ""broadcasting_state_changed"":
                is_live = data.get(""data"", {{}}).get(""is_live"", False)
                log(f""LIVE:{{is_live}}"")
        elif msg_type == ""shutdown"":
            log(""SHUTDOWN"")
            break
    except Exception as e:
        log(f""ERROR:{{e}}"")
";
            File.WriteAllText(scriptFile, pythonCode);

            if (string.IsNullOrEmpty(PythonPlugin.ResolvePythonExecutable(tempDir))) {
                // Skip test gracefully if Python is not installed on the system
                return;
            }

            var plugin = new PythonPlugin(scriptFile);

            var hostMock = new Mock<IGaspHost>();
            var broadcast = new BroadcastHub();
            var metaMock = new Mock<IMetadataService>();
            var profileManagerMock = new Mock<IProfileManager>();
            var profile = new GaspProfile { StationName = "Unit Test FM", Port = 9000 };
            profileManagerMock.Setup(p => p.CurrentProfile).Returns(profile);

            hostMock.Setup(h => h.Broadcast).Returns(broadcast);
            hostMock.Setup(h => h.Metadata).Returns(metaMock.Object);
            hostMock.Setup(h => h.ProfileManager).Returns(profileManagerMock.Object);

            try {
                plugin.Initialize(hostMock.Object);

                // Wait for process to start and produce init log
                for (int i = 0; i < 50 && (!File.Exists(logFile) || !SafeReadAllText(logFile).Contains("INIT:")); i++) {
                    await Task.Delay(100);
                }

                // Trigger metadata event
                metaMock.Raise(m => m.MetadataChanged += null, metaMock.Object, new MediaMetadata {
                    Title = "Bohemian Rhapsody",
                    Artist = "Queen",
                    Album = "A Night at the Opera",
                    Duration = TimeSpan.FromSeconds(354)
                });

                for (int i = 0; i < 50 && (!File.Exists(logFile) || !SafeReadAllText(logFile).Contains("TRACK:")); i++) {
                    await Task.Delay(100);
                }

                // Trigger broadcast state event
                broadcast.StartBroadcasting(System.Threading.Channels.Channel.CreateUnbounded<byte[]>().Reader);

                for (int i = 0; i < 50 && (!File.Exists(logFile) || !SafeReadAllText(logFile).Contains("LIVE:")); i++) {
                    await Task.Delay(100);
                }

                plugin.Shutdown();
                await Task.Delay(300);

                Assert.True(File.Exists(logFile), "Python plugin did not create output log file.");
                string logContent = SafeReadAllText(logFile);
                Assert.Contains("STARTED", logContent);
                Assert.Contains("INIT:Unit Test FM", logContent);
                Assert.Contains("TRACK:Bohemian Rhapsody", logContent);
                Assert.Contains("LIVE:True", logContent);
                Assert.Contains("SHUTDOWN", logContent);
            } finally {
                plugin.Dispose();
                if (Directory.Exists(tempDir)) {
                    try {
                        Directory.Delete(tempDir, true);
                    } catch { }
                }
            }
        }

        [Fact]
        public async Task PythonPlugin_WithGaspSdk_ExecutesAndReceivesEvents() {
            string tempDir = Path.Combine(Path.GetTempPath(), "gasp_sdk_py_" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(tempDir);

            // Locate src/Plugins/gasp.py by walking upwards from BaseDirectory
            string? currentDir = AppDomain.CurrentDomain.BaseDirectory;
            string? sourceSdk = null;
            while (currentDir != null) {
                string candidate = Path.Combine(currentDir, "src", "Gasp.Core", "Plugins", "gasp.py");
                if (File.Exists(candidate)) {
                    sourceSdk = candidate;
                    break;
                }
                currentDir = Directory.GetParent(currentDir)?.FullName;
            }

            Assert.True(sourceSdk != null && File.Exists(sourceSdk), $"Could not find source gasp.py. Searched up from {AppDomain.CurrentDomain.BaseDirectory}");
            string destSdk = Path.Combine(tempDir, "gasp.py");
            File.Copy(sourceSdk!, destSdk, true);

            string logFile = Path.Combine(tempDir, "sdk_output.log");
            string scriptFile = Path.Combine(tempDir, "main.py");

            string pythonCode = $@"
import os
import sys
from gasp import GaspPlugin, TrackInfo

log_path = r""{logFile}""

class MyPlugin(GaspPlugin):
    def on_init(self, station_info):
        with open(log_path, ""a"", encoding=""utf-8"") as f:
            f.write(f""SDK_INIT:{{self.station_name}}\n"")
            f.flush()

    def on_metadata_changed(self, track: TrackInfo):
        with open(log_path, ""a"", encoding=""utf-8"") as f:
            f.write(f""SDK_TRACK:{{track.artist}} - {{track.title}}\n"")
            f.flush()

    def on_broadcast_state_changed(self, is_live: bool):
        with open(log_path, ""a"", encoding=""utf-8"") as f:
            f.write(f""SDK_LIVE:{{is_live}}\n"")
            f.flush()

    def on_shutdown(self):
        with open(log_path, ""a"", encoding=""utf-8"") as f:
            f.write(""SDK_SHUTDOWN\n"")
            f.flush()

if __name__ == ""__main__"":
    plugin = MyPlugin()
    plugin.run()
";
            File.WriteAllText(scriptFile, pythonCode);

            if (string.IsNullOrEmpty(PythonPlugin.ResolvePythonExecutable(tempDir))) {
                // Skip test gracefully if Python is not installed on the system
                return;
            }

            var plugin = new PythonPlugin(scriptFile);
            var hostMock = new Mock<IGaspHost>();
            var broadcast = new BroadcastHub();
            var metaMock = new Mock<IMetadataService>();
            var profileManagerMock = new Mock<IProfileManager>();
            var profile = new GaspProfile { StationName = "Retro Synthwave Radio", Port = 9696 };
            profileManagerMock.Setup(p => p.CurrentProfile).Returns(profile);

            hostMock.Setup(h => h.Broadcast).Returns(broadcast);
            hostMock.Setup(h => h.Metadata).Returns(metaMock.Object);
            hostMock.Setup(h => h.ProfileManager).Returns(profileManagerMock.Object);

            try {
                plugin.Initialize(hostMock.Object);

                for (int i = 0; i < 50 && (!File.Exists(logFile) || !SafeReadAllText(logFile).Contains("SDK_INIT:")); i++) {
                    await Task.Delay(100);
                }

                metaMock.Raise(m => m.MetadataChanged += null, metaMock.Object, new MediaMetadata {
                    Title = "Resonance",
                    Artist = "HOME",
                    Album = "Odyssey",
                    Duration = TimeSpan.FromSeconds(212)
                });

                for (int i = 0; i < 50 && (!File.Exists(logFile) || !SafeReadAllText(logFile).Contains("SDK_TRACK:")); i++) {
                    await Task.Delay(100);
                }

                broadcast.StartBroadcasting(System.Threading.Channels.Channel.CreateUnbounded<byte[]>().Reader);

                for (int i = 0; i < 50 && (!File.Exists(logFile) || !SafeReadAllText(logFile).Contains("SDK_LIVE:")); i++) {
                    await Task.Delay(100);
                }

                plugin.Shutdown();
                await Task.Delay(300);

                Assert.True(File.Exists(logFile), "SDK test log file was not generated.");
                string logContent = SafeReadAllText(logFile);
                Assert.Contains("SDK_INIT:Retro Synthwave Radio", logContent);
                Assert.Contains("SDK_TRACK:HOME - Resonance", logContent);
                Assert.Contains("SDK_LIVE:True", logContent);
                Assert.Contains("SDK_SHUTDOWN", logContent);
            } finally {
                plugin.Dispose();
                if (Directory.Exists(tempDir)) {
                    try {
                        Directory.Delete(tempDir, true);
                    } catch { }
                }
            }
        }

        private static string SafeReadAllText(string path) {
            for (int i = 0; i < 20; i++) {
                try {
                    using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
                    using var reader = new StreamReader(stream, System.Text.Encoding.UTF8);
                    return reader.ReadToEnd();
                } catch (IOException) {
                    Thread.Sleep(50);
                }
            }
            using var finalStream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            using var finalReader = new StreamReader(finalStream, System.Text.Encoding.UTF8);
            return finalReader.ReadToEnd();
        }
    }
}

