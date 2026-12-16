using System;
using System.Text.Json;
using System.Threading.Tasks;
using Gasp.Updates;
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
