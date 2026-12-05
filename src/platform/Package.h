#pragma once

// Round 165n (store165): mixx running from an MSIX package (the Microsoft Store build, docs/STORE.md). The same
// mixx.exe ships in the installer, the zip and the Store package; it branches on "running packaged" only where the
// package changes what is right:
// - settings folder: the real path of the package's redirected %APPDATA% (core/StorePackage.h explains why), with a
//   one-time copy of the installer build's preferences;
// - no per-user file-type registration (the package manifest declares .lynx, .flp, .mid and audio files);
// - no relaunch through the 8.3 short path (WindowsApps paths are plain ASCII);
// - a restart goes through the package (shell:AppsFolder) so it keeps the package identity;
// - mixx ASIO is not offered for registration with other programs (the package folder changes with every update).
// Updates come from the Store: a packaged mixx never checks for updates (ui/Updater.h; the other builds do).

#include <juce_core/juce_core.h>

namespace mixx::platform
{
// True when this process runs with a package identity (GetCurrentPackageFamilyName succeeds). For tests on a PC
// without the package, MIXX_SIMULATE_PACKAGE_FAMILY=<family name> makes mixx behave as if it were packaged.
bool runningPackaged();

// The package family name ("mixx.LYNX_8wekyb3d8bbwe"); empty when not packaged.
juce::String packageFamilyName();

// The full package name (with version and architecture); empty when not packaged or simulated.
juce::String packageFullName();

// The settings folder of a packaged mixx (created, migrated on first use); an empty File when not packaged.
juce::File packagedSettingsFolder();

// Starts mixx again (after a language change): through the package when packaged, else this exe. False when it
// could not be started.
bool relaunchApp();

// A text report for `mixx.exe --packageinfo <out.txt>`: identity, folders, and a write/read check of the settings
// folder on the real disk (what Explorer sees). "result=OK" on the last line when everything checks out.
juce::String packageReport();
} // namespace mixx::platform
