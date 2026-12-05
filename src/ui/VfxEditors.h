#pragma once

#include <functional>
#include <memory>

#include <juce_gui_basics/juce_gui_basics.h>

#include "engine/AudioEngine.h"

// Editors of mixx's VFX note processors (round 164b, core/Vfx.h), in mixx's look: a header with the plugin's name,
// its presets (mixx's own and, when mixx is installed, mixx's factory presets) and — on a Channel Rack channel —
// the MIDI port its outputs go out on; then the plugin's own controls.
namespace mixx
{
// `locate` finds the VFX's ChannelDef in a song (a Channel Rack channel, or a node inside a Patcher); `channel` = its
// channel index, −1 inside a Patcher
// `running` (may be empty) finds the running instrument (its note processor shows the editor what it plays: the Level
// Scaler's events, the Keyboard Splitter's Manual mapping)
std::unique_ptr<juce::Component> makeVfxEditor (AudioEngine& engine, std::function<ChannelDef* (Song&)> locate, int channel,
                                                std::function<std::shared_ptr<Instrument>()> running = {});
std::unique_ptr<juce::Component> makeVfxEditor (AudioEngine& engine, int channel);
} // namespace mixx
