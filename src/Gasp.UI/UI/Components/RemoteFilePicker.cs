using Gasp.Linux;

namespace Gasp.App.UI.Components {
    /// <summary>
    /// Daemon-hosted stand-in for the native file dialogs. One instance per console window (scoped to its
    /// circuit); <see cref="FilePickerHost"/> renders the pending request and completes it.
    /// </summary>
    public sealed class RemoteFilePicker : IFilePicker, IDisposable {
        private TaskCompletionSource<IReadOnlyList<string>?>? _pending;

        public PickRequest? Current { get; private set; }
        public event Action? Changed;

        public Task<IReadOnlyList<string>?> PickAsync(PickRequest request) {
            _pending?.TrySetResult(null);              // a newer request replaces an abandoned one
            _pending = new TaskCompletionSource<IReadOnlyList<string>?>(TaskCreationOptions.RunContinuationsAsynchronously);
            Current = request;
            Changed?.Invoke();
            return _pending.Task;
        }

        public void Complete(IReadOnlyList<string>? result) {
            var p = _pending;
            _pending = null;
            Current = null;
            Changed?.Invoke();
            p?.TrySetResult(result);
        }

        /// <summary>The window closed with a dialog open: release whatever is waiting on it.</summary>
        public void Dispose() { _pending?.TrySetResult(null); _pending = null; }
    }
}
