#pragma once

#include "SynthPresets.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace mixxv1
{

struct ParamSpec
{
    const char* name;
    const char* unit;
    float minVal, maxVal, defVal;
    bool logScale;
};

// Exact 64 parameter specs of the original mixx v1 Synth (matching mixxdsp::SynthEngine)
inline const std::array<ParamSpec, 64>& synthSpecs()
{
    static const std::array<ParamSpec, 64> s {{
        { "Osc A", "", 0, 3, 2, false },
        { "Osc B", "", 0, 3, 2, false },
        { "Blend", "%", 0, 100, 35, false },
        { "B tune", "st", -24, 24, 0, false },
        { "Detune", "ct", 0, 40, 8, false },
        { "Width", "%", 0, 100, 75, false },
        { "Sub", "%", 0, 100, 0, false },
        { "Noise", "%", 0, 100, 0, false },
        { "Cutoff", "Hz", 30, 18000, 6000, true },
        { "Resonance", "%", 0, 100, 15, false },
        { "Env > filter", "oct", -5, 5, 1, false },
        { "Drive", "dB", 0, 18, 0, false },
        { "Attack", "ms", 1, 4000, 8, true },
        { "Decay", "ms", 5, 4000, 350, true },
        { "Sustain", "%", 0, 100, 70, false },
        { "Release", "ms", 5, 5000, 250, true },
        { "LFO rate", "Hz", 0.05f, 15, 0.5f, true },
        { "LFO > filter", "oct", 0, 4, 0, false },
        { "Vibrato", "ct", 0, 100, 0, false },
        { "Velocity", "%", 0, 100, 85, false },
        { "Delay mix", "%", 0, 50, 0, false },
        { "Delay time", "ms", 30, 1000, 300, true },
        { "Feedback", "%", 0, 80, 25, false },
        { "Output", "dB", -36, 6, 0, false },
        { "Unison", "", 0, 1, 1, false },
        { "Voicing", "", 0, 2, 0, false },
        { "Portamento", "ms", 0, 2000, 0, false },
        { "Glide mode", "", 0, 1, 0, false },
        { "Bend range", "st", 1, 24, 2, false },
        { "Pulse width", "%", 5, 95, 50, false },
        { "LFO shape", "", 0, 3, 0, false },
        { "Filter type", "", 0, 2, 0, false },
        { "A fine", "ct", -100, 100, 0, false },
        { "B fine", "ct", -100, 100, 0, false },
        { "Key tracking", "%", 0, 100, 0, false },
        { "Texture", "", 0, 5, 0, false },
        { "Texture mix", "%", 0, 100, 0, false },
        { "Texture motion", "Hz", 0.05f, 12, 0.4f, true },
        { "Texture tone", "Hz", 100, 18000, 3500, true },
        { "Texture spread", "%", 0, 100, 80, false },
        { "FM amount", "%", 0, 100, 0, false },
        { "FM ratio", "x", 0.125f, 16, 2, true },
        { "Ring mod", "%", 0, 100, 0, false },
        { "Wavefold", "%", 0, 100, 0, false },
        { "Crush bits", "bits", 5, 24, 24, false },
        { "Crush mix", "%", 0, 100, 0, false },
        { "Space mix", "%", 0, 60, 0, false },
        { "Space decay", "s", 0.2f, 8, 2.4f, true },
        { "Arp mode", "", 0, 6, 0, false },
        { "Arp rate", "", 0, 6, 3, false },
        { "Arp octaves", "", 1, 4, 1, false },
        { "Arp gate", "%", 5, 95, 70, false },
        { "Arp swing", "%", 0, 45, 0, false },
        { "Arp latch", "", 0, 1, 0, false },
        { "LFO > amp", "%", 0, 100, 0, false },
        { "Stereo motion", "%", 0, 100, 0, false },
        { "Wavetable A", "", 0, (float) mixxdsp::SynthWaveforms::count, 0, false },
        { "Position A", "%", 0, 100, 0, false },
        { "Wavetable B", "", 0, (float) mixxdsp::SynthWaveforms::count, 0, false },
        { "Position B", "%", 0, 100, 0, false },
        { "Scan amount", "%", 0, 100, 0, false },
        { "Scan rate", "Hz", 0.01f, 20, 0.3f, true },
        { "Warp A", "%", -100, 100, 0, false },
        { "Warp B", "%", -100, 100, 0, false }
    }};
    return s;
}

inline std::vector<float> synthDefaultParams()
{
    std::vector<float> v (64);
    const auto& s = synthSpecs();
    for (std::size_t i = 0; i < 64; ++i)
        v[i] = s[i].defVal;
    return v;
}

inline std::vector<float> synthPresetParams (int presetIndex)
{
    auto v = synthDefaultParams();
    const auto& bank = mixxdsp::synthPresets();
    if (presetIndex >= 0 && presetIndex < (int) bank.size())
    {
        const auto& s = synthSpecs();
        for (const auto& [idx, val] : bank[(std::size_t) presetIndex].values)
            if (idx >= 0 && idx < 64)
                v[(std::size_t) idx] = std::clamp (val, s[(std::size_t) idx].minVal, s[(std::size_t) idx].maxVal);
    }
    return v;
}

// Exact 28 parameter specs of merged mixx Auto XKey (original 25 AutoPitch + Gender, A4 Ref, Lowest Note)
inline const std::array<ParamSpec, 28>& autoXKeySpecs()
{
    static const std::array<ParamSpec, 28> s {{
        { "Transpose", "st", -24, 24, 0, false },
        { "Window", "ms", 15, 100, 40, false },
        { "Mix", "%", 0, 100, 100, false },
        { "Output", "dB", -24, 12, 0, false },
        { "Key", "", 0, 11, 0, false },
        { "Scale", "", 0, 2, 0, false },
        { "Retune Speed", "ms", 1, 500, 50, true },
        { "Amount", "%", 0, 100, 100, false },
        { "Humanize", "%", 0, 100, 25, false },
        { "Formants", "", 0, 1, 1, false },
        { "Allow C", "", 0, 1, 1, false },
        { "Allow C#", "", 0, 1, 1, false },
        { "Allow D", "", 0, 1, 1, false },
        { "Allow D#", "", 0, 1, 1, false },
        { "Allow E", "", 0, 1, 1, false },
        { "Allow F", "", 0, 1, 1, false },
        { "Allow F#", "", 0, 1, 1, false },
        { "Allow G", "", 0, 1, 1, false },
        { "Allow G#", "", 0, 1, 1, false },
        { "Allow A", "", 0, 1, 1, false },
        { "Allow A#", "", 0, 1, 1, false },
        { "Allow B", "", 0, 1, 1, false },
        { "Hold", "", 0, 1, 0, false },
        { "Mode", "", 0, 1, 0, false },
        { "Detune", "ct", -100, 100, 0, false },
        { "Gender", "x", 0.5f, 2.0f, 1.0f, true },
        { "A4 Ref", "Hz", 415.0f, 465.0f, 440.0f, false },
        { "Lowest Note", "Hz", 60.0f, 220.0f, 82.0f, false }
    }};
    return s;
}

inline float normFromRaw (const ParamSpec& s, float raw) noexcept
{
    const float clamped = std::clamp (raw, s.minVal, s.maxVal);
    if (s.logScale && s.minVal > 0.0f && s.maxVal > s.minVal)
        return std::clamp (std::log (clamped / s.minVal) / std::log (s.maxVal / s.minVal), 0.0f, 1.0f);
    return std::clamp ((clamped - s.minVal) / std::max (1.0e-6f, s.maxVal - s.minVal), 0.0f, 1.0f);
}

inline float rawFromNorm (const ParamSpec& s, float norm) noexcept
{
    const float n = std::clamp (norm, 0.0f, 1.0f);
    if (s.logScale && s.minVal > 0.0f && s.maxVal > s.minVal)
        return s.minVal * std::pow (s.maxVal / s.minVal, n);
    return s.minVal + n * (s.maxVal - s.minVal);
}

} // namespace mixxv1
