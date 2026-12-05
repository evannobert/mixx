#pragma once

// mixx's own engines that are built as VST3 / CLAP plugins for other hosts (round 180b, docs/PLUGIN_EXPORT.md): the entries
// of plugin/plugins.def with built = 1 (the CLAP) or 2 (the CLAP and a VST3 of its own). Only engines that need no mixx
// data files.

#include <array>

#include "core/Song.h"

namespace mixx::plugexport
{
struct Entry
{
    const char* name;     // the plugin's name in the host
    bool instrument;
    EffectKind effect;    // when ! instrument
    InstrumentKind synth; // when instrument
    const char* clapId;
};

#define MIXX_PLUGIN_ENTRY_0(...)
#define MIXX_PLUGIN_ENTRY_1(name, instrument, effect, synth, clapId) Entry { name, instrument != 0, EffectKind::effect, InstrumentKind::synth, clapId },
#define MIXX_PLUGIN_ENTRY_2 MIXX_PLUGIN_ENTRY_1
#define MIXX_PLUGIN(name, instrument, effect, synth, clapId, code, category, built) MIXX_PLUGIN_ENTRY_##built (name, instrument, effect, synth, clapId)
inline constexpr std::array catalog {
#include "plugin/plugins.def"
};
#undef MIXX_PLUGIN
#undef MIXX_PLUGIN_ENTRY_0
#undef MIXX_PLUGIN_ENTRY_1
#undef MIXX_PLUGIN_ENTRY_2
} // namespace mixx::plugexport
