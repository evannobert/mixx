cmake_minimum_required(VERSION 3.22)

# mixx DAW — GNU AGPL-3.0 (see LICENSE and NOTICE).
# Derived from upstream Ka1-S/LYNX-SHARE: https://github.com/Ka1-S/LYNX-SHARE

# macOS: Big Sur or newer (universal builds pass -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"); set before project()
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

project(mixx VERSION 0.1.32 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The same float results with every compiler and CPU: no fused multiply-add contraction (arm64 and newer x86 have
# FMA; the exact mixx engines rely on the plain operation order, as the Windows build compiles them)
if(NOT MSVC)
    add_compile_options(-ffp-contract=off)
endif()

if(WIN32)
    add_compile_definitions(NOMINMAX)
endif()

# mixx Guitar's exact engine (x87 arithmetic under its own control word): with GCC 15 at -O1 and above, inlining in this
# file breaks it (some presets silent or NaN against the DLL goldens; Clang and GCC -O0 / -fno-inline are exact; root
# cause not isolated, REA round 117). Linux GCC builds compile it without inlining (Slayer about 1.7x slower there).
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|i.86")
    set_source_files_properties(src/core/Slayer.cpp PROPERTIES COMPILE_OPTIONS "-fno-inline")
endif()

# The plugins are shared libraries: everything they link must be position independent (the option is declared below)
if(MIXX_BUILD_PLUGINS)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    if(NOT MSVC)
        add_compile_options(-ffunction-sections -fdata-sections) # (what the plugins' --gc-sections can drop)
    endif()
endif()

# ---------------------------------------------------------------------------
# JUCE-free core: model, sequencer, built-in instruments and .flp reader

add_library(mixx_core STATIC
    src/import_proj/LegacyProject.cpp
    src/core/Song.cpp
    src/core/Scheduler.cpp
    src/core/MarkerPlan.cpp
    src/core/Performance.cpp
    src/core/ClipLauncher.cpp
    src/core/SessionOps.cpp
    src/core/RemoteMap.cpp
    src/core/DrawMode.cpp
    src/core/Groove.cpp
    src/core/Patcherize.cpp
    src/core/Instruments.cpp
    src/core/RackRenderer.cpp
    src/core/RenderAhead.cpp
    src/core/RollingAudioLog.cpp
    src/core/ChordReadout.cpp
    src/core/LoadTrace.cpp
    src/core/ModuleWarmup.cpp
    src/core/LegacyProjImport.cpp
    src/core/LegacyProjExport.cpp
    src/core/XmlLite.cpp
    src/core/Gzip.cpp
    src/core/SessionImport.cpp
    src/core/SessionDevices.cpp
    src/core/SessionDevicesLot2.cpp
    src/core/SessionDevicesLot3.cpp
    src/core/SessionDevicesLot4.cpp
    src/core/MobileProjFormat.cpp
    src/core/MobileProjImport.cpp
    src/core/MobileProjEffects.cpp
    src/core/MobileProjNoteFx.cpp
    src/core/MobileProjDwSampler.cpp
    src/core/MobileProjSlicer.cpp
    src/core/SessionExport.cpp
    src/import_proj/LegacyProjectWrite.cpp
    src/core/Effects.cpp
    src/core/NoteEdit.cpp
    src/core/Recorder.cpp
    src/core/TakeRecording.cpp
    src/core/Comping.cpp
    src/core/Pdc.cpp
    src/core/WorkerPool.cpp
    src/core/TimeStretch.cpp
    src/core/Arpeggiator.cpp
    src/core/SynthPresets.cpp
    src/core/Slicer.cpp
    src/core/AudioToMidi.cpp
    src/core/Templates.cpp
    src/core/MixxWrapper.cpp
    src/core/MixxPluginDb.cpp
    src/core/MissingFiles.cpp
    src/core/PluginCatalog.cpp
    src/core/PluginDbFolder.cpp
    src/core/FolderWatcher.cpp
    src/core/ProjectSafety.cpp
    src/core/SessionIds.cpp
    src/core/SessionParts.cpp
    src/core/StandIns.cpp
    src/core/LiveSession.cpp
    src/core/LiveCrypto.cpp
    src/core/RemotePlugins.cpp
    src/core/PluginSubstitutes.cpp
    src/core/Preferences.cpp
    src/core/MidiSync.cpp
    src/core/ThemePalette.cpp
    src/core/LoopStarter.cpp
    src/core/SimpleTracks.cpp
    src/core/SimplePads.cpp
    src/core/KeyFollow.cpp
    src/core/GoalKnobs.cpp
    src/core/ChainPresets.cpp
    src/core/SoundLibrary.cpp
    src/core/GamepadMap.cpp
    src/core/ControllerProfile.cpp
    src/core/ControllerSession.cpp
    src/core/ExportBundle.cpp
    src/core/PluginLayout.cpp
    src/core/StateParams.cpp
    src/core/MixxEffects.cpp
    src/core/Effector.cpp
    src/core/MixxSamplers.cpp
    src/core/Fpc.cpp
    src/core/FpcInstrument.cpp
    src/core/FpcEnvelope.cpp
    src/core/MixxSynths.cpp
    src/core/MixxMatrixFm.cpp
    src/core/MixxGenerators.cpp
    src/core/PhysicalModels.cpp
    src/core/DrumSynthLive.cpp
    src/core/Harmless.cpp
    src/core/Harmor.cpp
    src/core/Gms.cpp
    src/core/GmsMobile.cpp
    src/core/PocketSuperSaw.cpp
    src/core/Morphine.cpp
    src/core/FruitKick.cpp
    src/core/BassDrum.cpp
    src/core/Ogun.cpp
    src/core/MiniSynth.cpp
    src/core/SimSynth.cpp
    src/core/Wasp.cpp
    src/core/Granulizer.cpp
    src/core/WaveTraveller.cpp
    src/core/MixxSlicer.cpp
    src/core/Slicex.cpp
    src/core/SlicexEngine.cpp
    src/core/SlicexInstrument.cpp
    src/core/Drumaxx.cpp
    src/core/Slayer.cpp
    src/core/Dx10.cpp
    src/core/Kepler.cpp
    src/core/TransistorBass.cpp
    src/core/PoiZone.cpp
    src/core/Toxic.cpp
    src/core/ToxicFx.cpp
    src/core/HarmlessFx.cpp
    src/core/SytrusEngine.cpp
    src/core/VintagePhaser.cpp
    src/core/EmphasizerFx.cpp
    src/core/EmphasisFx.cpp
    src/core/EmphasisEngine.cpp
    src/core/FreqShifterFl.cpp
    src/core/LowLifterFl.cpp
    src/core/TransporterFl.cpp
    src/core/MixxLegacyFx.cpp
    src/core/PocketFx.cpp
    src/core/PocketMultiFx.cpp
    src/core/PocketFxA.cpp src/core/PocketFxB.cpp src/core/PocketFxC.cpp src/core/PocketFxD.cpp src/core/PocketFxE.cpp src/core/PocketReverb.cpp
    src/core/VisualFx.cpp
    src/core/MixxExtraFx.cpp
    src/core/Scratcher.cpp
    src/core/Dvs.cpp
    src/core/Transmitter.cpp
    src/core/VideoPlayer.cpp
    src/core/VideoTime.cpp
    src/core/VideoTrack.cpp
    src/core/Adr.cpp
    src/core/DialogueAlign.cpp
    src/core/MixxDance.cpp
    src/core/Reeverb2.cpp
    src/core/LuxeVerb.cpp
    src/core/IldspMath.cpp
    src/core/ConvolverFx.cpp
    src/core/Vocodex.cpp
    src/core/MaximusFx.cpp
    src/core/GrossBeat.cpp
    src/core/LovePhilter.cpp
    src/core/MixxDynamics.cpp
    src/core/ParametricEqFl.cpp
    src/core/ParametricEqLinear.cpp
    src/core/EquoFx.cpp
    src/core/MultibandDelayFx.cpp
    src/core/PitchShifterFl.cpp
    src/core/MixxShapers.cpp
    src/core/MixxDelay.cpp
    src/core/StereoFx.cpp
    src/core/FrequencySplitter.cpp
    src/core/DistructorFx.cpp
    src/core/ChorusFx.cpp
    src/core/MixxBasicFx.cpp
    src/core/MixxDelayBank.cpp
    src/core/MixxVocoder.cpp
    src/core/DelphiMath.cpp
    src/core/MixxMultiband.cpp
    src/core/MixxChorusDist.cpp
    src/core/MixxPhaser.cpp
    src/core/MixxFilters.cpp
    src/core/NewtoneFx.cpp
    src/core/EdisonFx.cpp
    src/core/MixSuite.cpp
    src/core/EmberClassic.cpp
    src/core/VoxStrip.cpp
    src/core/RhythmPan.cpp
    src/core/VoiceMatch.cpp
    src/core/EchoSuite.cpp
    src/core/VocalPitch.cpp
    src/core/MixxTune.cpp
    src/core/MixxVerbs.cpp
    src/core/NebulaCloud.cpp
    src/core/MixxPatcher.cpp
    src/core/Patcher.cpp
    src/core/Rack.cpp
    src/core/Vfx.cpp
    src/core/VfxSequencer.cpp
    src/core/ThreeOsc.cpp
    src/core/Plucked.cpp
    src/core/SoundFont.cpp
    src/core/SoundFontLoad.cpp
    src/core/SoundFontIndex.cpp
    src/core/HardcoreFx.cpp
    src/core/FacetEq.cpp
    src/core/ApexLimiter.cpp
    src/core/Mastering.cpp
    src/core/MasterLooks.cpp
    src/core/DynamicsSuite.cpp
    src/core/VoiceTools.cpp
    src/core/MidiControls.cpp
    src/core/LinkFormula.cpp
    src/core/MidiOut.cpp
    src/core/FormulaController.cpp
    src/core/VoiceShift.cpp
    src/core/NativeEngines.cpp
    src/core/MixxBanks.cpp
    src/core/ModelParams.cpp
    src/core/ToxicBank.cpp
    src/core/BeepMapBank.cpp
    src/core/GranulizerBank.cpp
    src/core/EngineLayouts.cpp
    src/core/PoiZoneBank.cpp
    src/core/ModelParamsSynths.cpp
    src/core/PluginLayoutSynths.cpp
    src/core/HarmlessBank.cpp
    src/core/Dx10Bank.cpp
    src/core/SimSynthBank.cpp
    src/core/Layer.cpp
    src/core/XyController.cpp
    src/core/MixxCurve.cpp
    src/core/ControlSurface.cpp
    src/core/VoltageController.cpp
    src/core/FabFilterStates.cpp
    src/core/MixxResampler.cpp
    src/core/MixxKeys.cpp
    src/core/DirectWave.cpp
    src/core/OggVorbis.cpp
    src/core/BeepMap.cpp
    src/core/Sawer.cpp
    src/core/Inflate.cpp
    src/core/WavPack.cpp)
target_include_directories(mixx_core PUBLIC src third_party/sse2neon)

# workflow shell (key map, workspace layout, rack operations)
target_sources(mixx_core PRIVATE
    src/core/KeyMap.cpp
    src/core/PresetCycle.cpp
    src/core/DrumControls.cpp
    src/core/DrumBanks.cpp
    src/core/BankStates.cpp
    src/core/Sfz.cpp
    src/core/Workspace.cpp
    src/core/RackOps.cpp
    src/core/PlaylistTrackOps.cpp
    src/core/ChannelMiscFx.cpp
    src/core/MidiImport.cpp
    src/core/StartupSound.cpp
    src/core/Speech.cpp
    src/core/SpeechRules.cpp)

# workflow P2 (note tools, mixer operations, history labels, browser search)
target_sources(mixx_core PRIVATE
    src/core/NoteTools.cpp
    src/core/MidiTools.cpp
    src/core/MidiGenerate.cpp
    src/core/PianoRollTools.cpp
    src/core/EventEdit.cpp
    src/core/AudioEdit.cpp
    src/core/AudioEditTools.cpp
    src/core/MixxAutoSlicer.cpp
    src/core/MixerOps.cpp
    src/core/History.cpp
    src/core/EffectPresets.cpp
    src/core/PluginPresets.cpp
    src/core/GeneratorPresets.cpp
    src/core/ParamHelp.cpp
    src/core/SearchQuery.cpp src/core/SearchIndex.cpp src/core/SearchService.cpp src/core/BrowserView.cpp)

# spectral waveforms: band analysis and multi-resolution peak cache
target_sources(mixx_core PRIVATE
    src/core/WaveAnalysis.cpp
    src/core/Spectrogram.cpp)

# export options + MP3, plugin performance monitor, clip properties / arrangements (round 84)
target_sources(mixx_core PRIVATE
    src/core/ExportOptions.cpp
    src/core/Mp3Encoder.cpp
    src/core/Mp3Decoder.cpp
    src/core/PluginMonitor.cpp
    src/core/ProjectContents.cpp
    src/core/PlaylistOps.cpp
    src/core/QuickRender.cpp
    src/core/TempoDetect.cpp
    src/core/AutoWarp.cpp
    src/core/ScoreLog.cpp
    src/core/ChannelLoops.cpp
    src/core/PatternBlocks.cpp
    src/core/ChannelBurn.cpp
    src/core/AutoSampler.cpp)

# crash / freeze reports: consent, anonymiser, report JSON, GitHub issue URL (round 159)
target_sources(mixx_core PRIVATE
    src/core/CrashReport.cpp)

# in-app update check: versions, release list, build flavours, checksums, release notes (round 166b)
target_sources(mixx_core PRIVATE
    src/core/UpdateCheck.cpp)
# the first-start audio check: verdict and the devices to try (round 190gh, B23)
target_sources(mixx_core PRIVATE
    src/core/AudioCheck.cpp)
# the Browser's "Find similar samples" (round 190as)
target_sources(mixx_core PRIVATE
    src/core/SampleSimilarity.cpp)

# the embedded Python (pocketpy) and FL's VFX Script (round 165d)
target_sources(mixx_core PRIVATE
    src/core/Python.cpp
    src/core/VfxScript.cpp
    src/core/EdisonScript.cpp
    src/core/ScriptDialog.cpp
    src/core/PianoRollScript.cpp)

# pocketpy 2.2 (MIT; third_party/pocketpy, mixx's changes marked "mixx"): a small embeddable Python 3 interpreter,
# sandboxed (no os module / files) and interruptible (the watchdog)
add_library(pocketpy STATIC third_party/pocketpy/pocketpy.c)
target_include_directories(pocketpy PUBLIC third_party/pocketpy)
target_compile_definitions(pocketpy PUBLIC PK_ENABLE_OS=0 PK_ENABLE_WATCHDOG=1)
set_target_properties(pocketpy PROPERTIES C_STANDARD 11)
target_compile_options(pocketpy PRIVATE $<$<NOT:$<C_COMPILER_ID:MSVC>>:-w>)
target_link_libraries(mixx_core PUBLIC pocketpy)

# Monocypher 4.0.2 (BSD-2 / CC0; third_party/monocypher): Argon2id, BLAKE2b and XChaCha20-Poly1305 for the live
# sessions' end-to-end encryption (round 169b)
add_library(monocypher STATIC third_party/monocypher/monocypher.c)
target_include_directories(monocypher PUBLIC third_party/monocypher)
target_compile_options(monocypher PRIVATE $<$<NOT:$<C_COMPILER_ID:MSVC>>:-w>)
target_link_libraries(mixx_core PUBLIC monocypher)

# LAME's libmp3lame (LGPL; third_party/lame, encoder only, configured by third_party/lame/src/config.h)
file(GLOB LAME_SOURCES third_party/lame/src/*.c)
add_library(lame_encoder STATIC ${LAME_SOURCES})
target_include_directories(lame_encoder PUBLIC third_party/lame/include PRIVATE third_party/lame/src)
target_compile_definitions(lame_encoder PRIVATE HAVE_CONFIG_H)
target_compile_options(lame_encoder PRIVATE $<$<NOT:$<C_COMPILER_ID:MSVC>>:-w>)
target_link_libraries(mixx_core PUBLIC lame_encoder)

# WavPack decoder (BSD; read-only) for the .wv samples in the mixx packs
file(GLOB WAVPACK_SOURCES third_party/wavpack/src/*.c)
add_library(wavpack_decoder STATIC ${WAVPACK_SOURCES})
target_include_directories(wavpack_decoder PUBLIC third_party/wavpack/include PRIVATE third_party/wavpack/src)
target_compile_definitions(wavpack_decoder PRIVATE $<$<NOT:$<C_COMPILER_ID:MSVC>>:HAVE___BUILTIN_CLZ=1>)
target_link_libraries(mixx_core PUBLIC wavpack_decoder)

# libogg + libvorbis decoder (BSD; third_party/vorbis, mdct.c modified as mixx builds it, REA_rodada77) for FL's
# Ogg-in-WAV samples; no FMA contraction so the float operation order stays libvorbis'
file(GLOB VORBIS_SOURCES third_party/vorbis/src/*.c)
list(FILTER VORBIS_SOURCES EXCLUDE REGEX "/lookup\\.c$") # (included by lsp.c)
add_library(vorbis_decoder STATIC ${VORBIS_SOURCES})
target_include_directories(vorbis_decoder PUBLIC third_party/vorbis/include PRIVATE third_party/vorbis/src)
target_compile_options(vorbis_decoder PRIVATE $<$<NOT:$<C_COMPILER_ID:MSVC>>:-ffp-contract=off -w>
    # every symbol gets a lynx_ prefix (JUCE links its own copy with the same C names)
    $<IF:$<C_COMPILER_ID:MSVC>,/FI${CMAKE_CURRENT_SOURCE_DIR}/third_party/vorbis/include/lynx_vorbis_prefix.h,-include${CMAKE_CURRENT_SOURCE_DIR}/third_party/vorbis/include/lynx_vorbis_prefix.h>)
target_link_libraries(mixx_core PUBLIC vorbis_decoder)


# ---------------------------------------------------------------------------
# App (JUCE)

option(MIXX_BUILD_APP "Build the app with JUCE" ON)

if(MIXX_BUILD_APP)
    include(FetchContent)
    FetchContent_Declare(
        JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.4
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)

    # JUCE fixes mixx needs (Linux drag & drop from Wayland file managers, issue #11); see the file for details
    option(MIXX_PATCH_JUCE "Apply cmake/MixxPatchJuce.cmake to the JUCE sources" ON)
    if(MIXX_PATCH_JUCE)
        include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/MixxPatchJuce.cmake)
        mixx_patch_juce("${juce_SOURCE_DIR}")
    endif()

    juce_add_gui_app(mixx
        PRODUCT_NAME "mixx"
        COMPANY_NAME "vibez"
        COMPANY_COPYRIGHT "Copyright (C) 2026 Ka1-S (LYNX-SHARE) & Mixx contributors (AGPL-3.0)."
        DESCRIPTION "mixx digital audio workstation"
        BUNDLE_ID "audio.vibez.mixx"
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/resources/vibez_mixx/vibez-icon.png"
        ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/resources/vibez_mixx/vibez-icon.png"
        MICROPHONE_PERMISSION_ENABLED TRUE
        MICROPHONE_PERMISSION_TEXT "mixx records audio from your microphone or audio interface when you arm a track and press Record."
        DOCUMENT_EXTENSIONS mixx dawproject mid flp als
        HARDENED_RUNTIME_ENABLED FALSE
        PLIST_TO_MERGE "<plist><dict><key>CFBundleName</key><string>mixx</string><key>CFBundleDisplayName</key><string>mixx</string><key>LSMinimumSystemVersion</key><string>11.0</string><key>NSHighResolutionCapable</key><true/><key>NSDesktopFolderUsageDescription</key><string>mixx reads your projects, audio samples, and drum kits stored on the Desktop.</string><key>NSDocumentsFolderUsageDescription</key><string>mixx reads your projects, audio samples, and drum kits stored in Documents.</string><key>NSDownloadsFolderUsageDescription</key><string>mixx reads downloaded projects, stems, and samples from Downloads.</string><key>NSRemovableVolumesUsageDescription</key><string>mixx reads your projects and sample libraries from external drives.</string><key>NSNetworkVolumesUsageDescription</key><string>mixx reads your projects and sample libraries from network and cloud volumes.</string></dict></plist>")

    # ---------------------------------------------------------------------------
    # Clean layer separation:
    #   1. mixx_core       (JUCE-free DSP, Song model, formats, sequencer)
    #   2. mixx_engine_lib (platform + audio engine, zero src/ui/ files)
    #   3. mixx            (JUCE GUI app: Main.cpp + src/ui/ + mixx_engine_lib)
    #   4. mixx_engine     (headless engine daemon: MixxEngineMain.cpp + mixx_engine_lib)

    set(MIXX_PLATFORM_SOURCES
        src/platform/FileTypes.cpp
        src/platform/CrashGuard.cpp
        src/platform/Paths.cpp
        src/platform/Package.cpp
        src/platform/NativeEmbed.cpp
        src/platform/LinuxRealtime.cpp)

    set(MIXX_ENGINE_SOURCES
        src/engine/AudioEngine.cpp
        src/engine/AudioEngineSession.cpp
        src/engine/ChannelRackProcessor.cpp
        src/engine/Metronome.cpp
        src/engine/SampleLibrary.cpp
        src/engine/WavPackFormat.cpp
        src/engine/Mp3Format.cpp
        src/engine/ProjectFile.cpp
        src/engine/ProjectPackage.cpp
        src/engine/DawProjectIo.cpp
        src/engine/SessionPack.cpp
        src/engine/LiveLink.cpp
        src/engine/LiveSessions.cpp
        src/engine/MediaPack.cpp
        src/engine/LiveRemotePlugins.cpp
        src/engine/PluginHost.cpp
        src/engine/ExternalDaw.cpp
        src/engine/PluginSandbox.cpp
        src/engine/SandboxWorker.cpp
        src/engine/Exporter.cpp
        src/engine/ExternalDawExport.cpp
        src/engine/StreamPrefetcher.cpp
        src/engine/DllAsioDevice.cpp
        src/engine/PipeWireDevice.cpp
        src/engine/ClapFormat.cpp
        src/engine/Vst2Format.cpp
        src/engine/MidiFileIo.cpp
        src/engine/AudioLogger.cpp
        src/engine/MidiSyncIo.cpp
        src/engine/TempoLink.cpp
        src/engine/ControllerIo.cpp
        src/engine/PreviewPlayer.cpp)

    set(MIXX_ENGINE_EXT_SOURCES
        src/engine/RemoteControl.cpp
        src/engine/RemoteProjectControl.cpp
        src/engine/RemoteProjectDocument.cpp
        src/engine/RemotePluginControl.cpp
        src/engine/RemoteInstrumentControl.cpp
        src/engine/RemotePatternControl.cpp
        src/engine/GeneratorCatalog.cpp
        src/engine/RemotePlaylistControl.cpp
        src/engine/LiveTest.cpp
        src/engine/DeviceChangeTest.cpp
        src/engine/ShortExportTest.cpp
        src/engine/ExportParityTest.cpp
        src/engine/MidiHotplugTest.cpp
        src/engine/Bridge32Test.cpp
        src/engine/ClapTeardownTest.cpp)

    set(MIXX_UI_SOURCES
        src/ui/RemoteControlSettings.cpp
        src/ui/SessionDialogs.cpp
        src/ui/LiveSessionUi.cpp
        src/ui/LiveChat.cpp
        src/ui/LiveRemoteUi.cpp
        src/ui/MainComponent.cpp
        src/ui/ChannelRackComponent.cpp
        src/ui/PianoRollComponent.cpp
        src/ui/PlaylistComponent.cpp
        src/ui/PatternBlocksView.cpp
        src/ui/MixerComponent.cpp
        src/ui/QuickPick.cpp
        src/ui/PluginWindow.cpp
        src/ui/PluginPresetMenu.cpp
        src/ui/GeneratorPresetMenu.cpp
        src/ui/ProjectLoading.cpp
        src/ui/WindowOwner.cpp
        src/ui/PluginKeysTest.cpp
        src/ui/ParametricEqEditor.cpp
        src/ui/FacetEqEditor.cpp
        src/ui/ProEditors.cpp
        src/ui/PluginHeader.cpp
        src/ui/PluginSkin.cpp
        src/ui/PluginEditors.cpp
        src/ui/PatcherEditor.cpp
        src/ui/RackEditor.cpp
        src/ui/DrumRackShot.cpp
        src/ui/DynamicsDisplays.cpp
        src/ui/ExportDialog.cpp
        src/ui/ExternalDawExportDialog.cpp
        src/ui/SessionExportDialog.cpp
        src/ui/GamepadInput.cpp
        src/ui/ControllerBridge.cpp
        src/ui/OtherAppsExport.cpp
        src/ui/AutoSamplerDialog.cpp
        src/ui/AutomationUi.cpp
        src/ui/RemoteControl.cpp
        src/ui/ControllerEditors.cpp
        src/ui/MidiOutEditor.cpp
        src/ui/VisualEditors.cpp
        src/ui/MixxExtraEditors.cpp
        src/ui/VisualGl.cpp
        src/ui/DanceView.cpp
        src/ui/VideoPlayerView.cpp
        src/ui/VideoMedia.cpp
        src/ui/VideoMediaWindows.cpp
        src/ui/VideoTracks.cpp
        src/ui/AdrWindow.cpp
        src/ui/WaveTravellerEditor.cpp
        src/ui/FpcEditor.cpp
        src/ui/MixxSlicerEditor.cpp
        src/ui/MixxVoicePanel.cpp
        src/ui/SlicexEditor.cpp
        src/ui/NewtoneEditor.cpp
        src/ui/ChannelSettings.cpp
        src/ui/LayerEditor.cpp
        src/ui/Controllers164.cpp
        src/ui/VoltageEditor.cpp
        src/ui/SoundFontEditor.cpp
        src/ui/VfxEditors.cpp
        src/ui/BrowserComponent.cpp
        src/ui/Theme.cpp
        src/ui/ThemeSettings.cpp
        src/ui/ColourPicker.cpp
        src/ui/TrackIcons.cpp
        src/ui/Icons.cpp
        src/ui/I18n.cpp
        src/ui/EditorTools.cpp
        # workflow shell: workspace desktop, control contract, dialogs
        src/ui/Workspace.cpp
        src/ui/NativeChild.cpp
        src/ui/ExternalDrag.cpp
        src/ui/ExternalDragX11.cpp
        src/ui/ValueControl.cpp
        src/ui/Dialogs.cpp
        src/ui/SetupWizard.cpp
        src/ui/Splash.cpp
        # main window chrome: hint bar and toolbar widgets
        src/ui/HintBar.cpp
        src/ui/Toolbar.cpp
        # spectral waveforms: background analysis cache and drawing
        src/ui/WaveformView.cpp
        # workflow P2: note tool dialogs, tool windows, undo history, quick-add palette
        src/ui/NoteToolDialogs.cpp
        src/ui/PianoRollScripts.cpp
        src/ui/MidiClipboard.cpp
        src/ui/AudioClipboard.cpp
        src/ui/EventEditor.cpp
        src/ui/AudioEditor.cpp
        src/ui/AudioEditorTools.cpp
        src/ui/ToolWindow.cpp
        src/ui/SpeechDialog.cpp
        src/ui/TempoTapper.cpp
        src/ui/TempoDetectionDialog.cpp
        src/ui/LoopStarterWindow.cpp
        src/ui/SimpleWorkflow.cpp
        src/ui/FinishDock.cpp
        src/ui/SimpleDock.cpp
        src/ui/HistoryPanel.cpp
        src/ui/VersionsPanel.cpp
        src/ui/LyricsPanel.cpp
        src/ui/ReferenceMatchPanel.cpp
        src/ui/StartFromPanel.cpp
        src/ui/FirstSongTour.cpp
        src/ui/SupportMixx.cpp
        src/ui/PluginsOffPanel.cpp
        src/ui/MissingFilesDialog.cpp
        src/ui/SettingsDialog.cpp
        src/ui/SettingsPages.cpp
        src/ui/PluginManager.cpp
        src/ui/ShortcutManager.cpp
        src/ui/NewProjectDialog.cpp
        src/ui/ClipProperties.cpp
        src/ui/PluginMonitorWindow.cpp
        src/ui/ClipGridComponent.cpp
        src/ui/GroovePoolComponent.cpp
        src/ui/DetailView.cpp
        src/ui/ClipAudioPanel.cpp
        src/ui/SessionMixer.cpp
        src/ui/MapMode.cpp
        src/ui/MidiToolsPanel.cpp
        src/ui/TouchKeyboard.cpp
        src/ui/QuickAddPalette.cpp
        src/ui/PluginPickerView.cpp
        src/ui/PluginThumbs.cpp
        src/ui/PluginPicker.cpp
        src/ui/CrashReporter.cpp
        src/ui/Updater.cpp
        src/ui/AudioCheck.cpp
        src/ui/StemExtract.cpp
        src/ui/AudioToMidi.cpp)

    # Full app source list preserved for cmake/MixxPlugins.cmake
    set(MIXX_APP_SOURCES
        ${MIXX_PLATFORM_SOURCES}
        ${MIXX_ENGINE_SOURCES}
        ${MIXX_ENGINE_EXT_SOURCES}
        ${MIXX_UI_SOURCES})

    # the commit the build comes from (crash reports name it, round 159)
    execute_process(COMMAND git rev-parse --short=10 HEAD WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                    OUTPUT_VARIABLE mixx_GIT_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/mixx_build/mixx_build.h "#pragma once\n#define mixx_GIT_COMMIT \"${mixx_GIT_COMMIT}\"\n")

    # Session Link 4.1.1 (GPL-2.0-or-later, used under the GPLv3; third_party/link, round 190gl) with its bundled Asio
    # (Boost licence): header-only, used by src/engine/TempoLink.cpp alone (it sets Link's and Asio's macros itself)
    set_source_files_properties(src/engine/TempoLink.cpp PROPERTIES COMPILE_OPTIONS
        "$<IF:$<CXX_COMPILER_ID:MSVC>,/external:I${CMAKE_CURRENT_SOURCE_DIR}/third_party/link/include;/external:I${CMAKE_CURRENT_SOURCE_DIR}/third_party/link/asio/include;/external:W0,-isystem;${CMAKE_CURRENT_SOURCE_DIR}/third_party/link/include;-isystem;${CMAKE_CURRENT_SOURCE_DIR}/third_party/link/asio/include>")

    # Engine static library: strictly JUCE audio/platform/engine (zero src/ui/ sources)
    add_library(mixx_engine_lib STATIC ${MIXX_PLATFORM_SOURCES} ${MIXX_ENGINE_SOURCES})
    target_include_directories(mixx_engine_lib
        PUBLIC
            src
            third_party/clap/include
            third_party/onnxruntime
            ${CMAKE_CURRENT_BINARY_DIR}/mixx_build
            "${juce_SOURCE_DIR}/modules"
            "${juce_SOURCE_DIR}/modules/juce_audio_processors/format_types/VST3_SDK")
    set(MIXX_ENGINE_JUCE_DEFS
        JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
        JUCE_STANDALONE_APPLICATION=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_PLUGINHOST_VST3=1
        JUCE_USE_MP3AUDIOFORMAT=0
        JUCE_APPLICATION_NAME_STRING="mixx"
        JUCE_APPLICATION_VERSION_STRING="${PROJECT_VERSION}")
    foreach(m juce_core juce_data_structures juce_events juce_graphics juce_gui_basics juce_gui_extra
              juce_audio_basics juce_audio_devices juce_audio_formats juce_audio_processors juce_audio_utils juce_dsp)
        list(APPEND MIXX_ENGINE_JUCE_DEFS JUCE_MODULE_AVAILABLE_${m}=1)
    endforeach()
    target_compile_definitions(mixx_engine_lib PRIVATE ${MIXX_ENGINE_JUCE_DEFS})
    target_link_libraries(mixx_engine_lib PUBLIC mixx_core)

    if(WIN32)
        target_include_directories(mixx_engine_lib PUBLIC third_party/asiosdk/common)
        target_compile_definitions(mixx_engine_lib PUBLIC JUCE_ASIO=1)
        target_link_libraries(mixx_engine_lib PUBLIC winhttp bcrypt advapi32 ws2_32 iphlpapi)
    elseif(APPLE)
        target_compile_definitions(mixx_engine_lib PUBLIC JUCE_PLUGINHOST_AU=1)
        target_link_libraries(mixx_engine_lib PUBLIC ${CMAKE_DL_LIBS})
    else()
        target_compile_definitions(mixx_engine_lib PUBLIC JUCE_ALSA=1 JUCE_JACK=1 JUCE_PLUGINHOST_LV2=1)
        target_include_directories(mixx_engine_lib SYSTEM PUBLIC
            third_party/pipewire/include/pipewire-0.3
            third_party/pipewire/include/spa-0.2
            "${juce_SOURCE_DIR}/modules/juce_audio_processors/format_types/LV2_SDK"
            "${juce_SOURCE_DIR}/modules/juce_audio_processors/format_types/LV2_SDK/lv2"
            "${juce_SOURCE_DIR}/modules/juce_audio_processors/format_types/LV2_SDK/serd"
            "${juce_SOURCE_DIR}/modules/juce_audio_processors/format_types/LV2_SDK/sord"
            "${juce_SOURCE_DIR}/modules/juce_audio_processors/format_types/LV2_SDK/sord/src"
            "${juce_SOURCE_DIR}/modules/juce_audio_processors/format_types/LV2_SDK/sratom"
            "${juce_SOURCE_DIR}/modules/juce_audio_processors/format_types/LV2_SDK/lilv"
            "${juce_SOURCE_DIR}/modules/juce_audio_processors/format_types/LV2_SDK/lilv/src")
        target_link_libraries(mixx_engine_lib PUBLIC ${CMAKE_DL_LIBS})
    endif()

    target_sources(mixx PRIVATE src/Main.cpp ${MIXX_ENGINE_EXT_SOURCES} ${MIXX_UI_SOURCES})
    target_include_directories(mixx PRIVATE third_party/onnxruntime third_party/clap/include ${CMAKE_CURRENT_BINARY_DIR}/mixx_build)

    target_compile_definitions(mixx PRIVATE
        JUCE_WEB_BROWSER=1
        JUCE_USE_CURL=0
        JUCE_PLUGINHOST_VST3=1
        # MP3 is read by mixx (src/engine/Mp3Format, minimp3; round 157b), not by JUCE's MP3AudioFormat
        JUCE_USE_MP3AUDIOFORMAT=0
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:mixx,JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:mixx,JUCE_VERSION>")

    # per-platform UI & system libraries (audio drivers/plugin formats come from mixx_engine_lib)
    if(WIN32)
        target_link_libraries(mixx PRIVATE mfplat mfreadwrite mfuuid propsys) # the system's video decoder (round 174d)
        if(MINGW)
            target_sources(mixx PRIVATE cmake/mingw/mingw_guids.cpp)
            target_link_libraries(mixx PRIVATE
                opengl32 d2d1 d3d11 dxgi dwrite dcomp dwmapi
                wininet winmm shlwapi dbghelp comctl32 imm32 version
                ole32 oleaut32 uuid rpcrt4 windowscodecs avrt msimg32
                ksuser strmiids wmcodecdspuuid shcore crypt32 secur32)
        endif()
    elseif(APPLE)
        # the system's video decoder (round 174d, ui/VideoMediaMac.mm; manual retain / release)
        target_sources(mixx PRIVATE src/ui/VideoMediaMac.mm)
        set_source_files_properties(src/ui/VideoMediaMac.mm PROPERTIES COMPILE_OPTIONS "-fno-objc-arc")
        target_link_libraries(mixx PRIVATE "-framework AVFoundation" "-framework CoreMedia" "-framework CoreVideo")
    endif()

    # the UI font on Linux and the BSDs (src/ui/Theme.cpp); Windows and macOS use their own and don't carry the files
    if(UNIX AND NOT APPLE)
        juce_add_binary_data(LynxFontData
            HEADER_NAME LynxFontData.h
            NAMESPACE lynxfontdata
            SOURCES resources/fonts/OpenSans-Regular.ttf resources/fonts/OpenSans-Bold.ttf)
        target_link_libraries(mixx PRIVATE LynxFontData)
        target_compile_definitions(mixx PRIVATE mixx_BUNDLED_FONT=1)
    endif()

    juce_add_binary_data(VibezMixxAssets
        HEADER_NAME VibezMixxAssets.h
        NAMESPACE vibezassets
        SOURCES
            resources/vibez_mixx/vibez-wordmark.png
            resources/vibez_mixx/mixx.png
            resources/vibez_mixx/vibez-icon.png)

    if(APPLE)
        add_custom_command(TARGET mixx POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/resources/vibez_mixx/MaterialSymbolsOutlined.ttf"
                "$<TARGET_BUNDLE_CONTENT_DIR:mixx>/Resources/MaterialSymbolsOutlined.ttf"
            COMMENT "Copying MaterialSymbolsOutlined.ttf into mixx.app/Contents/Resources")
    else()
        add_custom_command(TARGET mixx POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/resources/vibez_mixx/MaterialSymbolsOutlined.ttf"
                "$<TARGET_FILE_DIR:mixx>/MaterialSymbolsOutlined.ttf"
            COMMENT "Copying MaterialSymbolsOutlined.ttf next to mixx binary")
    endif()

    target_link_libraries(mixx
        PRIVATE
            VibezMixxAssets
            mixx_engine_lib
            juce::juce_audio_utils
            juce::juce_audio_processors
            juce::juce_dsp
            juce::juce_opengl
        PUBLIC
            juce::juce_recommended_config_flags)
    # LTO for the shipped app; the Tests workflow builds without it (round speed185a: the LTO link was 7 of the 8.5
    # minutes of a cached CI App build). -DMIXX_LTO=OFF
    option(MIXX_LTO "Link the app with link-time optimisation" ON)
    if(MIXX_LTO)
        target_link_libraries(mixx PUBLIC juce::juce_recommended_lto_flags)
    endif()

    # Standalone open-source headless engine daemon (zero src/ui/ sources) for separate-process UIs (e.g. Electron)
    add_executable(mixx_engine
        src/engine/MixxEngineMain.cpp
        src/engine/EngineI18nStub.cpp)
    target_compile_definitions(mixx_engine PRIVATE
        MIXX_ENGINE_HEADLESS=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_PLUGINHOST_VST3=1
        JUCE_USE_MP3AUDIOFORMAT=0
        JUCE_STANDALONE_APPLICATION=1
        JUCE_APPLICATION_NAME_STRING="mixx-engine"
        JUCE_APPLICATION_VERSION_STRING="${PROJECT_VERSION}")
    target_link_libraries(mixx_engine PRIVATE
        mixx_engine_lib
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_dsp
        juce::juce_recommended_config_flags)
endif()

# mixx's own effects and instruments as VST3 / CLAP plugins for other hosts (round 180b, docs/PLUGIN_EXPORT.md). Off by
# default: nothing of it is configured or compiled in the normal build.
option(MIXX_BUILD_PLUGINS "Build mixx's own plugins as VST3 and CLAP" OFF)
if(MIXX_BUILD_APP AND MIXX_BUILD_PLUGINS)
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/MixxPlugins.cmake)
endif()

if(MIXX_BUILD_APP AND UNIX AND NOT APPLE)
    # one binary for many distributions: the C++ runtime goes inside (glibc and the desktop libraries stay shared)
    target_link_options(mixx PRIVATE -static-libstdc++ -static-libgcc)
endif()

# LYNX ASIO: universal ASIO driver on WASAPI (https://github.com/Ka1-S/LYNX-SHARE, REA round 97), an in-process COM DLL registered with regsvr32
if(WIN32)
    add_library(lynx-asio SHARED asio/LynxAsio.cpp asio/lynx-asio.def)
    target_include_directories(lynx-asio PRIVATE third_party/asiosdk/common)
    target_compile_definitions(lynx-asio PRIVATE UNICODE _UNICODE)
    target_link_libraries(lynx-asio PRIVATE ole32 uuid avrt user32 gdi32 advapi32)
endif()
