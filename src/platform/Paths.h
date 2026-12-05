#pragma once

// Per-OS folders (docs/PLATFORMS.md). Everything platform-specific about *where* mixx keeps or looks for files
// lives here, so the rest of the code asks for "the settings folder" instead of spelling out %APPDATA%.

#include <juce_core/juce_core.h>

namespace mixx::platform
{
// mixx's settings folder (created on first use):
//   Windows  %APPDATA%\mixx
//   macOS    ~/Library/Application Support/mixx
//   Linux    $XDG_CONFIG_HOME/mixx (default ~/.config/mixx)
juce::File settingsFolder();

// MIXX_PROFILE_DIR (core/TestProfile.h): the folder that replaces every user-data location, or an empty File.
juce::File profileOverride();
// MIXX_TEST_MODE: no prompts (they are logged to test-mode.log in the settings folder instead).
bool testMode();
void testModeLog (const juce::String& what);

// The user's Documents folder for what mixx writes there (Documents/mixx/...): <profile>/Documents under a test profile.
juce::File documentsFolder();

// Documents/mixx/ and its standard subfolders (created on demand):
//   Projects/Local   local saved projects
//   Projects/Online  downloaded & cloud-synced vibez.audio projects
//   Presets          user presets
juce::File mixxDocumentsFolder();
juce::File projectsLocalFolder();
juce::File projectsOnlineFolder();
juce::File presetsFolder();
void ensureMixxDocumentsLayout();

// A file or sub-folder inside the settings folder, e.g. settingsFile ("autosave").
juce::File settingsFile (const juce::String& relativePath);

// Rebuildable caches (waveform peaks):
//   Windows  %APPDATA%\mixx\<name>   (unchanged from earlier versions)
//   macOS    ~/Library/Caches/mixx/<name>
//   Linux    $XDG_CACHE_HOME/mixx/<name> (default ~/.cache/mixx/<name>)
juce::File cacheFolder (const juce::String& name);

// The standard plugin folders of this OS, in scan order (they need not exist yet: plugins installed later land
// there): VST3, VST2, CLAP (+ AU components on macOS, LV2 on Linux) and mixx's own Plugins folder.
juce::FileSearchPath standardPluginFolders();

// The plugin formats mixx scans for on this OS, for the UI ("VST, VST3, CLAP, LV2" on Linux).
juce::String pluginFormatNames();

// A file named by a path stored in a project or written by the FL import: on Windows as it is; on macOS/Linux FL's
// backslashes become '/' and, when the exact spelling does not exist, the letter case is matched against the disk
// (mixx's data was written for a case-insensitive file system).
juce::File localFile (const juce::String& path);
juce::File localFile (const std::string& utf8Path);

// Windows: when mixx.exe sits in a folder whose path has non-ASCII characters ("Área de Trabalho"), some plugins
// crash opening their editor (Waves 17's WebView builds a path from the host's module name and throws on it). This
// starts mixx again through the folder's 8.3 short name (plain ASCII), waits for it and returns true with its exit
// code: the caller then quits. False (nothing done) when the path is ASCII, has no short name, or on other systems.
bool relaunchFromAsciiPath (int& exitCode);
} // namespace mixx::platform
