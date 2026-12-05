#include "platform/Paths.h"
#include "engine/ProjectPackage.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include "core/SessionExport.h"
#include "core/ExportBundle.h"
#include "core/LegacyProjExport.h"
#include "core/MissingFiles.h"
#include "core/ProjectSafety.h"
#include "core/StandIns.h"
#include "engine/ExternalDaw.h"
#include "engine/Mp3Format.h"
#include "engine/ProjectFile.h"
#include "engine/SampleLibrary.h"

namespace mixx::ProjectPackage
{
namespace
{
juce::String str (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

juce::File fileFor (const std::string& path)
{
    auto p = str (path);
#if ! JUCE_WINDOWS
    p = p.replaceCharacter ('\\', '/');
#endif
    return juce::File::isAbsolutePath (p) ? juce::File (p) : juce::File();
}

bool needsWavForLive (const juce::File& file)
{
    juce::MemoryBlock head;
    if (juce::FileInputStream in (file); in.openedOk())
        in.readIntoMemoryBlock (head, 4096);
    return alsSampleNeedsWav (file.getFileExtension().toStdString(), static_cast<const std::uint8_t*> (head.getData()), head.getSize());
}

juce::MemoryBlock encodeWavForLive (const juce::File& source)
{
    SampleLibrary library;
    const auto data = library.load (source.getFullPathName());
    if (data == nullptr || data->frames() <= 0 || data->sampleRate <= 0.0)
        return {};
    const auto channels = data->isStereo() ? 2 : 1;
    juce::MemoryBlock out;
    auto stream = std::make_unique<juce::MemoryOutputStream> (out, false);
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), data->sampleRate, (unsigned int) channels, 32, {}, 0));
    if (writer == nullptr)
        return {};
    stream.release(); // writer owns it now
    const float* planes[2] { data->leftData(), channels > 1 ? data->rightData() : nullptr };
    if (! writer->writeFromFloatArrays (planes, channels, (int) data->frames()))
        return {};
    writer.reset();
    return out;
}

juce::MemoryBlock buildMidiBytes (const Song& original)
{
    const auto song = exportbundle::prepared (original);
    auto notes = exportbundle::songNotes (song);
    if (notes.empty() && ! original.patterns.empty())
        notes = original.activePattern().notes;
    if (notes.empty())
        return {};

    std::map<int, juce::MidiMessageSequence> byChannel;
    for (const auto& n : notes)
    {
        if (n.muted)
            continue;
        auto& seq = byChannel[n.channel];
        const auto velocity = (juce::uint8) juce::jlimit (1, 127, juce::roundToInt (n.velocity * 127.0f));
        const auto midiChannel = juce::jlimit (1, 16, n.colour + 1);
        seq.addEvent (juce::MidiMessage::noteOn (midiChannel, n.key, velocity), (double) n.start);
        seq.addEvent (juce::MidiMessage::noteOff (midiChannel, n.key), (double) (n.start + std::max<std::int64_t> (1, n.length)));
    }
    if (byChannel.empty())
        return {};

    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (ppq);
    juce::MidiMessageSequence meta;
    meta.addEvent (juce::MidiMessage::tempoMetaEvent (juce::roundToInt (60'000'000.0 / juce::jmax (1.0, song.bpm))), 0.0);
    meta.addEvent (juce::MidiMessage::timeSignatureMetaEvent (juce::jmax (1, song.beatsPerBar), meterUnit (song.beatUnit)), 0.0);
    if (const auto key = exportbundle::keySignature (song))
        meta.addEvent (juce::MidiMessage::keySignatureMetaEvent (key->sharps, key->minor), 0.0);
    midi.addTrack (meta);
    for (auto& [channel, seq] : byChannel)
    {
        const auto chName = channel >= 0 && channel < (int) song.channels.size() ? song.channels[(std::size_t) channel].name : std::string ("Channel");
        seq.addEvent (juce::MidiMessage::textMetaEvent (3, str (chName)), 0.0);
        seq.sort();
        seq.updateMatchedPairs();
        midi.addTrack (seq);
    }
    juce::MemoryBlock bytes;
    juce::MemoryOutputStream out (bytes, false);
    if (! midi.writeTo (out))
        return {};
    return bytes;
}
} // namespace

bool exportZip (const Song& song, const juce::String& projectName, const juce::File& zip, Result& result, juce::String& error)
{
    result = {};
    const auto plan = safety::packagePlan (song, "samples");

    Song packed = song;
    std::map<std::string, std::string> relink;
    juce::ZipFile::Builder builder;

    for (const auto& [original, inside] : plan)
    {
        const auto source = fileFor (original);
        if (! source.existsAsFile())
        {
            result.missing.add (str (original));
            continue; // the project keeps the old path (the Missing files dialog can find it later)
        }
        builder.addFile (source, 0, str (inside)); // samples are already compressed audio or barely compress
        relink[original] = inside;
        ++result.files;
    }
    applyRelocations (packed, relink);

    const auto name = juce::File::createLegalFileName (projectName.isNotEmpty() ? projectName : juce::String ("untitled"));
    const auto now = juce::Time::getCurrentTime();
    const auto json = ProjectFile::toJson (packed);
    builder.addEntry (new juce::MemoryInputStream (json.toRawUTF8(), json.getNumBytesAsUTF8(), true), 9, name + ProjectFile::extension, now);

    // Cached audio format metadata for DAW exports (.flp and .als)
    juce::AudioFormatManager formats;
    registerAudioFormats (formats);
    std::map<std::string, std::pair<double, double>> formatCache; // path -> { frames, rate }
    auto probeFormat = [&] (const std::string& path, double& frames, double& rate) {
        auto it = formatCache.find (path);
        if (it == formatCache.end())
        {
            std::pair<double, double> info { 0.0, 0.0 };
            const auto file = fileFor (path);
            if (file.existsAsFile())
                if (std::unique_ptr<juce::AudioFormatReader> reader { formats.createReaderFor (file) }; reader != nullptr && reader->sampleRate > 0.0)
                    info = { (double) reader->lengthInSamples, reader->sampleRate };
            it = formatCache.emplace (path, info).first;
        }
        frames = it->second.first;
        rate = it->second.second;
        return frames > 0.0 && rate > 0.0;
    };
    auto sampleSeconds = [&] (const std::string& path) {
        double frames = 0.0, rate = 0.0;
        return probeFormat (path, frames, rate) ? frames / rate : 0.0;
    };

    // mixx project (.flp) so mixx can open the package directly
    {
        flpexport::Options flOpts;
        flOpts.lynxOnly = flpexport::LynxOnly::substitute;
        if (const auto fl = findFlStudio(); fl.installDir.isDirectory())
            flOpts.flFactoryData = fl.installDir.getFullPathName().toStdString();
        flOpts.sampleSeconds = sampleSeconds;
        flOpts.samplePath = [&] (const std::string& path) -> std::string {
            if (const auto it = relink.find (path); it != relink.end())
                return juce::File (str (it->second)).getFileName().toStdString();
            return path;
        };
        flpexport::Report flReport;
        const auto flpBytes = flpexport::exportFlp (freeze::thawed (song), flOpts, flReport);
        if (! flpBytes.empty())
            builder.addEntry (new juce::MemoryInputStream (flpBytes.data(), flpBytes.size(), true), 9, name + ".flp", now);
    }

    // mixx set (.als) with relative sample paths pointing to samples/ (converting Live-incompatible formats)
    {
        std::map<std::string, std::string> liveConverted;
        AlsExportOptions alsOpts;
        alsOpts.version = AlsVersion::live12;
        alsOpts.creator = "mixx";
        alsOpts.sampleSeconds = sampleSeconds;
        alsOpts.sampleFormat = probeFormat;
        alsOpts.samplePath = [&] (const std::string& path, bool& relative) -> std::string {
            const auto it = relink.find (path);
            if (it == relink.end())
            {
                relative = false;
                return path;
            }
            const auto source = fileFor (path);
            if (source.existsAsFile() && needsWavForLive (source))
            {
                if (const auto conv = liveConverted.find (path); conv != liveConverted.end())
                {
                    relative = true;
                    return conv->second;
                }
                const auto wavBytes = encodeWavForLive (source);
                if (wavBytes.getSize() > 0)
                {
                    const auto wavInside = "samples/" + juce::File (str (it->second)).getFileNameWithoutExtension().toStdString() + "_live.wav";
                    builder.addEntry (new juce::MemoryInputStream (wavBytes.getData(), wavBytes.getSize(), true), 0, str (wavInside), now);
                    relative = true;
                    return liveConverted[path] = wavInside;
                }
            }
            relative = true;
            return it->second;
        };
        const auto als = exportAls (song, alsOpts);
        if (! als.bytes.empty())
            builder.addEntry (new juce::MemoryInputStream (als.bytes.data(), als.bytes.size(), true), 0, name + ".als", now);
    }

    // Standard MIDI file (.mid) for universal DAW compatibility
    if (const auto midiBytes = buildMidiBytes (song); midiBytes.getSize() > 0)
        builder.addEntry (new juce::MemoryInputStream (midiBytes.getData(), midiBytes.getSize(), true), 9, name + ".mid", now);

    juce::TemporaryFile temp (zip);
    {
        juce::FileOutputStream out (temp.getFile());
        if (! out.openedOk() || ! builder.writeToStream (out, nullptr))
        {
            error = "could not write " + zip.getFullPathName();
            return false;
        }
    }
    if (! temp.overwriteTargetFileWithTemporary())
    {
        error = "could not write " + zip.getFullPathName();
        return false;
    }
    return true;
}

bool collectSamples (const Song& song, const juce::File& folder, std::map<std::string, std::string>& relink, Result& result,
                     juce::String& error)
{
    result = {};
    relink.clear();
    if (! folder.createDirectory())
    {
        error = "could not create " + folder.getFullPathName();
        return false;
    }

    for (const auto& original : safety::referencedSamples (song))
    {
        const auto source = fileFor (original);
        if (! source.existsAsFile())
        {
            result.missing.add (str (original));
            continue;
        }
        if (source.getParentDirectory() == folder) // already there
        {
            relink[original] = source.getFullPathName().toStdString();
            continue;
        }
        const auto stem = safety::uniqueName (source.getFileNameWithoutExtension().toStdString(), [&] (const std::string& s) {
            return folder.getChildFile (str (s) + source.getFileExtension()).exists();
        });
        const auto target = folder.getChildFile (str (stem) + source.getFileExtension());
        if (! source.copyFileTo (target))
        {
            error = "could not copy " + source.getFullPathName();
            return false;
        }
        relink[original] = target.getFullPathName().toStdString();
        ++result.files;
    }
    return true;
}

juce::File extractZip (const juce::File& zipFile, const juce::File& destinationRoot, juce::String& error)
{
    juce::ZipFile zip (zipFile);
    if (zip.getNumEntries() == 0)
    {
        error = "not a project package (empty or not a zip file)";
        return {};
    }

    auto isAppleDoubleOrMacOsMeta = [] (const juce::String& path) {
        const auto norm = path.replaceCharacter ('\\', '/');
        if (norm.startsWithIgnoreCase ("__MACOSX/") || norm.containsIgnoreCase ("/__MACOSX/"))
            return true;
        const auto base = norm.fromLastOccurrenceOf ("/", false, false);
        return base.startsWith ("._");
    };

    bool hasProject = false;
    for (int i = 0; i < zip.getNumEntries(); ++i)
        if (const auto* e = zip.getEntry (i); e != nullptr && ! isAppleDoubleOrMacOsMeta (e->filename)
                                         && (e->filename.endsWithIgnoreCase (ProjectFile::extension) || e->filename.endsWithIgnoreCase (".mixx")
                                             || e->filename.endsWithIgnoreCase (".lynx") || e->filename.endsWithIgnoreCase (".flp")
                                             || e->filename.endsWithIgnoreCase (".als") || e->filename.endsWithIgnoreCase (".flm")))
            hasProject = true;
    if (! hasProject)
    {
        error = "the package has no project file (.mixx, .lynx, .flp, .als or .flm)";
        return {};
    }

    destinationRoot.createDirectory();
    const auto folder = destinationRoot.getNonexistentChildFile (juce::File::createLegalFileName (zipFile.getFileNameWithoutExtension()), {}, false);
    if (! folder.createDirectory())
    {
        error = "could not create " + folder.getFullPathName();
        return {};
    }
    if (const auto r = zip.uncompressTo (folder, false); r.failed()) // (JUCE refuses entries outside the folder)
    {
        error = r.getErrorMessage();
        return {};
    }

    // (an mixx Mobile share-zip, round 182c: the .flm with its library tree, "My Samples/…", beside it)
    for (const auto* pattern : { "*.mixx", "*.lynx", "*.flp", "*.als", "*.flm" })
    {
        auto found = folder.findChildFiles (juce::File::findFiles, true, pattern);
        found.sort();
        for (const auto& cand : found)
        {
            const auto rel = cand.getRelativePathFrom (folder);
            if (! isAppleDoubleOrMacOsMeta (rel))
                return cand;
        }
    }
    error = "the package has no project file (.mixx, .lynx, .flp, .als or .flm)";
    return {};
}

juce::File defaultExtractRoot()
{
    return mixx::platform::documentsFolder().getChildFile ("mixx/Projects/Unpacked");
}
} // namespace mixx::ProjectPackage
