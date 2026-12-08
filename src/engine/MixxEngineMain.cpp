// Standalone headless open-source mixx-engine IPC daemon (AGPL-3.0).
// Communicates via newline-delimited JSON-RPC over stdin/stdout so any separate UI
// (e.g. Electron) can drive real-time audio, MIDI, VST3/AU/CLAP plugins, mixer,
// and arrangement across a clean process boundary.

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "core/SessionImport.h"
#include "core/Effects.h"
#include "core/LegacyProjImport.h"
#include "core/MixerOps.h"
#include "core/NativeEngines.h"
#include "core/NoteEdit.h"
#include "core/PlaylistOps.h"
#include "core/RackOps.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/ExternalDaw.h"
#include "engine/MidiFileIo.h"
#include "engine/PluginHost.h"
#include "engine/ProjectFile.h"
#include "engine/ProjectPackage.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{
using namespace mixx;

std::mutex gStdoutMutex;

void emitJson (const juce::var& v)
{
    const auto line = juce::JSON::toString (v, true);
    std::lock_guard<std::mutex> lock (gStdoutMutex);
    std::fwrite (line.toRawUTF8(), 1, (std::size_t) line.getNumBytesAsUTF8(), stdout);
    std::fputc ('\n', stdout);
    std::fflush (stdout);
}

// Native floating window for hosting VST3/AU/CLAP plugin GUIs from mixx-engine
class NativePluginWindow final : public juce::DocumentWindow
{
public:
    NativePluginWindow (std::shared_ptr<void> ownerKeepAlive, juce::AudioPluginInstance& inst,
                        const juce::String& title, std::function<void()> onClosed)
        : juce::DocumentWindow (title, juce::Colour (0xff14161b), juce::DocumentWindow::closeButton | juce::DocumentWindow::minimiseButton),
          owner (std::move (ownerKeepAlive)),
          closedCallback (std::move (onClosed))
    {
        setUsingNativeTitleBar (true);
        setAlwaysOnTop (true);
        auto* ed = inst.createEditorIfNeeded();
        if (ed == nullptr)
            ed = new juce::GenericAudioProcessorEditor (inst);
        setContentOwned (ed, true);
        setResizable (ed->isResizable(), false);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
        toFront (true);
    }

    ~NativePluginWindow() override
    {
        clearContentComponent();
    }

    void closeButtonPressed() override
    {
        auto cb = std::move (closedCallback);
        if (cb)
            cb();
    }

private:
    std::shared_ptr<void> owner;
    std::function<void()> closedCallback;
};

struct PluginWindowBank
{
    std::map<juce::AudioPluginInstance*, std::unique_ptr<NativePluginWindow>> open;

    bool openForChannel (AudioEngine& engine, int channel)
    {
        auto inst = engine.getChannelInstrument (channel);
        auto* plug = dynamic_cast<PluginInstrument*> (inst.get());
        if (plug == nullptr)
            return false;
        return openInstance (inst, plug->getInstance(),
                             channel >= 0 && channel < (int) engine.getSong().channels.size()
                                 ? juce::String::fromUTF8 (engine.getSong().channels[(std::size_t) channel].name.c_str())
                                 : plug->getInstance().getName());
    }

    bool openForEffect (AudioEngine& engine, int insert, int slot)
    {
        auto fx = engine.getEffect (insert, slot);
        auto* plug = dynamic_cast<PluginEffect*> (fx.get());
        if (plug == nullptr)
            return false;
        return openInstance (fx, plug->getInstance(), plug->getInstance().getName());
    }

    bool openInstance (std::shared_ptr<void> keepAlive, juce::AudioPluginInstance& inst, const juce::String& title)
    {
        if (auto it = open.find (&inst); it != open.end())
        {
            it->second->setVisible (true);
            it->second->toFront (true);
            return true;
        }
        auto* key = &inst;
        auto win = std::make_unique<NativePluginWindow> (std::move (keepAlive), inst, title, [this, key] {
            juce::MessageManager::callAsync ([this, key] { open.erase (key); });
        });
        open[key] = std::move (win);
        return true;
    }

    void closeAll() { open.clear(); }
};

juce::String cleanName (juce::String s)
{
    static const std::pair<const char*, const char*> kMap[] = {
        { "mixx Love Philter", "mixx Filter Bank" }, { "Love Philter", "mixx Filter Bank" },
        { "mixx Convolver", "mixx Convolver" },      { "mixx Squeeze", "mixx Bitcrush" },
        { "mixx Granulizer", "mixx Granular" },      { "mixx Slicer", "mixx Beat Slicer" },
        { "mixx DX10", "mixx 2-Op FM" },             { "mixx Reeverb 2", "mixx Reverb 2" },
        { "mixx Reeverb", "mixx Reverb" },           { "Gross Beat", "mixx Time Gate" },
        { "Soundgoodizer", "mixx Enhancer" },          { "Maximus", "mixx Maximizer" },
        { "Vocodex", "mixx Vocoder" },                 { "Distructor", "mixx Multi-FX" },
        { "EQUO", "mixx Morph EQ" },                   { "3x Osc", "mixx 3x Synth" },
        { "Sytrus", "mixx Matrix FM" },                { "Harmor", "mixx Spectral Synth" },
        { "Harmless", "mixx Additive" },               { "mixx Keys", "mixx Studio Keys" },
        { "mixx Guitar", "mixx Guitar Model" },          { "mixx ", "mixx " },
        { "fruity ", "mixx " },                        { "FL ", "mixx " },
    };
    for (const auto& [from, to] : kMap)
        if (s.contains (from))
            s = s.replace (from, to);
    return s;
}

juce::String hexColour (std::uint32_t c)
{
    if (c == 0)
        return {};
    return "#" + juce::String::toHexString ((int) (c & 0xffffffu)).paddedLeft ('0', 6);
}

juce::var songToJson (const Song& s)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("bpm", s.bpm);
    root->setProperty ("ppq", (int) ppq);
    root->setProperty ("mode", s.mode == PlayMode::song ? "song" : "pattern");
    root->setProperty ("currentPattern", s.currentPattern);
    root->setProperty ("meterNum", s.meter().beats);
    root->setProperty ("meterDen", s.meter().unit);

    juce::Array<juce::var> tracksArr;
    const int nTracks = juce::jmax (16, (int) s.playlistTracks.size());
    for (int i = 0; i < nTracks; ++i)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("index", i);
        if (i < (int) s.playlistTracks.size())
        {
            const auto& pt = s.playlistTracks[(std::size_t) i];
            o->setProperty ("name", juce::String::fromUTF8 (pt.name.c_str()));
            o->setProperty ("colour", hexColour (pt.colour));
            o->setProperty ("muted", pt.muted);
            o->setProperty ("mode", pt.mode == PlaylistTrackMode::instrument ? "instrument"
                                    : pt.mode == PlaylistTrackMode::audio    ? "audio"
                                                                             : "unassigned");
            o->setProperty ("channel", pt.channel);
            o->setProperty ("mixerTrack", pt.mixerTrack);
        }
        else
        {
            o->setProperty ("name", "Track " + juce::String (i + 1));
            o->setProperty ("colour", "");
            o->setProperty ("muted", false);
            o->setProperty ("mode", "unassigned");
            o->setProperty ("channel", -1);
            o->setProperty ("mixerTrack", i + 1);
        }
        tracksArr.add (o);
    }
    root->setProperty ("tracks", tracksArr);

    juce::Array<juce::var> chArr;
    for (int i = 0; i < (int) s.channels.size(); ++i)
    {
        const auto& c = s.channels[(std::size_t) i];
        auto* o = new juce::DynamicObject();
        o->setProperty ("index", i);
        o->setProperty ("name", cleanName (juce::String::fromUTF8 (c.name.c_str())));
        o->setProperty ("instrument", (int) c.instrument);
        o->setProperty ("isPlugin", c.instrument == InstrumentKind::plugin);
        o->setProperty ("mixerTrack", c.mixerTrack);
        o->setProperty ("volume", c.volume);
        o->setProperty ("pan", c.pan);
        o->setProperty ("muted", c.muted);
        o->setProperty ("colour", hexColour (c.colour));
        chArr.add (o);
    }
    root->setProperty ("channels", chArr);

    juce::Array<juce::var> patArr;
    for (int i = 0; i < (int) s.patterns.size(); ++i)
    {
        const auto& p = s.patterns[(std::size_t) i];
        auto* o = new juce::DynamicObject();
        o->setProperty ("index", i);
        o->setProperty ("name", juce::String::fromUTF8 (p.name.c_str()));
        o->setProperty ("colour", hexColour (p.colour));
        o->setProperty ("length", (juce::int64) p.effectiveLength (s.meter()));

        juce::Array<juce::var> notesArr;
        for (int ni = 0; ni < (int) p.notes.size(); ++ni)
        {
            const auto& n = p.notes[(std::size_t) ni];
            auto* no = new juce::DynamicObject();
            no->setProperty ("index", ni);
            no->setProperty ("channel", n.channel);
            no->setProperty ("key", n.key);
            no->setProperty ("start", (juce::int64) n.start);
            no->setProperty ("length", (juce::int64) n.length);
            no->setProperty ("velocity", n.velocity);
            no->setProperty ("slide", n.slide);
            notesArr.add (no);
        }
        o->setProperty ("notes", notesArr);
        patArr.add (o);
    }
    root->setProperty ("patterns", patArr);

    juce::Array<juce::var> clipsArr;
    for (int i = 0; i < (int) s.playlist.size(); ++i)
    {
        const auto& c = s.playlist[(std::size_t) i];
        auto* o = new juce::DynamicObject();
        o->setProperty ("index", i);
        o->setProperty ("kind", c.kind == ClipKind::pattern ? "pattern" : c.kind == ClipKind::audio ? "audio" : "automation");
        o->setProperty ("track", c.track);
        o->setProperty ("start", (juce::int64) c.start);
        o->setProperty ("length", (juce::int64) c.length);
        o->setProperty ("pattern", c.pattern);
        o->setProperty ("channel", c.channel);
        o->setProperty ("muted", c.muted);
        clipsArr.add (o);
    }
    root->setProperty ("clips", clipsArr);

    juce::Array<juce::var> mixArr;
    const int nMix = juce::jmin (33, (int) s.mixer.size());
    for (int i = 0; i < nMix; ++i)
    {
        const auto& m = s.mixer[(std::size_t) i];
        auto* o = new juce::DynamicObject();
        o->setProperty ("index", i);
        o->setProperty ("name", i == 0 ? juce::String ("Master")
                                       : (m.name.empty() ? ("Insert " + juce::String (i)) : juce::String::fromUTF8 (m.name.c_str())));
        o->setProperty ("volume", m.volume);
        o->setProperty ("pan", m.pan);
        o->setProperty ("muted", m.muted);
        o->setProperty ("colour", hexColour (m.colour));

        juce::Array<juce::var> fxArr;
        for (int si = 0; si < (int) m.effects.size(); ++si)
        {
            const auto& fx = m.effects[(std::size_t) si];
            auto* fo = new juce::DynamicObject();
            fo->setProperty ("slot", si);
            fo->setProperty ("kind", (int) fx.kind);
            fo->setProperty ("isPlugin", fx.kind == EffectKind::plugin);
            fo->setProperty ("name", cleanName (fx.kind == EffectKind::plugin ? juce::String::fromUTF8 (fx.plugin.name.c_str())
                                                                              : juce::String::fromUTF8 (effectInfo (fx.kind).name)));
            fo->setProperty ("enabled", fx.enabled);
            fo->setProperty ("mix", fx.mix);
            fxArr.add (fo);
        }
        o->setProperty ("effects", fxArr);
        mixArr.add (o);
    }
    root->setProperty ("mixer", mixArr);
    return root;
}

int resolveTrackInsert (const Song& s, int track)
{
    if (track >= 0 && track < (int) s.playlistTracks.size())
    {
        const auto& pt = s.playlistTracks[(std::size_t) track];
        if (pt.mode == PlaylistTrackMode::instrument && pt.channel >= 0 && pt.channel < (int) s.channels.size())
            if (const int mt = s.channels[(std::size_t) pt.channel].mixerTrack; mt > 0 && mt < (int) s.mixer.size())
                return mt;
        if (pt.mixerTrack > 0 && pt.mixerTrack < (int) s.mixer.size())
            return pt.mixerTrack;
    }
    return (track >= 0 && track + 1 < (int) s.mixer.size()) ? (track + 1) : -1;
}

class TelemetryTimer final : public juce::Timer
{
public:
    explicit TelemetryTimer (AudioEngine& e) : engine (e) { startTimerHz (30); }

    void timerCallback() override
    {
        auto* ev = new juce::DynamicObject();
        ev->setProperty ("event", "telemetry");
        const auto& tr = engine.getTransport();
        ev->setProperty ("playing", tr.playing.load (std::memory_order_relaxed));
        ev->setProperty ("tick", tr.positionTicks.load (std::memory_order_relaxed));
        ev->setProperty ("bpm", tr.bpm.load (std::memory_order_relaxed));
        ev->setProperty ("mode", engine.getSong().mode == PlayMode::song ? "song" : "pattern");

        auto& meters = engine.getMeters();
        ev->setProperty ("masterL", meters.takePeak (0, 0));
        ev->setProperty ("masterR", meters.takePeak (0, 1));

        juce::Array<juce::var> insertMeters;
        const int count = juce::jmin (32, (int) engine.getSong().mixer.size() - 1);
        for (int i = 1; i <= count; ++i)
        {
            juce::Array<juce::var> pair;
            pair.add (meters.takePeak (i, 0));
            pair.add (meters.takePeak (i, 1));
            insertMeters.add (pair);
        }
        ev->setProperty ("meters", insertMeters);
        emitJson (ev);
    }

private:
    AudioEngine& engine;
};

juce::var handleCommand (AudioEngine& engine, PluginWindowBank& windows, const juce::String& method, const juce::var& params)
{
    auto* obj = params.getDynamicObject();
    auto getInt = [&] (const char* k, int def = 0) -> int {
        return (obj != nullptr && obj->hasProperty (k)) ? (int) obj->getProperty (k) : def;
    };
    auto getDouble = [&] (const char* k, double def = 0.0) -> double {
        return (obj != nullptr && obj->hasProperty (k)) ? (double) obj->getProperty (k) : def;
    };
    auto getBool = [&] (const char* k, bool def = false) -> bool {
        return (obj != nullptr && obj->hasProperty (k)) ? (bool) obj->getProperty (k) : def;
    };
    auto getStr = [&] (const char* k, const juce::String& def = {}) -> juce::String {
        return (obj != nullptr && obj->hasProperty (k)) ? obj->getProperty (k).toString() : def;
    };

    if (method == "ping")
    {
        auto* r = new juce::DynamicObject();
        r->setProperty ("ok", true);
        r->setProperty ("engine", "mixx-engine");
        r->setProperty ("version", "0.1.30");
        r->setProperty ("license", "AGPL-3.0");
        return r;
    }

    if (method == "song.get")
        return songToJson (engine.getSong());

    if (method == "transport.play") { engine.play(); return juce::var (true); }
    if (method == "transport.stop") { engine.stop(); return juce::var (true); }
    if (method == "transport.seek") { engine.seek (juce::jmax (0.0, getDouble ("tick", 0.0))); return juce::var (true); }
    if (method == "transport.setBpm")
    {
        const double bpm = juce::jlimit (20.0, 400.0, getDouble ("bpm", 130.0));
        engine.editSong ([bpm] (Song& s) { s.bpm = bpm; });
        return juce::var (bpm);
    }
    if (method == "transport.setMode")
    {
        const auto m = getStr ("mode", "song");
        engine.editSong ([m] (Song& s) { s.mode = (m == "pattern") ? PlayMode::pattern : PlayMode::song; });
        return juce::var (m);
    }
    if (method == "transport.metronome")
    {
        const bool on = getBool ("on", false);
        engine.getTransport().metronome.store (on, std::memory_order_relaxed);
        return juce::var (on);
    }
    if (method == "note.live")
    {
        const int ch = getInt ("channel", 0);
        const int key = juce::jlimit (0, 127, getInt ("key", 60));
        const float vel = (float) juce::jlimit (0.0, 1.0, getDouble ("velocity", 0.85));
        const bool on = getBool ("on", true);
        if (ch >= 0 && ch < (int) engine.getSong().channels.size())
            engine.sendLiveNote (ch, key, vel, on);
        return juce::var (true);
    }

    if (method == "plugin.openChannel")
        return juce::var (windows.openForChannel (engine, getInt ("channel", 0)));

    if (method == "plugin.openEffect")
        return juce::var (windows.openForEffect (engine, getInt ("insert", 0), getInt ("slot", 0)));

    if (method == "plugins.list")
    {
        auto* r = new juce::DynamicObject();
        juce::Array<juce::var> gens;
        for (const auto& e : natives::instrumentEngines())
        {
            if (e.kind == InstrumentKind::kepler || e.kind == InstrumentKind::keplerExo
                || e.kind == InstrumentKind::transistorbass || e.kind == InstrumentKind::sawer)
                continue;
            auto* g = new juce::DynamicObject();
            g->setProperty ("kind", (int) e.kind);
            g->setProperty ("name", cleanName (juce::String::fromUTF8 (e.name)));
            g->setProperty ("type", "builtin");
            gens.add (g);
        }
        juce::Array<juce::var> fxs;
        const EffectKind builtInFx[] = {
            EffectKind::parametricEq, EffectKind::eq, EffectKind::compressor, EffectKind::limiter,
            EffectKind::reverb, EffectKind::delay, EffectKind::chorus, EffectKind::distortion,
            EffectKind::filter, EffectKind::utility, EffectKind::volumeGate, EffectKind::pitchShift
        };
        for (auto k : builtInFx)
        {
            auto* f = new juce::DynamicObject();
            f->setProperty ("kind", (int) k);
            f->setProperty ("name", cleanName (juce::String::fromUTF8 (effectInfo (k).name)));
            f->setProperty ("type", "builtin");
            fxs.add (f);
        }
        auto types = engine.getPluginHost().getKnownPlugins().getTypes();
        std::sort (types.begin(), types.end(), [] (const auto& a, const auto& b) { return a.name.compareIgnoreCase (b.name) < 0; });
        for (const auto& t : types)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("kind", t.isInstrument ? (int) InstrumentKind::plugin : (int) EffectKind::plugin);
            o->setProperty ("id", t.createIdentifierString());
            o->setProperty ("name", t.name);
            o->setProperty ("manufacturer", t.manufacturerName);
            o->setProperty ("format", t.pluginFormatName);
            o->setProperty ("type", "plugin");
            if (t.isInstrument) gens.add (o);
            else fxs.add (o);
        }
        r->setProperty ("instruments", gens);
        r->setProperty ("effects", fxs);
        return r;
    }

    if (method == "track.addInstrument")
    {
        const int kindVal = getInt ("kind", (int) InstrumentKind::threeosc);
        const auto name = getStr ("name", "mixx 3x Synth");
        const auto pluginId = getStr ("pluginId", "");
        const int targetTrack = getInt ("track", -1);

        ChannelDef def;
        def.name = name.toStdString();
        def.instrument = (InstrumentKind) kindVal;
        if (def.instrument == InstrumentKind::plugin && pluginId.isNotEmpty())
        {
            def.plugin.id = pluginId.toStdString();
            def.plugin.name = name.toStdString();
        }
        else if (auto built = natives::makeChannel (def.instrument, flStudioAccess()))
        {
            def = *built;
            def.name = cleanName (juce::String::fromUTF8 (def.name.c_str())).toStdString();
        }

        int addedCh = -1;
        engine.editSongStructural ([&] (Song& s) {
            addedCh = trackmodes::addInstrumentTrack (s, std::move (def), targetTrack);
            if (addedCh >= 0)
            {
                const auto tracks = trackmodes::instrumentTracksOf (s, addedCh);
                const int tr = tracks.empty() ? 0 : tracks.front();
                Pattern pat;
                pat.name = s.channels[(std::size_t) addedCh].name;
                pat.colour = lynxPalette()[(std::size_t) s.patterns.size() % lynxPalette().size()];
                const int patIdx = (int) s.patterns.size();
                s.patterns.push_back (std::move (pat));
                s.currentPattern = patIdx;
                Clip clip;
                clip.kind = ClipKind::pattern;
                clip.track = tr;
                clip.pattern = patIdx;
                clip.start = 0;
                clip.length = ppq * 16;
                s.playlist.push_back (clip);
            }
        });
        if (addedCh >= 0 && (InstrumentKind) kindVal == InstrumentKind::plugin)
            windows.openForChannel (engine, addedCh);
        return songToJson (engine.getSong());
    }

    if (method == "track.replaceInstrument")
    {
        const int track = getInt ("track", 0);
        const int kindVal = getInt ("kind", (int) InstrumentKind::threeosc);
        const auto name = getStr ("name", "mixx 3x Synth");
        const auto pluginId = getStr ("pluginId", "");

        ChannelDef def;
        def.name = name.toStdString();
        def.instrument = (InstrumentKind) kindVal;
        if (def.instrument == InstrumentKind::plugin && pluginId.isNotEmpty())
        {
            def.plugin.id = pluginId.toStdString();
            def.plugin.name = name.toStdString();
        }
        else if (auto built = natives::makeChannel (def.instrument, flStudioAccess()))
        {
            def = *built;
            def.name = cleanName (juce::String::fromUTF8 (def.name.c_str())).toStdString();
        }

        int targetCh = -1;
        engine.editSongStructural ([&] (Song& s) {
            if (track >= 0 && track < (int) s.playlistTracks.size())
            {
                auto& pt = s.playlistTracks[(std::size_t) track];
                if (pt.mode == PlaylistTrackMode::instrument && pt.channel >= 0 && pt.channel < (int) s.channels.size())
                {
                    targetCh = pt.channel;
                    const auto newName = def.name;
                    if (replaceGenerator (s, pt.channel, std::move (def)))
                        pt.name = newName;
                    return;
                }
            }
            targetCh = trackmodes::addInstrumentTrack (s, std::move (def), track);
        });
        if (targetCh >= 0 && (InstrumentKind) kindVal == InstrumentKind::plugin)
            windows.openForChannel (engine, targetCh);
        return songToJson (engine.getSong());
    }

    if (method == "track.reorder")
    {
        const int from = getInt ("from", 0);
        const int to = getInt ("to", 0);
        if (from != to && from >= 0 && to >= 0)
        {
            const int step = to > from ? 1 : -1;
            engine.editSongStructural ([from, to, step] (Song& s) {
                for (int t = from; t != to; t += step)
                {
                    const int insA = resolveTrackInsert (s, t);
                    const int insB = resolveTrackInsert (s, t + step);
                    noteedit::swapTracks (s, t, t + step);
                    if (insA > 0 && insB > 0 && insA != insB)
                        mixerops::swapTracks (s, insA, insB);
                }
            });
        }
        return songToJson (engine.getSong());
    }

    if (method == "pattern.note.add")
    {
        const int patIdx = getInt ("pattern", 0);
        const int ch = getInt ("channel", 0);
        const int key = juce::jlimit (0, 127, getInt ("key", 60));
        const auto start = (std::int64_t) juce::jmax (0.0, getDouble ("start", 0.0));
        const auto len = (std::int64_t) juce::jmax (1.0, getDouble ("length", (double) (ppq / 4)));
        const float vel = (float) juce::jlimit (0.05, 1.0, getDouble ("velocity", 0.85));
        const bool slide = getBool ("slide", false);
        engine.editSong ([=] (Song& s) {
            if (patIdx < 0 || patIdx >= (int) s.patterns.size()) return;
            auto& pat = s.patterns[(std::size_t) patIdx];
            Note n;
            n.channel = juce::jmax (0, ch);
            n.key = key;
            n.start = start;
            n.length = len;
            n.velocity = vel;
            n.slide = slide;
            pat.notes.push_back (n);
            std::vector<int> tracked;
            noteedit::sortTracking (pat, tracked);
        });
        return songToJson (engine.getSong());
    }

    if (method == "pattern.notes.set")
    {
        const int patIdx = getInt ("pattern", 0);
        std::vector<Note> fresh;
        if (obj != nullptr && obj->hasProperty ("notes"))
            if (const auto* arr = obj->getProperty ("notes").getArray())
                for (const auto& item : *arr)
                    if (auto* no = item.getDynamicObject())
                    {
                        Note n;
                        n.channel = juce::jmax (0, (int) no->getProperty ("channel"));
                        n.key = juce::jlimit (0, 127, (int) no->getProperty ("key"));
                        n.start = (std::int64_t) juce::jmax (0.0, (double) no->getProperty ("start"));
                        n.length = (std::int64_t) juce::jmax (1.0, (double) no->getProperty ("length"));
                        n.velocity = (float) juce::jlimit (0.05, 1.0, no->hasProperty ("velocity") ? (double) no->getProperty ("velocity") : 0.85);
                        n.slide = (bool) no->getProperty ("slide");
                        fresh.push_back (n);
                    }
        engine.editSong ([patIdx, fresh] (Song& s) {
            if (patIdx < 0 || patIdx >= (int) s.patterns.size()) return;
            auto& pat = s.patterns[(std::size_t) patIdx];
            pat.notes = fresh;
            std::vector<int> tracked;
            noteedit::sortTracking (pat, tracked);
        });
        return songToJson (engine.getSong());
    }

    if (method == "pattern.note.delete")
    {
        const int patIdx = getInt ("pattern", 0);
        std::vector<int> indices;
        if (obj != nullptr && obj->hasProperty ("indices"))
            if (const auto* arr = obj->getProperty ("indices").getArray())
                for (const auto& v : *arr)
                    indices.push_back ((int) v);
        std::sort (indices.begin(), indices.end(), std::greater<int>());
        indices.erase (std::unique (indices.begin(), indices.end()), indices.end());
        engine.editSong ([patIdx, indices] (Song& s) {
            if (patIdx < 0 || patIdx >= (int) s.patterns.size()) return;
            auto& vec = s.patterns[(std::size_t) patIdx].notes;
            for (int idx : indices)
                if (idx >= 0 && idx < (int) vec.size())
                    vec.erase (vec.begin() + idx);
        });
        return songToJson (engine.getSong());
    }

    if (method == "mixer.set")
    {
        const int ins = getInt ("insert", 0);
        const bool hasVol = obj != nullptr && obj->hasProperty ("volume");
        const bool hasPan = obj != nullptr && obj->hasProperty ("pan");
        const bool hasMute = obj != nullptr && obj->hasProperty ("muted");
        const float vol = (float) getDouble ("volume", 0.8);
        const float pan = (float) getDouble ("pan", 0.0);
        const bool muted = getBool ("muted", false);
        engine.editSong ([=] (Song& s) {
            if (ins < 0 || ins >= (int) s.mixer.size()) return;
            auto& m = s.mixer[(std::size_t) ins];
            if (hasVol) m.volume = juce::jlimit (0.0f, 1.25f, vol);
            if (hasPan) m.pan = juce::jlimit (-1.0f, 1.0f, pan);
            if (hasMute) m.muted = muted;
        });
        return songToJson (engine.getSong());
    }

    if (method == "mixer.effect.add")
    {
        const int ins = getInt ("insert", 0);
        const auto kind = (EffectKind) getInt ("kind", (int) EffectKind::parametricEq);
        const auto pluginId = getStr ("pluginId", "");
        const auto name = getStr ("name", "");
        int addedSlot = -1;
        engine.editSongStructural ([&] (Song& s) {
            if (ins < 0 || ins >= (int) s.mixer.size()) return;
            EffectSlot fx;
            if (kind == EffectKind::plugin && pluginId.isNotEmpty())
            {
                fx.kind = EffectKind::plugin;
                fx.plugin.id = pluginId.toStdString();
                fx.plugin.name = name.toStdString();
            }
            else
            {
                fx = makeEffectSlot (kind);
            }
            addedSlot = (int) s.mixer[(std::size_t) ins].effects.size();
            s.mixer[(std::size_t) ins].effects.push_back (std::move (fx));
        });
        if (addedSlot >= 0 && kind == EffectKind::plugin)
            windows.openForEffect (engine, ins, addedSlot);
        return songToJson (engine.getSong());
    }

    if (method == "mixer.effect.remove")
    {
        const int ins = getInt ("insert", 0);
        const int slot = getInt ("slot", -1);
        engine.editSongStructural ([ins, slot] (Song& s) {
            if (ins < 0 || ins >= (int) s.mixer.size()) return;
            auto& fx = s.mixer[(std::size_t) ins].effects;
            if (slot >= 0 && slot < (int) fx.size())
                fx.erase (fx.begin() + slot);
        });
        return songToJson (engine.getSong());
    }

    if (method == "mixer.effect.toggle")
    {
        const int ins = getInt ("insert", 0);
        const int slot = getInt ("slot", -1);
        engine.editSong ([ins, slot] (Song& s) {
            if (ins < 0 || ins >= (int) s.mixer.size()) return;
            auto& fx = s.mixer[(std::size_t) ins].effects;
            if (slot >= 0 && slot < (int) fx.size())
                fx[(std::size_t) slot].enabled = ! fx[(std::size_t) slot].enabled;
        });
        return songToJson (engine.getSong());
    }

    if (method == "audio.preview")
    {
        const auto path = getStr ("path", "");
        engine.previewFile (path.isNotEmpty() ? juce::File (path) : juce::File());
        return juce::var (true);
    }

    if (method == "track.addAudio")
    {
        const auto path = getStr ("path", "");
        if (path.isEmpty())
            return songToJson (engine.getSong());
        const juce::File f (path);
        const auto name = getStr ("name", f.getFileNameWithoutExtension());
        const auto start = (std::int64_t) juce::jmax (0.0, getDouble ("start", 0.0));
        auto sample = engine.getSampleLibrary().load (path);
        std::int64_t lenTicks = ppq * 16;
        if (sample != nullptr && sample->sampleRate > 0.0)
        {
            const double secs = (double) sample->left.size() / sample->sampleRate;
            const double beats = secs * (engine.getSong().bpm / 60.0);
            lenTicks = juce::jmax ((std::int64_t) (ppq / 2), (std::int64_t) std::llround (beats * (double) ppq));
        }
        engine.editSongStructural ([&] (Song& s) {
            const int tr = trackmodes::addAudioTrack (s);
            ChannelDef ch;
            ch.instrument = InstrumentKind::audioClip;
            audioclips::loadSampleInto (ch, path.toStdString(), name.toStdString(), true);
            const int chIdx = (int) s.channels.size();
            ch.mixerTrack = juce::jlimit (1, (int) s.mixer.size() - 1, tr + 1);
            s.channels.push_back (std::move (ch));
            if (tr >= 0 && tr < (int) s.playlistTracks.size())
            {
                s.playlistTracks[(std::size_t) tr].name = name.toStdString();
                s.playlistTracks[(std::size_t) tr].mixerTrack = juce::jlimit (1, (int) s.mixer.size() - 1, tr + 1);
            }
            Clip clip;
            clip.kind = ClipKind::audio;
            clip.track = juce::jmax (0, tr);
            clip.channel = chIdx;
            clip.start = start;
            clip.length = lenTicks;
            s.playlist.push_back (clip);
        });
        return songToJson (engine.getSong());
    }

    if (method == "project.new")
    {
        windows.closeAll();
        Song fresh;
        ChannelDef def;
        if (auto built = natives::makeChannel (InstrumentKind::threeosc, flStudioAccess()))
            def = *built;
        else
            def.instrument = InstrumentKind::threeosc;
        def.name = "mixx 3x Synth";
        const int ch = trackmodes::addInstrumentTrack (fresh, std::move (def), 0);
        if (ch >= 0)
        {
            if (fresh.patterns.empty())
                fresh.patterns.push_back (Pattern {});
            fresh.patterns[0].name = "Pattern 1";
            fresh.patterns[0].colour = 0xffb366ffu;
            Clip clip;
            clip.kind = ClipKind::pattern;
            clip.track = 0;
            clip.pattern = 0;
            clip.start = 0;
            clip.length = ppq * 16;
            fresh.playlist.push_back (clip);
        }
        engine.setSong (std::move (fresh));
        return songToJson (engine.getSong());
    }

    if (method == "project.open")
    {
        const auto path = getStr ("path", "");
        juce::File f (path);
        if (! f.existsAsFile())
        {
            auto* err = new juce::DynamicObject();
            err->setProperty ("error", "File not found: " + path);
            return err;
        }
        auto ext = f.getFileExtension().toLowerCase();
        juce::String errMsg;

        if (ext == ".zip")
        {
            f = ProjectPackage::extractZip (f, ProjectPackage::defaultExtractRoot(), errMsg);
            if (f == juce::File())
            {
                auto* err = new juce::DynamicObject();
                err->setProperty ("error", errMsg.isNotEmpty() ? errMsg : "Failed to extract project zip");
                return err;
            }
            ext = f.getFileExtension().toLowerCase();
        }

        if (ext == ".flp" || ext == ".als" || ext == ".flm" || ext == ".songtmpl")
        {
            // Targeted scan for any third-party VST3/AU/CLAP plugins referenced by the project that aren't cached yet
            if (ext == ".flp" || ext == ".als")
            {
                if (juce::MemoryBlock data; f.loadFileAsData (data))
                {
                    try
                    {
                        const auto* bytes = static_cast<const std::uint8_t*> (data.getData());
                        auto uses = (ext == ".als")
                                        ? alsForeignPlugins (std::vector<std::uint8_t> (bytes, bytes + data.getSize()))
                                        : flpForeignPlugins (flp::parseProject ({ bytes, data.getSize() }));
                        auto& host = engine.getPluginHost();
                        uses.erase (std::remove_if (uses.begin(), uses.end(),
                                                    [&host] (const FlpPluginUse& u) { return host.findForeign (u.plugin, u.instrument) || host.recentlyMissed (u); }),
                                    uses.end());
                        if (! uses.empty())
                        {
                            const auto files = host.filesToScanFor (uses);
                            if (! files.isEmpty())
                                host.scanFiles (files, [] (float, const juce::String&) { return true; });
                            std::vector<FlpPluginUse> missed;
                            for (const auto& u : uses)
                                if (! host.findForeign (u.plugin, u.instrument))
                                    missed.push_back (u);
                            host.rememberMisses (missed);
                        }
                    }
                    catch (const std::exception&)
                    {
                    }
                }
            }

            windows.closeAll();
            if (! engine.importFlpFile (f, errMsg))
            {
                auto* err = new juce::DynamicObject();
                err->setProperty ("error", errMsg.isNotEmpty() ? errMsg : "Failed to import project");
                return err;
            }
            return songToJson (engine.getSong());
        }

        std::optional<Song> loaded;
        if (ext == ".mid" || ext == ".midi")
        {
            loaded = MidiFileIo::loadSong (f, errMsg);
        }
        else
        {
            loaded = ProjectFile::load (f, errMsg);
        }
        if (! loaded)
        {
            auto* err = new juce::DynamicObject();
            err->setProperty ("error", errMsg.isNotEmpty() ? errMsg : "Failed to load project");
            return err;
        }
        windows.closeAll();
        engine.setSong (std::move (*loaded));
        return songToJson (engine.getSong());
    }

    if (method == "project.save")
    {
        const auto path = getStr ("path", "");
        juce::String errMsg;
        const bool ok = ProjectFile::save (engine.getSong(), juce::File (path), errMsg);
        auto* r = new juce::DynamicObject();
        r->setProperty ("ok", ok);
        r->setProperty ("path", path);
        if (! ok) r->setProperty ("error", errMsg);
        return r;
    }

    auto* err = new juce::DynamicObject();
    err->setProperty ("error", "Unknown method: " + method);
    return err;
}

class MixxEngineApp final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "mixx-engine"; }
    const juce::String getApplicationVersion() override { return "0.1.30"; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise (const juce::String&) override
    {
       #if JUCE_MAC
        juce::Process::setDockIconVisible (false);
       #endif
        engine = std::make_unique<AudioEngine> (true, -1, true, false);
        engine->openAudioDevice();
        engine->openMidiDevices();

        if (engine->getSong().playlist.empty())
        {
            engine->editSongStructural ([] (Song& s) {
                ChannelDef def;
                if (auto built = natives::makeChannel (InstrumentKind::threeosc, flStudioAccess()))
                    def = *built;
                else
                {
                    def.name = "mixx 3x Synth";
                    def.instrument = InstrumentKind::threeosc;
                }
                def.name = "mixx 3x Synth";
                const int ch = trackmodes::addInstrumentTrack (s, std::move (def), 0);
                if (ch >= 0)
                {
                    if (s.patterns.empty())
                        s.patterns.push_back (Pattern {});
                    s.patterns[0].name = "Pattern 1";
                    s.patterns[0].colour = 0xffb366ffu;
                    Clip clip;
                    clip.kind = ClipKind::pattern;
                    clip.track = 0;
                    clip.pattern = 0;
                    clip.start = 0;
                    clip.length = ppq * 16;
                    s.playlist.push_back (clip);
                }
            });
        }

        telemetry = std::make_unique<TelemetryTimer> (*engine);

        {
            auto* ready = new juce::DynamicObject();
            ready->setProperty ("event", "ready");
            ready->setProperty ("song", songToJson (engine->getSong()));
            emitJson (ready);
        }

        running.store (true);
        reader = std::thread ([this] {
            std::string line;
            while (running.load() && std::getline (std::cin, line))
            {
                if (line.empty()) continue;
                const auto parsed = juce::JSON::parse (juce::String::fromUTF8 (line.c_str()));
                if (auto* req = parsed.getDynamicObject())
                {
                    const auto id = req->getProperty ("id");
                    const auto method = req->getProperty ("method").toString();
                    const auto params = req->getProperty ("params");
                    juce::MessageManager::callAsync ([this, id, method, params] {
                        if (engine == nullptr) return;
                        auto* resp = new juce::DynamicObject();
                        resp->setProperty ("id", id);
                        resp->setProperty ("result", handleCommand (*engine, windows, method, params));
                        emitJson (resp);
                    });
                }
            }
            running.store (false);
            juce::MessageManager::callAsync ([] {
                if (auto* app = juce::JUCEApplicationBase::getInstance())
                    app->quit();
            });
        });
    }

    void shutdown() override
    {
        running.store (false);
        telemetry.reset();
        windows.closeAll();
        if (engine != nullptr)
        {
            engine->stop();
            engine.reset();
        }
        if (reader.joinable())
            reader.detach();
    }

private:
    std::unique_ptr<AudioEngine> engine;
    std::unique_ptr<TelemetryTimer> telemetry;
    PluginWindowBank windows;
    std::atomic<bool> running { false };
    std::thread reader;
};
} // namespace

START_JUCE_APPLICATION (MixxEngineApp)
