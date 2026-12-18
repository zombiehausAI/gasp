using System;
using System.IO;
using System.Linq;
using Gasp.Admin;
using Xunit;

namespace Gasp.Tests {
    public class RemoteAdminTests : IDisposable {
        private readonly string _dir = Path.Combine(Path.GetTempPath(), "gasp-admin-" + Guid.NewGuid().ToString("N"));
        public RemoteAdminTests() { Directory.CreateDirectory(_dir); }
        public void Dispose() { try { Directory.Delete(_dir, true); } catch { } }

        [Fact]
        public void Key_is_valid_once_created_and_never_stored_in_clear() {
            var store = new ApiKeyStore(_dir);
            var (entry, key) = store.Create("laptop");
            Assert.StartsWith("gasp_", key);
            Assert.Equal("laptop", store.Validate(key)?.Name);
            Assert.DoesNotContain(key, File.ReadAllText(Path.Combine(_dir, "api_keys.json")));
            Assert.Equal(entry.Id, store.List().Single().Id);
        }

        [Fact]
        public void Wrong_empty_and_tampered_keys_are_rejected() {
            var store = new ApiKeyStore(_dir);
            var (_, key) = store.Create("a");
            Assert.Null(store.Validate(null));
            Assert.Null(store.Validate(""));
            Assert.Null(store.Validate("gasp_nope"));
            Assert.Null(store.Validate(key + "x"));
            Assert.Null(store.Validate(key.Substring("gasp_".Length)));
        }

        [Fact]
        public void Several_keys_work_independently_and_revoke_only_removes_one() {
            var store = new ApiKeyStore(_dir);
            var (_, k1) = store.Create("laptop");
            var (e2, k2) = store.Create("phone");
            Assert.NotNull(store.Validate(k1));
            Assert.NotNull(store.Validate(k2));
            Assert.True(store.Revoke("laptop"));
            Assert.Null(store.Validate(k1));
            Assert.NotNull(store.Validate(k2));
            Assert.True(store.Revoke(e2.Id));          // by id
            Assert.False(store.HasKeys);
            Assert.False(store.Revoke("laptop"));
        }

        [Fact]
        public void Duplicate_and_blank_names_are_refused_and_keys_persist_across_instances() {
            var store = new ApiKeyStore(_dir);
            var (_, key) = store.Create("Laptop");
            Assert.Throws<InvalidOperationException>(() => store.Create("laptop"));
            Assert.Throws<ArgumentException>(() => store.Create("  "));
            Assert.NotNull(new ApiKeyStore(_dir).Validate(key));   // survives a daemon restart
        }

        [Fact]
        public void Revocation_by_another_process_is_seen_without_restart() {
            var daemon = new ApiKeyStore(_dir);
            var (_, key) = daemon.Create("cli");
            Assert.NotNull(daemon.Validate(key));
            new ApiKeyStore(_dir).Revoke("cli");                   // `gaspd key revoke` in another process
            Assert.Null(daemon.Validate(key));
        }

        [Theory]
        [InlineData("studio", "http://studio:9697")]
        [InlineData("studio:9000", "http://studio:9000")]
        [InlineData("https://studio.lan", "https://studio.lan:9697")]
        [InlineData("https://studio.lan:8443/some/path?x=1", "https://studio.lan:8443")]
        [InlineData("  192.168.1.20  ", "http://192.168.1.20:9697")]
        public void Addresses_are_normalised(string input, string expected) =>
            Assert.Equal(expected, ConnectionStore.NormalizeUrl(input));

        [Theory]
        [InlineData("")]
        [InlineData("ftp://x")]
        public void Bad_addresses_are_rejected(string input) =>
            Assert.Throws<ArgumentException>(() => ConnectionStore.NormalizeUrl(input));

        [Fact]
        public void Connections_can_be_added_edited_found_and_removed() {
            var store = new ConnectionStore(_dir);
            var a = store.Save(new RemoteConnection { Name = "Studio", Url = "studio", Key = "gasp_1" });
            var b = store.Save(new RemoteConnection { Name = "Garage", Url = "garage:9000", Key = "gasp_2" });
            Assert.Equal(2, store.List().Count);
            Assert.Equal("gasp_2", store.Find("garage")!.Key);          // by name, case-insensitive
            Assert.Equal("Studio", store.Find(a.Id)!.Name);             // by id

            a.Key = "gasp_new";
            store.Save(a);                                              // same id = update
            Assert.Equal(2, store.List().Count);
            Assert.Equal("gasp_new", store.Find(a.Id)!.Key);

            Assert.Throws<InvalidOperationException>(() => store.Save(new RemoteConnection { Name = "studio", Url = "x", Key = "k" }));
            Assert.Throws<ArgumentException>(() => store.Save(new RemoteConnection { Name = "n", Url = "x", Key = "" }));
            Assert.True(store.Remove("Garage"));
            Assert.Single(store.List());
        }

        [Fact]
        public void Login_url_carries_the_escaped_key_and_plain_http_over_a_network_is_flagged() {
            var c = new RemoteConnection { Url = "http://10.0.0.5:9697", Key = "gasp_a+b/c" };
            Assert.Equal("http://10.0.0.5:9697/_gasp/login?key=gasp_a%2Bb%2Fc", ConnectionStore.LoginUrl(c));
            Assert.True(ConnectionStore.IsPlainHttpOverNetwork(c));
            Assert.False(ConnectionStore.IsPlainHttpOverNetwork(new RemoteConnection { Url = "http://127.0.0.1:9697" }));
            Assert.False(ConnectionStore.IsPlainHttpOverNetwork(new RemoteConnection { Url = "https://10.0.0.5:9697" }));
        }

        [Fact]
        public void Fingerprints_normalise_from_any_common_form_and_format_for_display() {
            Assert.Equal("abcd12", ConnectionStore.NormalizeFingerprint("AB:CD:12"));
            Assert.Equal("abcd12", ConnectionStore.NormalizeFingerprint(" ab cd 12 "));
            Assert.Equal("AB:CD:12", ConnectionStore.FormatFingerprint("abcd12"));
            Assert.Equal("", ConnectionStore.NormalizeFingerprint(null));
        }

        [Fact]
        public void A_trusted_certificate_survives_an_edit_but_not_a_change_of_address() {
            var store = new ConnectionStore(_dir);
            var c = store.Save(new RemoteConnection { Name = "Studio", Url = "https://studio:9697", Key = "gasp_k" });
            c.TrustedCertSha256 = "abcd12"; store.Save(c);

            var renamed = store.Find(c.Id)!; renamed.Name = "Main studio"; store.Save(renamed);
            Assert.Equal("abcd12", store.Find(c.Id)!.TrustedCertSha256);

            var moved = store.Find(c.Id)!; moved.Url = "https://elsewhere:9697"; moved.TrustedCertSha256 = "abcd12"; store.Save(moved);
            Assert.Null(store.Find(c.Id)!.TrustedCertSha256);   // a pin belongs to one address; a new address must be re-trusted
        }

        [Fact]
        public async System.Threading.Tasks.Task Testing_an_unreachable_daemon_reports_it_instead_of_throwing() {
            var r = await ConnectionStore.TestAsync(new RemoteConnection { Url = "http://127.0.0.1:1", Key = "gasp_x" });
            Assert.False(r.Reachable);
            Assert.False(string.IsNullOrWhiteSpace(r.Message));
        }
    }
}
