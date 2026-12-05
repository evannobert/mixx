# Architecture

**mixx** is a cross-platform Digital Audio Workstation written in C++20 and built on **JUCE 8**, derived from upstream **[Ka1-S/LYNX-SHARE](https://github.com/Ka1-S/LYNX-SHARE)** under the GNU AGPL-3.0 (see [LICENSE](LICENSE) and [NOTICE](NOTICE)).

## Layer Separation

The codebase is organized into four strict layers enforced in [`CMakeLists.txt`](CMakeLists.txt):

```mermaid
flowchart LR
    Core["src/core/\n(mixx_core, JUCE-free DSP & Song model)"]
    Platform["src/platform/\n(OS paths, crash guard, i18n interface)"]
    Engine["src/engine/\n(mixx_engine_lib, AudioEngine & hosting)"]
    UI["src/ui/ + src/Main.cpp\n(mixx GUI, themes, editors, shortcuts)"]
    Headless["src/engine/MixxEngineMain.cpp\n(mixx_engine headless daemon)"]

    Core --> Platform
    Core --> Engine
    Platform --> Engine
    Engine --> UI
    Engine --> Headless
```

| Directory | CMake Target | Responsibilities | Allowed Dependencies |
|---|---|---|---|
| `src/core/` | `mixx_core` | JUCE-free DSP instruments/effects, `Song` model, `.lynx`/`.flp`/`.als` import/export, `ThemePalette`, `KeyMap`, `NoteEdit`, `MixerOps`, `PlaylistOps` | C++20 stdlib + `third_party/` (`pocketpy`, `monocypher`, `lame`, `wavpack`, `vorbis`, `signalsmith`, `sse2neon`) |
| `src/platform/` | `mixx_engine_lib` | OS paths, file types, crash guard, Linux realtime thread helpers, core translation signatures (`I18n.h`) | `mixx_core`, `juce_core` |
| `src/engine/` | `mixx_engine_lib` | Real-time `AudioEngine`, `Transport`, `PluginHost` (VST3/AU/LV2/CLAP/VST2), `PluginSandbox`, `SampleLibrary`, `Exporter`, `DllAsioDevice`, `PipeWireDevice` | `mixx_core`, `src/platform/`, JUCE audio modules (never `src/ui/`) |
| `src/ui/` | `mixx` | Custom JUCE UI views (`PianoRollComponent`, `PlaylistComponent`, `MixerComponent`, `ChannelRackComponent`, `BrowserComponent`), `Theme`, `ShortcutManager`, dialogs, optional `vibez.audio` integration | `mixx_engine_lib`, `mixx_core`, `src/platform/`, JUCE GUI/OpenGL modules |
| `asio/` | `lynx-asio` (Win) | Upstream [Ka1-S/LYNX-SHARE](https://github.com/Ka1-S/LYNX-SHARE) universal WASAPI-backed ASIO driver (`LYNX ASIO`) | Windows SDK, ASIO SDK headers (GPLv3 option) |

## UI-to-Engine Boundary

UI contributors can work safely inside `src/ui/` (and theme/shortcut tables in `src/core/ThemePalette.*` and `src/core/KeyMap.*`) without risking real-time audio thread safety:

1. **Zero reverse includes:** `src/engine/` and `src/core/` never include any `src/ui/` header. The few UI hooks needed by plugin sandboxing (window icon, window handle, secondary key forwarding) are registered at startup through [`src/engine/EngineHooks.h`](src/engine/EngineHooks.h).
2. **Engine facade:** [`src/engine/EngineInterface.h`](src/engine/EngineInterface.h) exposes the main engine headers (`AudioEngine.h`, `Transport.h`, `PluginHost.h`, `SampleLibrary.h`, `Exporter.h`).
3. **Audio thread contract:**
   - The audio callback reads lock-free state and atomics (`Transport`, `RtStats`, snapshots).
   - UI actions mutate project state via `AudioEngine::editSong(...)` on the JUCE message thread.
   - Never allocate, perform disk I/O, or touch `juce::Component` methods from audio-thread code.

## Optional Online Integration

mixx runs **100% offline-first** with no login required on startup. Optional online features (cloud project sync, likes/catalog sync, notifications, messaging) communicate strictly over public HTTPS REST endpoints configured by `MIXX_API_BASE_URL` (defaulting to `https://vibez.audio`), with zero embedded API keys or backend secrets.
