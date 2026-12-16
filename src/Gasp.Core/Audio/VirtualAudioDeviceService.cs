using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using Gasp.Linux;

namespace Gasp.Audio {
    public class VirtualAudioDeviceStatus {
        public bool IsInstalled { get; set; }
        public string? CableInputId { get; set; }
        public string? CableOutputId { get; set; }
        public string? MicCableInputId { get; set; }
        public string? MicCableOutputId { get; set; }
        public string? DefaultPlaybackDeviceId { get; set; }
        public string? DefaultPlaybackDeviceName { get; set; }
        public bool IsRoutedToCable { get; set; }
        public string AudioServerName { get; set; } = string.Empty;
        public string StatusMessage { get; set; } = string.Empty;
    }

    /// <summary>
    /// Manages virtual PipeWire/PulseAudio null-sinks (gasp_sink, gasp_mic) and
    /// 1-click default playback routing + speaker restoration.
    /// </summary>
    public class VirtualAudioDeviceService {
        public const string VirtualSinkName = "gasp_sink";
        public const string VirtualMicSinkName = "gasp_mic";

        private string? _previousDefaultSink;
        private int? _gaspSinkModuleId;
        private int? _gaspMicModuleId;

        public VirtualAudioDeviceStatus GetStatus() {
            var sinks = LinuxAudioBackend.ListSinks();
            var defaultSink = sinks.FirstOrDefault(s => s.IsDefault);
            var gaspSink = sinks.FirstOrDefault(s => s.Name == VirtualSinkName);
            var gaspMic = sinks.FirstOrDefault(s => s.Name == VirtualMicSinkName);

            bool installed = gaspSink != null;
            bool routed = defaultSink != null && defaultSink.Name == VirtualSinkName;

            return new VirtualAudioDeviceStatus {
                IsInstalled = installed,
                CableInputId = gaspSink?.Id,
                CableOutputId = gaspSink != null ? $"{VirtualSinkName}.monitor" : null,
                MicCableInputId = gaspMic?.Id,
                MicCableOutputId = gaspMic != null ? $"{VirtualMicSinkName}.monitor" : null,
                DefaultPlaybackDeviceId = defaultSink?.Id,
                DefaultPlaybackDeviceName = defaultSink?.Name ?? "Unknown",
                IsRoutedToCable = routed,
                AudioServerName = LinuxAudioBackend.DetectAudioServer(),
                StatusMessage = installed
                    ? (routed ? "Active: System audio routed to gasp_sink" : "Virtual sinks ready")
                    : "Virtual sinks not created (click Setup Virtual Audio)"
            };
        }

        public Task<(bool Success, string Message)> SetupVirtualAudioAsync() {
            return Task.Run(() => {
                if (!LinuxAudioBackend.IsPactlAvailable()) {
                    return (false, "pactl not found. Install pulseaudio-utils (or pipewire-pulse).");
                }

                var sinks = LinuxAudioBackend.ListSinks();
                if (sinks.All(s => s.Name != VirtualSinkName)) {
                    var (exit, output) = LinuxAudioBackend.RunPactl(
                        $"load-module module-null-sink sink_name={VirtualSinkName} sink_properties=device.description=\"Gasp_Broadcast_Sink\"");
                    if (exit != 0) {
                        return (false, $"Failed to create {VirtualSinkName}: {output}");
                    }
                    if (int.TryParse(output.Trim(), out int modId)) {
                        _gaspSinkModuleId = modId;
                    }
                }

                if (sinks.All(s => s.Name != VirtualMicSinkName)) {
                    var (exit, output) = LinuxAudioBackend.RunPactl(
                        $"load-module module-null-sink sink_name={VirtualMicSinkName} sink_properties=device.description=\"Gasp_Virtual_Mic\"");
                    if (exit == 0 && int.TryParse(output.Trim(), out int modId)) {
                        _gaspMicModuleId = modId;
                    }
                }

                string currentDefault = LinuxAudioBackend.GetDefaultSink();
                if (!string.IsNullOrEmpty(currentDefault) && currentDefault != VirtualSinkName) {
                    _previousDefaultSink = currentDefault;
                }

                bool switched = LinuxAudioBackend.SetDefaultSink(VirtualSinkName);
                return switched
                    ? (true, $"Created {VirtualSinkName} and routed default audio.")
                    : (false, $"Created {VirtualSinkName}, but could not set default sink.");
            });
        }

        public Task<(bool Success, string Message)> RestorePhysicalSpeakersAsync() {
            return Task.Run(() => {
                string? target = _previousDefaultSink;
                if (string.IsNullOrEmpty(target)) {
                    target = LinuxAudioBackend.ListSinks()
                        .FirstOrDefault(s => s.Name != VirtualSinkName && s.Name != VirtualMicSinkName)?.Name;
                }

                if (string.IsNullOrEmpty(target)) {
                    return (false, "No physical playback sink found to restore.");
                }

                bool ok = LinuxAudioBackend.SetDefaultSink(target);
                return ok
                    ? (true, $"Restored default playback to {target}.")
                    : (false, $"Failed to restore default sink to {target}.");
            });
        }

        public void TeardownVirtualSinks() {
            if (_gaspSinkModuleId.HasValue) {
                LinuxAudioBackend.RunPactl($"unload-module {_gaspSinkModuleId.Value}");
                _gaspSinkModuleId = null;
            }
            if (_gaspMicModuleId.HasValue) {
                LinuxAudioBackend.RunPactl($"unload-module {_gaspMicModuleId.Value}");
                _gaspMicModuleId = null;
            }
        }
    }
}
