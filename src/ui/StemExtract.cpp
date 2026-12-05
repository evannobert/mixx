#include "ui/StemExtract.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "core/AudioEdit.h"
#include "core/NoteEdit.h"
#include "core/StemSplit.h"
#include "core/UpdateCheck.h"
#include "platform/Paths.h"
#include "ui/FileChoosers.h"
#include "ui/I18n.h"
#include "ui/OnnxRuntime.h"
#include "ui/Theme.h"

namespace mixx
{
namespace
{
constexpr const char* modelUrl = "https://huggingface.co/StemSplitio/htdemucs-onnx/resolve/main/htdemucs_fp16weights.onnx";
constexpr const char* modelSha256 = "d05c269d0178d2a72ad484b10b11dd370193fc923201c3b27a99f848745db70a";
constexpr std::int64_t modelBytes = 165612636;

// Not the settings folder (round 167x): on Windows that is the roaming %APPDATA%, no place for 166 MB.
juce::File modelFolder()
{
    if (platform::profileOverride() != juce::File())
        return platform::settingsFile ("models");
   #if JUCE_WINDOWS
    return juce::File::getSpecialLocation (juce::File::windowsLocalAppData).getChildFile ("mixx").getChildFile ("models");
   #elif JUCE_MAC
    return platform::settingsFile ("models"); // ~/Library/Application Support/mixx/models
   #else
    const auto xdg = juce::SystemStats::getEnvironmentVariable ("XDG_DATA_HOME", {});
    const auto data = xdg.startsWithChar ('/') ? juce::File (xdg) : juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".local/share");
    return data.getChildFile ("mixx").getChildFile ("models");
   #endif
}

juce::File modelFile() { return modelFolder().getChildFile ("htdemucs_fp16weights.onnx"); }

bool modelInstalled() { return modelFile().getSize() == modelBytes; }

juce::String runtimeLoadError()
{
   #if JUCE_MAC
    return tr ("ONNX Runtime could not be loaded. Stem extraction needs macOS 13.4 or newer.");
   #elif JUCE_WINDOWS
    return tr ("ONNX Runtime could not be loaded. Install the Microsoft Visual C++ Redistributable (x64) from https://aka.ms/vs/17/release/vc_redist.x64.exe and try again.");
   #else
    return tr ("ONNX Runtime could not be loaded. Stem extraction needs the system's libstdc++.");
   #endif
}

struct Runtime : onnx::Runtime
{
    bool load (juce::String& error)
    {
        return onnx::Runtime::load (error, tr ("Stem extraction needs ONNX Runtime ({0}). Install onnxruntime or place it in mixx.app/Contents/Frameworks/."),
                                    runtimeLoadError());
    }
};

class StemModel
{
public:
    ~StemModel()
    {
        if (api != nullptr)
        {
            api->ReleaseRunOptions (runOptions);
            api->ReleaseSession (session);
            api->ReleaseMemoryInfo (memory);
            api->ReleaseEnv (env);
        }
    }

    bool open (const juce::File& model, juce::String& error)
    {
        if (! runtime.load (error))
            return false;
        api = runtime.api;

        OrtSessionOptions* options = nullptr;
        auto ok = check (api->CreateEnv (ORT_LOGGING_LEVEL_ERROR, "mixx", &env), error)
               && check (api->CreateCpuMemoryInfo (OrtArenaAllocator, OrtMemTypeDefault, &memory), error)
               && check (api->CreateRunOptions (&runOptions), error)
               && check (api->CreateSessionOptions (&options), error)
               && check (api->SetIntraOpNumThreads (options, stemsplit::separationThreads (juce::SystemStats::getNumPhysicalCpus(), juce::SystemStats::getNumCpus())), error)
               && check (api->SetInterOpNumThreads (options, 1), error)
               && check (api->DisableCpuMemArena (options), error)
               && check (api->AddSessionConfigEntry (options, "session.intra_op.allow_spinning", "0"), error)
               && check (api->AddSessionConfigEntry (options, "session.inter_op.allow_spinning", "0"), error);
       #if JUCE_WINDOWS
        ok = ok && check (api->CreateSession (env, model.getFullPathName().toWideCharPointer(), options, &session), error);
       #else
        ok = ok && check (api->CreateSession (env, model.getFullPathName().toRawUTF8(), options, &session), error);
       #endif
        if (options != nullptr)
            api->ReleaseSessionOptions (options);
        if (! ok && session == nullptr && error.isNotEmpty())
            error = tr ("could not read {0}", { model.getFullPathName() }) + "\n\n" + error;
        return ok;
    }

    void terminate() { if (runOptions != nullptr) api->ReleaseStatus (api->RunOptionsSetTerminate (runOptions)); }

    bool run (const float* in, float* out, juce::String& error)
    {
        using namespace stemsplit;
        const std::int64_t shape[] { 1, 2, segmentFrames };
        OrtValue* input = nullptr;
        OrtValue* output = nullptr;
        OrtTensorTypeAndShapeInfo* info = nullptr;
        const char* inputName = "mix";
        const char* outputName = "stems";
        void* data = nullptr;
        std::size_t count = 0;
        auto ok = check (api->CreateTensorWithDataAsOrtValue (memory, const_cast<float*> (in), (std::size_t) (2 * segmentFrames) * sizeof (float), shape, 3,
                                                              ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &input), error)
               && check (api->Run (session, runOptions, &inputName, &input, 1, &outputName, 1, &output), error)
               && check (api->GetTensorTypeAndShape (output, &info), error)
               && check (api->GetTensorShapeElementCount (info, &count), error)
               && check (api->GetTensorMutableData (output, &data), error);
        const auto expected = (std::size_t) (numStems * 2 * segmentFrames);
        if (ok && count != expected)
        {
            error = tr ("The model returned an unexpected result.");
            ok = false;
        }
        if (ok)
            std::memcpy (out, data, expected * sizeof (float));
        if (info != nullptr)
            api->ReleaseTensorTypeAndShapeInfo (info);
        api->ReleaseValue (output);
        api->ReleaseValue (input);
        return ok;
    }

private:
    bool check (OrtStatus* status, juce::String& error)
    {
        if (status == nullptr)
            return true;
        error = juce::String::fromUTF8 (api->GetErrorMessage (status));
        api->ReleaseStatus (status);
        return false;
    }

    Runtime runtime;
    const OrtApi* api = nullptr;
    OrtEnv* env = nullptr;
    OrtMemoryInfo* memory = nullptr;
    OrtRunOptions* runOptions = nullptr;
    OrtSession* session = nullptr;
};

bool writeWav (const juce::File& file, const std::array<std::vector<float>, 2>& channels)
{
    juce::WavAudioFormat wav;
    auto stream = file.createOutputStream();
    if (stream == nullptr)
        return false;
    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), stemsplit::sampleRate, 2, 32, {}, 0));
    if (writer == nullptr)
        return false;
    stream.release();
    const float* data[] { channels[0].data(), channels[1].data() };
    return writer->writeFromFloatArrays (data, 2, (int) channels[0].size()) && writer->flush();
}

bool separateToFiles (StemModel& model, const SampleData& sample, const juce::String& name, const juce::File& folder,
                      const std::array<bool, stemsplit::numStems>& keepMask,
                      const std::function<bool()>& cancelled, const std::function<void (double)>& progress,
                      std::array<juce::File, stemsplit::numStems>& files, juce::String& error)
{
    using namespace stemsplit;
    const auto frames = (std::int64_t) sample.frames();
    if (frames <= 0 || sample.sampleRate <= 0.0)
    {
        error = tr ("The sample is empty.");
        return false;
    }
    const auto outFrames = juce::jmax<std::int64_t> (1, std::llround ((double) frames * sampleRate / sample.sampleRate));
    std::vector<float> left (sample.leftData(), sample.leftData() + frames);
    std::vector<float> right = sample.isStereo() ? std::vector<float> (sample.rightData(), sample.rightData() + frames) : left;
    left = audioedit::resampleChannel (left, outFrames, cancelled);
    right = audioedit::resampleChannel (right, outFrames, cancelled);
    if (cancelled())
        return false;

    Stems stems;
    if (! separate (left, right, [&] (const float* in, float* out) { return ! cancelled() && model.run (in, out, error) && ! cancelled(); }, progress, stems))
        return false;
    left = {};
    right = {};

    if (! folder.createDirectory())
    {
        error = tr ("can't write {0}", { folder.getFullPathName() });
        return false;
    }
    for (int s = 0; s < numStems; ++s)
    {
        if (! keepMask[(std::size_t) s])
            continue;
        auto& file = files[(std::size_t) s];
        file = folder.getNonexistentChildFile (name + " - " + stemNames[(std::size_t) s], ".wav", false);
        if (cancelled() || ! writeWav (file, stems[(std::size_t) s]))
        {
            if (! cancelled())
                error = tr ("can't write {0}", { file.getFullPathName() });
            for (int k = 0; k <= s; ++k)
                if (files[(std::size_t) k].existsAsFile())
                    files[(std::size_t) k].deleteFile();
            return false;
        }
    }
    return true;
}

bool addSelectedStemsToSong (Song& song, int clipIndex, const std::string& sourcePath, const std::string& baseName,
                             double durationBeats, const std::array<bool, stemsplit::numStems>& keepMask,
                             const std::array<std::string, stemsplit::numStems>& paths, bool muteOriginal)
{
    static constexpr std::array<std::uint32_t, stemsplit::numStems> stemColours {
        0xffff6b6bu, // drums
        0xffffb84du, // bass
        0xff00e5d4u, // instruments
        0xffad55ffu  // vocals
    };

    const bool fromClip = clipIndex >= 0 && clipIndex < (int) song.playlist.size()
                       && song.playlist[(std::size_t) clipIndex].kind == ClipKind::audio
                       && song.playlist[(std::size_t) clipIndex].channel >= 0
                       && song.playlist[(std::size_t) clipIndex].channel < (int) song.channels.size()
                       && song.channels[(std::size_t) song.playlist[(std::size_t) clipIndex].channel].samplePath == sourcePath;

    if (fromClip)
    {
        const auto source = song.playlist[(std::size_t) clipIndex];
        const auto sourceChannel = song.channels[(std::size_t) source.channel];
        if (muteOriginal)
            song.playlist[(std::size_t) clipIndex].muted = true;
        int inserted = 0;
        for (int s = 0; s < stemsplit::numStems; ++s)
        {
            if (! keepMask[(std::size_t) s] || paths[(std::size_t) s].empty())
                continue;
            const auto track = source.track + 1 + inserted;
            ++inserted;
            noteedit::insertTrack (song, track);

            auto channel = sourceChannel;
            channel.name = (sourceChannel.name.empty() ? baseName : sourceChannel.name) + " - " + stemsplit::stemNames[(std::size_t) s];
            channel.samplePath = paths[(std::size_t) s];
            channel.colour = stemColours[(std::size_t) s];
            channel.mixerTrack = song.claimFreeInsert();
            song.channels.push_back (channel);

            auto clip = source;
            clip.muted = false;
            clip.channel = (int) song.channels.size() - 1;
            clip.track = track;
            song.playlist.push_back (clip);
        }
        return inserted > 0;
    }

    // Standalone file: append new tracks at the bottom of used playlist tracks starting at beat 0
    int nextTrack = 0;
    for (const auto& c : song.playlist)
        nextTrack = std::max (nextTrack, c.track + 1);
    int inserted = 0;
    for (int s = 0; s < stemsplit::numStems; ++s)
    {
        if (! keepMask[(std::size_t) s] || paths[(std::size_t) s].empty())
            continue;
        ChannelDef channel;
        channel.name = baseName + " - " + stemsplit::stemNames[(std::size_t) s];
        channel.instrument = InstrumentKind::audioClip;
        channel.samplePath = paths[(std::size_t) s];
        channel.colour = stemColours[(std::size_t) s];
        channel.mixerTrack = song.claimFreeInsert();
        song.channels.push_back (channel);

        Clip clip;
        clip.kind = ClipKind::audio;
        clip.channel = (int) song.channels.size() - 1;
        clip.track = nextTrack + inserted;
        clip.start = 0;
        clip.length = std::max<std::int64_t> ((std::int64_t) mixx::ppq, (std::int64_t) std::llround (durationBeats * (double) mixx::ppq));
        song.playlist.push_back (clip);
        ++inserted;
    }
    return inserted > 0;
}

class StemExtractorContent final : public juce::Component,
                                   public juce::FileDragAndDropTarget,
                                   private juce::Thread,
                                   private juce::Timer
{
public:
    StemExtractorContent (AudioEngine& e, const juce::File& initialFile, int clipIdx, std::function<void()> doneCb, std::function<void()> closeCb)
        : juce::Thread ("mixx stem extraction"),
          engine (e), clipIndex (clipIdx), onDone (std::move (doneCb)), onClose (std::move (closeCb))
    {
        setSize (520, 420);
        if (initialFile.existsAsFile())
            setSourceFile (initialFile, clipIdx);
        else if (clipIdx >= 0)
        {
            const auto& song = engine.getSong();
            if (clipIdx < (int) song.playlist.size())
            {
                const auto& c = song.playlist[(std::size_t) clipIdx];
                if (c.kind == ClipKind::audio && c.channel >= 0 && c.channel < (int) song.channels.size())
                    setSourceFile (juce::File (juce::String::fromUTF8 (song.channels[(std::size_t) c.channel].samplePath.c_str())), clipIdx);
            }
        }
        startTimer (60);
    }

    ~StemExtractorContent() override
    {
        stopTimer();
        abandon();
    }

    void abandon()
    {
        cancelWork();
        waitForThreadToExit (-1);
        if (! completedSuccessfully)
            for (auto& f : files)
                if (f.existsAsFile())
                    f.deleteFile();
    }

    void setSourceFile (const juce::File& f, int newClipIndex = -1)
    {
        if (running)
            return;
        sourceFile = f;
        clipIndex = newClipIndex;
        sourcePath = f.getFullPathName().toStdString();
        sampleInfoText = {};
        if (f.existsAsFile())
        {
            if (const auto s = engine.getSampleLibrary().load (f.getFullPathName()))
            {
                const auto secs = s->sampleRate > 0.0 ? (double) s->frames() / s->sampleRate : 0.0;
                const auto mins = (int) (secs / 60.0);
                const auto rem = (int) std::round (secs - mins * 60.0);
                sampleInfoText = juce::String::formatted ("%d:%02d  |  %.1f kHz  |  %s",
                                                          mins, rem, s->sampleRate / 1000.0, s->isStereo() ? "Stereo" : "Mono");
            }
            else
            {
                sampleInfoText = tr ("Unable to decode audio file");
            }
        }
        statusText = modelInstalled()
                         ? tr ("HT-Demucs AI ready  |  4-stem separation")
                         : tr ("First run downloads HT-Demucs model (~166 MB)");
        repaint();
    }

    bool isInterestedInFileDrag (const juce::StringArray& paths) override
    {
        if (running) return false;
        for (const auto& p : paths)
            if (juce::File (p).hasFileExtension ("wav;mp3;flac;aif;aiff;ogg;m4a;mp4"))
                return true;
        return false;
    }

    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragOver = false; repaint(); }

    void filesDropped (const juce::StringArray& paths, int, int) override
    {
        dragOver = false;
        for (const auto& p : paths)
        {
            const juce::File f (p);
            if (f.hasFileExtension ("wav;mp3;flac;aif;aiff;ogg;m4a;mp4"))
            {
                setSourceFile (f, -1);
                break;
            }
        }
    }

    void paint (juce::Graphics& g) override
    {
        using namespace theme;
        const auto b = getLocalBounds().toFloat();
        // Sleek dark obsidian studio background
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff151822), 0.0f, 0.0f,
                                                 juce::Colour (0xff0d0f16), 0.0f, b.getBottom(), false));
        g.fillAll();

        // Top subtle aqua->purple accent bar
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff00e5d4), 0.0f, 0.0f,
                                                 juce::Colour (0xffad55ff), b.getRight(), 0.0f, false));
        g.fillRect (0.0f, 0.0f, b.getWidth(), 2.5f);

        // Header
        g.setColour (juce::Colour (0xfff4f7ff));
        g.setFont (font (18.0f, true));
        g.drawText (tr ("AI Stem Extractor"), 22, 16, 260, 24, juce::Justification::centredLeft);

        g.setColour (juce::Colour (0xff8a92a6));
        g.setFont (font (11.5f));
        g.drawText (tr ("HT-Demucs 4-Stem Separation"), 22, 40, 300, 16, juce::Justification::centredLeft);

        // Drop zone card
        const auto drop = dropBounds().toFloat();
        g.setColour (dragOver ? juce::Colour (0xff1c2536) : juce::Colour (0xff11141e));
        g.fillRoundedRectangle (drop, 10.0f);
        g.setColour (dragOver ? juce::Colour (0xff00e5d4) : juce::Colour (0xff2a3042));
        g.drawRoundedRectangle (drop.reduced (0.5f), 10.0f, dragOver ? 1.8f : 1.0f);

        if (sourceFile.existsAsFile())
        {
            g.setColour (juce::Colour (0xfff2f5fc));
            g.setFont (font (14.0f, true));
            g.drawText (sourceFile.getFileName(), drop.reduced (14.0f, 10.0f).withHeight (22.0f), juce::Justification::centredLeft, true);
            g.setColour (juce::Colour (0xff00e5d4));
            g.setFont (font (11.5f));
            g.drawText (sampleInfoText, drop.reduced (14.0f, 10.0f).withTrimmedTop (24.0f).withHeight (18.0f), juce::Justification::centredLeft, true);
            g.setColour (juce::Colour (0xff7d859a));
            g.setFont (font (11.0f));
            g.drawText (tr ("Click to change file or drop another track"), drop.reduced (14.0f, 10.0f).withTrimmedTop (44.0f), juce::Justification::centredLeft, true);
        }
        else
        {
            g.setColour (juce::Colour (0xffd8deec));
            g.setFont (font (13.5f, true));
            g.drawText (tr ("Drop an audio file here, or click to browse"), drop.withTrimmedTop (14.0f).withHeight (22.0f), juce::Justification::centred);
            g.setColour (juce::Colour (0xff7a8298));
            g.setFont (font (11.0f));
            g.drawText (tr ("WAV, MP3, FLAC, AIFF, OGG, M4A"), drop.withTrimmedTop (38.0f).withHeight (18.0f), juce::Justification::centred);
        }

        // Stems section label
        g.setColour (juce::Colour (0xff9aa3b8));
        g.setFont (font (11.5f, true));
        g.drawText (tr ("STEMS TO EXTRACT"), 22, 160, 200, 16, juce::Justification::centredLeft);

        // 4 stem toggle pills (display order: Vocals, Drums, Bass, Instruments)
        static constexpr std::array<int, 4> displayOrder { 3, 0, 1, 2 };
        static constexpr std::array<const char*, 4> labels { "Vocals", "Drums", "Bass", "Instruments" };
        static const std::array<juce::Colour, 4> colours {
            juce::Colour (0xffad55ff),
            juce::Colour (0xffff6b6b),
            juce::Colour (0xffffb84d),
            juce::Colour (0xff00e5d4)
        };
        for (int i = 0; i < 4; ++i)
        {
            const auto r = stemPillBounds (i).toFloat();
            const auto on = keepMask[(std::size_t) displayOrder[(std::size_t) i]];
            const auto col = colours[(std::size_t) i];
            g.setColour (on ? col.withAlpha (0.18f) : juce::Colour (0xff141722));
            g.fillRoundedRectangle (r, 8.0f);
            g.setColour (on ? col.withAlpha (0.85f) : juce::Colour (0xff292f40));
            g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, on ? 1.4f : 1.0f);

            const auto dot = juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ r.getX() + 16.0f, r.getCentreY() });
            g.setColour (on ? col : juce::Colour (0xff495066));
            g.fillEllipse (dot);

            g.setColour (on ? juce::Colour (0xfff4f7ff) : juce::Colour (0xff7d859a));
            g.setFont (font (12.5f, on));
            g.drawText (tr (labels[(std::size_t) i]), r.withTrimmedLeft (26.0f), juce::Justification::centredLeft);
        }

        // Destination section
        g.setColour (juce::Colour (0xff9aa3b8));
        g.setFont (font (11.5f, true));
        g.drawText (tr ("DESTINATION"), 22, 232, 200, 16, juce::Justification::centredLeft);

        auto drawDest = [&] (juce::Rectangle<int> rect, const juce::String& title, bool active) {
            const auto r = rect.toFloat();
            g.setColour (active ? juce::Colour (0xff1d2436) : juce::Colour (0xff131620));
            g.fillRoundedRectangle (r, 8.0f);
            g.setColour (active ? juce::Colour (0xff00e5d4).withAlpha (0.8f) : juce::Colour (0xff292f40));
            g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, active ? 1.3f : 1.0f);
            g.setColour (active ? juce::Colour (0xfff2f5fc) : juce::Colour (0xff8a92a6));
            g.setFont (font (12.0f, active));
            g.drawText (title, r, juce::Justification::centred);
        };
        drawDest (destPlaylistBounds(), tr ("Add to Playlist"), ! exportToFolder);
        drawDest (destFolderBounds(), tr ("Export WAVs to Folder..."), exportToFolder);

        // Mute original clip toggle (when launched from a clip & adding to playlist)
        if (clipIndex >= 0 && ! exportToFolder)
        {
            const auto cb = muteOrigBounds().toFloat();
            const auto box = juce::Rectangle<float> (cb.getX(), cb.getCentreY() - 7.0f, 14.0f, 14.0f);
            g.setColour (muteOriginal ? juce::Colour (0xff00e5d4) : juce::Colour (0xff1a1e2c));
            g.fillRoundedRectangle (box, 3.5f);
            g.setColour (muteOriginal ? juce::Colour (0xff00e5d4) : juce::Colour (0xff3c4358));
            g.drawRoundedRectangle (box, 3.5f, 1.0f);
            if (muteOriginal)
            {
                g.setColour (juce::Colour (0xff0b0d14));
                juce::Path tick;
                tick.startNewSubPath (box.getX() + 3.2f, box.getCentreY());
                tick.lineTo (box.getCentreX() - 0.5f, box.getBottom() - 3.4f);
                tick.lineTo (box.getRight() - 3.0f, box.getY() + 3.4f);
                g.strokePath (tick, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            g.setColour (juce::Colour (0xffc8d0e4));
            g.setFont (font (12.0f));
            g.drawText (tr ("Mute original clip in Playlist"), cb.withTrimmedLeft (22.0f), juce::Justification::centredLeft);
        }

        // Progress bar & status
        const auto progRect = progressBounds().toFloat();
        g.setColour (juce::Colour (0xff12151f));
        g.fillRoundedRectangle (progRect, 5.0f);
        g.setColour (juce::Colour (0xff262c3d));
        g.drawRoundedRectangle (progRect, 5.0f, 1.0f);

        const double p = progress.load();
        if (running)
        {
            if (p >= 0.0)
            {
                const auto fillW = (float) juce::jlimit (0.02, 1.0, p) * progRect.getWidth();
                g.setGradientFill (juce::ColourGradient (juce::Colour (0xff00e5d4), progRect.getX(), 0.0f,
                                                         juce::Colour (0xffad55ff), progRect.getRight(), 0.0f, false));
                g.fillRoundedRectangle (progRect.withWidth (fillW), 5.0f);
            }
            else
            {
                // Indeterminate animated shimmer bar
                const float phase = std::fmod ((float) juce::Time::getMillisecondCounter() * 0.0012f, 1.0f);
                const float segW = progRect.getWidth() * 0.30f;
                const float x = progRect.getX() - segW + phase * (progRect.getWidth() + segW);
                g.saveState();
                g.reduceClipRegion (progRect.toNearestInt());
                g.setGradientFill (juce::ColourGradient (juce::Colour (0xff00e5d4), x, 0.0f,
                                                         juce::Colour (0xffad55ff), x + segW, 0.0f, false));
                g.fillRoundedRectangle ({ x, progRect.getY(), segW, progRect.getHeight() }, 5.0f);
                g.restoreState();
            }
        }

        g.setColour (errorText.isNotEmpty() ? juce::Colour (0xffff6b6b) : juce::Colour (0xff9aa3b8));
        g.setFont (font (11.5f));
        juce::String shownStatus;
        {
            const std::lock_guard<std::mutex> lock (statusLock);
            shownStatus = errorText.isNotEmpty() ? errorText : statusText;
        }
        g.drawText (shownStatus, 22, (int) progRect.getBottom() + 6, getWidth() - 44, 18, juce::Justification::centredLeft, true);

        // Action buttons
        const auto extractBtn = extractButtonBounds().toFloat();
        const bool canStart = ! running && sourceFile.existsAsFile() && anyStemSelected();
        if (canStart)
        {
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff00e5d4), extractBtn.getX(), 0.0f,
                                                     juce::Colour (0xffad55ff), extractBtn.getRight(), 0.0f, false));
            g.fillRoundedRectangle (extractBtn, 8.0f);
            g.setColour (juce::Colour (0xff0a0d14));
        }
        else
        {
            g.setColour (juce::Colour (0xff1d2130));
            g.fillRoundedRectangle (extractBtn, 8.0f);
            g.setColour (juce::Colour (0xff5c6478));
        }
        g.setFont (font (13.0f, true));
        g.drawText (running ? tr ("Extracting...") : tr ("Extract Stems"), extractBtn, juce::Justification::centred);

        const auto cancelBtn = cancelButtonBounds().toFloat();
        g.setColour (juce::Colour (0xff1a1e2c));
        g.fillRoundedRectangle (cancelBtn, 8.0f);
        g.setColour (juce::Colour (0xff2e3448));
        g.drawRoundedRectangle (cancelBtn.reduced (0.5f), 8.0f, 1.0f);
        g.setColour (juce::Colour (0xffc8d0e4));
        g.setFont (font (12.5f));
        g.drawText (running ? tr ("Cancel") : tr ("Close"), cancelBtn, juce::Justification::centred);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto pt = e.getPosition();

        if (cancelButtonBounds().contains (pt))
        {
            if (running)
                cancelWork();
            else if (onClose)
                onClose();
            return;
        }

        if (running)
            return;

        if (dropBounds().contains (pt))
        {
            browseForAudio();
            return;
        }

        static constexpr std::array<int, 4> displayOrder { 3, 0, 1, 2 };
        for (int i = 0; i < 4; ++i)
        {
            if (stemPillBounds (i).contains (pt))
            {
                auto& flag = keepMask[(std::size_t) displayOrder[(std::size_t) i]];
                flag = ! flag;
                repaint();
                return;
            }
        }

        if (destPlaylistBounds().contains (pt))
        {
            exportToFolder = false;
            repaint();
            return;
        }
        if (destFolderBounds().contains (pt))
        {
            exportToFolder = true;
            repaint();
            return;
        }
        if (clipIndex >= 0 && ! exportToFolder && muteOrigBounds().contains (pt))
        {
            muteOriginal = ! muteOriginal;
            repaint();
            return;
        }
        if (extractButtonBounds().contains (pt) && sourceFile.existsAsFile() && anyStemSelected())
        {
            beginExtraction();
        }
    }

private:
    juce::Rectangle<int> dropBounds() const { return { 22, 68, getWidth() - 44, 78 }; }
    juce::Rectangle<int> stemPillBounds (int i) const
    {
        const int gap = 10;
        const int w = (getWidth() - 44 - gap * 3) / 4;
        return { 22 + i * (w + gap), 182, w, 36 };
    }
    juce::Rectangle<int> destPlaylistBounds() const { return { 22, 254, (getWidth() - 54) / 2, 34 }; }
    juce::Rectangle<int> destFolderBounds() const { return { 32 + (getWidth() - 54) / 2, 254, (getWidth() - 54) / 2, 34 }; }
    juce::Rectangle<int> muteOrigBounds() const { return { 22, 296, 260, 22 }; }
    juce::Rectangle<int> progressBounds() const { return { 22, 328, getWidth() - 44, 10 }; }
    juce::Rectangle<int> cancelButtonBounds() const { return { 22, getHeight() - 48, 108, 34 }; }
    juce::Rectangle<int> extractButtonBounds() const { return { getWidth() - 22 - 170, getHeight() - 48, 170, 34 }; }

    bool anyStemSelected() const
    {
        for (bool b : keepMask)
            if (b) return true;
        return false;
    }

    void browseForAudio()
    {
        chooser = ui::makeFileChooser (tr ("Choose audio file to split into stems"), juce::File(), "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg;*.m4a");
        ui::launchChooser (chooser, juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                           [safe = juce::Component::SafePointer<StemExtractorContent> (this)] (const juce::FileChooser& fc) {
                               if (safe == nullptr) return;
                               const auto f = fc.getResult();
                               if (f.existsAsFile())
                                   safe->setSourceFile (f, -1);
                           });
    }

    void beginExtraction()
    {
        errorText = {};
        {
            Runtime rt;
            juce::String rtErr;
            if (! rt.load (rtErr))
            {
                errorText = rtErr;
                repaint();
                return;
            }
        }

        sampleData = engine.getSampleLibrary().load (sourceFile.getFullPathName());
        if (sampleData == nullptr)
        {
            errorText = tr ("Could not load audio file.");
            repaint();
            return;
        }

        if (exportToFolder)
        {
            chooser = ui::makeFileChooser (tr ("Choose folder to save stems"), sourceFile.getParentDirectory(), {});
            ui::launchChooser (chooser, juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                               [safe = juce::Component::SafePointer<StemExtractorContent> (this)] (const juce::FileChooser& fc) {
                                   if (safe == nullptr) return;
                                   const auto dir = fc.getResult();
                                   if (dir != juce::File())
                                       safe->launchWorker (dir);
                               });
            return;
        }

        launchWorker (engine.getRecordingFolder().getChildFile ("Stems"));
    }

    void launchWorker (const juce::File& targetFolder)
    {
        outputFolder = targetFolder;
        files = {};
        workerError = {};
        cancelled = false;
        completedSuccessfully = false;
        progress = -1.0;
        running = true;
        setStatus (modelInstalled() ? tr ("Loading HT-Demucs model...") : tr ("Downloading HT-Demucs model (~166 MB)..."));
        startThread (juce::Thread::Priority::low);
        repaint();
    }

    void cancelWork()
    {
        cancelled = true;
        signalThreadShouldExit();
        const std::lock_guard<std::mutex> lock (activeLock);
        if (activeModel != nullptr)
            activeModel->terminate();
       #if ! (JUCE_LINUX || JUCE_BSD)
        if (activeStream != nullptr)
            activeStream->cancel();
       #endif
    }

    void setStatus (const juce::String& text)
    {
        const std::lock_guard<std::mutex> lock (statusLock);
        statusText = text;
    }

    void run() override
    {
        if (! modelInstalled() && ! downloadModel())
            return;
        if (threadShouldExit())
            return;

        setStatus (tr ("Loading HT-Demucs model..."));
        progress = -1.0;
        StemModel local;
        if (! local.open (modelFile(), workerError))
            return;
        {
            const std::lock_guard<std::mutex> lock (activeLock);
            activeModel = &local;
        }

        setStatus (tr ("Separating stems... 0%"));
        if (! threadShouldExit())
        {
            completedSuccessfully = separateToFiles (
                local, *sampleData, sourceFile.getFileNameWithoutExtension(), outputFolder, keepMask,
                [this] { return threadShouldExit(); },
                [this] (double p) {
                    progress = p;
                    setStatus (tr ("Separating stems... {0}%", { juce::String ((int) std::round (p * 100.0)) }));
                },
                files, workerError);
        }

        const std::lock_guard<std::mutex> lock (activeLock);
        activeModel = nullptr;
    }

    bool downloadModel()
    {
        setStatus (tr ("Downloading HT-Demucs model... 0%"));
        progress = 0.0;
        const auto target = modelFile();
        const auto part = target.withFileExtension ("part");
        target.getParentDirectory().createDirectory();
        target.deleteFile();
        const auto ok = downloadHttp (part) && verifyModel (part) && part.moveFileTo (target);
        if (! ok)
        {
            part.deleteFile();
            if (workerError.isEmpty() && ! threadShouldExit())
                workerError = tr ("Could not download HT-Demucs model.");
        }
        return ok;
    }

    bool downloadHttp (const juce::File& dest)
    {
        auto options = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                           .withConnectionTimeoutMs (15000)
                           .withNumRedirectsToFollow (8);
        auto web = juce::URL (modelUrl).createInputStream (options);
        if (web == nullptr)
        {
            workerError = tr ("Could not connect to download HT-Demucs model.");
            return false;
        }
        {
            const std::lock_guard<std::mutex> lock (activeLock);
            activeStream = dynamic_cast<juce::WebInputStream*> (web.get());
        }
        auto out = dest.createOutputStream();
        if (out == nullptr)
        {
            const std::lock_guard<std::mutex> lock (activeLock);
            activeStream = nullptr;
            workerError = tr ("Can't write {0}", { dest.getFullPathName() });
            return false;
        }
        juce::HeapBlock<char> buf (65536);
        std::int64_t total = 0;
        while (! threadShouldExit())
        {
            const auto n = web->read (buf, 65536);
            if (n <= 0)
                break;
            if (! out->write (buf, (std::size_t) n))
            {
                workerError = tr ("Disk write failed while downloading model.");
                break;
            }
            total += n;
            const auto frac = juce::jlimit (0.0, 1.0, (double) total / (double) modelBytes);
            progress = frac;
            setStatus (tr ("Downloading HT-Demucs model... {0}%", { juce::String ((int) std::round (frac * 100.0)) }));
        }
        out->flush();
        {
            const std::lock_guard<std::mutex> lock (activeLock);
            activeStream = nullptr;
        }
        return ! threadShouldExit() && workerError.isEmpty() && total == modelBytes;
    }

    bool verifyModel (const juce::File& file)
    {
        setStatus (tr ("Verifying HT-Demucs model..."));
        progress = -1.0;
        juce::FileInputStream in (file);
        update::Sha256Stream hash;
        juce::HeapBlock<char> buffer (65536);
        while (in.openedOk() && ! in.isExhausted() && ! threadShouldExit())
        {
            const auto n = in.read (buffer, 65536);
            if (n <= 0) break;
            hash.add (buffer, (std::size_t) n);
        }
        if (threadShouldExit())
            return false;
        if (hash.finish() == modelSha256)
            return true;
        workerError = tr ("Downloaded model failed checksum verification.");
        return false;
    }

    void timerCallback() override
    {
        if (! running)
            return;
        repaint();
        if (isThreadRunning())
            return;

        running = false;
        if (cancelled)
        {
            for (auto& f : files)
                if (f.existsAsFile())
                    f.deleteFile();
            setStatus (tr ("Cancelled."));
            progress = 0.0;
            repaint();
            return;
        }
        if (! completedSuccessfully)
        {
            for (auto& f : files)
                if (f.existsAsFile())
                    f.deleteFile();
            errorText = workerError.isNotEmpty() ? workerError : tr ("Stem extraction failed.");
            progress = 0.0;
            repaint();
            return;
        }

        if (exportToFolder)
        {
            setStatus (tr ("Saved stems to {0}", { outputFolder.getFileName() }));
            progress = 1.0;
            outputFolder.revealToUser();
            repaint();
            return;
        }

        std::array<std::string, stemsplit::numStems> paths;
        for (std::size_t s = 0; s < paths.size(); ++s)
            if (files[s].existsAsFile())
                paths[s] = files[s].getFullPathName().toStdString();

        const double bpm = std::max (20.0, engine.getSong().bpm);
        const double secs = (sampleData != nullptr && sampleData->sampleRate > 0.0) ? (double) sampleData->frames() / sampleData->sampleRate : 4.0;
        const double durationBeats = secs * (bpm / 60.0);
        const auto baseName = sourceFile.getFileNameWithoutExtension().toStdString();

        bool added = false;
        engine.editSong ([&] (Song& s) {
            added = addSelectedStemsToSong (s, clipIndex, sourcePath, baseName, durationBeats, keepMask, paths, muteOriginal);
        });
        if (added && onDone)
            onDone();

        setStatus (tr ("Done! Stems added to Playlist."));
        progress = 1.0;
        repaint();
        if (onClose)
            onClose();
    }

    AudioEngine& engine;
    int clipIndex = -1;
    std::function<void()> onDone, onClose;
    juce::File sourceFile, outputFolder;
    std::string sourcePath;
    juce::String sampleInfoText, statusText, errorText, workerError;
    std::shared_ptr<const SampleData> sampleData;
    std::array<bool, stemsplit::numStems> keepMask { true, true, true, true };
    std::array<juce::File, stemsplit::numStems> files;
    bool exportToFolder = false;
    bool muteOriginal = true;
    bool dragOver = false;
    bool running = false;
    std::atomic<bool> cancelled { false };
    std::atomic<bool> completedSuccessfully { false };
    std::atomic<double> progress { -1.0 };
    std::mutex statusLock, activeLock;
    StemModel* activeModel = nullptr;
    juce::WebInputStream* activeStream = nullptr;
    std::unique_ptr<juce::FileChooser> chooser;
};

class StemExtractorWindow final : public juce::DocumentWindow
{
public:
    StemExtractorWindow (AudioEngine& engine, const juce::File& initialFile, int clipIdx, std::function<void()> done)
        : juce::DocumentWindow (tr ("AI Stem Extractor"), juce::Colour (0xff151822), juce::DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (true);
        setResizable (false, false);
        auto* content = new StemExtractorContent (engine, initialFile, clipIdx, std::move (done), [this] { closeButtonPressed(); });
        setContentOwned (content, true);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
        toFront (true);
    }

    ~StemExtractorWindow() override
    {
        if (instance() == this)
            instance() = nullptr;
    }

    void closeButtonPressed() override
    {
        delete this;
    }

    void updateSource (const juce::File& f, int clipIdx)
    {
        if (auto* c = dynamic_cast<StemExtractorContent*> (getContentComponent()))
            c->setSourceFile (f, clipIdx);
        toFront (true);
    }

    static StemExtractorWindow*& instance()
    {
        static StemExtractorWindow* win = nullptr;
        return win;
    }
};
} // namespace

void openStemExtractor (AudioEngine& engine, const juce::File& initialFile, int sourceClipIndex, std::function<void()> done)
{
    if (auto* win = StemExtractorWindow::instance())
    {
        if (initialFile.existsAsFile() || sourceClipIndex >= 0)
            win->updateSource (initialFile, sourceClipIndex);
        else
            win->toFront (true);
        return;
    }
    StemExtractorWindow::instance() = new StemExtractorWindow (engine, initialFile, sourceClipIndex, std::move (done));
}

void extractStemsFromClip (AudioEngine& engine, int clipIndex, std::function<void()> done)
{
    const auto& song = engine.getSong();
    if (clipIndex < 0 || clipIndex >= (int) song.playlist.size())
        return;
    const auto& clip = song.playlist[(std::size_t) clipIndex];
    if (clip.kind != ClipKind::audio || clip.channel < 0 || clip.channel >= (int) song.channels.size())
        return;
    const juce::File f (juce::String::fromUTF8 (song.channels[(std::size_t) clip.channel].samplePath.c_str()));
    openStemExtractor (engine, f, clipIndex, std::move (done));
}

void shutdownStemExtraction()
{
    if (auto* win = StemExtractorWindow::instance())
        delete win;
}

juce::String extractStemsToFolder (AudioEngine& engine, const juce::File& input, const juce::File& folder)
{
    const auto sample = engine.getSampleLibrary().load (input.getFullPathName());
    if (sample == nullptr)
        return "can't read " + input.getFullPathName();
    if (! modelInstalled())
        return "no model at " + modelFile().getFullPathName();
    juce::String error;
    StemModel model;
    if (! model.open (modelFile(), error))
        return error;
    std::array<juce::File, stemsplit::numStems> files;
    const std::array<bool, stemsplit::numStems> all { true, true, true, true };
    separateToFiles (model, *sample, input.getFileNameWithoutExtension(), folder, all, [] { return false; }, {}, files, error);
    return error;
}
} // namespace mixx
