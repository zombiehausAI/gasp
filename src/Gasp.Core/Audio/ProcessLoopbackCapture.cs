using System;
using System.Diagnostics;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using Gasp.Linux;

namespace Gasp.Audio {
    public enum AudioCaptureMode {
        DefaultLoopback,
        VirtualAudioCable,
        ProcessSpecific
    }

    /// <summary>
    /// Captures system/application audio on Linux via PipeWire/PulseAudio monitor streams (parec).
    /// Outputs 44.1kHz 16-bit stereo PCM chunks to AudioStream.
    /// </summary>
    public class ProcessLoopbackCapture : IAudioCaptureService {
        private readonly Channel<byte[]> _audioChannel = Channel.CreateBounded<byte[]>(
            new BoundedChannelOptions(200) { FullMode = BoundedChannelFullMode.DropOldest });

        private Process? _parecProcess;
        private CancellationTokenSource? _cts;
        private readonly object _lock = new();
        private string? _captureDeviceId;

        public ChannelReader<byte[]> AudioStream => _audioChannel.Reader;
        public AudioCaptureMode CurrentMode { get; private set; } = AudioCaptureMode.DefaultLoopback;
        public uint TargetProcessId { get; private set; }
        public bool IsCapturing { get; private set; }
        public string? LastError { get; private set; }

        public void StartCapture(uint processId) {
            StartCapture(AudioCaptureMode.ProcessSpecific, processId, null);
        }

        public void StartCapture(uint processId, string? deviceId) {
            var mode = processId > 0 ? AudioCaptureMode.ProcessSpecific : AudioCaptureMode.DefaultLoopback;
            StartCapture(mode, processId, deviceId);
        }

        public void StartCapture(AudioCaptureMode mode, uint processId = 0, string? deviceId = null) {
            lock (_lock) {
                StopCaptureInternal();
                CurrentMode = mode;
                TargetProcessId = processId;
                _captureDeviceId = deviceId;

                string targetMonitor = ResolveMonitorDevice(mode, processId, deviceId);
                _cts = new CancellationTokenSource();
                _parecProcess = LinuxAudioBackend.StartParec(targetMonitor, 44100, 2);

                if (_parecProcess == null) {
                    LastError = "parec not found. Install pulseaudio-utils / pipewire-pulse.";
                    IsCapturing = false;
                    return;
                }

                LastError = null;
                IsCapturing = true;
                var token = _cts.Token;
                var proc = _parecProcess;
                Task.Run(() => ReadLoopAsync(proc, token), token);
            }
        }

        private static string ResolveMonitorDevice(AudioCaptureMode mode, uint processId, string? explicitDeviceId) {
            if (!string.IsNullOrWhiteSpace(explicitDeviceId)) {
                return explicitDeviceId.EndsWith(".monitor", StringComparison.Ordinal)
                    ? explicitDeviceId
                    : $"{explicitDeviceId}.monitor";
            }

            if (mode == AudioCaptureMode.VirtualAudioCable) {
                return $"{VirtualAudioDeviceService.VirtualSinkName}.monitor";
            }

            if (mode == AudioCaptureMode.ProcessSpecific && processId > 0) {
                // Route the target process to gasp_sink so its audio is isolated for capture
                LinuxAudioBackend.RunPactl($"load-module module-null-sink sink_name={VirtualAudioDeviceService.VirtualSinkName}");
                var routing = new LocalAudioRoutingService();
                if (routing.RouteProcessToSink(processId, VirtualAudioDeviceService.VirtualSinkName)) {
                    return $"{VirtualAudioDeviceService.VirtualSinkName}.monitor";
                }
            }

            string defSink = LinuxAudioBackend.GetDefaultSink();
            return string.IsNullOrWhiteSpace(defSink) ? "@DEFAULT_MONITOR@" : $"{defSink}.monitor";
        }

        private async Task ReadLoopAsync(Process proc, CancellationToken ct) {
            byte[] buffer = new byte[1764 * 2]; // ~20ms at 44.1kHz stereo 16-bit
            try {
                var stream = proc.StandardOutput.BaseStream;
                while (!ct.IsCancellationRequested && !proc.HasExited) {
                    int read = await stream.ReadAsync(buffer, 0, buffer.Length, ct);
                    if (read <= 0) {
                        break;
                    }
                    byte[] chunk = new byte[read];
                    Buffer.BlockCopy(buffer, 0, chunk, 0, read);
                    _audioChannel.Writer.TryWrite(chunk);
                }
            } catch (OperationCanceledException) {
            } catch (Exception ex) {
                LastError = ex.Message;
            } finally {
                IsCapturing = false;
            }
        }

        public void StopCapture() {
            lock (_lock) {
                StopCaptureInternal();
            }
        }

        private void StopCaptureInternal() {
            _cts?.Cancel();
            _cts?.Dispose();
            _cts = null;

            if (_parecProcess != null) {
                try {
                    if (!_parecProcess.HasExited) {
                        _parecProcess.Kill(true);
                    }
                    _parecProcess.Dispose();
                } catch { }
                _parecProcess = null;
            }

            IsCapturing = false;
        }

        public void Dispose() {
            StopCapture();
            _audioChannel.Writer.TryComplete();
        }
    }
}
