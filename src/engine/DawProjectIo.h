#pragma once

// DAWproject (.dawproject) open interchange format v1.0 exporter and importer.
// Spec: https://github.com/bitwig/dawproject (ZIP archive containing metadata.xml,
// project.xml, and embedded audio files under audio/).

#include <juce_core/juce_core.h>

#include <optional>

#include "core/Song.h"

namespace mixx::dawproject
{
// Exports `song` to a spec-compliant v1.0 `.dawproject` ZIP archive at `destFile`.
// Returns false and populates `error` on failure.
bool exportFile (const Song& song, const juce::File& destFile, const juce::String& projectName, juce::String& error);

// Imports a `.dawproject` archive, extracting any embedded audio files into a unique
// subfolder of `ProjectPackage::defaultExtractRoot()`, and returns the resulting Song.
// Returns std::nullopt and populates `error` on failure.
std::optional<Song> importFile (const juce::File& sourceFile, juce::String& error);
} // namespace mixx::dawproject
