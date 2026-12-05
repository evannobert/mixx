#include "engine/DawProjectIo.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <vector>

#include "core/Templates.h"
#include "engine/ProjectPackage.h"

namespace mixx::dawproject
{
namespace
{
juce::String toJuce (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

juce::String formatHexColour (std::uint32_t argb)
{
    const auto rgb = argb & 0x00ffffffu;
    return "#" + juce::String::toHexString ((int) rgb).paddedLeft ('0', 6);
}

std::uint32_t parseHexColour (const juce::String& hex)
{
    auto s = hex.trim();
    if (s.startsWithChar ('#'))
        s = s.substring (1);
    if (s.length() == 6)
        return 0xff000000u | (std::uint32_t) s.getHexValue32();
    if (s.length() == 8)
        return (std::uint32_t) s.getHexValue32();
    return 0;
}

juce::File resolveLocalFile (const std::string& path)
{
    auto p = toJuce (path);
#if ! JUCE_WINDOWS
    p = p.replaceCharacter ('\\', '/');
#endif
    return juce::File::isAbsolutePath (p) ? juce::File (p) : juce::File();
}

juce::String sanitiseEntryName (const juce::String& raw)
{
    juce::String out;
    for (int i = 0; i < raw.length(); ++i)
    {
        const auto c = raw[i];
        if (juce::CharacterFunctions::isLetterOrDigit (c) || c == '.' || c == '-' || c == '_' || c == ' ')
            out += c;
        else
            out += '_';
    }
    out = out.trim();
    return out.isEmpty() ? "audio.wav" : out;
}

double ticksToBeats (std::int64_t ticks) noexcept { return (double) ticks / (double) ppq; }

std::int64_t timeToTicks (double value, const juce::String& timeUnit, double bpm) noexcept
{
    if (timeUnit.equalsIgnoreCase ("seconds"))
    {
        const double beats = value * (std::max (1.0, bpm) / 60.0);
        return (std::int64_t) std::llround (beats * (double) ppq);
    }
    return (std::int64_t) std::llround (value * (double) ppq);
}

struct AudioMeta
{
    int channels = 2;
    double sampleRate = 44100.0;
    double durationSeconds = 0.0;
};

AudioMeta probeAudio (juce::AudioFormatManager& fm, const juce::File& file)
{
    AudioMeta m;
    if (std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file)); reader != nullptr)
    {
        m.channels = std::max (1, (int) reader->numChannels);
        m.sampleRate = reader->sampleRate > 0.0 ? reader->sampleRate : 44100.0;
        m.durationSeconds = (double) reader->lengthInSamples / m.sampleRate;
    }
    return m;
}

juce::String xmlToUtf8String (const juce::XmlElement& xml)
{
    juce::XmlElement::TextFormat fmt;
    fmt.addDefaultHeader = true;
    fmt.dtd = {};
    fmt.lineWrapLength = 0;
    return xml.toString (fmt);
}

// Helper: find a child element by tag name, or nested inside a <Channel>
const juce::XmlElement* findChild (const juce::XmlElement* parent, const char* tag)
{
    return parent != nullptr ? parent->getChildByName (tag) : nullptr;
}

double readGainValue (const juce::XmlElement* volEl, double fallbackLinear = 1.0)
{
    if (volEl == nullptr || ! volEl->hasAttribute ("value"))
        return fallbackLinear;
    const double v = volEl->getDoubleAttribute ("value", fallbackLinear);
    const auto unit = volEl->getStringAttribute ("unit", "linear");
    if (unit.equalsIgnoreCase ("decibel") || unit.equalsIgnoreCase ("db"))
        return std::pow (10.0, v / 20.0);
    return std::max (0.0, v);
}

float readPanValue (const juce::XmlElement* panEl)
{
    if (panEl == nullptr || ! panEl->hasAttribute ("value"))
        return 0.0f;
    const double v = panEl->getDoubleAttribute ("value", 0.5);
    const auto unit = panEl->getStringAttribute ("unit", "normalized");
    if (unit.equalsIgnoreCase ("normalized") || (v >= 0.0 && v <= 1.0 && ! unit.equalsIgnoreCase ("bipolar")))
        return std::clamp ((float) (v * 2.0 - 1.0), -1.0f, 1.0f);
    return std::clamp ((float) v, -1.0f, 1.0f);
}

bool readBoolParam (const juce::XmlElement* el)
{
    if (el == nullptr)
        return false;
    return el->getBoolAttribute ("value", false);
}

// Resolve a <File path="..." external="..."/> element to a local File
juce::File resolveDawProjectFile (const juce::XmlElement* fileEl, const juce::File& extractDir)
{
    if (fileEl == nullptr)
        return {};
    auto path = fileEl->getStringAttribute ("path").trim();
    if (path.isEmpty())
        return {};
    const bool external = fileEl->getBoolAttribute ("external", false);
    if (external)
    {
        auto f = juce::File (path);
        if (f.existsAsFile())
            return f;
    }
    // Strip leading "./" or "/"
    while (path.startsWith ("./"))
        path = path.substring (2);
    while (path.startsWithChar ('/'))
        path = path.substring (1);
    auto rel = extractDir.getChildFile (path);
    if (rel.existsAsFile())
        return rel;
    // Fallback: search by filename inside extractDir/audio
    const auto name = path.fromLastOccurrenceOf ("/", false, false);
    if (name.isNotEmpty())
    {
        auto candidate = extractDir.getChildFile ("audio").getChildFile (name);
        if (candidate.existsAsFile())
            return candidate;
    }
    return rel;
}

struct ParsedTrack
{
    juce::String id;
    juce::String name;
    std::uint32_t colour = 0;
    bool isMaster = false;
    bool hasAudio = false;
    bool hasNotes = false;
    float faderPos = unityFader;
    float pan = 0.0f;
    bool muted = false;
    bool solo = false;
};

void collectStructureTracks (const juce::XmlElement& container, std::vector<ParsedTrack>& out)
{
    for (const auto* child : container.getChildIterator())
    {
        if (! child->hasTagName ("Track"))
            continue;

        const auto contentType = child->getStringAttribute ("contentType").toLowerCase();
        const auto* ch = child->getChildByName ("Channel");
        const auto role = ch != nullptr ? ch->getStringAttribute ("role").toLowerCase() : juce::String();

        // Group / folder tracks can nest child <Track> elements
        if (contentType.contains ("tracks") && role != "master")
        {
            collectStructureTracks (*child, out);
            continue;
        }

        ParsedTrack t;
        t.id = child->getStringAttribute ("id");
        t.name = child->getStringAttribute ("name");
        t.colour = parseHexColour (child->getStringAttribute ("color"));
        t.isMaster = (role == "master");
        t.hasAudio = contentType.contains ("audio");
        t.hasNotes = contentType.contains ("notes");

        if (ch != nullptr)
        {
            const double linGain = readGainValue (findChild (ch, "Volume"), 1.0);
            t.faderPos = faderPosition ((float) linGain);
            t.pan = readPanValue (findChild (ch, "Pan"));
            t.muted = readBoolParam (findChild (ch, "Mute"));
            t.solo = readBoolParam (findChild (ch, "Solo"));
        }

        out.push_back (std::move (t));

        // Also check for any nested child tracks inside non-group tracks
        collectStructureTracks (*child, out);
    }
}

struct ImportContext
{
    Song& song;
    const juce::File& extractDir;
    juce::AudioFormatManager& formatManager;
    std::map<juce::String, int> trackIdToPlaylistIndex;
    std::map<int, int> trackIndexToMidiChannel;
    std::map<juce::String, int> audioPathToChannel;
    int patternCounter = 0;
    int audioClipCounter = 0;

    int ensureTrackForId (const juce::String& trackId)
    {
        if (trackId.isNotEmpty())
        {
            if (auto it = trackIdToPlaylistIndex.find (trackId); it != trackIdToPlaylistIndex.end())
                return it->second;
        }
        // Allocate a new playlist track
        int idx = 0;
        for (const auto& [id, ti] : trackIdToPlaylistIndex)
            idx = std::max (idx, ti + 1);
        if ((int) song.playlistTracks.size() <= idx)
            song.playlistTracks.resize ((std::size_t) idx + 1);
        if (trackId.isNotEmpty())
            trackIdToPlaylistIndex[trackId] = idx;
        return idx;
    }

    int ensureMidiChannelForTrack (int trackIdx)
    {
        if (auto it = trackIndexToMidiChannel.find (trackIdx); it != trackIndexToMidiChannel.end())
            return it->second;

        ChannelDef ch;
        const bool validTrack = trackIdx >= 0 && trackIdx < (int) song.playlistTracks.size();
        ch.name = (validTrack && ! song.playlistTracks[(std::size_t) trackIdx].name.empty())
                      ? song.playlistTracks[(std::size_t) trackIdx].name
                      : ("Track " + std::to_string (trackIdx + 1));
        ch.instrument = InstrumentKind::synth;
        ch.colour = validTrack ? song.playlistTracks[(std::size_t) trackIdx].colour : 0u;
        if (validTrack && song.playlistTracks[(std::size_t) trackIdx].mixerTrack > 0)
            ch.mixerTrack = song.playlistTracks[(std::size_t) trackIdx].mixerTrack;
        else
            ch.mixerTrack = song.claimFreeInsert();

        const int chIdx = (int) song.channels.size();
        song.channels.push_back (std::move (ch));
        trackIndexToMidiChannel[trackIdx] = chIdx;

        if (validTrack)
        {
            auto& pt = song.playlistTracks[(std::size_t) trackIdx];
            if (pt.mode == PlaylistTrackMode::unassigned)
            {
                pt.mode = PlaylistTrackMode::instrument;
                pt.channel = chIdx;
                pt.mixerTrack = song.channels[(std::size_t) chIdx].mixerTrack;
            }
        }
        return chIdx;
    }

    int ensureAudioChannelForFile (const juce::File& audioFile, int trackIdx)
    {
        const auto key = audioFile.getFullPathName() + "|" + juce::String (trackIdx);
        if (auto it = audioPathToChannel.find (key); it != audioPathToChannel.end())
            return it->second;

        ChannelDef ch;
        ch.name = audioFile.getFileNameWithoutExtension().toStdString();
        if (ch.name.empty())
            ch.name = "Audio " + std::to_string (++audioClipCounter);
        ch.instrument = InstrumentKind::audioClip;
        ch.volume = audioClipUnityVolume;
        ch.sampler.declickMode = audioClipDeclickMode;
        ch.samplePath = audioFile.getFullPathName().toStdString();

        const bool validTrack = trackIdx >= 0 && trackIdx < (int) song.playlistTracks.size();
        ch.colour = validTrack ? song.playlistTracks[(std::size_t) trackIdx].colour : 0u;
        if (validTrack && song.playlistTracks[(std::size_t) trackIdx].mixerTrack > 0)
            ch.mixerTrack = song.playlistTracks[(std::size_t) trackIdx].mixerTrack;
        else
            ch.mixerTrack = song.claimFreeInsert();

        const int chIdx = (int) song.channels.size();
        song.channels.push_back (std::move (ch));
        audioPathToChannel[key] = chIdx;

        if (validTrack)
        {
            auto& pt = song.playlistTracks[(std::size_t) trackIdx];
            if (pt.mode == PlaylistTrackMode::unassigned)
            {
                pt.mode = PlaylistTrackMode::audio;
                pt.mixerTrack = song.channels[(std::size_t) chIdx].mixerTrack;
            }
        }
        return chIdx;
    }

    void importNotesClip (const juce::XmlElement& clipEl, const juce::XmlElement& notesEl,
                          int trackIdx, const juce::String& inheritedTimeUnit)
    {
        const auto tu = clipEl.getStringAttribute ("timeUnit", inheritedTimeUnit);
        const auto contentTu = clipEl.getStringAttribute ("contentTimeUnit", tu);

        const double startVal = clipEl.getDoubleAttribute ("time", 0.0);
        const double durVal = clipEl.getDoubleAttribute ("duration", 0.0);
        const double playStartVal = clipEl.getDoubleAttribute ("playStart", 0.0);

        const auto clipStart = std::max<std::int64_t> (0, timeToTicks (startVal, tu, song.bpm));
        const auto clipOffset = std::max<std::int64_t> (0, timeToTicks (playStartVal, contentTu, song.bpm));
        auto clipLen = timeToTicks (durVal, tu, song.bpm);

        const int chIdx = ensureMidiChannelForTrack (trackIdx);

        Pattern pat;
        const auto clipName = clipEl.getStringAttribute ("name").trim();
        pat.name = clipName.isNotEmpty() ? clipName.toStdString()
                                         : ("Pattern " + std::to_string (++patternCounter));
        if (const auto col = parseHexColour (clipEl.getStringAttribute ("color")); col != 0)
            pat.colour = col;
        else if (trackIdx >= 0 && trackIdx < (int) song.playlistTracks.size())
            pat.colour = song.playlistTracks[(std::size_t) trackIdx].colour;

        std::int64_t maxNoteEnd = 0;
        for (const auto* nEl : notesEl.getChildIterator())
        {
            if (! nEl->hasTagName ("Note"))
                continue;
            Note n;
            n.channel = chIdx;
            n.start = std::max<std::int64_t> (0, timeToTicks (nEl->getDoubleAttribute ("time", 0.0), contentTu, song.bpm));
            n.length = std::max<std::int64_t> (1, timeToTicks (nEl->getDoubleAttribute ("duration", 0.25), contentTu, song.bpm));
            n.key = std::clamp (nEl->getIntAttribute ("key", 60), 0, 127);
            n.velocity = std::clamp ((float) nEl->getDoubleAttribute ("vel", 0.78), 0.0f, 1.0f);
            n.release = std::clamp ((float) nEl->getDoubleAttribute ("rel", 0.5), 0.0f, 1.0f);
            maxNoteEnd = std::max (maxNoteEnd, n.start + n.length);
            pat.notes.push_back (n);
        }

        if (pat.notes.empty())
            return;

        pat.sortNotes();
        if (clipLen <= 0)
            clipLen = std::max<std::int64_t> (song.barTicks(), maxNoteEnd);
        pat.lengthTicks = std::max (clipLen, maxNoteEnd);

        const int patIdx = (int) song.patterns.size();
        song.patterns.push_back (std::move (pat));

        Clip c;
        c.kind = ClipKind::pattern;
        c.pattern = patIdx;
        c.track = trackIdx;
        c.start = clipStart;
        c.length = clipLen;
        c.offset = clipOffset;
        song.playlist.push_back (c);
    }

    void importAudioClip (const juce::XmlElement& clipEl, const juce::XmlElement& audioEl,
                          int trackIdx, const juce::String& inheritedTimeUnit)
    {
        const auto* fileEl = audioEl.getChildByName ("File");
        const auto audioFile = resolveDawProjectFile (fileEl, extractDir);
        if (audioFile == juce::File())
            return;

        const auto tu = clipEl.getStringAttribute ("timeUnit", inheritedTimeUnit);
        const auto contentTu = clipEl.getStringAttribute ("contentTimeUnit", "seconds");

        const double startVal = clipEl.getDoubleAttribute ("time", 0.0);
        const double durVal = clipEl.getDoubleAttribute ("duration", 0.0);
        const double playStartVal = clipEl.getDoubleAttribute ("playStart", 0.0);
        const double fadeInVal = clipEl.getDoubleAttribute ("fadeInTime", 0.0);
        const double fadeOutVal = clipEl.getDoubleAttribute ("fadeOutTime", 0.0);

        const auto clipStart = std::max<std::int64_t> (0, timeToTicks (startVal, tu, song.bpm));
        auto clipLen = timeToTicks (durVal, tu, song.bpm);
        const auto clipOffset = std::max<std::int64_t> (0, timeToTicks (playStartVal, contentTu, song.bpm));
        const auto fadeInTicks = std::max<std::int64_t> (0, timeToTicks (fadeInVal, tu, song.bpm));
        const auto fadeOutTicks = std::max<std::int64_t> (0, timeToTicks (fadeOutVal, tu, song.bpm));

        if (clipLen <= 0)
        {
            double durSec = audioEl.getDoubleAttribute ("duration", 0.0);
            if (durSec <= 0.0 && audioFile.existsAsFile())
                durSec = probeAudio (formatManager, audioFile).durationSeconds;
            if (durSec > 0.0)
                clipLen = timeToTicks (durSec, "seconds", song.bpm);
            else
                clipLen = song.barTicks();
        }

        const int chIdx = ensureAudioChannelForFile (audioFile, trackIdx);

        Clip c;
        c.kind = ClipKind::audio;
        c.channel = chIdx;
        c.track = trackIdx;
        c.start = clipStart;
        c.length = std::max<std::int64_t> (1, clipLen);
        c.offset = clipOffset;
        c.fadeIn = fadeInTicks;
        c.fadeOut = fadeOutTicks;
        song.playlist.push_back (c);
    }

    void importClipsElement (const juce::XmlElement& clipsEl, int trackIdx, const juce::String& inheritedTimeUnit)
    {
        const auto tu = clipsEl.getStringAttribute ("timeUnit", inheritedTimeUnit);
        for (const auto* clipEl : clipsEl.getChildIterator())
        {
            if (! clipEl->hasTagName ("Clip"))
                continue;

            // Direct <Notes>
            if (const auto* notesEl = clipEl->getChildByName ("Notes"))
            {
                importNotesClip (*clipEl, *notesEl, trackIdx, tu);
                continue;
            }

            // Direct <Audio>
            if (const auto* audioEl = clipEl->getChildByName ("Audio"))
            {
                importAudioClip (*clipEl, *audioEl, trackIdx, tu);
                continue;
            }

            // <Warps><Audio>...</Audio></Warps>
            if (const auto* warpsEl = clipEl->getChildByName ("Warps"))
            {
                if (const auto* audioEl = warpsEl->getChildByName ("Audio"))
                {
                    importAudioClip (*clipEl, *audioEl, trackIdx, tu);
                    continue;
                }
            }

            // Nested <Clips><Clip><Audio>...</Audio></Clip></Clips> (Bitwig / Studio One style)
            if (const auto* innerClips = clipEl->getChildByName ("Clips"))
            {
                for (const auto* innerClip : innerClips->getChildIterator())
                {
                    if (! innerClip->hasTagName ("Clip"))
                        continue;
                    if (const auto* audioEl = innerClip->getChildByName ("Audio"))
                    {
                        importAudioClip (*clipEl, *audioEl, trackIdx, tu);
                        break;
                    }
                    if (const auto* warpsEl = innerClip->getChildByName ("Warps"))
                    {
                        if (const auto* audioEl = warpsEl->getChildByName ("Audio"))
                        {
                            importAudioClip (*clipEl, *audioEl, trackIdx, tu);
                            break;
                        }
                    }
                }
            }
        }
    }

    void importLanes (const juce::XmlElement& lanesEl, int inheritedTrackIdx, const juce::String& inheritedTimeUnit)
    {
        const auto tu = lanesEl.getStringAttribute ("timeUnit", inheritedTimeUnit);
        int trackIdx = inheritedTrackIdx;
        if (lanesEl.hasAttribute ("track"))
            trackIdx = ensureTrackForId (lanesEl.getStringAttribute ("track"));

        for (const auto* child : lanesEl.getChildIterator())
        {
            if (child->hasTagName ("Lanes"))
                importLanes (*child, trackIdx, tu);
            else if (child->hasTagName ("Clips"))
                importClipsElement (*child, trackIdx >= 0 ? trackIdx : ensureTrackForId ({}), tu);
        }
    }
};
} // namespace

bool exportFile (const Song& song, const juce::File& destFile, const juce::String& projectName, juce::String& error)
{
    if (destFile == juce::File())
    {
        error = "No destination file specified.";
        return false;
    }

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    // 1. metadata.xml
    juce::XmlElement metaXml ("MetaData");
    const auto title = ! song.info.title.empty() ? toJuce (song.info.title)
                                                 : (projectName.isNotEmpty() ? projectName : destFile.getFileNameWithoutExtension());
    metaXml.createNewChildElement ("Title")->addTextElement (title);
    if (! song.info.author.empty())
        metaXml.createNewChildElement ("Artist")->addTextElement (toJuce (song.info.author));
    if (! song.info.genre.empty())
        metaXml.createNewChildElement ("Genre")->addTextElement (toJuce (song.info.genre));
    if (! song.info.url.empty())
        metaXml.createNewChildElement ("Website")->addTextElement (toJuce (song.info.url));
    if (! song.info.comments.empty())
        metaXml.createNewChildElement ("Comment")->addTextElement (toJuce (song.info.comments));

    // 2. Build the clip list to export. If the Playlist is empty, synthesize clips from the active pattern
    //    so Pattern-mode projects export their notes cleanly too.
    std::vector<Clip> exportClips = song.playlist;
    std::vector<Pattern> extraPatterns;
    if (exportClips.empty() && ! song.patterns.empty())
    {
        const auto& pat = song.activePattern();
        std::map<int, std::vector<Note>> byChannel;
        for (const auto& n : pat.notes)
            if (! n.muted)
                byChannel[n.channel].push_back (n);
        int row = 0;
        const auto patLen = pat.effectiveLength (song.meter());
        for (auto& [ch, notes] : byChannel)
        {
            Pattern p;
            p.name = (ch >= 0 && ch < (int) song.channels.size() && ! song.channels[(std::size_t) ch].name.empty())
                         ? song.channels[(std::size_t) ch].name
                         : pat.name;
            p.notes = std::move (notes);
            p.lengthTicks = patLen;
            const int syntheticPatIdx = -1 - (int) extraPatterns.size();
            extraPatterns.push_back (std::move (p));

            Clip c;
            c.kind = ClipKind::pattern;
            c.pattern = syntheticPatIdx;
            c.track = row++;
            c.start = 0;
            c.length = patLen;
            exportClips.push_back (c);
        }
    }

    // Group clips by playlist track
    struct TrackClips
    {
        bool hasAudio = false;
        bool hasNotes = false;
        std::vector<const Clip*> clips;
    };
    std::map<int, TrackClips> byTrack;
    for (const auto& c : exportClips)
    {
        if (c.muted || c.kind == ClipKind::automation)
            continue;
        auto& tc = byTrack[c.track];
        if (c.kind == ClipKind::audio)
            tc.hasAudio = true;
        else if (c.kind == ClipKind::pattern)
            tc.hasNotes = true;
        tc.clips.push_back (&c);
    }

    // 3. project.xml
    juce::XmlElement projXml ("Project");
    projXml.setAttribute ("version", "1.0");

    auto* appEl = projXml.createNewChildElement ("Application");
    appEl->setAttribute ("name", "mixx");
    appEl->setAttribute ("version", "0.1.29");

    auto* transportEl = projXml.createNewChildElement ("Transport");
    auto* tempoEl = transportEl->createNewChildElement ("Tempo");
    tempoEl->setAttribute ("id", "id_tempo");
    tempoEl->setAttribute ("unit", "bpm");
    tempoEl->setAttribute ("value", song.bpm);

    auto* tsEl = transportEl->createNewChildElement ("TimeSignature");
    tsEl->setAttribute ("id", "id_ts");
    tsEl->setAttribute ("numerator", std::max (1, song.beatsPerBar));
    tsEl->setAttribute ("denominator", meterUnit (song.beatUnit));

    // <Structure>
    auto* structEl = projXml.createNewChildElement ("Structure");

    // Master track
    {
        auto* masterTr = structEl->createNewChildElement ("Track");
        masterTr->setAttribute ("id", "id_master");
        masterTr->setAttribute ("contentType", "audio");
        masterTr->setAttribute ("loaded", "true");
        masterTr->setAttribute ("name", "Master");

        auto* masterCh = masterTr->createNewChildElement ("Channel");
        masterCh->setAttribute ("id", "id_ch_master");
        masterCh->setAttribute ("role", "master");
        masterCh->setAttribute ("audioChannels", 2);

        const float masterVol = ! song.mixer.empty() ? faderGain (song.mixer[0].volume) : 1.0f;
        const float masterPan = ! song.mixer.empty() ? std::clamp (0.5f + 0.5f * song.mixer[0].pan, 0.0f, 1.0f) : 0.5f;
        const bool masterMute = ! song.mixer.empty() && song.mixer[0].muted;

        auto* v = masterCh->createNewChildElement ("Volume");
        v->setAttribute ("id", "id_vol_master");
        v->setAttribute ("unit", "linear");
        v->setAttribute ("value", (double) masterVol);

        auto* p = masterCh->createNewChildElement ("Pan");
        p->setAttribute ("id", "id_pan_master");
        p->setAttribute ("unit", "normalized");
        p->setAttribute ("value", (double) masterPan);

        auto* m = masterCh->createNewChildElement ("Mute");
        m->setAttribute ("id", "id_mute_master");
        m->setAttribute ("value", masterMute ? "true" : "false");
    }

    // Regular tracks (one per active playlist track)
    for (const auto& [trackIdx, tc] : byTrack)
    {
        const bool hasPt = trackIdx >= 0 && trackIdx < (int) song.playlistTracks.size();
        const auto* pt = hasPt ? &song.playlistTracks[(std::size_t) trackIdx] : nullptr;

        // Find associated mixer track (from PlaylistTrack link or first clip's channel)
        int mixerIdx = (pt != nullptr && pt->mixerTrack > 0 && pt->mixerTrack < (int) song.mixer.size()) ? pt->mixerTrack : -1;
        juce::String trName = (pt != nullptr && ! pt->name.empty()) ? toJuce (pt->name) : juce::String();
        std::uint32_t trColour = pt != nullptr ? pt->colour : 0u;

        if (mixerIdx < 0 || trName.isEmpty() || trColour == 0)
        {
            for (const auto* c : tc.clips)
            {
                int chIdx = -1;
                if (c->kind == ClipKind::audio)
                    chIdx = c->channel;
                else if (c->kind == ClipKind::pattern && c->pattern >= 0 && c->pattern < (int) song.patterns.size())
                {
                    if (! song.patterns[(std::size_t) c->pattern].notes.empty())
                        chIdx = song.patterns[(std::size_t) c->pattern].notes.front().channel;
                }
                if (chIdx >= 0 && chIdx < (int) song.channels.size())
                {
                    const auto& ch = song.channels[(std::size_t) chIdx];
                    if (mixerIdx < 0 && ch.mixerTrack > 0 && ch.mixerTrack < (int) song.mixer.size())
                        mixerIdx = ch.mixerTrack;
                    if (trName.isEmpty() && ! ch.name.empty())
                        trName = toJuce (ch.name);
                    if (trColour == 0 && ch.colour != 0)
                        trColour = ch.colour;
                    break;
                }
            }
        }
        if (trName.isEmpty())
            trName = "Track " + juce::String (trackIdx + 1);

        juce::String contentType = (tc.hasAudio && tc.hasNotes) ? "audio notes"
                                   : tc.hasAudio               ? "audio"
                                                               : "notes";

        const auto idSuffix = juce::String (trackIdx);
        auto* trEl = structEl->createNewChildElement ("Track");
        trEl->setAttribute ("id", "id_tr_" + idSuffix);
        trEl->setAttribute ("contentType", contentType);
        trEl->setAttribute ("loaded", "true");
        trEl->setAttribute ("name", trName);
        if (trColour != 0)
            trEl->setAttribute ("color", formatHexColour (trColour));

        auto* chEl = trEl->createNewChildElement ("Channel");
        chEl->setAttribute ("id", "id_ch_" + idSuffix);
        chEl->setAttribute ("role", "regular");
        chEl->setAttribute ("audioChannels", 2);
        chEl->setAttribute ("destination", "id_ch_master");

        const auto* mt = (mixerIdx >= 0 && mixerIdx < (int) song.mixer.size()) ? &song.mixer[(std::size_t) mixerIdx] : nullptr;
        const float vol = mt != nullptr ? faderGain (mt->volume) : 1.0f;
        const float pan = mt != nullptr ? std::clamp (0.5f + 0.5f * mt->pan, 0.0f, 1.0f) : 0.5f;
        const bool muted = (pt != nullptr && pt->muted) || (mt != nullptr && mt->muted);
        const bool solo = mt != nullptr && mt->solo;

        auto* v = chEl->createNewChildElement ("Volume");
        v->setAttribute ("id", "id_vol_" + idSuffix);
        v->setAttribute ("unit", "linear");
        v->setAttribute ("value", (double) vol);

        auto* p = chEl->createNewChildElement ("Pan");
        p->setAttribute ("id", "id_pan_" + idSuffix);
        p->setAttribute ("unit", "normalized");
        p->setAttribute ("value", (double) pan);

        auto* m = chEl->createNewChildElement ("Mute");
        m->setAttribute ("id", "id_mute_" + idSuffix);
        m->setAttribute ("value", muted ? "true" : "false");

        auto* s = chEl->createNewChildElement ("Solo");
        s->setAttribute ("id", "id_solo_" + idSuffix);
        s->setAttribute ("value", solo ? "true" : "false");
    }

    // <Arrangement>
    auto* arrEl = projXml.createNewChildElement ("Arrangement");
    arrEl->setAttribute ("id", "id_arr");

    // <Markers>
    if (! song.markers().empty())
    {
        auto* markersEl = arrEl->createNewChildElement ("Markers");
        for (const auto& mk : song.markers())
        {
            auto* mEl = markersEl->createNewChildElement ("Marker");
            mEl->setAttribute ("time", ticksToBeats (mk.tick));
            if (! mk.name.empty())
                mEl->setAttribute ("name", toJuce (mk.name));
        }
    }

    // <Lanes timeUnit="beats">
    auto* rootLanesEl = arrEl->createNewChildElement ("Lanes");
    rootLanesEl->setAttribute ("timeUnit", "beats");

    // Audio files to embed in the zip: canonicalPath -> { entryPath, sourceFile, meta }
    struct EmbeddedAudio
    {
        juce::String entryPath;
        juce::File file;
        AudioMeta meta;
    };
    std::map<juce::String, EmbeddedAudio> embeddedAudio;
    std::set<juce::String> usedEntryNames;

    auto registerAudioFile = [&] (const juce::File& f) -> const EmbeddedAudio*
    {
        if (! f.existsAsFile())
            return nullptr;
        const auto canon = f.getFullPathName();
        if (auto it = embeddedAudio.find (canon); it != embeddedAudio.end())
            return &it->second;

        auto baseName = sanitiseEntryName (f.getFileName());
        auto stem = f.getFileNameWithoutExtension();
        auto ext = f.getFileExtension();
        auto candidate = baseName;
        int suffix = 2;
        while (usedEntryNames.count (candidate.toLowerCase()) > 0)
            candidate = sanitiseEntryName (stem + "_" + juce::String (suffix++) + ext);
        usedEntryNames.insert (candidate.toLowerCase());

        EmbeddedAudio ea;
        ea.entryPath = "audio/" + candidate;
        ea.file = f;
        ea.meta = probeAudio (fm, f);
        auto [it, inserted] = embeddedAudio.emplace (canon, std::move (ea));
        return &it->second;
    };

    for (const auto& [trackIdx, tc] : byTrack)
    {
        auto* trackLanesEl = rootLanesEl->createNewChildElement ("Lanes");
        trackLanesEl->setAttribute ("track", "id_tr_" + juce::String (trackIdx));
        auto* clipsEl = trackLanesEl->createNewChildElement ("Clips");

        for (const auto* c : tc.clips)
        {
            if (c->kind == ClipKind::pattern)
            {
                const Pattern* pat = nullptr;
                if (c->pattern >= 0 && c->pattern < (int) song.patterns.size())
                    pat = &song.patterns[(std::size_t) c->pattern];
                else if (c->pattern < 0)
                {
                    const int idx = -1 - c->pattern;
                    if (idx >= 0 && idx < (int) extraPatterns.size())
                        pat = &extraPatterns[(std::size_t) idx];
                }
                if (pat == nullptr)
                    continue;

                auto* clipEl = clipsEl->createNewChildElement ("Clip");
                clipEl->setAttribute ("time", ticksToBeats (c->start));
                clipEl->setAttribute ("duration", ticksToBeats (std::max<std::int64_t> (1, c->length)));
                clipEl->setAttribute ("playStart", 0.0);
                if (! pat->name.empty())
                    clipEl->setAttribute ("name", toJuce (pat->name));
                if (pat->colour != 0)
                    clipEl->setAttribute ("color", formatHexColour (pat->colour));

                auto* notesEl = clipEl->createNewChildElement ("Notes");
                const auto patLen = pat->effectiveLength (song.meter());
                const auto passes = clipPasses (*c, patLen);
                const std::int64_t clipEndLocal = c->offset + c->length;

                for (std::int64_t pass = passes.first; pass <= passes.last; ++pass)
                {
                    const std::int64_t passOffset = pass * passes.length;
                    for (const auto& n : pat->notes)
                    {
                        if (n.muted)
                            continue;
                        if (passes.loops && n.start >= passes.length)
                            continue;
                        const std::int64_t absInClip = passOffset + n.start;
                        if (absInClip < c->offset || absInClip >= clipEndLocal)
                            continue;
                        const std::int64_t relStart = absInClip - c->offset;
                        const std::int64_t maxDur = clipEndLocal - absInClip;
                        const std::int64_t dur = std::clamp<std::int64_t> (n.length, 1, std::max<std::int64_t> (1, maxDur));

                        auto* nEl = notesEl->createNewChildElement ("Note");
                        nEl->setAttribute ("time", ticksToBeats (relStart));
                        nEl->setAttribute ("duration", ticksToBeats (dur));
                        nEl->setAttribute ("channel", std::clamp (n.colour, 0, 15));
                        nEl->setAttribute ("key", std::clamp (n.key, 0, 127));
                        nEl->setAttribute ("vel", (double) std::clamp (n.velocity, 0.0f, 1.0f));
                        nEl->setAttribute ("rel", (double) std::clamp (n.release, 0.0f, 1.0f));
                    }
                }
            }
            else if (c->kind == ClipKind::audio)
            {
                if (c->channel < 0 || c->channel >= (int) song.channels.size())
                    continue;
                const auto& ch = song.channels[(std::size_t) c->channel];
                const auto srcFile = resolveLocalFile (ch.samplePath);
                const auto* embedded = registerAudioFile (srcFile);
                if (embedded == nullptr)
                    continue;

                auto* clipEl = clipsEl->createNewChildElement ("Clip");
                clipEl->setAttribute ("time", ticksToBeats (c->start));
                clipEl->setAttribute ("duration", ticksToBeats (std::max<std::int64_t> (1, c->length)));
                clipEl->setAttribute ("playStart", ticksToBeats (std::max<std::int64_t> (0, c->offset)));
                if (c->effectiveFadeIn() > 0)
                    clipEl->setAttribute ("fadeInTime", ticksToBeats (c->effectiveFadeIn()));
                if (c->effectiveFadeOut() > 0)
                    clipEl->setAttribute ("fadeOutTime", ticksToBeats (c->effectiveFadeOut()));
                if (! ch.name.empty())
                    clipEl->setAttribute ("name", toJuce (ch.name));
                if (ch.colour != 0)
                    clipEl->setAttribute ("color", formatHexColour (ch.colour));

                auto* audioEl = clipEl->createNewChildElement ("Audio");
                audioEl->setAttribute ("channels", embedded->meta.channels);
                audioEl->setAttribute ("duration", embedded->meta.durationSeconds);
                audioEl->setAttribute ("sampleRate", embedded->meta.sampleRate);

                auto* fileEl = audioEl->createNewChildElement ("File");
                fileEl->setAttribute ("path", embedded->entryPath);
                fileEl->setAttribute ("external", "false");
            }
        }
    }

    // 4. Package into a ZIP archive atomically
    juce::ZipFile::Builder builder;

    const auto metaStr = xmlToUtf8String (metaXml);
    const auto projStr = xmlToUtf8String (projXml);
    auto metaBlock = juce::MemoryBlock (metaStr.toRawUTF8(), metaStr.getNumBytesAsUTF8());
    auto projBlock = juce::MemoryBlock (projStr.toRawUTF8(), projStr.getNumBytesAsUTF8());

    builder.addEntry (new juce::MemoryInputStream (metaBlock, true), 9, "metadata.xml", juce::Time::getCurrentTime());
    builder.addEntry (new juce::MemoryInputStream (projBlock, true), 9, "project.xml", juce::Time::getCurrentTime());

    for (const auto& [canon, ea] : embeddedAudio)
        builder.addFile (ea.file, 0, ea.entryPath);

    destFile.getParentDirectory().createDirectory();
    const auto tempFile = destFile.getSiblingFile (destFile.getFileName() + ".tmp");
    tempFile.deleteFile();

    {
        juce::FileOutputStream out (tempFile);
        if (! out.openedOk())
        {
            error = "Could not create " + destFile.getFullPathName();
            return false;
        }
        double progress = 0.0;
        if (! builder.writeToStream (out, &progress))
        {
            tempFile.deleteFile();
            error = "Could not write DAWproject archive.";
            return false;
        }
        out.flush();
    }

    if (! tempFile.moveFileTo (destFile))
    {
        tempFile.deleteFile();
        error = "Could not finalize " + destFile.getFullPathName();
        return false;
    }
    return true;
}

std::optional<Song> importFile (const juce::File& sourceFile, juce::String& error)
{
    if (! sourceFile.existsAsFile())
    {
        error = "File does not exist: " + sourceFile.getFullPathName();
        return std::nullopt;
    }

    juce::ZipFile zip (sourceFile);
    if (zip.getNumEntries() == 0)
    {
        error = "Not a valid DAWproject archive (empty or unreadable ZIP).";
        return std::nullopt;
    }

    const int projEntryIdx = zip.getIndexOfFileName ("project.xml", true);
    if (projEntryIdx < 0)
    {
        error = "DAWproject archive is missing project.xml.";
        return std::nullopt;
    }

    // Parse project.xml
    std::unique_ptr<juce::XmlElement> projXml;
    {
        std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (projEntryIdx));
        if (in == nullptr)
        {
            error = "Could not read project.xml from archive.";
            return std::nullopt;
        }
        projXml = juce::XmlDocument::parse (in->readEntireStreamAsString());
        if (projXml == nullptr || ! projXml->hasTagName ("Project"))
        {
            error = "Invalid project.xml inside DAWproject archive.";
            return std::nullopt;
        }
    }

    // Parse optional metadata.xml
    std::unique_ptr<juce::XmlElement> metaXml;
    if (const int metaIdx = zip.getIndexOfFileName ("metadata.xml", true); metaIdx >= 0)
    {
        if (std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (metaIdx)); in != nullptr)
            metaXml = juce::XmlDocument::parse (in->readEntireStreamAsString());
    }

    // Extract embedded audio/media files into a unique subfolder of defaultExtractRoot()
    auto extractRoot = ProjectPackage::defaultExtractRoot();
    extractRoot.createDirectory();
    auto baseDirName = sanitiseEntryName (sourceFile.getFileNameWithoutExtension()) + "_dawproject";
    auto extractDir = extractRoot.getChildFile (baseDirName);
    for (int n = 2; extractDir.exists(); ++n)
        extractDir = extractRoot.getChildFile (baseDirName + "_" + juce::String (n));

    bool extractedAny = false;
    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        const auto* entry = zip.getEntry (i);
        if (entry == nullptr || entry->filename.endsWithChar ('/') || entry->filename.endsWithChar ('\\'))
            continue;
        const auto name = entry->filename;
        if (name.equalsIgnoreCase ("project.xml") || name.equalsIgnoreCase ("metadata.xml"))
            continue;
        if (name.contains (".."))
            continue;
        if (! extractedAny)
        {
            extractDir.createDirectory();
            extractedAny = true;
        }
        zip.uncompressEntry (i, extractDir, true);
    }

    // Build Song
    Song song = makeNewProject();
    song.patterns.clear();
    song.channels.clear();
    song.playlist.clear();
    song.mode = PlayMode::song;
    song.linkTracksToMixer = true;

    // Metadata
    if (metaXml != nullptr)
    {
        if (const auto* el = metaXml->getChildByName ("Title"))
            song.info.title = el->getAllSubText().trim().toStdString();
        if (const auto* el = metaXml->getChildByName ("Artist"))
            song.info.author = el->getAllSubText().trim().toStdString();
        if (const auto* el = metaXml->getChildByName ("Genre"))
            song.info.genre = el->getAllSubText().trim().toStdString();
        if (const auto* el = metaXml->getChildByName ("Website"))
            song.info.url = el->getAllSubText().trim().toStdString();
        if (const auto* el = metaXml->getChildByName ("Comment"))
            song.info.comments = el->getAllSubText().trim().toStdString();
    }

    // Transport
    if (const auto* transportEl = projXml->getChildByName ("Transport"))
    {
        if (const auto* tempoEl = transportEl->getChildByName ("Tempo"))
            song.bpm = std::clamp (tempoEl->getDoubleAttribute ("value", 120.0), minTempo, maxTempo);
        if (const auto* tsEl = transportEl->getChildByName ("TimeSignature"))
        {
            song.beatsPerBar = std::clamp (tsEl->getIntAttribute ("numerator", 4), 1, 16);
            song.beatUnit = meterUnit (tsEl->getIntAttribute ("denominator", 4));
        }
    }

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    ImportContext ctx { song, extractDir, fm };

    // Structure
    if (const auto* structEl = projXml->getChildByName ("Structure"))
    {
        std::vector<ParsedTrack> tracks;
        collectStructureTracks (*structEl, tracks);

        int nextTrackIdx = 0;
        for (const auto& t : tracks)
        {
            if (t.isMaster)
            {
                if (! song.mixer.empty())
                {
                    song.mixer[0].volume = t.faderPos;
                    song.mixer[0].pan = t.pan;
                    song.mixer[0].muted = t.muted;
                }
                continue;
            }

            const int ti = nextTrackIdx++;
            if ((int) song.playlistTracks.size() <= ti)
                song.playlistTracks.resize ((std::size_t) ti + 1);

            const int mixerIdx = song.claimFreeInsert();
            auto& pt = song.playlistTracks[(std::size_t) ti];
            pt.name = t.name.toStdString();
            pt.colour = t.colour;
            pt.muted = t.muted;
            pt.mixerTrack = mixerIdx;

            if (mixerIdx > 0 && mixerIdx < (int) song.mixer.size())
            {
                auto& mt = song.mixer[(std::size_t) mixerIdx];
                mt.name = t.name.toStdString();
                mt.colour = t.colour;
                mt.volume = t.faderPos;
                mt.pan = t.pan;
                mt.muted = t.muted;
                mt.solo = t.solo;
            }

            if (t.id.isNotEmpty())
                ctx.trackIdToPlaylistIndex[t.id] = ti;
        }
    }

    // Arrangement
    if (const auto* arrEl = projXml->getChildByName ("Arrangement"))
    {
        // Time signature automation / markers
        if (const auto* markersEl = arrEl->getChildByName ("Markers"))
        {
            const auto tu = markersEl->getStringAttribute ("timeUnit", "beats");
            for (const auto* mEl : markersEl->getChildIterator())
            {
                if (! mEl->hasTagName ("Marker"))
                    continue;
                Marker mk;
                mk.tick = std::max<std::int64_t> (0, timeToTicks (mEl->getDoubleAttribute ("time", 0.0), tu, song.bpm));
                mk.name = mEl->getStringAttribute ("name").toStdString();
                song.addMarker (std::move (mk));
            }
        }

        // Lanes
        for (const auto* child : arrEl->getChildIterator())
        {
            if (child->hasTagName ("Lanes"))
                ctx.importLanes (*child, -1, child->getStringAttribute ("timeUnit", "beats"));
        }
    }

    song.keepOnePattern();
    return song;
}
} // namespace mixx::dawproject
