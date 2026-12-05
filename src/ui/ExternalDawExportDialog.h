#pragma once

#include "engine/AudioEngine.h"

namespace mixx
{
// File › Export › "mixx project..." (round 171e, idea by Tookolld): the song as an mixx project, a .flp
// or mixx's zipped loop package (.zip with every sample). What only mixx has is rendered to audio first (option A, the
// default) or replaced by the nearest FL plugin (option B); the export report lists what went over exactly, rendered,
// substituted and left out (engine/FlStudioExport.h).
void showFlStudioExportDialog (AudioEngine& engine, const juce::File& suggestedFolder, const juce::String& projectName);

// The panel only (--snapshot); nothing is written.
std::unique_ptr<juce::Component> makeFlStudioExportPanel (AudioEngine& engine);
} // namespace mixx
