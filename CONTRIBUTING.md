# Contributing to mixx

Thanks for helping improve **mixx**! Whether you want to tweak a theme, add a piano-roll shortcut, polish a mixer widget, or improve cross-platform builds, contributions are welcome.

## Fast Local Build

For day-to-day UI/engine iteration, disable link-time optimization (`-DMIXX_LTO=OFF`) so incremental links finish in seconds:

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DMIXX_LTO=OFF
cmake --build build --target mixx -j
```

See [README.md](README.md#build-from-source) for platform dependencies on macOS, Windows, and Linux.

## Where to Start (UI vs. Engine)

Check [ARCHITECTURE.md](ARCHITECTURE.md) before making changes:

- **UI views, panels, themes, shortcuts (`src/ui/`, `src/core/ThemePalette.*`, `src/core/KeyMap.*`):**
  You can iterate freely on look-and-feel, layouts, keyboard shortcuts, and dialogs without touching real-time audio code.
- **Engine & DSP (`src/engine/`, `src/core/`):**
  - Never `#include "ui/..."` from `src/engine/`, `src/core/`, or `src/platform/`.
  - Keep the audio callback lock-free and allocation-free; mutate song state from the message thread via `AudioEngine::editSong(...)`.
  - Verify both targets still build:
    ```bash
    cmake --build build --target mixx mixx_engine -j
    ```

## Licensing & Attribution Rules

- **GNU AGPL-3.0:** All contributions are licensed under the GNU Affero General Public License v3.0 ([LICENSE](LICENSE)).
- **Upstream attribution:** Keep upstream **[Ka1-S/LYNX-SHARE](https://github.com/Ka1-S/LYNX-SHARE)** notices and third-party license headers in [NOTICE](NOTICE) and [THIRD_PARTY.md](THIRD_PARTY.md) intact.
- **No secrets or proprietary blobs:** Never commit API keys, tokens, credentials, personal identifiers, or closed-source binaries. Online features must use public HTTP endpoints (configurable via `MIXX_API_BASE_URL`).

## Pull Request Checklist

1. Pick an issue (look for [`good first issue`](https://github.com/evannobert/mixx/labels/good%20first%20issue) or [`help wanted`](https://github.com/evannobert/mixx/labels/help%20wanted)) or open a concise issue describing your change.
2. Keep changes focused and preserve existing comments/docstrings.
3. Build cleanly (`mixx` and `mixx_engine`) with no new compiler warnings in touched files.
4. For UI changes, attach a before/after screenshot or short screen recording to your PR.
