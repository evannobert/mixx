#pragma once

// =================================================================================================
// Mixx Audio Engine Public Boundary (src/engine/)
// =================================================================================================
//
// This umbrella header documents and exposes the primary engine interfaces consumed by src/ui/.
// Contributors working on UI views, themes, shortcuts, or panels in src/ui/ should interact with
// the audio engine strictly through these interfaces (never from src/engine/ back into src/ui/).
//
// Threading Contract:
//   - Audio thread: lock-free / wait-free only. Never allocate, lock UI mutexes, touch disk, or
//     call JUCE Component methods on the audio callback.
//   - UI / Message thread: read lock-free snapshots and atomics (e.g. Transport, RtStats) and
//     mutate song state via AudioEngine::editSong(...) so updates are safely synchronized.
// =================================================================================================

#include "engine/AudioEngine.h"
#include "engine/EngineHooks.h"
#include "engine/Exporter.h"
#include "engine/PluginHost.h"
#include "engine/SampleLibrary.h"
#include "engine/Transport.h"
