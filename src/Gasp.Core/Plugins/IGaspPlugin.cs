using System;
using System.Collections.Generic;

namespace Gasp.Plugins {
    public interface IGaspPlugin {
        string Name { get; }
        string Version { get; }
        string Author { get; }
        void Initialize(IGaspHost host);
        void Shutdown();
    }

    public interface IUiExtension {
        string CardTitle { get; }
        Type ComponentType { get; }
    }
}
