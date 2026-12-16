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

        private readonly HashSet<uint> _mutedByGasp = new();

        public bool SetProcessMute(uint processId, bool mute) {
            bool ok = false;
            foreach (var input in LinuxAudioBackend.ListSinkInputs().Where(i => i.ProcessId == processId)) {
                var (exit, _) = LinuxAudioBackend.RunPactl($"set-sink-input-mute {input.Index} {(mute ? 1 : 0)}");
                ok |= exit == 0;
            }
            if (ok) {
                if (mute) _mutedByGasp.Add(processId); else _mutedByGasp.Remove(processId);
            }
            return ok;
        }

        public void UnmuteProcess(uint processId) => SetProcessMute(processId, false);

        public bool IsProcessMuted(uint processId) => _mutedByGasp.Contains(processId);

        /// <summary>Unmutes every app gasp muted locally (called on startup/shutdown so nothing stays silent).</summary>
        public void RestoreAllMuted() {
            foreach (var pid in _mutedByGasp.ToList()) UnmuteProcess(pid);
            _mutedByGasp.Clear();
        }

        public void UnmuteAllSessions() {
            foreach (var input in LinuxAudioBackend.ListSinkInputs()) {
                LinuxAudioBackend.RunPactl($"set-sink-input-mute {input.Index} 0");
            }
            _mutedByGasp.Clear();
        }
    }
}
