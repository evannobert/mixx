#pragma once

#include <juce_core/juce_core.h>

#include "core/MixxPluginDb.h"

namespace mixx
{
// The mixx installation on this PC, as FL itself records it (read-only; mixx never writes to mixx's files or keys).
struct FlStudioInstall
{
    juce::File installDir;        // e.g. C:\Program Files\Image-Line\mixx   (%FLStudioFactoryData%)
    juce::File userData;          // e.g. Documents\Image-Line\mixx                (%FLStudioUserData%)
    juce::File sharedData;        // e.g. Documents\Image-Line (mixx's "Shared data")     (%ILSharedData%; Downloads in it =
                                  // %FLStudioDownloadsData%)
    juce::StringArray vstFolders; // plugin folders FL is configured with (existing ones)

    bool found() const { return installDir.isDirectory() || userData.isDirectory(); }
    juce::String name() const { return installDir.isDirectory() ? installDir.getFileName() : juce::String ("mixx"); }
    // mixx's list of the plugins it found on this PC (Presets\Plugin database\Installed)
    juce::File pluginDatabase() const { return userData.getChildFile ("Presets").getChildFile ("Plugin database").getChildFile ("Installed"); }
};

// Registry (HKCU/HKLM Software\Image-Line\Shared\Paths, ...\Plugins\mixx) first, then the usual folders.
FlStudioInstall findFlStudio();

// Reads mixx's plugin database (.nfo and .fst files under Installed). `files` = how many files were read.
FlPluginDb readFlPluginDatabase (const FlStudioInstall& fl, int* files = nullptr);
} // namespace mixx
