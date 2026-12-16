using System;

namespace Gasp.Audio {
    /// <summary>
    /// Pure managed continuous audio stream resampler and channel downmixer.
    /// Converts incoming PCM (16-bit signed or 32-bit float, any sample rate/channel count)
    /// into broadcast-standard 16-bit 44.1kHz stereo PCM.
    /// </summary>
    public sealed class ContinuousAudioResampler : IDisposable {
        private readonly int _inSampleRate;
        private readonly int _inChannels;
        private readonly bool _isFloat;
        private readonly int _outSampleRate;
        private readonly bool _isDirectPassthrough;

        public ContinuousAudioResampler(int inSampleRate, int inChannels, bool isFloat = false, int targetSampleRate = 44100) {
            _inSampleRate = Math.Max(8000, inSampleRate);
            _inChannels = Math.Clamp(inChannels, 1, 8);
            _isFloat = isFloat;
            _outSampleRate = targetSampleRate;
            _isDirectPassthrough = (_inSampleRate == _outSampleRate && _inChannels == 2 && !_isFloat);
        }

        public byte[]? Process(byte[] inputPcm) {
            if (inputPcm == null || inputPcm.Length == 0) {
                return null;
            }

            if (_isDirectPassthrough) {
                return inputPcm;
            }

            int bytesPerSample = _isFloat ? 4 : 2;
            int bytesPerFrame = bytesPerSample * _inChannels;
            int inFrames = inputPcm.Length / bytesPerFrame;
            if (inFrames == 0) {
                return null;
            }

            // Convert input to stereo float frames
            float[] stereo = new float[inFrames * 2];
            for (int f = 0; f < inFrames; f++) {
                int baseOff = f * bytesPerFrame;
                if (_inChannels == 1) {
                    float s = ReadSample(inputPcm, baseOff);
                    stereo[f * 2] = s;
                    stereo[f * 2 + 1] = s;
                } else {
                    stereo[f * 2] = ReadSample(inputPcm, baseOff);
                    stereo[f * 2 + 1] = ReadSample(inputPcm, baseOff + bytesPerSample);
                }
            }

            if (_inSampleRate == _outSampleRate) {
                return FloatStereoToPcm16(stereo, inFrames);
            }

            double ratio = (double)_inSampleRate / _outSampleRate;
            int outFrames = Math.Max(1, (int)(inFrames / ratio));
            float[] resampled = new float[outFrames * 2];

            for (int i = 0; i < outFrames; i++) {
                double srcPos = i * ratio;
                int idx0 = Math.Min((int)srcPos, inFrames - 1);
                int idx1 = Math.Min(idx0 + 1, inFrames - 1);
                float frac = (float)(srcPos - idx0);

                resampled[i * 2] = stereo[idx0 * 2] * (1f - frac) + stereo[idx1 * 2] * frac;
                resampled[i * 2 + 1] = stereo[idx0 * 2 + 1] * (1f - frac) + stereo[idx1 * 2 + 1] * frac;
            }

            return FloatStereoToPcm16(resampled, outFrames);
        }

        private float ReadSample(byte[] buf, int offset) {
            if (_isFloat) {
                return Math.Clamp(BitConverter.ToSingle(buf, offset), -1f, 1f);
            }
            short s = BitConverter.ToInt16(buf, offset);
            return s / 32768f;
        }

        private static byte[] FloatStereoToPcm16(float[] stereo, int frames) {
            byte[] output = new byte[frames * 4];
            for (int i = 0; i < frames * 2; i++) {
                float clamped = Math.Clamp(stereo[i], -1f, 1f);
                short s = (short)(clamped * 32767f);
                output[i * 2] = (byte)(s & 0xFF);
                output[i * 2 + 1] = (byte)((s >> 8) & 0xFF);
            }
            return output;
        }

        public void Dispose() { }
    }
}
