using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;

namespace Gasp.Linux {
    /// <summary>
    /// Enumerates active audio-producing applications via PipeWire/PulseAudio sink-inputs.
    /// Works identically on both Wayland and X11 without compositor-specific APIs.
    /// </summary>
    public class PulseAudioWindowEnumerator : IWindowEnumerator {
        public IEnumerable<WindowInfo> GetActiveWindows() {
            var map = new Dictionary<uint, WindowInfo>();
            uint myPid = (uint)Environment.ProcessId;

            foreach (var input in LinuxAudioBackend.ListSinkInputs()) {
                if (input.ProcessId == 0 || input.ProcessId == myPid) {
                    continue;
                }

                string procName = input.AppName;
                if (string.IsNullOrWhiteSpace(procName)) {
                    try {
                        using var p = Process.GetProcessById((int)input.ProcessId);
                        procName = p.ProcessName;
                    } catch {
                        procName = "Audio App";
                    }
                }

                if (!map.ContainsKey(input.ProcessId)) {
                    map[input.ProcessId] = new WindowInfo {
                        Handle = (nint)input.Index,
                        ProcessId = input.ProcessId,
                        ProcessName = procName,
                        Title = input.MediaName
                    };
                }
            }

            return map.Values.OrderBy(w => w.ProcessName).ToList();
        }
    }
}
