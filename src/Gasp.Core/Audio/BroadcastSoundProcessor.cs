using System;

namespace Gasp.Audio {
    /// <summary>
    /// Broadcast Mastering Presets replicating classic FM hardware audio processors (Orban Optimod / Omnia).
    /// </summary>
    public enum BroadcastProcessorPreset {
        WarmFmRadio,
        ClubPunchBass,
        CrispTalkRadio,
        LateNightSmooth,
        PristineDigital
    }

    /// <summary>
    /// Professional Broadcast Sound Processor & Final Mastering Engine.
    /// Provides 3-Band Automatic Gain Control (AGC), high-frequency de-esser/limiter,
    /// multiband density compression, and a zero-overshoot true-peak brickwall limiter.
    /// </summary>
    public class BroadcastSoundProcessor {
        public const int SampleRate = 44100;

        public bool IsEnabled { get; set; } = false;
        public BroadcastProcessorPreset Preset { get; private set; } = BroadcastProcessorPreset.WarmFmRadio;

        // Drive / Input Gain (-6 dB to +12 dB)
        public float DriveDb { get; set; } = 2.0f;

        // Target perceived loudness level in dBFS (-24 dB to -10 dB, default -14 dB)
        public float TargetLufs { get; set; } = -14.0f;

        // Brickwall Limiter Ceiling (-3.0 dB to -0.1 dB)
        public float CeilingDb { get; set; } = -0.5f;

        // Stereo Width Expander (0.0 Mono to 2.0 Super-Wide, 1.0 Normal)
        public float StereoEnhancer { get; set; } = 1.15f;

        // Real-time telemetry for UI meters
        public float GainReductionDb { get; private set; } = 0.0f;
        public float AgcGainDb { get; private set; } = 0.0f;
        public float LowBandGrDb { get; private set; } = 0.0f;
        public float MidBandGrDb { get; private set; } = 0.0f;
        public float HighBandGrDb { get; private set; } = 0.0f;

        // DSP Coefficients and state
        private float _currentAgcGain = 1.0f;
        private readonly float _agcAttack = MathF.Exp(-1.0f / (1.5f * SampleRate));   // 1.5s musical slow attack
        private readonly float _agcRelease = MathF.Exp(-1.0f / (2.5f * SampleRate));  // 2.5s gentle release

        // 3-Band Crossover Filters (Low: <220Hz, Mid: 220Hz-4200Hz, High: >4200Hz)
        private float _lp1L, _lp1R;
        private float _hp1L, _hp1R;

        // Band Level Detectors
        private float _envLow = 0.001f;
        private float _envMid = 0.001f;
        private float _envHigh = 0.001f;

        // Fast Peak Limiter envelope
        private float _peakLimiterEnv = 0.0f;
        private readonly float _limiterAttack = MathF.Exp(-1.0f / (0.0015f * SampleRate)); // 1.5ms peak attack
        private readonly float _limiterRelease = MathF.Exp(-1.0f / (0.060f * SampleRate)); // 60ms fast release

        // Crossover coefficients (approx 220Hz low, 4200Hz high at 44.1kHz)
        private readonly float _crossLowCoef = 2.0f * MathF.PI * 220.0f / SampleRate;
        private readonly float _crossHighCoef = 2.0f * MathF.PI * 4200.0f / SampleRate;

        // Preset equalization offsets
        private float _presetBassBoost = 1.8f;
        private float _presetMidPresence = 0.5f;
        private float _presetHighAir = 1.2f;

        public BroadcastSoundProcessor() {
            ApplyPreset(BroadcastProcessorPreset.WarmFmRadio);
        }

        public void ApplyPreset(BroadcastProcessorPreset preset) {
            Preset = preset;
            switch (preset) {
                case BroadcastProcessorPreset.WarmFmRadio:
                    DriveDb = 2.5f;
                    TargetLufs = -14.0f;
                    CeilingDb = -0.5f;
                    StereoEnhancer = 1.15f;
                    _presetBassBoost = 2.0f;
                    _presetMidPresence = 0.8f;
                    _presetHighAir = 1.5f;
                    break;

                case BroadcastProcessorPreset.ClubPunchBass:
                    DriveDb = 4.0f;
                    TargetLufs = -12.0f;
                    CeilingDb = -0.2f;
                    StereoEnhancer = 1.25f;
                    _presetBassBoost = 3.5f;
                    _presetMidPresence = 0.2f;
                    _presetHighAir = 2.0f;
                    break;

                case BroadcastProcessorPreset.CrispTalkRadio:
                    DriveDb = 3.0f;
                    TargetLufs = -15.0f;
                    CeilingDb = -1.0f;
                    StereoEnhancer = 1.0f; // clean mono-compatible center
                    _presetBassBoost = -0.5f; // cut boominess
                    _presetMidPresence = 3.0f; // vocal presence
                    _presetHighAir = 1.0f;
                    break;

                case BroadcastProcessorPreset.LateNightSmooth:
                    DriveDb = 1.0f;
                    TargetLufs = -16.0f;
                    CeilingDb = -1.0f;
                    StereoEnhancer = 1.2f;
                    _presetBassBoost = 1.5f;
                    _presetMidPresence = -0.5f;
                    _presetHighAir = 0.5f; // roll off harsh highs
                    break;

                case BroadcastProcessorPreset.PristineDigital:
                    DriveDb = 0.0f;
                    TargetLufs = -14.0f;
                    CeilingDb = -0.1f;
                    StereoEnhancer = 1.0f;
                    _presetBassBoost = 0.0f;
                    _presetMidPresence = 0.0f;
                    _presetHighAir = 0.0f;
                    break;
            }
        }

        /// <summary>
        /// Processes a single stereo frame (L, R in range -1.0 to +1.0) through the broadcast mastering chain.
        /// </summary>
        public (float OutL, float OutR) ProcessSample(float inL, float inR) {
            if (!IsEnabled) {
                GainReductionDb = 0.0f;
                AgcGainDb = 0.0f;
                return (inL, inR);
            }

            // 1. Input Drive
            float driveGain = MathF.Pow(10.0f, DriveDb / 20.0f);
            float sL = inL * driveGain;
            float sR = inR * driveGain;

            // 2. Slow-Acting Wideband AGC (Level Normalizer)
            float inMagnitude = MathF.Max(MathF.Abs(sL), MathF.Abs(sR));
            float targetLinear = MathF.Pow(10.0f, TargetLufs / 20.0f);

            float targetAgc = 1.0f;
            if (inMagnitude > 0.001f) {
                targetAgc = Math.Clamp(targetLinear / inMagnitude, 0.25f, 4.0f);
            }

            if (_currentAgcGain > targetAgc) {
                _currentAgcGain = _agcAttack * _currentAgcGain + (1.0f - _agcAttack) * targetAgc;
            } else {
                _currentAgcGain = _agcRelease * _currentAgcGain + (1.0f - _agcRelease) * targetAgc;
            }

            sL *= _currentAgcGain;
            sR *= _currentAgcGain;
            AgcGainDb = 20.0f * MathF.Log10(MathF.Max(0.0001f, _currentAgcGain));

            // 3. 3-Band Frequency Split
            // Low band
            _lp1L += _crossLowCoef * (sL - _lp1L);
            _lp1R += _crossLowCoef * (sR - _lp1R);
            float lowL = _lp1L;
            float lowR = _lp1R;

            // High band
            _hp1L += _crossHighCoef * (sL - _hp1L);
            _hp1R += _crossHighCoef * (sR - _hp1R);
            float highL = sL - _hp1L;
            float highR = sR - _hp1R;

            // Mid band is whatever remains
            float midL = sL - lowL - highL;
            float midR = sR - lowR - highR;

            // 4. Band Compressors & Preset Tone Shaping
            float bassGain = MathF.Pow(10.0f, _presetBassBoost / 20.0f);
            float midGain = MathF.Pow(10.0f, _presetMidPresence / 20.0f);
            float highGain = MathF.Pow(10.0f, _presetHighAir / 20.0f);

            // Low compression
            float lowMag = MathF.Max(MathF.Abs(lowL), MathF.Abs(lowR)) * bassGain;
            _envLow = MathF.Max(lowMag, _envLow * 0.999f);
            float lowComp = _envLow > 0.5f ? 1.0f / (1.0f + (_envLow - 0.5f) * 1.5f) : 1.0f;
            lowL *= bassGain * lowComp;
            lowR *= bassGain * lowComp;
            LowBandGrDb = 20.0f * MathF.Log10(lowComp);

            // Mid compression
            float midMag = MathF.Max(MathF.Abs(midL), MathF.Abs(midR)) * midGain;
            _envMid = MathF.Max(midMag, _envMid * 0.999f);
            float midComp = _envMid > 0.45f ? 1.0f / (1.0f + (_envMid - 0.45f) * 1.8f) : 1.0f;
            midL *= midGain * midComp;
            midR *= midGain * midComp;
            MidBandGrDb = 20.0f * MathF.Log10(midComp);

            // High compression / De-esser
            float highMag = MathF.Max(MathF.Abs(highL), MathF.Abs(highR)) * highGain;
            _envHigh = MathF.Max(highMag, _envHigh * 0.998f);
            float highComp = _envHigh > 0.35f ? 1.0f / (1.0f + (_envHigh - 0.35f) * 2.2f) : 1.0f;
            highL *= highGain * highComp;
            highR *= highGain * highComp;
            HighBandGrDb = 20.0f * MathF.Log10(highComp);

            // 5. Recombine bands
            float combinedL = lowL + midL + highL;
            float combinedR = lowR + midR + highR;

            // 6. Mid-Side Stereo Field Enhancer
            if (MathF.Abs(StereoEnhancer - 1.0f) > 0.01f) {
                float midSignal = (combinedL + combinedR) * 0.5f;
                float sideSignal = (combinedL - combinedR) * 0.5f * StereoEnhancer;
                combinedL = midSignal + sideSignal;
                combinedR = midSignal - sideSignal;
            }

            // 7. Fast Brickwall Look-Ahead / Peak Limiter
            float ceilingLinear = MathF.Pow(10.0f, CeilingDb / 20.0f);
            float peakMag = MathF.Max(MathF.Abs(combinedL), MathF.Abs(combinedR));

            if (peakMag > _peakLimiterEnv) {
                _peakLimiterEnv = _limiterAttack * _peakLimiterEnv + (1.0f - _limiterAttack) * peakMag;
            } else {
                _peakLimiterEnv = _limiterRelease * _peakLimiterEnv + (1.0f - _limiterRelease) * peakMag;
            }

            float limiterGain = 1.0f;
            if (_peakLimiterEnv > ceilingLinear) {
                limiterGain = ceilingLinear / _peakLimiterEnv;
            }

            GainReductionDb = 20.0f * MathF.Log10(Math.Clamp(limiterGain, 0.01f, 1.0f));

            combinedL *= limiterGain;
            combinedR *= limiterGain;

            // Analog soft saturation on absolute peak overshoots
            combinedL = SoftClip(combinedL, ceilingLinear);
            combinedR = SoftClip(combinedR, ceilingLinear);

            return (combinedL, combinedR);
        }

        private static float SoftClip(float x, float maxPeak) {
            float absX = MathF.Abs(x);
            if (absX <= maxPeak * 0.9f) return x;
            float sign = x < 0.0f ? -1.0f : 1.0f;
            float excess = absX - (maxPeak * 0.9f);
            float headroom = maxPeak * 0.1f;
            return sign * ((maxPeak * 0.9f) + headroom * MathF.Tanh(excess / headroom));
        }

        public void DecayTelemetry() {
            GainReductionDb *= 0.88f;
            if (MathF.Abs(GainReductionDb) < 0.1f) GainReductionDb = 0.0f;
        }
    }
}
