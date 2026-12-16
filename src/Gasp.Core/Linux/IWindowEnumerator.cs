using System.Collections.Generic;

namespace Gasp.Linux {
    public interface IWindowEnumerator {
        IEnumerable<WindowInfo> GetActiveWindows();
    }
}
