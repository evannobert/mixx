#pragma once

// mixx's Control Surface (an effect slot) and Dashboard (a Channel Rack generator), REA_rodada164a §5: a panel the user
// builds from knobs, sliders, buttons, check boxes and XY pads; each control is a control output any parameter can be
// linked to ("Link to internal controller", Patcher cables). mixx keeps both on the Patcher's Surface model
// (SurfaceControl, round 151): the controls live in the slot's / channel's `patcher.surface`.
//
//  - Control Surface (EffectKind::controlSurface): output k's value is params[k] (automatable like any effect
//    parameter); the controls' own value fields mirror it.
//  - Dashboard (InstrumentKind::dashboard): output k's value is the controls' value (the instrument copies them on every
//    snapshot).

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Song.h"

namespace mixx
{
class Effect;
class Instrument;
}

namespace mixx::surface
{
// A panel publishes at most this many outputs (an XY pad counts two): a Dashboard up to mixx's 1024 (round 165;
// REA_rodada164a §5), a Control Surface one effect parameter per output (round 165: up to maxEffectParams).
constexpr int maxOutputs = 1024;
constexpr int maxSurfaceOutputs = maxEffectParams;
inline int maxOutputsOf (bool controlSurface) noexcept { return controlSurface ? maxSurfaceOutputs : maxOutputs; }

// The output index of control `index`'s first value (an XY pad has two: X, then Y).
int firstOutput (const std::vector<SurfaceControl>& controls, int index) noexcept;
// The name of output k ("Knob 1", "XY 1 X").
std::string outputName (const std::vector<SurfaceControl>& controls, int k);

// Sets a control's value(s) (0..1) in a Control Surface slot (its params too) or any surface.
void setValue (EffectSlot& slot, int index, float value, float valueY);
void setValue (std::vector<SurfaceControl>& controls, int index, float value, float valueY);
// Adds / removes a control of a Control Surface slot keeping each other control's output values (params) in place.
int add (EffectSlot& slot, SurfaceControl control);
void remove (EffectSlot& slot, int index);
// The params of a Control Surface from its controls' values.
void syncParams (EffectSlot& slot) noexcept;

std::unique_ptr<Effect> makeEffect();
std::unique_ptr<Instrument> makeDashboard();

// A Dashboard's MIDI side (round 165, REA_rodada165c-dash165 §2 [DECOMP Dashboard_x64.dll 0x7b79b0, 0x7b8100,
// 0x7b82e0, 0x7b7d40, 0x7b7d70, 0x7b50a0]): mixx's Dashboard sends on its MIDI port and channel — the patch selector as a
// program change (with the bank select before it) and each control whose record is not a controller output as a
// MIDI message (SurfaceControl::midi) — when it loads and whenever the value changes. Its notes go to that port too.
struct DashboardMidi
{
    int channel = 0;   // MIDI channel 0…15 (mixx's header word 0)
    int port = 0;      // MIDI port 0…255 (mixx's header word 5)
    int program = 0;   // the patch selector: 1…128 sends program − 1; 0 = none (mixx's parameter 0)
    int bankMsb = -1;  // CC 0 before the program (−1 = none; mixx's header word 2)
    int bankLsb = -1;  // CC 32 (mixx's header word 3)
    bool operator== (const DashboardMidi&) const = default;
};
// A Dashboard channel's settings from its state (mixx's Dashboard state, or the short one mixx writes for a new one);
// mixx's defaults when the state is empty or does not parse.
DashboardMidi dashboardMidi (const std::vector<std::uint8_t>& state) noexcept;
// Writes the settings into the state (mixx's layout; a short state of mixx's when it holds none).
void writeDashboardMidi (std::vector<std::uint8_t>& state, const DashboardMidi& settings);
// The MIDI messages (status, data 1, data 2; size 2 or 3) control `c` sends for its value 0..1, as mixx's Dashboard does:
// CC (14-bit when the range passes 127: the high 7 bits, then the low ones on the same CC), RPN / NRPN (parameter
// number select, then data entry CC 6 (+ 38)), channel pressure, note on (velocity = value; 0 = note off).
// Returns how many were written (≤ 6); 0 for a controller output.
struct MidiBytes
{
    std::uint8_t bytes[3] {};
    std::uint8_t size = 0;
};
int midiOf (const SurfaceControl& c, float value, int channel, MidiBytes out[6]) noexcept;
// The raw value mixx's Dashboard sends for a control's value 0..1 (its range low…high, rounded).
int midiValueOf (const SurfaceControl& c, float value) noexcept;

// A new panel with a few controls to start from (mixx's default Control Surface is empty; mixx's new one has two knobs).
std::vector<SurfaceControl> starterControls();

// mixx's Control Surface state (0xD5, REA_rodada15 §11.2 / REA_rodada164a §5): the controls with their kind, name, place
// and value(s), in output order; nullopt when the state does not parse.
std::optional<std::vector<SurfaceControl>> parseFlControlSurface (const std::vector<std::uint8_t>& state);
// The mixx output of mixx's published output `flOutput` (FL numbers them freely; mixx in panel order).
std::optional<int> flOutputToLynx (const std::vector<std::uint8_t>& state, int flOutput);

// mixx's Dashboard state (0xD5, REA_rodada164f-flimport): a list of "records" (one per value control, in the panel's
// order of value controls: record k = parameter k + 1 = the k-th control that holds a value) and the skinned panel.
// A record of type 4 publishes its value on mixx's controller output `number`; other types send MIDI (CC…).
struct FlDashboard
{
    std::vector<SurfaceControl> controls; // the value controls (knob, slider, check box) with mixx's names and values
    std::vector<int> flOutputs;           // [mixx output] mixx's output number (−1: the record sends MIDI, no output)
};
std::optional<FlDashboard> parseFlDashboard (const std::vector<std::uint8_t>& state);
// The mixx output (Dashboard channel) of mixx's Dashboard output `flOutput`
std::optional<int> flDashboardOutputToLynx (const std::vector<std::uint8_t>& state, int flOutput);
} // namespace mixx::surface
