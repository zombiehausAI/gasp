using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using Gasp.Linux;

namespace Gasp.Audio {
    public class MicrophoneCaptureService : IMicrophoneCaptureService {
        private readonly Channel<byte[]> _micChannel = Channel.CreateBounded<byte[]>(
            new BoundedChannelOptions(200) { FullMode = BoundedChannelFullMode.DropOldest });

        private readonly VoiceChangerProcessor _voiceChanger;
        private Process? _parecProcess;
        private Process? _monitorPacat;
        private Process? _virtualPacat;
        private CancellationTokenSource? _cts;
        private readonly object _lock = new();

        public ChannelReader<byte[]> MicrophoneStream => _micChannel.Reader;
        public string CurrentEffect { get; set; } = "Normal";

        public bool IsMonitoring { get; set; }
        public bool IsMicTestMode { get; set; }
        public float InputLevel { get; private set; }
        public string? VirtualOutputDeviceId { get; private set; }
        public bool IsVirtualOutputActive => _virtualPacat != null && !_virtualPacat.HasExited;

        public MicrophoneCaptureService(VoiceChangerProcessor voiceChanger) {
            _voiceChanger = voiceChanger;
        }

        public IEnumerable<MicrophoneDevice> GetDevices() {
            return LinuxAudioBackend.ListSources(includeMonitors: false)
                .Select(s => new MicrophoneDevice {
                    Id = s.Id,
                    Name = s.Description
                })
                .ToList();
        }

        public void StartCapture(string? deviceId = null) {
            lock (_lock) {
                StopCaptureInternal();
                _cts = new CancellationTokenSource();
                _parecProcess = LinuxAudioBackend.StartParec(deviceId, 44100, 2);
                if (_parecProcess == null) {
                    return;
                }

                if (IsMonitoring) {
                    _monitorPacat = LinuxAudioBackend.StartPacat(null, 44100, 2, "gasp-mic-monitor");
                }

                if (!string.IsNullOrWhiteSpace(VirtualOutputDeviceId)) {
                    _virtualPacat = LinuxAudioBackend.StartPacat(VirtualOutputDeviceId, 44100, 2, "gasp-virtual-mic");
                }

                var proc = _parecProcess;
                var token = _cts.Token;
                Task.Run(() => ReadLoopAsync(proc, token), token);
            }
        }

        private async Task ReadLoopAsync(Process proc, CancellationToken ct) {
            byte[] buffer = new byte[1764]; // 10ms at 44.1kHz stereo 16-bit
            try {
                var stream = proc.StandardOutput.BaseStream;
                while (!ct.IsCancellationRequested && !proc.HasExited) {
                    int read = await stream.ReadAsync(buffer, 0, buffer.Length, ct);
                    if (read <= 0) {
                        break;
                    }

                    byte[] raw = new byte[read];
                    Buffer.BlockCopy(buffer, 0, raw, 0, read);

                    var fx = Enum.TryParse<VoiceEffect>(CurrentEffect, true, out var parsed) ? parsed : VoiceEffect.Normal;
                    _voiceChanger.Process(raw, fx);
                    byte[] processed = raw;
                    InputLevel = ComputePeakLevel(processed);

                    if (!IsMicTestMode) {
                        _micChannel.Writer.TryWrite(processed);
                    }

                    if (IsMonitoring) {
                        WriteToPacat(ref _monitorPacat, null, "gasp-mic-monitor", processed);
                    } else {
                        StopPacat(ref _monitorPacat);
                    }

                    if (!string.IsNullOrWhiteSpace(VirtualOutputDeviceId)) {
                        WriteToPacat(ref _virtualPacat, VirtualOutputDeviceId, "gasp-virtual-mic", processed);
                    }
                }
            } catch (OperationCanceledException) {
            } catch { }
        }

        private static void WriteToPacat(ref Process? pacat, string? deviceId, string name, byte[] pcm) {
            try {
                if (pacat == null || pacat.HasExited) {
                    pacat = LinuxAudioBackend.StartPacat(deviceId, 44100, 2, name);
                }
                pacat?.StandardInput.BaseStream.Write(pcm, 0, pcm.Length);
            } catch { }
        }

        private static float ComputePeakLevel(byte[] pcm) {
            float peak = 0f;
            for (int i = 0; i + 1 < pcm.Length; i += 2) {
                short s = (short)(pcm[i] | (pcm[i + 1] << 8));
                float abs = Math.Abs(s / 32768f);
                if (abs > peak) {
                    peak = abs;
                }
            }
            return peak;
        }

        public void StopMonitoringPlayback() {
            lock (_lock) {
                IsMonitoring = false;
                StopPacat(ref _monitorPacat);
            }
        }

        public void SetVirtualOutputDevice(string? deviceId) {
            lock (_lock) {
                VirtualOutputDeviceId = deviceId;
                StopPacat(ref _virtualPacat);
                if (!string.IsNullOrWhiteSpace(deviceId) && _parecProcess != null && !_parecProcess.HasExited) {
                    _virtualPacat = LinuxAudioBackend.StartPacat(deviceId, 44100, 2, "gasp-virtual-mic");
                }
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

            StopPacat(ref _monitorPacat);
            StopPacat(ref _virtualPacat);
            InputLevel = 0f;
        }

        private static void StopPacat(ref Process? proc) {
            if (proc != null) {
                try {
                    if (!proc.HasExited) {
                        proc.Kill(true);
                    }
                    proc.Dispose();
                } catch { }
                proc = null;
            }
        }

        public void Dispose() {
            StopCapture();
            _micChannel.Writer.TryComplete();
        }
    }
}
