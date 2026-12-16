using System;
using System.IO;

namespace Gasp.Linux {
    /// <summary>
    /// One engine per user: gasp (console) and gaspd (daemon) share ~/.gasp/gasp.lock,
    /// so only one of them can run at a time. The kernel releases the lock if the process dies.
    /// </summary>
    public sealed class SingleInstanceLock : IDisposable {
        private FileStream? _stream;

        private SingleInstanceLock(FileStream stream) { _stream = stream; }

        public static SingleInstanceLock? TryAcquire(string dataDir) {
            try {
                var fs = new FileStream(Path.Combine(dataDir, "gasp.lock"),
                    FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
                return new SingleInstanceLock(fs);
            } catch (IOException) {
                return null;
            }
        }

        public void Dispose() {
            _stream?.Dispose();
            _stream = null;
        }
    }
}
