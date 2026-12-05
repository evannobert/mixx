# mixx

An open-source, cross-platform Digital Audio Workstation built with **C++20** and **JUCE 8**, derived from upstream **[Ka1-S/LYNX-SHARE](https://github.com/Ka1-S/LYNX-SHARE)** under the **GNU AGPL-3.0**.

> **Screenshots / Demo:** *(Add screenshots or a short screen recording of mixx in action here — see [open issue #8](https://github.com/evannobert/mixx/issues) to contribute media!)*

---

## Build from Source

JUCE `8.0.4` is fetched automatically via CMake `FetchContent`, and all other libraries (`pocketpy`, `monocypher`, `lame`, `wavpack`, `vorbis`, `signalsmith`, `clap`, `link`, `asiosdk`, `pipewire` headers) are vendored in `third_party/`.

> **Tip:** Pass `-DMIXX_LTO=OFF` during development to skip multi-minute link-time optimization.

### macOS (Apple Silicon & Intel)

```bash
brew install cmake ninja
git clone https://github.com/evannobert/mixx.git
cd mixx
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DMIXX_LTO=OFF
cmake --build build --target mixx -j$(sysctl -n hw.ncpu)
open build/mixx_artefacts/Release/mixx.app
```

### Windows (MSVC / Visual Studio 2022)

Open a **Developer Command Prompt** or **PowerShell** with Visual Studio 2022 Build Tools and Git installed:

```powershell
git clone https://github.com/evannobert/mixx.git
cd mixx
cmake -B build -G "Visual Studio 17 2022" -A x64 -DMIXX_LTO=OFF
cmake --build build --config Release --target mixx --parallel
.\build\mixx_artefacts\Release\mixx.exe
```

*(Optional)* To also build the standalone **LYNX ASIO** WASAPI driver DLL on Windows, include `--target mixx lynx-asio`.

### Linux

Install JUCE 8 and audio/UI system dependencies first:

- **Ubuntu / Debian:**
  ```bash
  sudo apt-get update && sudo apt-get install -y \
    build-essential cmake ninja-build git pkg-config \
    libasound2-dev libjack-jackd2-dev libfreetype6-dev libfontconfig1-dev \
    libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxcomposite-dev \
    libgl1-mesa-dev libglu1-mesa-dev libwebkit2gtk-4.1-dev libgtk-3-dev
  ```
- **Fedora:**
  ```bash
  sudo dnf install -y \
    gcc-c++ cmake ninja-build git pkgconfig \
    alsa-lib-devel jack-audio-connection-kit-devel freetype-devel fontconfig-devel \
    libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXcomposite-devel \
    mesa-libGL-devel mesa-libGLU-devel webkit2gtk4.1-devel gtk3-devel
  ```

Then configure and build:

```bash
git clone https://github.com/evannobert/mixx.git
cd mixx
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DMIXX_LTO=OFF
cmake --build build --target mixx -j$(nproc)
./build/mixx_artefacts/Release/mixx
```

### Optional Targets

- **Headless audio engine daemon** (zero UI sources):
  ```bash
  cmake --build build --target mixx_engine -j
  ```
- **Export built-in instruments/effects as VST3 & CLAP plugins**: configure with `-DMIXX_BUILD_PLUGINS=ON`.

---

## Architecture & Contributing

mixx keeps the **custom JUCE UI (`src/ui/`) cleanly decoupled from the audio engine (`src/engine/`, `mixx_engine_lib`) and JUCE-free DSP/model core (`src/core/`, `mixx_core`)** behind explicit interfaces ([`src/engine/EngineInterface.h`](src/engine/EngineInterface.h)).

- Read [ARCHITECTURE.md](ARCHITECTURE.md) for the layer diagram, folder breakdown, and real-time audio thread contract.
- Read [CONTRIBUTING.md](CONTRIBUTING.md) for contributor guidelines and look for [`good first issue`](https://github.com/evannobert/mixx/labels/good%20first%20issue) / [`help wanted`](https://github.com/evannobert/mixx/labels/help%20wanted) issues to jump in.

## Offline-First & Optional Online Integration

mixx runs **100% offline out of the box** — no account or sign-in is required on launch. Optional online sync, catalog browsing, and sharing features communicate exclusively via public REST endpoints (configurable via `MIXX_API_BASE_URL`, defaulting to `https://vibez.audio`) with zero embedded API keys or private secrets in the client codebase.

## License & Attribution

- **License:** [GNU Affero General Public License v3.0 (AGPL-3.0)](LICENSE)
- **Upstream Attribution:** mixx is derived from and builds upon **[Ka1-S/LYNX-SHARE](https://github.com/Ka1-S/LYNX-SHARE)** (GNU AGPL-3.0). All upstream LYNX code—including the core DSP engines, sequencer, project formats, plugin hosting, and **LYNX ASIO** (`asio/`)—is credited to **Ka1-S / LYNX-SHARE**. See [NOTICE](NOTICE) and [THIRD_PARTY.md](THIRD_PARTY.md) for full details and component licenses.
