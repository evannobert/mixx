// Built-in mixx factory preset banks for all mixx stock effects (FL-stock-inspired, cleanly renamed for mixx).
// Included by core/EffectPresets.cpp and parsed alongside EffectPresetTable.inc and EffectBanks168r.inc.
namespace mixx::presets
{
namespace
{
const char* const effectBanksMixx = R"PRESETS(

[mixx Hallverb]
Default              | Low cut =#0.15; High cut =#0.75; Predelay =#0.05; Room size =#0.55; Diffusion =#0.80; Decay =#0.35; High damping =#0.50; Dry =#0.80; Wet =#0.35
Cathedral            | Low cut =#0.20; High cut =#0.65; Predelay =#0.18; Room size =#0.95; Diffusion =#0.90; Decay =#0.78; High damping =#0.40; Dry =#0.75; Wet =#0.55
Large Hall           | Low cut =#0.18; High cut =#0.72; Predelay =#0.12; Room size =#0.85; Diffusion =#0.85; Decay =#0.55; High damping =#0.45; Dry =#0.80; Wet =#0.42
Small Studio         | Low cut =#0.22; High cut =#0.80; Predelay =#0.03; Room size =#0.28; Diffusion =#0.75; Decay =#0.18; High damping =#0.60; Dry =#0.85; Wet =#0.28
Vocal Plate          | Low cut =#0.32; High cut =#0.78; Predelay =#0.14; Room size =#0.62; Diffusion =#0.92; Decay =#0.42; High damping =#0.55; Dry =#0.82; Wet =#0.38
Drum Room            | Low cut =#0.15; High cut =#0.70; Predelay =#0.02; Room size =#0.38; Diffusion =#0.70; Decay =#0.22; High damping =#0.45; Dry =#0.85; Wet =#0.30
Dark Cave            | Low cut =#0.10; High cut =#0.35; Predelay =#0.22; Room size =#0.92; Diffusion =#0.85; Decay =#0.72; High damping =#0.25; Dry =#0.70; Wet =#0.60
Bright Venue         | Low cut =#0.25; High cut =#0.92; Predelay =#0.10; Room size =#0.74; Diffusion =#0.88; Decay =#0.48; High damping =#0.78; Dry =#0.80; Wet =#0.40
Ambient Wash         | Low cut =#0.28; High cut =#0.68; Predelay =#0.25; Room size =#1.00; Diffusion =#0.96; Decay =#0.92; High damping =#0.50; Dry =#0.45; Wet =#0.80

[mixx Room Verb]
Default              | Low cut =#0.15; High cut =#0.75; Predelay =#0.05; Room size =#0.50; Diffusion =#0.75; Color =#0.50; Decay =#0.35; High damping =#0.50; Dry =#0.80; Wet =#0.35
Tight Room           | Low cut =#0.20; High cut =#0.80; Predelay =#0.02; Room size =#0.25; Diffusion =#0.70; Color =#0.55; Decay =#0.16; High damping =#0.60; Dry =#0.85; Wet =#0.26
Live Club            | Low cut =#0.18; High cut =#0.72; Predelay =#0.08; Room size =#0.58; Diffusion =#0.80; Color =#0.48; Decay =#0.38; High damping =#0.48; Dry =#0.80; Wet =#0.36
Studio Hall          | Low cut =#0.22; High cut =#0.76; Predelay =#0.12; Room size =#0.80; Diffusion =#0.85; Color =#0.52; Decay =#0.56; High damping =#0.50; Dry =#0.78; Wet =#0.44
Warm Chamber         | Low cut =#0.16; High cut =#0.55; Predelay =#0.06; Room size =#0.48; Diffusion =#0.88; Color =#0.35; Decay =#0.42; High damping =#0.35; Dry =#0.80; Wet =#0.38
Large Cathedral      | Low cut =#0.20; High cut =#0.68; Predelay =#0.20; Room size =#0.96; Diffusion =#0.92; Color =#0.45; Decay =#0.82; High damping =#0.40; Dry =#0.70; Wet =#0.58

[mixx Impulse Verb]
Default              | Dry =#0.80; Wet =#0.40; Input separation =#0.50; Wet separation =#0.50
Subtle Room          | Dry =#0.88; Wet =#0.24; Input separation =#0.50; Wet separation =#0.55
Wide Space           | Dry =#0.76; Wet =#0.50; Input separation =#0.60; Wet separation =#0.85
Full Wet Wash        | Dry =#0.15; Wet =#0.90; Input separation =#0.50; Wet separation =#0.90

[mixx Soft Clip]
Default              | Threshold =#0.80; Post =#0.80
Warm Soft Clip       | Threshold =#0.65; Post =#0.82
Hard 808 Clip        | Threshold =#0.45; Post =#0.88
Gentle Catch         | Threshold =#0.90; Post =#0.80
Loud Master          | Threshold =#0.58; Post =#0.92

[mixx Crunch Dist]
Default              | Pre amp =#0.50; Threshold =#0.50; Type =#0.00; Mix =#1.00; Post gain =#0.50
Subtle Crunch        | Pre amp =#0.32; Threshold =#0.68; Type =#0.00; Mix =#0.45; Post gain =#0.52
Warm Overdrive       | Pre amp =#0.58; Threshold =#0.45; Type =#0.00; Mix =#0.75; Post gain =#0.46
Heavy Fuzz           | Pre amp =#0.88; Threshold =#0.25; Type =#1.00; Mix =#0.90; Post gain =#0.38
808 Grit             | Pre amp =#0.64; Threshold =#0.42; Type =#0.00; Mix =#0.55; Post gain =#0.50
Lead Bite            | Pre amp =#0.76; Threshold =#0.35; Type =#1.00; Mix =#0.80; Post gain =#0.42

[mixx Warm Drive]
Default              | Pre band =#0.50; Color =#0.50; Pre amp =#0.40; x100 =#0.00; Post filter =#0.60; Post gain =#0.50
Tube Warmth          | Pre band =#0.45; Color =#0.42; Pre amp =#0.32; x100 =#0.00; Post filter =#0.72; Post gain =#0.52
Saturated Bass       | Pre band =#0.35; Color =#0.38; Pre amp =#0.55; x100 =#0.00; Post filter =#0.48; Post gain =#0.48
Screaming Lead       | Pre band =#0.62; Color =#0.72; Pre amp =#0.78; x100 =#1.00; Post filter =#0.68; Post gain =#0.36
Lo-Fi Drive          | Pre band =#0.55; Color =#0.30; Pre amp =#0.60; x100 =#0.00; Post filter =#0.32; Post gain =#0.48

[mixx Curve Shaper]
Default              | Pre amp =#0.50; Mix =#1.00; Post gain =#0.50; Oversampling =#1.00; HQ =#1.00
Soft Saturation      | Pre amp =#0.62; Mix =#0.70; Post gain =#0.48; Oversampling =#1.00; HQ =#1.00
Warm Tube            | Pre amp =#0.58; Mix =#0.55; Post gain =#0.50; Oversampling =#1.00; HQ =#1.00
Hard Clip            | Pre amp =#0.78; Mix =#1.00; Post gain =#0.42; Oversampling =#1.00; HQ =#1.00
Parallel Grit        | Pre amp =#0.85; Mix =#0.35; Post gain =#0.50; Oversampling =#1.00; HQ =#1.00

[mixx Multi-Dist]
Default              | M1 In =#0.50; M1 Mix =#1.00; M1 Out =#0.50; M2 In =#0.50; M2 Mix =#0.50; M2 Out =#0.50
Warm Saturation      | M1 In =#0.60; M1 Mix =#0.65; M1 Out =#0.48; M2 In =#0.50; M2 Mix =#0.30; M2 Out =#0.50
Heavy Stack          | M1 In =#0.82; M1 Mix =#0.95; M1 Out =#0.44; M2 In =#0.70; M2 Mix =#0.75; M2 Out =#0.46
Lo-Fi Radio          | M1 In =#0.65; M1 Mix =#0.80; M1 Out =#0.48; M3 In =#0.55; M3 Mix =#0.60; M3 Out =#0.50

[mixx Stereo Wide]
Default              | Pan =#0.50; Volume =#0.80; Separation =#0.50; Phase offset =#0.50; Effects post =#0.00; Invert =#0.00
Wide Stereo          | Pan =#0.50; Volume =#0.80; Separation =#0.82; Phase offset =#0.58; Effects post =#0.00; Invert =#0.00
Subtle Width         | Pan =#0.50; Volume =#0.80; Separation =#0.64; Phase offset =#0.53; Effects post =#0.00; Invert =#0.00
Mono Check           | Pan =#0.50; Volume =#0.80; Separation =#0.00; Phase offset =#0.50; Effects post =#0.00; Invert =#0.00
Haas Right           | Pan =#0.50; Volume =#0.80; Separation =#0.60; Phase offset =#0.72; Effects post =#0.00; Invert =#0.00
Haas Left            | Pan =#0.50; Volume =#0.80; Separation =#0.60; Phase offset =#0.28; Effects post =#0.00; Invert =#0.00

[mixx Stereo Matrix]
Default              | R > L =#0.50; Left =#1.00; Right =#1.00; L > R =#0.50; Delay =#0.50; Phase =#0.50
Wide Haas            | R > L =#0.50; Left =#1.00; Right =#1.00; L > R =#0.50; Delay =#0.64; Phase =#0.50
Mono Sum             | R > L =#0.75; Left =#0.75; Right =#0.75; L > R =#0.75; Delay =#0.50; Phase =#0.50
Side Only            | R > L =#0.00; Left =#1.00; Right =#1.00; L > R =#0.00; Delay =#0.50; Phase =#0.50
Swap L/R             | R > L =#1.00; Left =#0.50; Right =#0.50; L > R =#1.00; Delay =#0.50; Phase =#0.50

[mixx Transient Snap]
Default              | Attack =#0.50; Drive =#0.00; Release =#0.50; Gain =#0.50; On =#1.00
Drum Punch           | Attack =#0.74; Drive =#0.20; Release =#0.42; Gain =#0.50; On =#1.00
Snappy Kick          | Attack =#0.82; Drive =#0.30; Release =#0.35; Gain =#0.50; On =#1.00
Soften Attacks       | Attack =#0.25; Drive =#0.00; Release =#0.55; Gain =#0.52; On =#1.00
Room Bloom           | Attack =#0.52; Drive =#0.10; Release =#0.78; Gain =#0.48; On =#1.00
Tight Gate           | Attack =#0.65; Drive =#0.15; Release =#0.18; Gain =#0.52; On =#1.00

[mixx Free Filter]
Default              | Type =#0.00; Frequency =#0.85; Q =#0.20; Gain =#0.50
Warm Lowpass         | Type =#0.00; Frequency =#0.52; Q =#0.28; Gain =#0.50
Sub Highpass         | Type =#0.33; Frequency =#0.16; Q =#0.20; Gain =#0.50
Telephone Bandpass   | Type =#0.17; Frequency =#0.50; Q =#0.55; Gain =#0.50
Vocal Presence       | Type =#0.50; Frequency =#0.68; Q =#0.35; Gain =#0.68
Air Boost            | Type =#0.83; Frequency =#0.82; Q =#0.25; Gain =#0.72

[mixx Analog Filter]
Default              | Cutoff =#0.85; Resonance =#0.10; Low pass =#1.00; Band pass =#0.00; High pass =#0.00
Warm Lowpass         | Cutoff =#0.50; Resonance =#0.25; Low pass =#1.00; Band pass =#0.00; High pass =#0.00
Acid Resonance       | Cutoff =#0.46; Resonance =#0.76; Low pass =#1.00; Band pass =#0.00; High pass =#0.00
Radio Bandpass       | Cutoff =#0.54; Resonance =#0.42; Low pass =#0.00; Band pass =#1.00; High pass =#0.00
Thin Highpass        | Cutoff =#0.42; Resonance =#0.20; Low pass =#0.00; Band pass =#0.00; High pass =#1.00

[mixx Jet Flanger]
Default              | Delay =#0.25; Depth =#0.50; Rate =#0.35; Phase =#0.25; Damp =#0.50; Feed =#0.45; Dry =#0.70; Wet =#0.50
Classic Jet          | Delay =#0.18; Depth =#0.75; Rate =#0.22; Phase =#0.35; Damp =#0.40; Feed =#0.72; Dry =#0.65; Wet =#0.65
Subtle Sweep         | Delay =#0.30; Depth =#0.32; Rate =#0.28; Phase =#0.50; Damp =#0.60; Feed =#0.25; Dry =#0.80; Wet =#0.35
Deep Slow            | Delay =#0.35; Depth =#0.85; Rate =#0.12; Phase =#0.40; Damp =#0.50; Feed =#0.60; Dry =#0.65; Wet =#0.58
Metallic Ring        | Delay =#0.08; Depth =#0.40; Rate =#0.45; Phase =#0.15; Damp =#0.20; Feed =#0.88; Dry =#0.55; Wet =#0.70

[mixx Stereo Flangus]
Default              | Order =#0.50; Depth =#0.45; Speed =#0.35; Delay =#0.40; Spread =#0.60; Cross =#0.30; Dry =#0.75; Wet =#0.45
Rich Ensemble        | Order =#0.80; Depth =#0.62; Speed =#0.28; Delay =#0.50; Spread =#0.85; Cross =#0.45; Dry =#0.70; Wet =#0.58
Subtle Spread        | Order =#0.40; Depth =#0.28; Speed =#0.24; Delay =#0.35; Spread =#0.70; Cross =#0.20; Dry =#0.85; Wet =#0.32
Thick Pad            | Order =#1.00; Depth =#0.78; Speed =#0.18; Delay =#0.60; Spread =#0.95; Cross =#0.55; Dry =#0.60; Wet =#0.68

[mixx Vintage Phaser]
Default              | Min freq. =#0.20; Max freq. =#0.75; Feedback =#0.45; LFO speed =#0.30; L/R phase =#0.25
Classic 4-Stage      | Min freq. =#0.22; Max freq. =#0.72; Feedback =#0.52; LFO speed =#0.26; L/R phase =#0.20
Slow Space           | Min freq. =#0.15; Max freq. =#0.82; Feedback =#0.68; LFO speed =#0.12; L/R phase =#0.50
Vocal Shimmer        | Min freq. =#0.35; Max freq. =#0.85; Feedback =#0.35; LFO speed =#0.38; L/R phase =#0.35
Deep Stereo          | Min freq. =#0.12; Max freq. =#0.78; Feedback =#0.75; LFO speed =#0.20; L/R phase =#0.65

[mixx AutoPan]
Default              | Pan =#0.50; Volume =#0.80; LFO shape =#0.00; LFO target =#0.00; LFO amount =#0.50; LFO speed =#0.40
Slow Drift           | Pan =#0.50; Volume =#0.80; LFO shape =#0.00; LFO target =#0.00; LFO amount =#0.65; LFO speed =#0.22
Fast Tremolo         | Pan =#0.50; Volume =#0.80; LFO shape =#0.00; LFO target =#1.00; LFO amount =#0.72; LFO speed =#0.68
Wide Bounce          | Pan =#0.50; Volume =#0.80; LFO shape =#0.00; LFO target =#0.00; LFO amount =#0.92; LFO speed =#0.48
Subtle Motion        | Pan =#0.50; Volume =#0.80; LFO shape =#0.00; LFO target =#0.00; LFO amount =#0.28; LFO speed =#0.30

[mixx Gain & Pan]
Default              | Balance =#0.50; Volume =#0.80
-3 dB Trim           | Balance =#0.50; Volume =#0.68
-6 dB Pad            | Balance =#0.50; Volume =#0.55
+3 dB Boost          | Balance =#0.50; Volume =#0.92
Hard Left            | Balance =#0.00; Volume =#0.80
Hard Right           | Balance =#1.00; Volume =#0.80

[mixx Morph EQ]
Default              | Band shift =#0.50; Band mix =#0.50; Morph =#0.50; Smoothness =#0.50; Volume =#0.80; Bandwidth =#0.50
Vocal Presence       | Band shift =#0.62; Band mix =#0.65; Morph =#0.55; Smoothness =#0.60; Volume =#0.80; Bandwidth =#0.45
Warm Tilt            | Band shift =#0.35; Band mix =#0.60; Morph =#0.40; Smoothness =#0.70; Volume =#0.80; Bandwidth =#0.60
Bright Air           | Band shift =#0.74; Band mix =#0.55; Morph =#0.68; Smoothness =#0.55; Volume =#0.80; Bandwidth =#0.55

[mixx XY FX]
Default              | Type =#0.00; Bypass =#0.00; Wet =#0.50; X =#0.50; Y =#0.50; Mod rate =#0.35
Filter Sweep         | Type =#0.00; Bypass =#0.00; Wet =#0.85; X =#0.42; Y =#0.65; Mod rate =#0.28
Dub Delay            | Type =#0.25; Bypass =#0.00; Wet =#0.45; X =#0.55; Y =#0.60; Mod rate =#0.30
Lo-Fi Crush          | Type =#0.50; Bypass =#0.00; Wet =#0.65; X =#0.38; Y =#0.52; Mod rate =#0.25
Reverb Wash          | Type =#0.75; Bypass =#0.00; Wet =#0.55; X =#0.68; Y =#0.60; Mod rate =#0.20

[mixx Multi-Tap Delay]
Default              | Dry =#0.80; Output =#0.80; Input =#0.50; Feedback =#0.40
Wide Multi-Tap       | Dry =#0.80; Output =#0.85; Input =#0.62; Feedback =#0.55
Subtle Echo          | Dry =#0.85; Output =#0.72; Input =#0.35; Feedback =#0.28
Feedback Wash        | Dry =#0.65; Output =#0.85; Input =#0.70; Feedback =#0.78

[Emphasizer]
Default              | Input gain =#0.50; Emphasis =#0.35; Soft clipping =#0.00; Level matching =#1.00; Bypass =#0.00; Output =#0.80
Gentle Lift          | Input gain =#0.56; Emphasis =#0.25; Soft clipping =#0.00; Level matching =#1.00; Bypass =#0.00; Output =#0.80
Warm Punch           | Input gain =#0.66; Emphasis =#0.52; Soft clipping =#1.00; Level matching =#1.00; Bypass =#0.00; Output =#0.80
Loud Master          | Input gain =#0.76; Emphasis =#0.72; Soft clipping =#1.00; Level matching =#0.00; Bypass =#0.00; Output =#0.88

[Emphasis]
Default              | Bypass =#0.00; True peak =#1.00; Input gain =#0.50; Emphasis =#0.40; Ceiling =#0.95; Level matching =#0.00
Transparent Master   | Bypass =#0.00; True peak =#1.00; Input gain =#0.58; Emphasis =#0.30; Ceiling =#0.96; Level matching =#0.00
Punchy Loud          | Bypass =#0.00; True peak =#1.00; Input gain =#0.70; Emphasis =#0.62; Ceiling =#0.97; Level matching =#0.00
Soft Ceiling         | Bypass =#0.00; True peak =#1.00; Input gain =#0.54; Emphasis =#0.48; Ceiling =#0.90; Level matching =#1.00

)PRESETS";
} // namespace
} // namespace mixx::presets
