using System;
using System.Text.Json;
using System.Threading.Tasks;
using Gasp.Updates;
using System.IO;
using System.Threading;
using System.Net.Http;
using Xunit;

namespace Gasp.Tests {
    public class UpdateServiceTests {
        [Fact]
        public void UpdateResponse_DeserializesProperlyFromJson() {
            string json = @"{
                ""projectId"": ""d2e8813f-2a03-4b5d-b3e3-3a2d066e48b0"",
                ""softwareSlug"": ""gasp"",
                ""softwareName"": ""gasp"",
                ""latestVersion"": ""1.0.4"",
                ""isUpdateAvailable"": true,
                ""currentVersion"": ""1.0.0"",
                ""releaseDateUtc"": ""2026-09-19T17:23:44.4652104Z"",
                ""downloadUrl"": ""/downloads/GaspSetup-v1.0.4.msi"",
                ""fileSizeBytes"": 65732209,
                ""osPlatform"": ""Windows"",
                ""isMandatory"": false,
                ""changelogSummary"": [
                    ""Feature A"",
                    ""Improvement B""
                ]
            }";

            var response = JsonSerializer.Deserialize<UpdateResponse>(json);

            Assert.NotNull(response);
            Assert.Equal("gasp", response.SoftwareSlug);
            Assert.Equal("1.0.4", response.LatestVersion);
            Assert.True(response.IsUpdateAvailable);
            Assert.Equal(2, response.ChangelogSummary.Count);
            Assert.Equal(65732209, response.FileSizeBytes);
        }

        [Fact]
        public void UpdateCheckResult_FactoryMethods_ReturnExpectedStatuses() {
            var info = new UpdateResponse {
                SoftwareName = "gasp",
                LatestVersion = "1.0.4",
                IsUpdateAvailable = true
            };

            var avail = UpdateCheckResult.Available(info);
            Assert.Equal(UpdateStatus.UpdateAvailable, avail.Status);
            Assert.Equal(info, avail.UpdateInfo);

            var notAvail = UpdateCheckResult.NotAvailable(info);
            Assert.Equal(UpdateStatus.UpToDate, notAvail.Status);

            var failed = UpdateCheckResult.Failed("Connection timeout");
            Assert.Equal(UpdateStatus.Error, failed.Status);
            Assert.Equal("Connection timeout", failed.ErrorMessage);
        }

        private class MockHttpMessageHandler : HttpMessageHandler {
            private readonly string _responseJson;
            public MockHttpMessageHandler(string responseJson) {
                _responseJson = responseJson;
            }
            protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) {
                var response = new HttpResponseMessage(System.Net.HttpStatusCode.OK) {
                    Content = new StringContent(_responseJson, System.Text.Encoding.UTF8, "application/json")
                };
                return Task.FromResult(response);
            }
        }

        [Fact]
        public void UpdateService_CurrentVersion_IsValid() {
            var service = new UpdateService();
            Assert.NotNull(service.CurrentVersion);
            Assert.True(service.CurrentVersion.Major >= 1);
        }
    }
}

namespace Gasp.Tests {
    public class UpdateSelectionTests {
        private const string Releases = @"[
            {""tag_name"":""v1.2.0"",""prerelease"":true,""assets"":[]},
            {""tag_name"":""v1.1.0"",""draft"":false,""prerelease"":false,""body"":""notes"",""assets"":[
                {""name"":""gasp-v1.1.0-linux-x64.tar.gz"",""browser_download_url"":""https://x/gasp-v1.1.0-linux-x64.tar.gz"",""size"":42},
                {""name"":""gasp-v1.1.0-linux-x64.tar.gz.sha256"",""browser_download_url"":""https://x/gasp-v1.1.0-linux-x64.tar.gz.sha256""},
                {""name"":""install.sh"",""browser_download_url"":""https://x/install.sh""}]},
            {""tag_name"":""v1.0.0"",""assets"":[]}
        ]";

        [Fact]
        public void SelectUpdate_PicksNewestStableWithTarballAndChecksum() {
            var info = UpdateService.SelectUpdate(Releases, new Version(1, 0, 0), includePrereleases: false);
            Assert.NotNull(info);
            Assert.Equal("1.1.0", info!.LatestVersion);
            Assert.EndsWith("-linux-x64.tar.gz", info.DownloadUrl);
            Assert.EndsWith(".sha256", info.ChecksumUrl);
            Assert.Equal(42, info.FileSizeBytes);
        }

        [Fact]
        public void SelectUpdate_IncludesPrereleasesOnlyWhenAsked() {
            var info = UpdateService.SelectUpdate(Releases, new Version(1, 0, 0), includePrereleases: true);
            Assert.Equal("1.2.0", info!.LatestVersion);
        }

        [Fact]
        public void SelectUpdate_ReturnsNullWhenCurrent() {
            Assert.Null(UpdateService.SelectUpdate(Releases, new Version(1, 1, 0), false));
        }

        [Fact]
        public void Normalize_TreatsFourPartAssemblyVersionAsThreePart() {
            Assert.Equal(new Version(1, 0, 0), UpdateService.Normalize(new Version(1, 0, 0, 0)));
        }
    }

    public class UpdateCoordinatorTests {
        private class FakeService : IUpdateService {
            public Version CurrentVersion => new Version(1, 0, 0);
            public int Installs;
            public Task<UpdateCheckResult> CheckForUpdatesAsync(bool pre = false, CancellationToken ct = default) =>
                Task.FromResult(UpdateCheckResult.Available(new UpdateResponse { LatestVersion = "1.1.0", DownloadUrl = "https://x/a.tar.gz" }));
            public Task<string?> DownloadUpdateAsync(UpdateResponse r, IProgress<double>? progress = null, CancellationToken ct = default) {
                progress?.Report(100);
                return Task.FromResult<string?>("/tmp/a.tar.gz");
            }
            public Task<(bool Success, string Output)> InstallUpdateAsync(string p, CancellationToken ct = default) {
                Installs++;
                return Task.FromResult((true, ""));
            }
        }

        private static string TempDir() => Path.Combine(Path.GetTempPath(), "gasp-upd-" + Guid.NewGuid().ToString("N"));

        [Fact]
        public async Task Check_ShowsNotification_ButNeverInstallsOnItsOwn() {
            var svc = new FakeService();
            using var c = new UpdateCoordinator(svc, TempDir());
            await c.CheckAsync();
            Assert.True(c.NotificationVisible);
            Assert.Equal(UpdatePhase.Available, c.Phase);
            Assert.Equal(0, svc.Installs);
        }

        [Fact]
        public async Task Defer_HidesBanner_AndPersistsPerVersion() {
            string dir = TempDir();
            using (var c = new UpdateCoordinator(new FakeService(), dir)) {
                await c.CheckAsync();
                c.Defer();
                Assert.False(c.NotificationVisible);
                Assert.NotNull(c.Available);
            }
            using var c2 = new UpdateCoordinator(new FakeService(), dir);
            await c2.CheckAsync();
            Assert.False(c2.NotificationVisible);
        }

        [Fact]
        public async Task Install_RunsDownloadThenInstall_AndEndsInstalled() {
            var svc = new FakeService();
            using var c = new UpdateCoordinator(svc, TempDir());
            await c.CheckAsync();
            await c.InstallAsync();
            Assert.Equal(UpdatePhase.Installed, c.Phase);
            Assert.Equal(1, svc.Installs);
            Assert.Equal(100, c.Progress);
        }
    }
}
