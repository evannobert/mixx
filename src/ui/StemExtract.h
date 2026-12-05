#pragma once

#include <functional>

#include <juce_core/juce_core.h>

#include "engine/AudioEngine.h"

namespace mixx
{
// Opens the dedicated AI Stem Extractor window (HT-Demucs 4-stem: Vocals, Drums, Bass, Instruments).
// If `sourceClipIndex >= 0`, extracts from that Playlist audio clip; otherwise uses `initialFile` (or lets the user browse/drop a file).
void openStemExtractor (AudioEngine& engine, const juce::File& initialFile = {}, int sourceClipIndex = -1, std::function<void()> done = {});

// The audio clip menu's "Extract stems from sample" (issue #27): opens the Stem Extractor pre-loaded with the clip.
void extractStemsFromClip (AudioEngine& engine, int clipIndex, std::function<void()> done);

// App shutdown: a job still running stops at its next check and is waited for (before the engine goes).
void shutdownStemExtraction();

// --stemsplit: separates `input` into `folder` with the model already installed. Empty, or what went wrong.
juce::String extractStemsToFolder (AudioEngine& engine, const juce::File& input, const juce::File& folder);
} // namespace mixx
