using System;
using System.Collections.Generic;
using System.Linq;
using Gasp.Linux;

namespace Gasp.Audio {
    public class PlaybackDeviceInfo {
        public string Id { get; set; } = string.Empty;
        public string Name { get; set; } = string.Empty;
        public bool IsDefault { get; set; }
    }

    public class LocalAudioRoutingService {
        public List<PlaybackDeviceInfo> GetOutputDevices() {
            return LinuxAudioBackend.ListSinks()
                .Select(s => new PlaybackDeviceInfo {
                    Id = s.Id,
                    Name = s.Description,
                    IsDefault = s.IsDefault
                })
                .ToList();
        }

        public bool RouteProcessToSink(uint processId, string sinkName) {
            var inputs = LinuxAudioBackend.ListSinkInputs()
                .Where(i => i.ProcessId == processId)
                .ToList();

            if (inputs.Count == 0) {
                return false;
            }

            bool allOk = true;
            foreach (var input in inputs) {
                var (exit, _) = LinuxAudioBackend.RunPactl($"move-sink-input {input.Index} \"{sinkName}\"");
                if (exit != 0) {
                    allOk = false;
                }
            }
            return allOk;
        }
    }
}
