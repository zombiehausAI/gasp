using System;
using System.IO;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace Gasp.Updates {
    public enum UpdatePhase { Idle, Available, Downloading, Installing, Installed, Failed }

    /// <summary>
    /// Shared update state for the UI: background checks, optional download+install with progress,
    /// and per-version deferral. Updates are never applied without the user asking for it.
    /// </summary>
    public class UpdateCoordinator : IDisposable {
        private static readonly TimeSpan StartupDelay = TimeSpan.FromSeconds(8);
        private static readonly TimeSpan CheckInterval = TimeSpan.FromHours(6);

        private readonly IUpdateService _service;
        private readonly string _statePath;
        private readonly CancellationTokenSource _cts = new();
        private readonly object _gate = new();
        private int _started;
        private bool _installedDismissed;
        private string _deferredVersion = "";

        public UpdateCoordinator(IUpdateService service, string? stateDir = null) {
            _service = service;
            stateDir ??= Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".gasp");
            _statePath = Path.Combine(stateDir, "update-state.json");
            LoadState();
        }

        public event Action? Changed;

        public UpdatePhase Phase { get; private set; } = UpdatePhase.Idle;
        public UpdateResponse? Available { get; private set; }
        public double Progress { get; private set; }
        public string? Error { get; private set; }
        public bool IsChecking { get; private set; }
        public string CurrentVersion => _service.CurrentVersion.ToString(3);

        public bool IsDeferred => Available != null && _deferredVersion == Available.LatestVersion;

        /// <summary>True when the banner should show: an update is known and the user hasn't deferred it.</summary>
        public bool NotificationVisible => Available != null && Phase switch {
            UpdatePhase.Idle => false,
            UpdatePhase.Available or UpdatePhase.Failed => !IsDeferred,
            UpdatePhase.Installed => !_installedDismissed,
            _ => true
        };

        public void StartBackgroundChecks() {
            if (Interlocked.Exchange(ref _started, 1) == 1) {
                return;
            }
            _ = Task.Run(async () => {
                try {
                    await Task.Delay(StartupDelay, _cts.Token);
                    while (!_cts.IsCancellationRequested) {
                        await CheckAsync();
                        await Task.Delay(CheckInterval, _cts.Token);
                    }
                } catch (OperationCanceledException) { }
            });
        }

        public async Task<UpdateCheckResult> CheckAsync(bool includePrereleases = false) {
            if (Phase is UpdatePhase.Downloading or UpdatePhase.Installing or UpdatePhase.Installed) {
                return UpdateCheckResult.NotAvailable();
            }
            IsChecking = true;
            Changed?.Invoke();
            var result = await _service.CheckForUpdatesAsync(includePrereleases, _cts.Token);
            lock (_gate) {
                IsChecking = false;
                if (result.Status == UpdateStatus.UpdateAvailable && result.UpdateInfo != null) {
                    Available = result.UpdateInfo;
                    Phase = UpdatePhase.Available;
                    Error = null;
                } else if (result.Status == UpdateStatus.UpToDate) {
                    Available = null;
                    Phase = UpdatePhase.Idle;
                }
            }
            Changed?.Invoke();
            return result;
        }

        /// <summary>User chose "Later": hide the banner for this version. Still installable from Settings.</summary>
        public void Defer() {
            if (Phase == UpdatePhase.Installed) {
                _installedDismissed = true;
            } else if (Available != null) {
                _deferredVersion = Available.LatestVersion;
                SaveState();
            }
            Changed?.Invoke();
        }

        public async Task InstallAsync() {
            var release = Available;
            if (release == null || Phase is UpdatePhase.Downloading or UpdatePhase.Installing) {
                return;
            }
            if (string.IsNullOrWhiteSpace(release.DownloadUrl)) {
                Fail("This release has no Linux tarball attached.");
                return;
            }
            try {
                Error = null;
                Progress = 0;
                Phase = UpdatePhase.Downloading;
                Changed?.Invoke();

                var progress = new InlineProgress(p => {
                    Progress = p;
                    Changed?.Invoke();
                });
                string? tarball = await _service.DownloadUpdateAsync(release, progress, _cts.Token);
                if (tarball == null) {
                    Fail("Download failed.");
                    return;
                }

                Phase = UpdatePhase.Installing;
                Changed?.Invoke();
                var (ok, output) = await _service.InstallUpdateAsync(tarball, _cts.Token);
                if (!ok) {
                    Fail("Install failed: " + LastLines(output));
                    return;
                }
                _installedDismissed = false;
                Phase = UpdatePhase.Installed;
                Changed?.Invoke();
            } catch (OperationCanceledException) {
                Phase = UpdatePhase.Available;
                Changed?.Invoke();
            } catch (Exception ex) {
                Fail(ex.Message);
            }
        }

        // Progress<T> posts to the thread pool, which reorders updates and races with the final state.
        private sealed class InlineProgress : IProgress<double> {
            private readonly Action<double> _handler;
            public InlineProgress(Action<double> handler) => _handler = handler;
            public void Report(double value) => _handler(value);
        }

        private void Fail(string message) {
            Error = message;
            Phase = UpdatePhase.Failed;
            Changed?.Invoke();
        }

        private static string LastLines(string text, int count = 4) {
            var lines = text.Split('\n', StringSplitOptions.RemoveEmptyEntries);
            return string.Join(" | ", lines[Math.Max(0, lines.Length - count)..]).Trim();
        }

        private void LoadState() {
            try {
                if (File.Exists(_statePath)) {
                    using var doc = JsonDocument.Parse(File.ReadAllText(_statePath));
                    if (doc.RootElement.TryGetProperty("deferredVersion", out var v)) {
                        _deferredVersion = v.GetString() ?? "";
                    }
                }
            } catch { }
        }

        private void SaveState() {
            try {
                Directory.CreateDirectory(Path.GetDirectoryName(_statePath)!);
                File.WriteAllText(_statePath, JsonSerializer.Serialize(new { deferredVersion = _deferredVersion }));
            } catch { }
        }

        public void Dispose() {
            _cts.Cancel();
            _cts.Dispose();
        }
    }
}
