using System;
using System.Threading;
using System.Threading.Tasks;

namespace Gasp.Server {
    public interface IStreamServer : IDisposable {
        void Start(int port);
        void Stop();
    }
}
