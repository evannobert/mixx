#include "ui/PluginPresetMenu.h"
#include "ui/ExternalDrag.h"
#include "ui/GeneratorPresetMenu.h"
#include "ui/FileChoosers.h"
#include "ui/QuickPick.h"
#include "engine/ExternalDaw.h"
#include "ui/BrowserComponent.h"
#include "ui/VibezAnalytics.h"
#include "ui/VibezLikesSync.h"

#include "core/PluginDbFolder.h"

#include "ui/AudioClipboard.h"
#include "ui/SpeechDialog.h"
#include "ui/StemExtract.h"
#include "ui/UiTrace.h"

#include "core/ChainPresets.h"
#include "core/ControlSurface.h"
#include "core/EffectPresets.h"
#include "core/MixxBanks.h"
#include "core/MixxEffects.h"
#include "core/PresetCycle.h"
#include "core/Speech.h"
#include "core/SynthPresets.h"
#include "engine/ProjectFile.h"
#include "ui/PluginHeader.h"
#include "core/NativeEngines.h"
#include "core/VoltageController.h"
#include "core/LegacyProjImport.h"
#include "core/ProjectContents.h"
#include "core/SearchIndex.h"
#include "core/SearchQuery.h"
#include "core/SearchService.h"
#include "core/SampleFiles.h"
#include "core/SampleSimilarity.h"
#include "engine/SampleLibrary.h"
#include "core/ValueMath.h"
#include "core/Vfx.h"
#include "platform/Paths.h"
#include "platform/CrashGuard.h"
#include "core/FolderWatcher.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#else
 #include <sys/resource.h>
 #include <sys/stat.h>
 #include <unistd.h>
 #if JUCE_LINUX
  #include <sys/syscall.h>
 #endif
#endif

#include <fstream>
#include <mutex>
#include <string_view>
#include "engine/PluginHost.h"
#include "engine/Text.h"
#include "ui/HintBar.h"
#include "ui/I18n.h"
#include "ui/Icons.h"
#include "ui/PlaylistComponent.h"
#include "ui/Theme.h"
#include "ui/ValueControl.h"
#include "ui/WaveformView.h"
#include "ui/AudioEditor.h"
#include "ui/AutomationUi.h"
#include "ui/ChannelRackComponent.h"
#include "ui/MixerComponent.h"
#include "ui/SoundFontEditor.h"
#include "ui/ToolWindow.h"

namespace mixx
{
namespace
{
bool isAudio (const juce::File& f)
{
    return SampleLibrary::isSampleFile (f);
}

bool isProjectZip (const juce::File& f)
{
    if (! f.hasFileExtension ("zip"))
        return false;
    const std::string path = f.getFullPathName().toStdString();
    if (path.empty())
        return false;

    std::int64_t size = 0;
    std::int64_t mtime = 0;
   #if ! JUCE_WINDOWS
    struct stat st {};
    if (::stat (path.c_str(), &st) != 0 || ! S_ISREG (st.st_mode))
        return false;
    size = (std::int64_t) st.st_size;
    // Skip cloud-only dataless placeholder zips (iCloud / Dropbox / Google Drive) so indexing never blocks or downloads
    if (size < 22 || st.st_blocks == 0)
        return false;
   #if JUCE_MAC
    mtime = (std::int64_t) st.st_mtimespec.tv_sec * 1000 + (std::int64_t) (st.st_mtimespec.tv_nsec / 1000000);
   #else
    mtime = (std::int64_t) st.st_mtime * 1000;
   #endif
   #else
    if (! f.existsAsFile())
        return false;
    size = f.getSize();
    if (size < 22)
        return false;
    mtime = f.getLastModificationTime().toMilliseconds();
   #endif

    struct CacheEntry { std::int64_t mtime = 0; std::int64_t size = 0; bool isProject = false; };
    static std::mutex cacheMu;
    static std::map<std::string, CacheEntry> cache;
    {
        std::lock_guard<std::mutex> lk (cacheMu);
        if (const auto it = cache.find (path); it != cache.end() && it->second.mtime == mtime && it->second.size == size)
            return it->second.isProject;
    }

    auto rd16 = [] (const std::uint8_t* p) -> std::uint16_t {
        return (std::uint16_t) ((std::uint16_t) p[0] | ((std::uint16_t) p[1] << 8));
    };
    auto rd32 = [] (const std::uint8_t* p) -> std::uint32_t {
        return (std::uint32_t) p[0] | ((std::uint32_t) p[1] << 8)
             | ((std::uint32_t) p[2] << 16) | ((std::uint32_t) p[3] << 24);
    };
    auto endsWithCI = [] (std::string_view s, std::string_view suf) -> bool {
        if (s.size() < suf.size()) return false;
        const std::size_t off = s.size() - suf.size();
        for (std::size_t i = 0; i < suf.size(); ++i)
            if (std::tolower ((unsigned char) s[off + i]) != std::tolower ((unsigned char) suf[i]))
                return false;
        return true;
    };
    auto containsMacOsMeta = [] (std::string_view s) -> bool {
        // Case-insensitive check for "__macosx/" or "__macosx\"
        constexpr std::string_view needle = "__macosx";
        if (s.size() <= needle.size()) return false;
        for (std::size_t i = 0; i + needle.size() < s.size(); ++i)
        {
            if (i > 0 && s[i - 1] != '/' && s[i - 1] != '\\')
                continue;
            bool match = true;
            for (std::size_t j = 0; j < needle.size(); ++j)
                if (std::tolower ((unsigned char) s[i + j]) != (unsigned char) needle[j]) { match = false; break; }
            if (match && (s[i + needle.size()] == '/' || s[i + needle.size()] == '\\'))
                return true;
        }
        return false;
    };

    bool found = false;
    std::ifstream in (path, std::ios::binary);
    if (in.is_open())
    {
        const std::size_t tailLen = (std::size_t) std::min<std::int64_t> (size, 65557);
        std::vector<std::uint8_t> tail (tailLen);
        in.seekg (size - (std::int64_t) tailLen, std::ios::beg);
        if (in.read (reinterpret_cast<char*> (tail.data()), (std::streamsize) tailLen))
        {
            std::int64_t eocd = -1;
            for (std::int64_t i = (std::int64_t) tailLen - 22; i >= 0; --i)
            {
                if (tail[(std::size_t) i] == 0x50 && tail[(std::size_t) i + 1] == 0x4b
                    && tail[(std::size_t) i + 2] == 0x05 && tail[(std::size_t) i + 3] == 0x06)
                {
                    eocd = i;
                    break;
                }
            }
            if (eocd >= 0)
            {
                const std::uint32_t cdSize = rd32 (tail.data() + eocd + 12);
                const std::uint32_t cdOffset = rd32 (tail.data() + eocd + 16);
                if (cdSize > 0 && cdSize <= 4u * 1024u * 1024u
                    && cdSize != 0xFFFFFFFFu && cdOffset != 0xFFFFFFFFu
                    && (std::uint64_t) cdOffset + (std::uint64_t) cdSize <= (std::uint64_t) size)
                {
                    std::vector<std::uint8_t> cd (cdSize);
                    in.seekg ((std::streamoff) cdOffset, std::ios::beg);
                    if (in.read (reinterpret_cast<char*> (cd.data()), (std::streamsize) cdSize))
                    {
                        std::size_t pos = 0;
                        while (pos + 46 <= cd.size())
                        {
                            if (cd[pos] != 0x50 || cd[pos + 1] != 0x4b || cd[pos + 2] != 0x01 || cd[pos + 3] != 0x02)
                                break;
                            const std::size_t nameLen = rd16 (cd.data() + pos + 28);
                            const std::size_t extraLen = rd16 (cd.data() + pos + 30);
                            const std::size_t commentLen = rd16 (cd.data() + pos + 32);
                            if (pos + 46 + nameLen + extraLen + commentLen > cd.size())
                                break;
                            const std::string_view entryName (reinterpret_cast<const char*> (cd.data() + pos + 46), nameLen);
                            if (! containsMacOsMeta (entryName))
                            {
                                const std::size_t slash = entryName.find_last_of ("/\\");
                                const std::string_view base = (slash == std::string_view::npos) ? entryName : entryName.substr (slash + 1);
                                if (! (base.size() >= 2 && base[0] == '.' && base[1] == '_')
                                    && (endsWithCI (base, ".mixx") || endsWithCI (base, ".flp") || endsWithCI (base, ".als")))
                                {
                                    found = true;
                                    break;
                                }
                            }
                            pos += 46 + nameLen + extraLen + commentLen;
                        }
                    }
                }
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk (cacheMu);
        cache[path] = { mtime, size, found };
    }
    return found;
}

bool isListed (const juce::File& f)
{
    if (f.hasFileExtension ("zip"))
        return isProjectZip (f);
    return f.hasFileExtension ("wav;flac;ogg;mp3;aif;aiff;wv;speech;mid;midi;fsc;mixx;lynx;dawproject;flp;als;flm;fst;gmsynth;mixxtrack;lynxtrack;lynxpreset;fxp;fxb;vstpreset;sf2;sf3;sfz");
}

constexpr int maxResults = 500;
constexpr int maxSimilar = 100; // "Find similar samples" lists the nearest 100

juce::Array<juce::File> childrenOf (const juce::File& folder)
{
   #if JUCE_MAC
    // JUCE's macOS iterator makes an NSURL of every entry to read its hidden flag, and a name NSString rejects
    // throws an Objective-C exception that ends the app (issue #42). readdir has no such step; names that are
    // not valid UTF-8 are skipped, the rest precomposed like JUCE does.
    // The listing itself is search::listFolderNames (JUCE-free, so the core tests run it on odd names).
    juce::Array<juce::File> children;
    for (const auto& name : search::listFolderNames (folder.getFullPathName().toStdString()))
        children.add (folder.getChildFile (juce::String::fromUTF8 (name.data(), (int) name.size()).convertToPrecomposedUnicode()));
    return children;
   #else
    return folder.findChildFiles (juce::File::findFilesAndDirectories, false, "*");
   #endif
}

search::FileSystem diskFileSystem()
{
    search::FileSystem fs;
    fs.separator = juce::File::getSeparatorChar() == '\\' ? '\\' : '/';
    fs.folderTime = [] (const std::string& path) -> std::int64_t {
        const juce::File folder (juce::String::fromUTF8 (path.c_str()));
        return folder.isDirectory() ? folder.getLastModificationTime().toMilliseconds() : -1;
    };
    fs.list = [] (const std::string& path) {
        search::FolderListing listing;
        const juce::File folder (juce::String::fromUTF8 (path.c_str()));
        if (! folder.isDirectory())
            return listing;
        listing.exists = true;
        listing.time = folder.getLastModificationTime().toMilliseconds();
        auto children = childrenOf (folder);
        children.sort();
        for (const auto& c : children)
        {
            if (c.isDirectory())
            {
               #if JUCE_MAC
                // Skip macOS protected media libraries (Apple Music, Photos, TV, iMovie) so the background
                // browser indexer never triggers the Apple Music / Media Library TCC prompt on launch.
                const auto ext = c.getFileExtension().toLowerCase();
                if (ext == ".musiclibrary" || ext == ".photoslibrary" || ext == ".tvlibrary"
                    || ext == ".imovielibrary" || ext == ".photolibrary" || ext == ".migratedphotolibrary"
                    || (c.getFileName().equalsIgnoreCase ("Music")
                        && folder == juce::File::getSpecialLocation (juce::File::userMusicDirectory)))
                    continue;
               #endif
                // junctions and links (Windows' "My Music" inside Documents points back to itself) are not followed
                if (! c.isSymbolicLink())
                    listing.subfolders.push_back (c.getFileName().toStdString());
            }
            else if (isListed (c))
                listing.files.push_back (c.getFileName().toStdString());
        }
        return listing;
    };
    return fs;
}

std::vector<std::string> toPaths (const juce::Array<juce::File>& folders)
{
    std::vector<std::string> paths;
    for (const auto& f : folders)
        paths.push_back (f.getFullPathName().toStdString());
    return paths;
}

void drawHeart (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col, bool filled)
{
    const float outer = juce::jmin (r.getWidth(), r.getHeight()) * 0.5f;
    juce::Path p;
    p.addStar (r.getCentre(), 5, outer * 0.44f, outer, 0.0f);
    g.setColour (col);
    if (filled)
        g.fillPath (p);
    else
        g.strokePath (p, juce::PathStrokeType (1.2f));
}

Icon iconFor (const juce::File& f, bool folder)
{
    if (folder)
        return Icon::folder;
    if (isAudio (f))
        return Icon::audioFile;
    if (f.hasFileExtension ("mid;midi;fsc"))
        return Icon::pianoRoll;
    if (f.hasFileExtension ("mixx;lynx;dawproject;flp;als;flm") || isProjectZip (f))
        return Icon::project;
    if (f.hasFileExtension ("fst;gmsynth;mixxtrack;lynxtrack;sf2;sf3;sfz;lynxpreset;fxp;fxb;vstpreset"))
        return Icon::preset;
    return Icon::file;
}

// The hint for a file or folder row: what the mouse can do with it.
juce::String rowHint (const juce::File& f, bool folder, bool expanded)
{
    if (folder)
        return (expanded ? tr ("Folder: [LMB] close") : tr ("Folder: [LMB] open")) + "  " + tr ("[RMB] menu (collapse all, show in the file manager)");
    if (f.hasFileExtension ("speech"))
        return tr ("Speech preset: [2xLMB] edit speech properties and add as a voice sample");
    if (isAudio (f))
        return tr ("Sample: [LMB] preview  [2xLMB] new channel  drag to the Channel Rack or the Playlist  [Enter] into the selected channel  "
                   "[Shift][Up] / [Shift][Down] swap through the files");
    if (f.hasFileExtension ("fsc"))
        return tr ("Score: drag onto the Piano Roll to load its notes");
    if (f.hasFileExtension ("mid;midi"))
        return tr ("MIDI file: [2xLMB] open it as a project");
    if (f.hasFileExtension ("mixx;lynx;dawproject;flp;als;flm") || isProjectZip (f))
        return tr ("Project: [2xLMB] open it");
    if (f.hasFileExtension ("mixxtrack;lynxtrack") || (f.hasFileExtension ("fst") && f.getFullPathName().containsIgnoreCase ("Mixer presets")))
        return tr ("Mixer preset: [2xLMB] load it onto the selected mixer tracks  drag onto a mixer track (onto the empty mixer space: a new track)");
    if (f.hasFileExtension ("fst"))
        return tr ("Preset: [2xLMB] new channel with it (synth presets)  drag onto a mixer insert: effect preset");
    if (f.hasFileExtension ("lynxpreset") && f.isAChildOf (genpresetui::root()))
        return tr ("Generator preset: [2xLMB] new channel with it");
    if (f.hasFileExtension ("lynxpreset;fxp;fxb;vstpreset"))
        return tr ("Plugin preset: [2xLMB] load it into its plugin (an open plugin window, or the selected channel's plugin)");
    if (f.hasFileExtension ("sfz"))
        return tr ("SFZ instrument: [LMB] preview  [2xLMB] new mixx Soundfont channel (or into the selected one)  drag to the Channel Rack");
    if (f.hasFileExtension ("sf2;sf3;sfz"))
        return tr ("SoundFont: [LMB] preview its first preset  [2xLMB] new mixx Soundfont channel (or into the selected one)  drag to the Channel Rack");
    return {};
}

// A user / channel colour made readable as text and icons on the Browser's dark rows.
juce::Colour readable (juce::Colour c)
{
    return c.withMultipliedSaturation (0.8f).withBrightness (juce::jlimit (0.72f, 0.92f, c.getBrightness() + 0.15f));
}

// The Current project's sections in clean production order.
enum class Category
{
    patterns,
    generators,
    effects,
    samples,
    automation,
    initialized, // mixx's "Initialized controls" (REA round 146)
    history
};

constexpr Category categories[] = { Category::patterns, Category::generators, Category::effects, Category::samples,
                                     Category::automation, Category::initialized, Category::history };

juce::String categoryName (Category c)
{
    switch (c)
    {
        case Category::history: return tr ("History");
        case Category::patterns: return tr ("Patterns");
        case Category::effects: return tr ("Effects");
        case Category::generators: return tr ("Generators");
        case Category::automation: return tr ("Automation");
        case Category::initialized: return tr ("Initialized controls");
        case Category::samples: return tr ("Audio files");
    }
    return {};
}

juce::String categoryHint (Category c)
{
    switch (c)
    {
        case Category::history: return tr ("Undo history of this project: [LMB] go back to that step");
        case Category::patterns: return tr ("Patterns of this project, in their colours");
        case Category::effects: return tr ("Effects in use, with the insert they sit on");
        case Category::generators: return tr ("Generators in use (the Channel Rack's channels), with the insert they play into");
        case Category::automation: return tr ("Automation clips of this project");
        case Category::initialized: return tr ("Initialized controls: to be reset when the song starts (a control's menu > Init song with this position)");
        case Category::samples: return tr ("Audio files used by this project (samples, audio clips), in the colour of the channel that plays them");
    }
    return {};
}

Icon categoryIcon (Category c)
{
    switch (c)
    {
        case Category::history: return Icon::undo;
        case Category::patterns: return Icon::pattern;
        case Category::effects: return Icon::mixer;
        case Category::generators: return Icon::keyboard;
        case Category::automation: return Icon::automate;
        case Category::initialized: return Icon::automate;
        case Category::samples: return Icon::audioFile;
    }
    return Icon::folder;
}

// Each top-level folder has its own colour (FL colours its Browser's folders by kind; mixx uses its own set).
juce::Colour rootColour (int index)
{
    static const juce::Colour colours[] = { juce::Colour (0xff6ea8fe), juce::Colour (0xff3ddc84), juce::Colour (0xffe58fd0),
                                            juce::Colour (0xffb39ddb), juce::Colour (0xffb39ddb), juce::Colour (0xfff5b942),
                                            juce::Colour (0xff4cc9c0), juce::Colour (0xfff2a65a), juce::Colour (0xff9fb7d0) };
    return index >= 0 && index < (int) std::size (colours) ? colours[index] : juce::Colour (0xff8fd18c);
}
} // namespace

namespace
{
// The plugin being dragged from the Plugin database (one drag at a time; message thread).
struct DraggedPlugin
{
    std::function<std::optional<ChannelDef>()> generator;
    std::function<std::optional<EffectSlot>()> effect;
};
DraggedPlugin& draggedPlugin()
{
    static DraggedPlugin d;
    return d;
}
} // namespace

// --- search: the process's search worker ------------------------------------------------------------

// Round 190hd: the indexer process (REA 190hc action 5, parts 2-3, after Live's Indexer: "StartIndex" runs the library
// indexer as a separate process at a low priority and rescans on file-system events). The Browser's index of its
// folders (core/SearchIndex.h) is kept up to date by `mixx --browser-indexer <pid> <roots file>`: a child at the
// lowest priority (Windows: idle class + background mode, so its disk reads are low priority too; elsewhere nice 19
// and, on Linux, the idle I/O class) that walks the folders whose times changed, writes the index file, tells this
// process, and then sleeps on the system's change notifications for those trees (core/FolderWatcher.h) until the
// next change. It never shares a thread, a lock or a frame with the UI; it ends with its parent. This process then
// saves nothing and only takes in what the child wrote (search::Service::setExternalIndexer / reload). A child that
// cannot start or ends: the in-process pass as before.
namespace
{
juce::File indexFile() { return platform::settingsFile ("browser-index.txt"); }
juce::File indexRootsFile() { return platform::settingsFile ("browser-index-roots.txt"); }

std::string loadIndexText()
{
    const auto f = indexFile();
    juce::MemoryBlock data;
    if (! f.existsAsFile() || f.getSize() > 256 * 1024 * 1024 || ! f.loadFileAsData (data))
        return std::string();
    return std::string (static_cast<const char*> (data.getData()), data.getSize());
}

void saveIndexText (const std::string& text)
{
    const auto f = indexFile();
    const auto temp = f.getSiblingFile (f.getFileName() + ".tmp");
    if (temp.replaceWithData (text.data(), text.size()))
        temp.moveFileTo (f);
}

#if JUCE_WINDOWS
juce::String indexerSignalName (juce::int64 parentPid) { return "Local\\mixx-browser-index-" + juce::String (parentPid); }
#endif

juce::int64 thisProcessId()
{
#if JUCE_WINDOWS
    return (juce::int64) GetCurrentProcessId();
#else
    return (juce::int64) getpid();
#endif
}

class IndexerProcess
{
public:
    explicit IndexerProcess (search::Service& s) : service (s) {}
    ~IndexerProcess() { stop(); }

    // starts the child for these folders (once; again when they change); false: it could not start
    bool start (const std::vector<std::string>& folders)
    {
        if (watcher.joinable() && folders == roots && child.isRunning())
            return true;
        stop();
        roots = folders;
        juce::StringArray lines;
        for (const auto& r : roots)
            lines.add (juce::String::fromUTF8 (r.c_str()));
        if (! indexRootsFile().replaceWithText (lines.joinIntoString ("\n") + "\n"))
            return false;
       #if JUCE_WINDOWS
        signal = CreateEventW (nullptr, FALSE, FALSE, indexerSignalName (thisProcessId()).toWideCharPointer());
        if (signal == nullptr)
            return false;
       #endif
        const juce::StringArray args { juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName(), "--browser-indexer",
                                       juce::String (thisProcessId()), indexRootsFile().getFullPathName() };
       #if JUCE_WINDOWS
        const auto started = child.start (args, 0);
       #else
        const auto started = child.start (args, juce::ChildProcess::wantStdOut);
       #endif
        if (! started)
        {
            closeSignal();
            return false;
        }
        service.setExternalIndexer (true);
        stopping = false;
        watcher = std::thread ([this] { watch(); });
        return true;
    }

    void stop()
    {
        stopping = true;
        if (child.isRunning())
            child.kill(); // (our own child; a write it was making is a temporary file, replaced by the next)
       #if JUCE_WINDOWS
        if (signal != nullptr)
            SetEvent (signal);
       #endif
        if (watcher.joinable())
            watcher.join();
        closeSignal();
        service.setExternalIndexer (false);
    }

private:
    // (its own thread) the child's news: the index file was written
    void watch()
    {
        for (;;)
        {
           #if JUCE_WINDOWS
            const auto woken = WaitForSingleObject (signal, 2000) == WAIT_OBJECT_0;
            if (stopping)
                return;
            if (woken)
                service.reload();
            if (child.isRunning())
                continue;
           #else
            char c = 0;
            if (child.readProcessOutput (&c, 1) == 1) // (blocks; one byte at a time: a line is a write)
            {
                if (c == '\n')
                    service.reload();
                continue;
            }
            if (stopping)
                return;
           #endif
            // the child ended on its own (a crash): this process indexes again, as before
            service.setExternalIndexer (false);
            service.refresh (roots);
            return;
        }
    }

    void closeSignal()
    {
       #if JUCE_WINDOWS
        if (signal != nullptr)
            CloseHandle (signal);
        signal = nullptr;
       #endif
    }

    search::Service& service;
    juce::ChildProcess child;
    std::vector<std::string> roots;
    std::atomic<bool> stopping { false };
   #if JUCE_WINDOWS
    HANDLE signal = nullptr;
   #endif
    std::thread watcher;
};

// (the child) the lowest priority for the CPU and the disk
void lowerIndexerPriority()
{
#if JUCE_WINDOWS
    // background mode first (low disk and memory priority), then the idle class (the order: setting background mode
    // left the class at Normal, measured)
    SetPriorityClass (GetCurrentProcess(), PROCESS_MODE_BACKGROUND_BEGIN);
    SetPriorityClass (GetCurrentProcess(), IDLE_PRIORITY_CLASS);
#else
    setpriority (PRIO_PROCESS, 0, 19);
 #if JUCE_LINUX
    syscall (SYS_ioprio_set, 1 /* IOPRIO_WHO_PROCESS */, 0, 3 << 13 /* IOPRIO_CLASS_IDLE */);
 #endif
#endif
}

// (the child) returns when the parent process has ended
void waitForParentEnd (juce::int64 parentPid)
{
#if JUCE_WINDOWS
    if (const auto parent = OpenProcess (SYNCHRONIZE, FALSE, (DWORD) parentPid))
    {
        WaitForSingleObject (parent, INFINITE);
        CloseHandle (parent);
    }
#else
    while (getppid() == (pid_t) parentPid)
        std::this_thread::sleep_for (std::chrono::seconds (2));
#endif
}
} // namespace

int BrowserComponent::runIndexerProcess (const juce::StringArray& args)
{
    const auto i = args.indexOf ("--browser-indexer");
    const auto parentPid = args[i + 1].getLargeIntValue();
    const juce::File rootsFile (args[i + 2].unquoted());
    lowerIndexerPriority();
    std::thread ([parentPid] {
        waitForParentEnd (parentPid);
        crashguard::exitNow (0);
    }).detach();

    std::vector<std::string> roots;
    juce::StringArray lines;
    lines.addLines (rootsFile.loadFileAsString());
    for (const auto& line : lines)
        if (line.isNotEmpty() && juce::File::isAbsolutePath (line) && juce::File (line).isDirectory())
            roots.push_back (line.toStdString());

#if JUCE_WINDOWS
    const auto signal = OpenEventW (EVENT_MODIFY_STATE, FALSE, indexerSignalName (parentPid).toWideCharPointer());
#endif
    search::Service::Callbacks cb;
    cb.load = loadIndexText;
    cb.save = saveIndexText;
    cb.indexChanged = [&] { // (the file is written by then)
#if JUCE_WINDOWS
        if (signal != nullptr)
            SetEvent (signal);
#else
        std::fputs ("changed\n", stdout);
        std::fflush (stdout);
#endif
    };
    search::Service service (diskFileSystem(), std::move (cb));
    if (! roots.empty())
        service.refresh (roots);
    // then a pass after each change in those trees (a copy of a whole library: once it has been quiet for 2 s)
    folderwatch::Options options;
    options.quietMs = 2000;
    options.maxDelayMs = 10000;
    options.pollMs = 30000; // (where there are no notifications: a tree's folder times, every 30 s)
    folderwatch::Watcher watcher (roots, [&service, roots] { service.refresh (roots); }, options);
    for (;;)
        std::this_thread::sleep_for (std::chrono::hours (1)); // (ends with the parent: waitForParentEnd)
}

// The Browser's search index and its worker (core/SearchService.h, round 162): one per process while a Browser exists,
// the index kept in the settings folder between sessions. Its news reach the Browsers through two broadcasters (they
// are thread-safe and coalesce); the worker is joined (never killed) before they go.
struct BrowserComponent::SearchShared
{
    juce::ChangeBroadcaster statusChanged, indexChanged;
    std::unique_ptr<search::Service> service; // (last: goes first)
    std::unique_ptr<IndexerProcess> indexer;  // (round 190hd; before the service)

    ~SearchShared()
    {
        indexer.reset();
        service.reset();
    }

    static juce::File file() { return indexFile(); }

    // the background pass over these folders: by the indexer process where it may run, else here (round 190hd)
    void refreshInBackground (std::vector<std::string> roots)
    {
        if (allowIndexerProcess && juce::SystemStats::getEnvironmentVariable ("MIXX_INDEXER_PROCESS", {}) != "0")
        {
            if (indexer == nullptr)
                indexer = std::make_unique<IndexerProcess> (*service);
            if (indexer->start (roots))
                return;
        }
        service->refresh (std::move (roots));
    }

    static std::shared_ptr<SearchShared> get()
    {
        static std::weak_ptr<SearchShared> current; // (message thread)
        if (auto s = current.lock())
            return s;
        auto s = std::make_shared<SearchShared>();
        search::Service::Callbacks cb;
        cb.load = loadIndexText;
        cb.save = saveIndexText;
        cb.statusChanged = [raw = s.get()] { raw->statusChanged.sendChangeMessage(); };
        cb.indexChanged = [raw = s.get()] { raw->indexChanged.sendChangeMessage(); };
        s->service = std::make_unique<search::Service> (diskFileSystem(), std::move (cb));
        current = s;
        return s;
    }
};

// "Find similar samples" (round 190as): the analysis of the Browser's samples and its worker (core/SampleSimilarity.h),
// one per process while a Browser exists, the index kept in the settings folder between sessions. The worker has the
// lowest priority, rests as long as it works and waits while mixx plays, records or renders.
struct BrowserComponent::SimilarShared
{
    juce::ChangeBroadcaster statusChanged;
    SampleLibrary library;                        // its own readers: nothing goes into the engine's sample cache
    std::unique_ptr<similarity::Service> service; // (last: goes first)
    bool passAsked = false;                       // the background pass was started in this session (message thread)

    ~SimilarShared() { service.reset(); }

    static juce::File file() { return platform::settingsFile ("browser-similar.idx"); }

    static std::shared_ptr<SimilarShared> get (AudioEngine& engine)
    {
        static std::weak_ptr<SimilarShared> current; // (message thread)
        if (auto s = current.lock())
            return s;
        auto s = std::make_shared<SimilarShared>();
        similarity::Service::Callbacks cb;
        cb.fs = diskFileSystem();
        cb.stat = [] (const std::string& path, std::int64_t& size, std::int64_t& time) {
            const juce::File f (juce::String::fromUTF8 (path.c_str()));
            if (! f.existsAsFile())
                return false;
            size = f.getSize();
            time = f.getLastModificationTime().toMilliseconds();
            return true;
        };
        cb.decode = [raw = s.get()] (const std::string& path, double seconds, std::vector<float>& mono, double& rate) {
            return raw->library.readMono (juce::File (juce::String::fromUTF8 (path.c_str())), seconds, mono, rate);
        };
        cb.accepts = [] (const std::string& name) {
            const auto dot = name.find_last_of ('.');
            if (dot == std::string::npos)
                return false;
            const auto extension = name.substr (dot + 1);
            return isSampleExtension (extension) && extension.size() != 6; // (not .speech: it has no audio of its own)
        };
        cb.load = [] {
            const auto f = file();
            juce::MemoryBlock data;
            if (! f.existsAsFile() || f.getSize() > 64 * 1024 * 1024 || ! f.loadFileAsData (data))
                return std::string();
            return std::string (static_cast<const char*> (data.getData()), data.getSize());
        };
        cb.save = [] (const std::string& bytes) {
            const auto f = file();
            const auto temp = f.getSiblingFile (f.getFileName() + ".tmp");
            if (temp.replaceWithData (bytes.data(), bytes.size()))
                temp.moveFileTo (f);
        };
        cb.statusChanged = [raw = s.get()] { raw->statusChanged.sendChangeMessage(); };
        // (the engine outlives every Browser; these are atomics)
        cb.shouldPause = [&engine] { return engine.bounceStillPlaying() || engine.isRecording() || AudioEngine::offlineRendersRunning().load() > 0; };
        s->service = std::make_unique<similarity::Service> (std::move (cb));
        current = s;
        return s;
    }
};

// A click anywhere outside the search box (another panel, the toolbar, the Browser's own list) takes the keyboard
// back from it, so Space plays / stops again (issue #9; FL ends typing in its search field the same way).
namespace
{
std::function<void()>& vibezCreateHandler()
{
    static std::function<void()> fn;
    return fn;
}
std::function<void()>& vibezSignInHandler()
{
    static std::function<void()> fn;
    return fn;
}
bool isVibezFile (const juce::File& file)
{
    return file != juce::File() && file.isAChildOf (vibezlikes::rootFolder());
}
std::map<BrowserComponent*, juce::Component::SafePointer<juce::Component>>& browserHeaderTrailing()
{
    static std::map<BrowserComponent*, juce::Component::SafePointer<juce::Component>> m;
    return m;
}
std::map<BrowserComponent*, juce::Rectangle<int>>& browserLogoRects()
{
    static std::map<BrowserComponent*, juce::Rectangle<int>> m;
    return m;
}

bool requireVibezSignIn (const juce::File& file, BrowserComponent* browser, const juce::String& reason = {})
{
    if (! isVibezFile (file) || vibezapi::loadSession().signedIn)
        return true;
    juce::ignoreUnused (browser);
    ui::postHint ({ reason.isNotEmpty() ? reason : tr ("Sign in to vibez.audio to drag, download, or purchase tracks."), {} }, 4000);
    if (auto& fn = vibezSignInHandler())
        fn();
    return false;
}

void showVibezPurchasePrompt (const juce::File& file, juce::Component* parent = nullptr)
{
    auto* browser = dynamic_cast<BrowserComponent*> (parent);
    if (browser == nullptr && parent != nullptr)
        browser = parent->findParentComponentOfClass<BrowserComponent>();
    if (! requireVibezSignIn (file, browser, tr ("Sign in to vibez.audio to purchase tracks.")))
        return;
    vibezlikes::LicenseInfo info;
    vibezlikes::isFileLocked (file, &info);
    const auto stem = file.getFileNameWithoutExtension();
    const int sep = stem.indexOf (" - ");
    const auto fallbackArtist = sep > 0 ? stem.substring (0, sep).trim() : juce::String();
    const auto fallbackTitle = sep > 0 ? stem.substring (sep + 3).trim() : stem;
    const auto title = info.trackTitle.isNotEmpty() ? info.trackTitle : fallbackTitle;
    const auto artist = info.trackArtist.isNotEmpty() ? info.trackArtist : fallbackArtist;
    const auto url = info.url.isNotEmpty() ? info.url : juce::String ("https://vibez.audio");
   #if MIXX_HAS_MODERN_WEBVIEW
    juce::Component::SafePointer<BrowserComponent> safeBrowser (browser);
    VibezPurchaseWindow::open (url, info.slug, title, artist, [safeBrowser] {
        // Re-sync purchased licenses when the purchase browser closes so newly bought tracks unlock automatically
        vibezlikes::syncAsync ([safeBrowser] {
            if (safeBrowser != nullptr)
                safeBrowser->refreshRoots();
        });
    });
   #else
    juce::ignoreUnused (parent);
    juce::URL (url).launchInDefaultBrowser();
   #endif
}
} // namespace

class BrowserComponent::FocusWatcher final : public juce::MouseListener
{
public:
    explicit FocusWatcher (BrowserComponent& b) : browser (b) { juce::Desktop::getInstance().addGlobalMouseListener (this); }
    ~FocusWatcher() override { juce::Desktop::getInstance().removeGlobalMouseListener (this); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        auto* clicked = e.eventComponent;
        if (! browser.isTypingInSearch() || clicked == nullptr)
            return;
        if (clicked == &browser.searchBox || browser.searchBox.isParentOf (clicked))
            return;
        // a menu (the box's own right-click menu: Paste...) keeps it
        if (clicked->getTopLevelComponent() != browser.getTopLevelComponent() && clicked->getTopLevelComponent()->isAlwaysOnTop()
            && dynamic_cast<juce::ResizableWindow*> (clicked->getTopLevelComponent()) == nullptr)
            return;
        browser.leaveSearchBox();
    }

private:
    BrowserComponent& browser;
};

// --- the tree (and, flat, the search results) ---------------------------------------------------------

class BrowserComponent::FileTree final : public juce::Component,
                                         public ui::HintSource,
                                         public juce::FileDragAndDropTarget
{
public:
    static constexpr int rowHeight = 22;

    FileTree (BrowserComponent& b, bool isFlat) : browser (b), flat (isFlat)
    {
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
    }

    enum class Kind
    {
        fsFolder, // a folder on disk (top-level ones carry their own name and colour)
        file,     // a file on disk
        project,  // "Current project"
        category, // one of its sections
        item,     // something of the project (pattern, sample, generator, effect, automation clip, undo step)
        plugins,  // the Plugin database and its folders (round 142): built-in, FL engines, installed plugins
        plugin,   // one of its plugins (double-click adds it)
        collection // a collection's heading in the STARRED tab (round 190ce): its items are its children
    };

    struct Node
    {
        Kind kind = Kind::file;
        juce::File file;
        juce::Array<juce::File> also; // fsFolder: more folders listed as this one (a merged root and its shared subfolders, round 178a)
        bool folder = false, expanded = false, loaded = false;
        int depth = 0;
        Node* parent = nullptr;
        std::vector<std::unique_ptr<Node>> children;

        juce::String label, detail; // display name (empty: the file's) and the dimmed detail after it
        juce::Colour colour;        // transparent: the default
        Icon icon = Icon::none;     // none: by file type
        Category category = Category::samples;
        projectcontents::Item item; // kind == item (history: item.index = the step)
        bool history = false, missing = false, current = false;
        bool initial = false; // an initialized control (item.index = into Song::initialValues)
        std::function<void()> activate; // kind == plugin: adds it
        // kind == plugin: what it adds (one of them), also when it is dragged (round 162)
        std::function<std::optional<ChannelDef>()> generator;
        std::function<std::optional<EffectSlot>()> effect;
        std::string pluginKey;  // kind == plugin: what a user name is stored under (ui/QuickPick.h, issue #11)
        juce::String original;  // kind == plugin: the name before the user renamed it
        // round 166f (issue #16): kind == plugins — 0 the Effects folder or one of the user's effect folders, 1 the
        // Generators' (-1 the other database folders); userFolder = the user's folder path ("" = Effects / Generators)
        int folderKind = -1;
        std::string userFolder;
        // round 190bj (issue B4): mixx's own groups under Effects / Generators — the format folder of their Installed
        // entries ("mixx", "mixx engines", "VFX"; "" = Installed itself), core/PluginDbFolder.h groupFolder()
        std::string group;
        bool isGroup = false;
        int collection = -1; // kind == collection: which one (0 = Starred)
    };

    // What a row is to the collections (core/BrowserCollections.h): a file's or folder's path, a Plugin database
    // entry's key; empty = a row that can't be in one (the project's items, headings).
    static std::string itemOf (const Node& n)
    {
        if (n.kind == Kind::plugin)
            return n.pluginKey.empty() ? std::string() : collections::pluginItem (n.pluginKey);
        if ((n.kind == Kind::file || n.kind == Kind::fsFolder) && n.file != juce::File())
            return n.file.getFullPathName().toStdString();
        return {};
    }
    std::string selectedItem() const { return juce::isPositiveAndBelow (selected, (int) rows.size()) ? itemOf (*rows[(std::size_t) selected]) : std::string(); }
    const Node* selectedNode() const { return juce::isPositiveAndBelow (selected, (int) rows.size()) ? rows[(std::size_t) selected] : nullptr; }
    juce::String selectedLabel() const
    {
        const auto* n = selectedNode();
        return n == nullptr ? juce::String() : n->label.isNotEmpty() ? n->label : n->file.getFileName();
    }
    static std::unique_ptr<Node> makeCollection (int collection, int itemCount, bool open)
    {
        auto n = std::make_unique<Node>();
        n->kind = Kind::collection;
        n->collection = collection;
        n->folder = n->loaded = true;
        n->expanded = open;
        n->label = BrowserComponent::collectionName (collection);
        n->detail = juce::String (itemCount);
        n->colour = BrowserComponent::collectionColour (collection);
        return n;
    }
    // A Plugin database entry outside the database's tree (a collection's item): the same row, double-click and drag.
    static std::unique_ptr<Node> makePluginItem (BrowserComponent& browser, const std::string& key)
    {
        auto safe = juce::Component::SafePointer<BrowserComponent> (&browser);
        for (int generators = 1; generators >= 0; --generators)
        {
            auto n = std::make_unique<Node>();
            n->kind = Kind::plugin;
            n->pluginKey = key;
            if (generators == 1)
            {
                for (auto& e : quickpick::generatorEntries (browser.engine))
                    if (e.key == key)
                    {
                        n->label = quickpick::shownName (browser.engine, e.key, e.label);
                        n->original = e.label;
                        n->detail = e.detail;
                        n->icon = e.folder == 3 ? Icon::plugin : Icon::keyboard;
                        n->generator = e.make;
                        n->activate = [safe, make = e.make] {
                            if (auto c = make(); c && safe != nullptr && safe->onAddInstrument)
                                safe->onAddInstrument (std::move (*c));
                        };
                        return n;
                    }
            }
            else
                for (auto& e : quickpick::effectEntries (browser.engine))
                    if (e.key == key)
                    {
                        n->label = quickpick::shownName (browser.engine, e.key, e.label);
                        n->original = e.label;
                        n->detail = e.detail;
                        n->icon = e.folder == 3 ? Icon::plugin : Icon::mixer;
                        n->effect = e.make;
                        n->activate = [safe, make = e.make] {
                            if (auto fx = make(); fx && safe != nullptr && safe->onAddEffect)
                                safe->onAddEffect (std::move (*fx));
                        };
                        return n;
                    }
        }
        return nullptr; // (the plugin is not installed any more: the collection leaves it out)
    }

    Node* rootNode() const noexcept { return root.get(); }
    void ensureChildrenLoaded (Node& n) { if (! n.loaded) load (n); }

    // tree mode: the given top-level nodes
    void setTopLevel (std::vector<std::unique_ptr<Node>> nodes)
    {
        std::set<juce::String> openPaths;
        std::function<void (const Node&)> collectOpen = [&] (const Node& n) {
            if (n.expanded && n.kind == Kind::fsFolder && n.file != juce::File())
                openPaths.insert (n.file.getFullPathName());
            for (const auto& c : n.children)
                collectOpen (*c);
        };
        if (root != nullptr)
            collectOpen (*root);

        root = std::make_unique<Node>();
        root->kind = Kind::fsFolder;
        root->folder = root->expanded = root->loaded = true;
        root->depth = -1;
        std::function<void (Node&)> restoreOpen = [&] (Node& n) {
            if (n.kind == Kind::fsFolder && n.file != juce::File() && openPaths.count (n.file.getFullPathName()) > 0)
            {
                n.expanded = true;
                load (n);
                for (auto& c : n.children)
                    restoreOpen (*c);
            }
        };
        for (auto& n : nodes)
        {
            n->parent = root.get();
            n->depth = 0;
            if (n->kind == Kind::collection) // (its items came with it, including auto-sorted category folders)
            {
                std::function<void (Node&, int)> assignLinks = [&] (Node& parent, int d) {
                    for (auto& c : parent.children)
                    {
                        c->parent = &parent;
                        c->depth = d;
                        if (! c->children.empty())
                            assignLinks (*c, d + 1);
                    }
                };
                assignLinks (*n, 1);
            }
            if (n->expanded)
                load (*n);
            restoreOpen (*n);
            root->children.push_back (std::move (n));
        }
        selected = hovered = -1;
        rebuild();
    }

    static std::unique_ptr<Node> makeFolder (const juce::File& folder, const juce::String& label, juce::Colour colour)
    {
        auto n = std::make_unique<Node>();
        n->kind = Kind::fsFolder;
        n->file = folder;
        n->folder = true;
        n->label = label;
        n->colour = colour;
        return n;
    }

    // round 166f (issue #16): the user's folders of one kind (mixx's Plugin database folders) as nodes under `kindNode`,
    // parents before children; the map gives each path's node
    template <typename MakeFolder>
    static std::map<std::string, Node*> userFolderNodes (Node& kindNode, bool instruments, MakeFolder& folder, AudioEngine& engine)
    {
        std::map<std::string, Node*> out;
        for (const auto& path : engine.getPluginHost().databaseFolders().kind (instruments)) // (a std::set: "A" before "A/B")
        {
            const auto parentPath = plugincatalog::parentFolder (path);
            auto* parent = parentPath.empty() ? &kindNode : (out.count (parentPath) ? out[parentPath] : nullptr);
            if (parent == nullptr) continue;
            auto n = folder (parent, juce::String::fromUTF8 (plugincatalog::folderLeaf (path).c_str()), Icon::folder);
            n->folderKind = instruments ? 1 : 0;
            n->userFolder = path;
            n->colour = theme::colour::info;
            out[path] = n.get();
            parent->children.push_back (std::move (n));
        }
        return out;
    }
    static Node* userFolderOf (const std::map<std::string, Node*>& nodes, AudioEngine& engine, bool instruments, const std::string& key)
    {
        const auto& folders = engine.getPluginHost().databaseFolders();
        const auto it = folders.of.find (key);
        if (it == folders.of.end() || ! folders.kind (instruments).count (it->second)) return nullptr;
        const auto n = nodes.find (it->second);
        return n != nodes.end() ? n->second : nullptr;
    }
    // subfolders first, then the plugins, each A-Z
    static void sortFolder (Node& n)
    {
        std::stable_sort (n.children.begin(), n.children.end(), [] (const auto& a, const auto& b) {
            if (a->folder != b->folder) return a->folder;
            return a->label.compareNatural (b->label) < 0;
        });
    }

    // mixx's "Plugin database", interpreted (round 142, issue #5): Generators and Effects, each with mixx's built-in ones,
    // mixx's engines (those the user's FL installation provides) and the installed VST3 / CLAP plugins
    static std::unique_ptr<Node> makePluginDatabase (BrowserComponent& browser, const std::set<juce::String>& open)
    {
        auto folder = [&open] (Node* parent, const juce::String& label, Icon icon) {
            auto n = std::make_unique<Node>();
            n->kind = Kind::plugins;
            n->folder = n->loaded = true;
            n->label = label;
            n->icon = icon;
            n->parent = parent;
            n->depth = parent != nullptr ? parent->depth + 1 : 0;
            n->expanded = open.count ((parent != nullptr && parent->kind == Kind::plugins ? parent->label + "/" : juce::String()) + label) > 0;
            return n;
        };
        auto node = [] (Node& parent, const juce::String& label, const juce::String& detail, Icon icon) -> Node& {
            auto n = std::make_unique<Node>();
            n->kind = Kind::plugin;
            n->label = label;
            n->detail = detail;
            n->icon = icon;
            n->parent = &parent;
            n->depth = parent.depth + 1;
            parent.children.push_back (std::move (n));
            return *parent.children.back();
        };
        quickpick::refreshPluginDatabase (browser.engine); // (the folders as they are on disk now: issue #104)
        auto root = folder (nullptr, tr ("Plugin database"), Icon::plugin);
        root->colour = theme::colour::info;
        auto safe = juce::Component::SafePointer<BrowserComponent> (&browser);
        // a generator / an effect: double-click adds it (to the rack / the selected insert), or drag it there
        auto generatorEntry = [&node, safe] (Node& parent, const juce::String& label, const juce::String& detail, Icon icon,
                                             std::function<std::optional<ChannelDef>()> make) {
            auto& n = node (parent, label, detail, icon);
            n.generator = make;
            n.activate = [safe, make] {
                if (auto c = make(); c && safe != nullptr && safe->onAddInstrument)
                    safe->onAddInstrument (std::move (*c));
            };
        };
        auto effectEntry = [&node, safe] (Node& parent, const juce::String& label, const juce::String& detail, Icon icon,
                                          std::function<std::optional<EffectSlot>()> make) {
            auto& n = node (parent, label, detail, icon);
            n.effect = make;
            n.activate = [safe, make] {
                if (auto fx = make(); fx && safe != nullptr && safe->onAddEffect)
                    safe->onAddEffect (std::move (*fx));
            };
        };
        // the entries (ui/QuickPick.h), each under the name the user gave it (issue #11: mixx's renamed plugins, "1_EQ"),
        // sorted by that name in each folder
        auto& engine = browser.engine;
        auto named = [&engine] (const std::string& key, const juce::String& label) { return quickpick::shownName (engine, key, label); };
        auto byLabel = [] (Node& folderNode) {
            std::stable_sort (folderNode.children.begin(), folderNode.children.end(),
                              [] (const auto& a, const auto& b) { return a->label.compareNatural (b->label) < 0; });
        };

        // Generators (organized cleanly into Synths, Pianos & Keys, Strings & Guitar, Bass, Drums, Samplers, Installed)
        {
            auto gens = folder (root.get(), tr ("Generators"), Icon::keyboard);
            gens->folderKind = 1;
            auto installed = folder (gens.get(), tr ("Installed"), Icon::folder);
            installed->group = "";
            installed->isGroup = true;

            auto genList = quickpick::generatorEntries (engine, false);
            std::vector<plugincatalog::BuiltinPlugin> builtins;
            for (const auto& e : genList)
                if (e.folder != 3)
                {
                    const auto bname = e.key.rfind ("lynx:gen:", 0) == 0 ? e.key.substr (9) : e.label.toStdString();
                    builtins.push_back ({ e.key, bname, true, e.folder == 1 });
                }
            const auto catFolders = plugincatalog::withDefaultCategories (engine.getPluginHost().databaseFolders(), true, builtins);
            std::map<std::string, Node*> catNodes;
            for (const auto& path : catFolders.kind (true))
            {
                const auto parentPath = plugincatalog::parentFolder (path);
                auto* parent = parentPath.empty() ? gens.get() : (catNodes.count (parentPath) ? catNodes[parentPath] : nullptr);
                if (parent == nullptr) continue;
                auto n = folder (parent, juce::String::fromUTF8 (plugincatalog::folderLeaf (path).c_str()), Icon::folder);
                n->folderKind = 1;
                n->userFolder = path;
                n->colour = theme::colour::info;
                catNodes[path] = n.get();
                parent->children.push_back (std::move (n));
            }
            for (auto& e : genList)
            {
                Node* target = nullptr;
                if (const auto it = catFolders.of.find (e.key); it != catFolders.of.end())
                    if (const auto nit = catNodes.find (it->second); nit != catNodes.end())
                        target = nit->second;
                if (target == nullptr)
                    target = (e.folder == 3) ? installed.get() : gens.get();
                generatorEntry (*target, named (e.key, e.label), e.detail, e.folder == 3 ? Icon::plugin : Icon::keyboard, e.make);
                target->children.back()->pluginKey = e.key;
                target->children.back()->original = e.label;
            }
            for (auto& [path, n] : catNodes) sortFolder (*n);
            if (! installed->children.empty())
            {
                byLabel (*installed);
                gens->children.push_back (std::move (installed));
            }
            root->children.push_back (std::move (gens));
        }
        // Effects (organized cleanly by function: EQ, Filter, Dynamics, Delay & Reverb, Distortion, Pitch & Vocal, etc.)
        {
            auto fxs = folder (root.get(), tr ("Effects"), Icon::mixer);
            fxs->folderKind = 0;
            auto installed = folder (fxs.get(), tr ("Installed"), Icon::folder);
            installed->group = "";
            installed->isGroup = true;

            auto fxList = quickpick::effectEntries (engine, false);
            std::vector<plugincatalog::BuiltinPlugin> builtins;
            for (const auto& e : fxList)
                if (e.folder != 3)
                {
                    const auto bname = e.key.rfind ("lynx:fx:", 0) == 0 ? e.key.substr (8) : e.label.toStdString();
                    builtins.push_back ({ e.key, bname, e.flPlugin, e.flPlugin });
                }
            const auto catFolders = plugincatalog::withDefaultCategories (engine.getPluginHost().databaseFolders(), false, builtins);
            std::map<std::string, Node*> catNodes;
            for (const auto& path : catFolders.kind (false))
            {
                const auto parentPath = plugincatalog::parentFolder (path);
                auto* parent = parentPath.empty() ? fxs.get() : (catNodes.count (parentPath) ? catNodes[parentPath] : nullptr);
                if (parent == nullptr) continue;
                auto n = folder (parent, juce::String::fromUTF8 (plugincatalog::folderLeaf (path).c_str()), Icon::folder);
                n->folderKind = 0;
                n->userFolder = path;
                n->colour = theme::colour::info;
                catNodes[path] = n.get();
                parent->children.push_back (std::move (n));
            }
            for (auto& e : fxList)
            {
                Node* target = nullptr;
                if (const auto it = catFolders.of.find (e.key); it != catFolders.of.end())
                    if (const auto nit = catNodes.find (it->second); nit != catNodes.end())
                        target = nit->second;
                if (target == nullptr)
                    target = (e.folder == 3) ? installed.get() : fxs.get();
                effectEntry (*target, named (e.key, e.label), e.detail, e.folder == 3 ? Icon::plugin : Icon::mixer, e.make);
                target->children.back()->pluginKey = e.key;
                target->children.back()->original = e.label;
            }
            for (auto& [path, n] : catNodes) sortFolder (*n);
            if (! installed->children.empty())
            {
                byLabel (*installed);
                fxs->children.push_back (std::move (installed));
            }
            root->children.push_back (std::move (fxs));
        }
        // (the counts, dimmed after each folder; prune all empty category folders so "(0)" clutter stays hidden)
        std::function<int (Node&, bool)> countAndPrune = [&countAndPrune] (Node& n, bool keepEmpty) {
            int total = 0;
            for (auto it = n.children.begin(); it != n.children.end();)
            {
                if ((*it)->kind == Kind::plugin)
                {
                    ++total;
                    ++it;
                }
                else
                {
                    const int sub = countAndPrune (**it, false);
                    if (sub == 0 && ! keepEmpty && (*it)->kind == Kind::plugins)
                        it = n.children.erase (it);
                    else
                    {
                        total += sub;
                        ++it;
                    }
                }
            }
            if (n.kind == Kind::plugins)
                n.detail = juce::String (total);
            return total;
        };
        countAndPrune (*root, true);
        return root;
    }

    static std::unique_ptr<Node> makeProject (bool open)
    {
        auto n = std::make_unique<Node>();
        n->kind = Kind::project;
        n->folder = true;
        n->expanded = open;
        n->label = tr ("Current project");
        n->icon = Icon::project;
        n->colour = theme::colour::accent;
        return n;
    }

    // flat mode: a list of files with their path relative to the folder searched that holds them
    // (`details`: the dimmed text after each name, e.g. how similar the file is; round 190as)
    void setFiles (const juce::Array<juce::File>& files, const juce::Array<juce::File>& newBases, const juce::String& newStatus,
                   const juce::StringArray& details = {})
    {
        bases = newBases;
        status = newStatus;
        flatNodes.clear();
        for (const auto& f : files)
        {
            auto n = std::make_unique<Node>();
            n->file = f;
            n->detail = details[(int) flatNodes.size()];
            flatNodes.push_back (std::move (n));
        }
        selected = hovered = -1;
        rebuild();
    }

    // flat mode: project items (the PROJECT tab's search)
    void setNodes (std::vector<std::unique_ptr<Node>> nodes, const juce::String& newStatus)
    {
        bases.clear();
        status = newStatus;
        flatNodes = std::move (nodes);
        selected = hovered = -1;
        rebuild();
    }

    void setStatus (const juce::String& text)
    {
        status = text;
        repaint();
    }

    // Removes the folders on disk `drop` takes (round 164: the content filter found them empty), keeping what is open
    // and selected. False when nothing went.
    bool pruneFolders (const std::function<bool (const juce::File&)>& drop)
    {
        if (flat || root == nullptr)
            return false;
        auto* keep = juce::isPositiveAndBelow (selected, (int) rows.size()) ? rows[(std::size_t) selected] : nullptr;
        bool removed = false, lostSelection = false;
        std::function<void (Node&)> walk = [&] (Node& n) {
            for (auto it = n.children.begin(); it != n.children.end();)
            {
                auto& c = **it;
                if (c.kind == Kind::fsFolder && drop (c.file) && std::all_of (c.also.begin(), c.also.end(), drop))
                {
                    for (auto* s = keep; s != nullptr; s = s->parent)
                        lostSelection = lostSelection || s == &c;
                    it = n.children.erase (it);
                    removed = true;
                    continue;
                }
                if (c.kind == Kind::fsFolder && c.loaded)
                    walk (c);
                ++it;
            }
        };
        walk (*root);
        if (! removed)
            return false;
        rebuild();
        selected = -1;
        if (! lostSelection)
            for (int i = 0; i < (int) rows.size(); ++i)
                if (rows[(std::size_t) i] == keep)
                    selected = i;
        hovered = -1;
        return true;
    }

    juce::File selectedFile() const
    {
        return juce::isPositiveAndBelow (selected, (int) rows.size()) ? rows[(std::size_t) selected]->file : juce::File();
    }

    // the top-level folder on disk that holds the selection (none: the selection is not a file)
    juce::File selectedRoot() const
    {
        if (! juce::isPositiveAndBelow (selected, (int) rows.size()))
            return {};
        for (auto* n = rows[(std::size_t) selected]; n != nullptr; n = n->parent)
            if (n->kind == Kind::fsFolder && n->depth == 0)
                return n->file;
        return {};
    }

    bool selectedIsFolder() const { return juce::isPositiveAndBelow (selected, (int) rows.size()) && rows[(std::size_t) selected]->folder; }
    int numRows() const { return (int) rows.size(); }
    int getSelectedRow() const { return selected; }

    void select (int row, bool preview)
    {
        row = rows.empty() ? -1 : juce::jlimit (0, (int) rows.size() - 1, row);
        if (row != selected)
        {
            repaintRow (selected);
            selected = row;
            repaintRow (selected);
        }
        scrollToRow (row);
        if (row >= 0)
            browser.fileSelected (rows[(std::size_t) row]->file, preview && ! rows[(std::size_t) row]->folder);
    }

    // Left / Right: close the selected folder (or go to its parent) / open it
    void openSelected (bool open)
    {
        if (! juce::isPositiveAndBelow (selected, (int) rows.size()))
            return;
        auto* n = rows[(std::size_t) selected];

        if (n->folder && n->expanded != open)
        {
            toggle (*n);
            return;
        }

        if (! open && n->parent != nullptr && n->parent != root.get())
            for (int i = 0; i < (int) rows.size(); ++i)
                if (rows[(std::size_t) i] == n->parent)
                {
                    select (i, false);
                    return;
                }
    }

    void collapseAll()
    {
        if (root == nullptr)
            return;
        std::function<void (Node&)> close = [&close] (Node& n) {
            for (auto& c : n.children)
            {
                c->expanded = false;
                close (*c);
            }
        };
        close (*root);
        selected = hovered = -1;
        rebuild();
    }

    void expandAll (Node& n)
    {
        n.expanded = true;
        load (n);
        if (n.kind == Kind::project || n.kind == Kind::category)
            for (auto& c : n.children)
                if (c->folder && c->kind != Kind::fsFolder)
                    expandAll (*c);
        rebuild();
    }

    // mixx's folder "Expand all": the folder and its sub-folders open (on disk: down to `depth` levels, so a big
    // library is not scanned at once)
    // --snapshot: opens the top-level folder `f` and its sub-folders (round 164)
    void expandTop (const juce::File& f, int depth)
    {
        if (root != nullptr)
            for (auto& c : root->children)
                if (c->kind == Kind::fsFolder && c->file == f)
                    expandFolder (*c, depth);
    }

    // Opens the folders down to `file` (a file or folder under one of the top-level folders) and returns its row, or
    // -1 when no folder shown here holds it (round 190ce: hot-swap shows the linked sample, "Show in its folder").
    int revealFile (const juce::File& file)
    {
        if (root == nullptr || flat)
            return -1;
        for (auto& top : root->children)
        {
            if (top->kind != Kind::fsFolder)
                continue;
            juce::Array<juce::File> bases { top->file };
            bases.addArray (top->also);
            const auto holds = [&file] (const juce::File& folder) { return folder.isDirectory() && (file == folder || file.isAChildOf (folder)); };
            if (std::none_of (bases.begin(), bases.end(), holds))
                continue;
            auto* node = top.get();
            for (int guard = 0; guard < 64 && node != nullptr; ++guard)
            {
                node->expanded = true;
                load (*node);
                Node* next = nullptr;
                for (auto& c : node->children)
                    if (c->file == file)
                    {
                        rebuild();
                        return rowOfFile (file);
                    }
                    else if (c->folder && file.isAChildOf (c->file))
                        next = c.get();
                node = next;
            }
            rebuild();
        }
        return -1;
    }

    void expandFolder (Node& n, int depth)
    {
        n.expanded = true;
        load (n);
        if (depth > 1)
            for (auto& c : n.children)
                if (c->folder)
                    expandFolder (*c, depth - 1);
        rebuild();
    }

    void rebuild()
    {
        rows.clear();

        if (flat)
            for (auto& n : flatNodes)
                rows.push_back (n.get());
        else if (root != nullptr)
            addRows (*root);

        updateSize();
        repaint();
    }

    void updateSize()
    {
        if (auto* parent = getParentComponent())
        {
            const auto width = parent->getWidth();
            const auto viewHeight = parent->getParentComponent() != nullptr ? parent->getParentComponent()->getHeight() : parent->getHeight();
            setSize (width, juce::jmax (viewHeight, (int) rows.size() * rowHeight));
        }
    }

    // The project changed: the open sections are listed again (only those whose items changed), keeping what is
    // open and selected.
    void refreshProject()
    {
        if (root == nullptr)
            return;

        bool changed = false;
        const auto key = selectionKey();
        std::function<void (Node&)> visit = [&] (Node& n) {
            if (n.kind == Kind::category)
            {
                Node fresh;
                fresh.kind = Kind::category;
                fresh.category = n.category;
                fresh.depth = n.depth;
                listCategory (fresh, browser.engine.getSong(), &browser.engine, ! n.loaded, browser.projectFile);
                if (n.detail != fresh.detail)
                {
                    n.detail = fresh.detail;
                    changed = true;
                }
                if (! n.loaded)
                    return;
                if (signature (fresh) != signature (n))
                {
                    n.children = std::move (fresh.children);
                    for (auto& c : n.children)
                        c->parent = &n;
                    changed = true;
                }
                else
                    for (std::size_t i = 0; i < n.children.size(); ++i) // the same items: only the "current" marks
                        n.children[i]->current = fresh.children[i]->current;
                return;
            }
            for (auto& c : n.children)
                if (c->kind == Kind::project || c->kind == Kind::category)
                    visit (*c);
        };
        visit (*root);
        pendingKey = key;

        if (changed)
        {
            rebuild();
            restoreSelection (pendingKey);
        }
        else
            repaint();
    }

    void paint (juce::Graphics& g) override
    {
        using namespace theme::colour;
        g.fillAll (bg2);
        const auto clip = g.getClipBounds();
        const auto first = juce::jmax (0, clip.getY() / rowHeight), last = juce::jmin ((int) rows.size() - 1, clip.getBottom() / rowHeight);
        const auto previewing = browser.isPreviewPlaying() ? browser.previewedFile : juce::File();

        for (int i = first; i <= last; ++i)
        {
            const auto& n = *rows[(std::size_t) i];
            auto r = juce::Rectangle<int> (0, i * rowHeight, getWidth(), rowHeight);

            // an open project section sits on a slightly raised band (FL draws its open folders on a band)
            if ((n.kind == Kind::project || n.kind == Kind::category) && n.expanded)
            {
                g.setColour (bg3);
                g.fillRect (r);
            }

            if (i == selected)
            {
                g.setColour (accentMuted);
                g.fillRect (r);
                g.setColour (accent);
                g.fillRect (r.withWidth (2));
            }
            else if (i == hovered)
            {
                g.setColour (bg4);
                g.fillRect (r);
            }

            const auto indent = flat ? 6 : 6 + n.depth * 14;
            auto x = (float) indent;

            if (n.folder) // a chevron: right when closed, down when open
            {
                juce::Path p;
                const auto c = juce::Point<float> (x + 5.0f, (float) r.getCentreY());
                if (n.expanded)
                    p.addTriangle (c.x - 3.5f, c.y - 2.0f, c.x + 3.5f, c.y - 2.0f, c.x, c.y + 2.5f);
                else
                    p.addTriangle (c.x - 2.0f, c.y - 3.5f, c.x - 2.0f, c.y + 3.5f, c.x + 2.5f, c.y);
                g.setColour (i == hovered || i == selected ? textPrimary : textSecondary);
                g.fillPath (p);
            }
            if (! flat || n.kind != Kind::item)
                x += 12.0f;

            const auto playing = ! n.folder && n.file != juce::File() && n.file == previewing;
            const auto hasColour = ! n.colour.isTransparent();
            auto iconColour = playing ? accent : hasColour ? readable (n.colour) : n.folder ? warning.withAlpha (0.85f) : textSecondary;
            if (n.missing)
                iconColour = meterClip;
            const auto icon = n.icon != Icon::none ? n.icon : iconFor (n.file, n.folder);
            if (n.kind == Kind::collection) // a collection's heading: heart for Liked (0), colour square for others
            {
                if (n.collection == 0)
                    drawHeart (g, juce::Rectangle<float> (x + 2.0f, (float) r.getY() + 5.0f, 12.0f, 12.0f), n.colour, true);
                else
                {
                    g.setColour (n.colour);
                    g.fillRect (juce::Rectangle<float> (x + 3.0f, (float) r.getY() + 6.0f, 10.0f, 10.0f));
                }
            }
            else
                icons::draw (g, icon, juce::Rectangle<float> (x, (float) r.getY() + 3.0f, 16.0f, 16.0f), iconColour);
            x += 21.0f;

            auto text = r.withLeft ((int) x).withTrimmedRight (6);

            // Star button for Favourites (collection 0) + colour squares for other collections at the right edge
            if (const auto item = itemOf (n); ! item.empty())
            {
                const auto bits = BrowserComponent::collectionStore().mask (item);
                const bool hostFav = n.kind == Kind::plugin && ! n.pluginKey.empty()
                                     && browser.engine.getPluginHost().favourites().count (n.pluginKey) > 0;
                const bool liked = (bits & 1u) != 0 || hostFav;
                if (liked || i == hovered || n.kind == Kind::plugin)
                {
                    const auto hr = text.removeFromRight (16).withSizeKeepingCentre (11, 11).toFloat();
                    drawHeart (g, hr, liked ? juce::Colour (0xfffbbf24) : textDisabled.withAlpha (0.75f), liked);
                    text.removeFromRight (2);
                }
                if ((bits & ~1u) != 0)
                {
                    for (int c = collections::count - 1; c >= 1; --c)
                        if ((bits >> c & 1) != 0)
                        {
                            const auto chip = text.removeFromRight (9).withSizeKeepingCentre (7, 7);
                            g.setColour (BrowserComponent::collectionColour (c));
                            g.fillRect (chip.toFloat());
                        }
                    text.removeFromRight (3);
                }
            }

            const auto flatDetail = flat && n.kind == Kind::file && n.detail.isNotEmpty(); // "87%" of a similar sample
            if (flat && n.kind == Kind::file) // the folder it lives in, on the right (similar samples: how similar)
            {
                const auto where = flatDetail ? n.detail : n.file.getParentDirectory().getRelativePathFrom (baseOf (n.file));
                g.setFont (theme::font (theme::type::caption));
                g.setColour (textDisabled);
                const auto w = juce::jmin (text.getWidth() / 2, juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), where) + 4);
                g.drawText (where, text.removeFromRight (w), juce::Justification::centredRight, true);
            }

            const auto name = n.label.isNotEmpty() ? n.label
                              : n.folder || ! isAudio (n.file) ? n.file.getFileName()
                                                               : n.file.getFileNameWithoutExtension();
            const auto bold = (n.folder && n.expanded) || n.current || n.kind == Kind::project;
            const juce::Font font (theme::font (theme::type::body, bold));
            g.setFont (font);

            auto nameColour = playing ? accentHover : n.folder || i == hovered || i == selected ? textPrimary : textPrimary.withAlpha (0.86f);
            if (n.kind == Kind::item && hasColour && n.item.kind == projectcontents::Kind::pattern)
                nameColour = readable (n.colour); // FL writes the patterns in their colours
            if (n.missing)
                nameColour = meterClip.withAlpha (0.9f);
            if (n.kind == Kind::item && n.history && ! n.current && n.item.index > browser.engine.getHistoryPosition())
                nameColour = textDisabled; // undone steps (redo)
            g.setColour (nameColour);

            const auto nameWidth = juce::GlyphArrangement::getStringWidthInt (font, name);
            g.drawText (name, text, juce::Justification::centredLeft, true);

            // the detail after the name, dimmed: "(insert)", "3x", "missing", a section's count
            if (n.detail.isNotEmpty() && ! flatDetail && nameWidth + 12 < text.getWidth())
            {
                g.setFont (theme::font (theme::type::small));
                g.setColour (n.missing ? meterClip.withAlpha (0.7f) : textDisabled);
                const auto shown = n.kind == Kind::category || n.kind == Kind::project ? n.detail : "(" + n.detail + ")";
                if (n.kind == Kind::category) // the count on the right
                    g.drawText (shown, text, juce::Justification::centredRight, true);
                else
                    g.drawText (shown, text.withTrimmedLeft (nameWidth + 6), juce::Justification::centredLeft, true);
            }
        }

        if (juce::isPositiveAndBelow (dropRow, (int) rows.size())) // files from the system would go here
        {
            g.setColour (accent);
            g.drawRect (juce::Rectangle<int> (0, dropRow * rowHeight, getWidth(), rowHeight), 2);
        }

        if (rows.empty() && status.isNotEmpty())
        {
            g.setColour (textDisabled);
            g.setFont (theme::font (theme::type::small));
            g.drawFittedText (status, getLocalBounds().reduced (10).withHeight (60), juce::Justification::centredTop, 3);
        }
    }

    int rowAt (int y) const
    {
        const auto row = y / rowHeight;
        return y >= 0 && row < (int) rows.size() ? row : -1;
    }

    // --- files dragged in from the system (issue #12): copied into the folder under the mouse ----------------------
    // The folder row a drop at y lands in: a folder on disk, or a file's own folder; -1 = nowhere to copy to.
    int dropFolderRow (int y) const
    {
        auto row = rowAt (y);
        if (row < 0)
            return -1;
        const Node* n = rows[(std::size_t) row];
        if (n->kind == Kind::file)
            n = n->parent;
        if (n == nullptr || n->kind != Kind::fsFolder || ! n->file.isDirectory())
            return -1;
        const auto it = std::find (rows.begin(), rows.end(), n);
        return it != rows.end() ? (int) (it - rows.begin()) : -1;
    }

    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        // the files the Browser lists (samples, MIDI, projects, presets): an other file would not show in the folder
        return ! flat && std::any_of (files.begin(), files.end(), [] (const juce::String& f) {
            const juce::File file (f);
            return file.existsAsFile() && isListed (file);
        });
    }

    void fileDragMove (const juce::StringArray&, int, int y) override
    {
        if (const auto row = dropFolderRow (y); row != dropRow)
        {
            dropRow = row;
            repaint();
        }
    }

    void fileDragExit (const juce::StringArray&) override
    {
        dropRow = -1;
        repaint();
    }

    void filesDropped (const juce::StringArray& files, int, int y) override
    {
        dropRow = -1;
        repaint();
        const auto row = dropFolderRow (y);
        if (row < 0)
        {
            browser.showNote (tr ("Drop the files on a folder to copy them there"));
            return;
        }
        auto* folderNode = rows[(std::size_t) row];
        const auto folder = folderNode->file;
        int copied = 0;
        juce::File first;
        for (const auto& path : files)
        {
            const juce::File source (path);
            if (! source.existsAsFile() || ! isListed (source) || source.getParentDirectory() == folder)
                continue;
            // never over a file that is there: "Kick (2).wav"
            auto target = folder.getChildFile (source.getFileName());
            if (target.exists())
                target = folder.getNonexistentChildFile (source.getFileNameWithoutExtension(), source.getFileExtension(), true);
            if (source.copyFileTo (target))
            {
                ++copied;
                if (first == juce::File())
                    first = target;
            }
        }
        if (copied == 0)
        {
            browser.showNote (tr ("Nothing was copied to {0}", { folder.getFileName() }));
            return;
        }
        // the folder lists again, open, with the first copy selected
        folderNode->children.clear();
        folderNode->loaded = false;
        folderNode->expanded = true;
        load (*folderNode);
        rebuild();
        for (int i = 0; i < (int) rows.size(); ++i)
            if (rows[(std::size_t) i]->file == first)
            {
                select (i, false);
                break;
            }
        browser.showNote (copied == 1 ? tr ("Copied 1 file to {0}", { folder.getFileName() })
                                      : tr ("Copied {0} files to {1}", { juce::String (copied), folder.getFileName() }));
    }

    void mouseMove (const juce::MouseEvent& e) override { setHovered (rowAt (e.y)); }
    void mouseExit (const juce::MouseEvent&) override { setHovered (-1); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragStarted = false;
        const auto row = rowAt (e.y);
        pressedRow = row;

        if (row < 0)
            return;

        auto& n = *rows[(std::size_t) row];

        if (e.mods.isPopupMenu())
        {
            select (row, false);
            showMenu (n);
            return;
        }

        // One-click heart toggle at the right edge of any file / folder / plugin row
        if (e.x >= getWidth() - 24 && e.getNumberOfClicks() == 1)
        {
            if (const auto item = itemOf (n); ! item.empty())
            {
                const bool isPlugin = n.kind == Kind::plugin && ! n.pluginKey.empty();
                const std::string key = isPlugin ? n.pluginKey : std::string();
                const bool hostFav = isPlugin && browser.engine.getPluginHost().favourites().count (key) > 0;
                const bool wasLiked = (BrowserComponent::collectionStore().mask (item) & 1u) != 0 || hostFav;
                if (isPlugin)
                    browser.engine.getPluginHost().setFavourite (key, ! wasLiked);
                browser.setInCollection (item, 0, ! wasLiked);
                repaint();
                return;
            }
        }

        if (n.folder)
        {
            select (row, false);
            if (e.getNumberOfClicks() == 1) // a click opens / closes it (the second click of a double click does not undo it)
                toggle (n);
            return;
        }

        if (n.kind == Kind::item)
        {
            select (row, n.item.kind == projectcontents::Kind::sample && ! n.missing);
            itemClicked (n);
            return;
        }
        if (n.kind == Kind::plugin)
        {
            select (row, false);
            return;
        }

        // a click previews, even when the file is already selected (click again: hear it again)
        select (row, true);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragStarted || e.getDistanceFromDragStart() < 5 || ! juce::isPositiveAndBelow (pressedRow, (int) rows.size()))
            return;

        const auto& n = *rows[(std::size_t) pressedRow];
        auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this);

        if (n.folder || container == nullptr)
            return;

        if (n.kind == Kind::plugin && (n.generator || n.effect)) // a plugin onto the Channel Rack / the Mixer (round 162)
        {
            dragStarted = true;
            draggedPlugin() = { n.generator, n.effect };
            container->startDragging (juce::String (n.generator ? generatorDragDescription : effectDragDescription) + "|" + n.label, this,
                                      juce::ScaledImage (dragImage (n)), true);
            return;
        }

        if (n.kind == Kind::item && n.item.kind == projectcontents::Kind::pattern) // a pattern onto the Playlist
        {
            dragStarted = true;
            container->startDragging (juce::String (patternDragDescription) + "|" + juce::String (n.item.index), this,
                                      juce::ScaledImage (dragImage (n)), true);
            return;
        }

        if (n.file.existsAsFile())
        {
            dragStarted = true;
            if (! requireVibezSignIn (n.file, &browser))
                return;
            if (vibezlikes::isFileLocked (n.file))
            {
                showVibezPurchasePrompt (n.file, &browser);
                return;
            }
            container->startDragging (juce::String (dragDescription) + "|" + n.file.getFullPathName(), this, juce::ScaledImage (dragImage (n)),
                                      true);
        }
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const auto row = rowAt (e.y);

        if (row < 0 || rows[(std::size_t) row]->folder || ! e.mods.isLeftButtonDown())
            return;

        const auto& n = *rows[(std::size_t) row];
        if (browser.isHotSwapping() && (n.kind == Kind::plugin || n.kind == Kind::file)) // round 190ce: it replaces the linked device
        {
            select (row, false);
            browser.hotSwapLoadSelected();
            return;
        }
        if (n.kind == Kind::plugin)
        {
            if (n.activate)
                n.activate();
            return;
        }
        if (n.kind != Kind::item)
        {
            browser.openFile (n.file);
            return;
        }

        const auto& item = n.item;
        switch (item.kind)
        {
            case projectcontents::Kind::pattern:
                if (browser.onOpenPattern)
                    browser.onOpenPattern (item.index);
                break;
            case projectcontents::Kind::sample:
                if (! n.missing)
                    browser.openFile (n.file);
                break;
            case projectcontents::Kind::generator:
                if (browser.onOpenChannel)
                    browser.onOpenChannel (item.index);
                break;
            case projectcontents::Kind::effect:
                if (browser.onOpenEffect)
                    browser.onOpenEffect (item.index, item.slot);
                break;
            case projectcontents::Kind::automation:
                if (! n.history && ! n.initial && browser.onOpenAutomation)
                    browser.onOpenAutomation (item.index);
                break;
        }
    }

    ui::Hint hintAt (juce::Point<int> p) override
    {
        ui::Hint h;
        const auto row = rowAt (p.y);

        if (row < 0)
        {
            h.text = flat ? tr ("Search results: files in the current folder and below that match") : tr ("Browser: [LMB] open a folder or preview a sample");
            return h;
        }

        const auto& n = *rows[(std::size_t) row];
        h.hasMenu = true;

        switch (n.kind)
        {
            case Kind::project:
                h.text = tr ("Current project: what this project uses (patterns, effects, generators, automation, audio files)  [LMB] open  [RMB] expand / collapse all");
                return h;
            case Kind::category:
                h.text = categoryHint (n.category) + "  " + (n.expanded ? tr ("[LMB] close") : tr ("[LMB] open"));
                h.value = n.detail;
                return h;
            case Kind::fsFolder:
                if (n.depth == 0 || (n.parent != nullptr && n.parent->kind == Kind::project))
                {
                    h.text = n.label + ": " + n.file.getFullPathName() + "  " + (n.expanded ? tr ("[LMB] close") : tr ("[LMB] open")) + "  " + tr ("[RMB] menu");
                    return h;
                }
                break;
            case Kind::item:
                return itemHint (n);
            case Kind::plugins:
                h.text = tr ("Plugin database: mixx's built-in generators and effects, mixx engines and the installed plugins") + "  "
                         + (n.expanded ? tr ("[LMB] close") : tr ("[LMB] open"));
                h.value = n.detail;
                return h;
            case Kind::plugin:
                h.text = n.label + " (" + n.detail + ")  "
                         + (n.generator ? tr ("[double-click] add it as a new channel, or drag it onto the Channel Rack")
                                        : tr ("[double-click] add it to the selected insert, or drag it onto a mixer insert or an effect slot"));
                h.hasMenu = true;
                return h;
            case Kind::collection:
                h.text = tr ("Collection: the items you put in it (right-click an item > Collections, or the keys 1-7 on a selected row)") + "  "
                         + (n.expanded ? tr ("[LMB] close") : tr ("[LMB] open")) + "  " + tr ("[RMB] menu");
                h.value = n.detail;
                return h;
            case Kind::file:
                break;
        }

        h.text = rowHint (n.file, n.folder, n.expanded);
        h.value = n.folder ? juce::String() : n.file.getFileExtension().substring (1).toUpperCase();
        return h;
    }

    // for snapshots: the first audio file under the first folders on disk (opening them)
    int firstAudioRow()
    {
        for (int pass = 0; pass < 3; ++pass)
        {
            for (int i = 0; i < (int) rows.size(); ++i)
                if (rows[(std::size_t) i]->kind == Kind::file && isAudio (rows[(std::size_t) i]->file))
                    return i;

            for (auto* n : rows)
                if (n->kind == Kind::fsFolder && ! n->expanded)
                {
                    toggle (*n);
                    break;
                }
        }
        return -1;
    }

    // the first row labelled `label`, or -1
    int rowOfFile (const juce::File& file) const
    {
        for (int i = 0; i < (int) rows.size(); ++i)
            if (rows[(std::size_t) i]->file == file)
                return i;
        return -1;
    }

    int rowLabelled (const juce::String& label) const
    {
        for (int i = 0; i < (int) rows.size(); ++i)
            if (rows[(std::size_t) i]->label == label)
                return i;
        return -1;
    }

    // for snapshots: opens these project sections; returns the first row of a sample item
    int openProjectSections (std::initializer_list<Category> open)
    {
        for (auto* n : std::vector<Node*> (rows))
            if (n->kind == Kind::category && std::find (open.begin(), open.end(), n->category) != open.end() && ! n->expanded)
            {
                n->expanded = true;
                load (*n);
            }
        rebuild();
        for (int i = 0; i < (int) rows.size(); ++i)
            if (rows[(std::size_t) i]->kind == Kind::item && rows[(std::size_t) i]->item.kind == projectcontents::Kind::sample)
                return i;
        return -1;
    }

    void setHovered (int row)
    {
        if (row != hovered)
        {
            repaintRow (hovered);
            hovered = row;
            repaintRow (hovered);
        }
    }

    // flat mode, PROJECT tab search: every project item whose name matches
    static std::vector<std::unique_ptr<Node>> projectMatches (const Song& song, const juce::String& query)
    {
        const auto parsed = search::parse (query.toStdString());
        std::vector<std::unique_ptr<Node>> found;
        for (auto c : categories)
        {
            if (c == Category::history)
                continue;
            Node section;
            section.kind = Kind::category;
            section.category = c;
            listCategory (section, song, {});
            for (auto& child : section.children)
                if (search::matches (parsed, child->label.toStdString()))
                {
                    child->parent = nullptr;
                    found.push_back (std::move (child));
                }
        }
        return found;
    }

private:
    juce::File baseOf (const juce::File& f) const
    {
        for (const auto& b : bases)
            if (f.isAChildOf (b))
                return b;
        return f.getParentDirectory();
    }

    void load (Node& n)
    {
        if (n.loaded)
            return;
        n.loaded = true;

        if (n.kind == Kind::project)
        {
            const auto& song = browser.engine.getSong();
            for (auto c : categories)
            {
                auto child = std::make_unique<Node>();
                child->kind = Kind::category;
                child->folder = true;
                child->category = c;
                child->label = categoryName (c);
                child->icon = categoryIcon (c);
                child->depth = n.depth + 1;
                child->parent = &n;
                listCategory (*child, song, &browser.engine, true, browser.projectFile); // the counts show while closed
                const int itemCount = (int) child->children.size();
                child->children.clear();
                // Hide empty Automation / Initialized controls sections so "(0)" clutter stays out of the way
                if (itemCount == 0 && (c == Category::automation || c == Category::initialized))
                    continue;
                n.children.push_back (std::move (child));
            }
            // Only show "Project folder" if it has subfolders or extra files not already listed under Audio files
            if (browser.projectFile.existsAsFile())
            {
                const auto projDir = browser.projectFile.getParentDirectory();
                std::set<juce::String> sampleNames;
                for (const auto& item : projectcontents::samples (song))
                {
                    const auto p = juce::String::fromUTF8 (item.path.c_str()).replaceCharacter ('\\', '/');
                    sampleNames.insert (p.fromLastOccurrenceOf ("/", false, false).toLowerCase());
                }
                bool hasExtra = false;
                for (const auto& f : childrenOf (projDir))
                {
                    if (f.isHidden() || f.getFileName().startsWithChar ('.'))
                        continue;
                    if (f.isDirectory()) { hasExtra = true; break; }
                    if (f == browser.projectFile) continue;
                    if (isListed (f) && sampleNames.count (f.getFileName().toLowerCase()) == 0)
                    {
                        hasExtra = true;
                        break;
                    }
                }
                if (hasExtra)
                {
                    auto folder = makeFolder (projDir, tr ("Project folder"), juce::Colour());
                    folder->icon = Icon::folder;
                    folder->depth = n.depth + 1;
                    folder->parent = &n;
                    n.children.push_back (std::move (folder));
                }
            }
            return;
        }

        if (n.kind == Kind::category)
        {
            loadCategory (n);
            return;
        }

        auto list = [] (const juce::File& folder, juce::Array<juce::File>& folders, juce::Array<juce::File>& files) {
           #if JUCE_MAC
            // not JUCE's iterator on macOS: one name NSString rejects would end the app as the folder opens (issue #42)
            for (const auto& c : childrenOf (folder))
                (c.isDirectory() ? folders : files).add (c);
           #else
            folders = folder.findChildFiles (juce::File::findDirectories, false, "*", juce::File::FollowSymlinks::noCycles);
            files = folder.findChildFiles (juce::File::findFiles, false, "*", juce::File::FollowSymlinks::noCycles);
           #endif
        };
        juce::Array<juce::File> folders, files;
        std::map<juce::String, juce::Array<juce::File>> alsoOf; // a merged subfolder's other copies (by its path)
        if (n.also.isEmpty())
            list (n.file, folders, files);
        else
        {
            // a merged root (mixx's Scores, Mixer presets): the union of its folders, the first one's entry on a clash
            juce::Array<juce::File> sources { n.file };
            sources.addArray (n.also);
            std::vector<juce::Array<juce::File>> srcFolders (sources.size()), srcFiles (sources.size());
            std::vector<browserview::Listing> listings (sources.size());
            for (int i = 0; i < sources.size(); ++i)
            {
                list (sources[i], srcFolders[(std::size_t) i], srcFiles[(std::size_t) i]);
                for (const auto& f : srcFolders[(std::size_t) i])
                    listings[(std::size_t) i].folders.push_back (f.getFileName().toStdString());
                for (const auto& f : srcFiles[(std::size_t) i])
                    listings[(std::size_t) i].files.push_back (f.getFileName().toStdString());
            }
            auto find = [] (const juce::Array<juce::File>& in, const std::string& name) {
                for (const auto& f : in)
                    if (f.getFileName().equalsIgnoreCase (juce::String (name)))
                        return f;
                return juce::File();
            };
            const auto merged = browserview::mergeListings (listings);
            for (const auto& e : merged.folders)
            {
                const auto f = find (srcFolders[(std::size_t) e.from], e.name);
                folders.add (f);
                for (const auto a : e.also)
                    alsoOf[f.getFullPathName()].add (find (srcFolders[(std::size_t) a], e.name));
            }
            for (const auto& e : merged.files)
                files.add (find (srcFiles[(std::size_t) e.from], e.name));
        }
        auto byName = [] (const juce::File& a, const juce::File& b) { return a.getFileName().compareNatural (b.getFileName()) < 0; };
        std::sort (folders.begin(), folders.end(), byName);
        std::sort (files.begin(), files.end(), byName);

        for (const auto& f : folders)
        {
            if (f.isHidden() || f.getFileName().startsWithChar ('.'))
                continue;
            const auto also = alsoOf.count (f.getFullPathName()) ? alsoOf[f.getFullPathName()] : juce::Array<juce::File>();
            if (browser.filterHides (f) && std::all_of (also.begin(), also.end(), [this] (const juce::File& a) { return browser.filterHides (a); }))
                continue; // nothing in it is listed under the content filter (round 164)
            auto c = std::make_unique<Node>();
            c->kind = Kind::fsFolder;
            c->file = f;
            c->also = also;
            c->folder = true;
            c->depth = n.depth + 1;
            c->parent = &n;
            n.children.push_back (std::move (c));
        }

        for (const auto& f : files)
            if (browser.lists (f))
            {
                auto c = std::make_unique<Node>();
                c->file = f;
                c->depth = n.depth + 1;
                c->parent = &n;
                n.children.push_back (std::move (c));
            }
    }

    void loadCategory (Node& n)
    {
        n.loaded = true;
        n.children.clear();
        listCategory (n, browser.engine.getSong(), &browser.engine, false, browser.projectFile);
    }

    // The items of one project section (history needs the engine; the PROJECT search passes none).
    static void listCategory (Node& n, const Song& song, AudioEngine* engine, bool countOnly = false, const juce::File& projectFile = {})
    {
        auto add = [&n] (projectcontents::Item item, Icon icon, juce::Colour colour) -> Node& {
            auto c = std::make_unique<Node>();
            c->kind = Kind::item;
            c->label = juce::String::fromUTF8 (item.name.c_str());
            c->detail = juce::String::fromUTF8 (item.detail.c_str());
            c->colour = colour;
            c->icon = icon;
            c->depth = n.depth + 1;
            c->parent = &n;
            c->item = std::move (item);
            n.children.push_back (std::move (c));
            return *n.children.back();
        };

        switch (n.category)
        {
            case Category::history:
                if (engine != nullptr)
                {
                    // each label compares two whole states: only listed while the section is open, the last 30
                    const auto size = engine->getHistorySize(), at = engine->getHistoryPosition();
                    for (int i = size - 1; ! countOnly && i >= juce::jmax (0, size - 30); --i) // newest first, as FL lists it
                    {
                        const auto l = engine->getHistoryLabel (i);
                        projectcontents::Item item;
                        item.kind = projectcontents::Kind::automation; // (unused for history rows)
                        item.index = i;
                        item.name = tr (l.text, { juce::String::fromUTF8 (l.arg.c_str()) }).toStdString();
                        auto& node = add (std::move (item), Icon::undo, juce::Colour());
                        node.history = true;
                        node.current = i == at;
                    }
                    n.detail = juce::String (size);
                }
                break;
            case Category::patterns:
                for (auto& item : projectcontents::patterns (song))
                {
                    const auto colour = PlaylistComponent::patternColour (song, item.index);
                    const auto current = item.index == song.currentPattern;
                    if (item.uses == 0)
                        item.detail = tr ("not in the Playlist").toStdString();
                    add (std::move (item), Icon::pattern, colour).current = current;
                }
                break;
            case Category::effects:
                for (auto& item : projectcontents::effects (song))
                    add (item, item.plugin ? Icon::plugin : Icon::mixer, item.colour != 0 ? juce::Colour (item.colour) : juce::Colour());
                break;
            case Category::generators:
                for (auto& item : projectcontents::generators (song))
                {
                    const auto& channel = song.channels[(std::size_t) item.index];
                    const auto icon = item.plugin ? Icon::plugin
                                      : projectcontents::playsSampleFile (channel.instrument) ? Icon::audioFile
                                                                                               : Icon::keyboard;
                    const auto colour = channel.instrument == InstrumentKind::audioClip ? PlaylistComponent::audioClipColour (channel)
                                        : item.colour != 0                               ? juce::Colour (item.colour)
                                                                                         : juce::Colour();
                    const auto selected = engine != nullptr && engine->getSelectedChannel() == item.index;
                    add (std::move (item), icon, colour).current = selected;
                }
                break;
            case Category::automation:
                for (auto& item : projectcontents::automations (song))
                    add (item, Icon::automate, item.colour != 0 ? juce::Colour (item.colour) : theme::colour::automation);
                break;
            case Category::initialized:
                for (int i = 0; i < (int) song.initialValues.size(); ++i)
                {
                    const auto& v = song.initialValues[(std::size_t) i];
                    projectcontents::Item item;
                    item.kind = projectcontents::Kind::automation;
                    item.index = i;
                    item.name = (engine != nullptr ? describeAutomationTarget (*engine, v.target) : juce::String ("?")).toStdString();
                    item.detail = std::to_string ((int) std::lround (v.value * 100.0f)) + "%";
                    add (std::move (item), Icon::automate, theme::colour::automation).initial = true;
                }
                break;
            case Category::samples:
                for (auto& item : projectcontents::samples (song))
                {
                    const juce::String rawPath = juce::String::fromUTF8 (item.path.c_str());
                    juce::File file (juce::File::isAbsolutePath (rawPath) ? rawPath : juce::String());
                    if (! file.existsAsFile() && projectFile.existsAsFile())
                    {
                        const auto projDir = projectFile.getParentDirectory();
                        const auto norm = rawPath.replaceCharacter ('\\', '/');
                        const auto baseName = norm.fromLastOccurrenceOf ("/", false, false);
                        if (auto rel = projDir.getChildFile (norm); rel.existsAsFile())
                            file = rel;
                        else if (baseName.isNotEmpty())
                        {
                            if (auto inProj = projDir.getChildFile (baseName); inProj.existsAsFile())
                                file = inProj;
                            else if (auto inSamples = projDir.getChildFile ("Samples").getChildFile (baseName); inSamples.existsAsFile())
                                file = inSamples;
                            else if (auto inAudio = projDir.getChildFile ("Audio").getChildFile (baseName); inAudio.existsAsFile())
                                file = inAudio;
                        }
                    }
                    auto colour = item.colour != 0 ? juce::Colour (item.colour) : theme::colour::audioClip;
                    if (item.index >= 0 && song.channels[(std::size_t) item.index].instrument == InstrumentKind::audioClip)
                        colour = PlaylistComponent::audioClipColour (song.channels[(std::size_t) item.index]);
                    auto& node = add (std::move (item), Icon::audioFile, colour);
                    node.file = file;
                    node.missing = ! countOnly && ! file.existsAsFile();
                    if (node.missing)
                        node.detail = tr ("missing");
                }
                break;
        }

        if (n.category != Category::history)
            n.detail = juce::String ((int) n.children.size());
    }

    static juce::String signature (const Node& n)
    {
        juce::String s;
        for (const auto& c : n.children)
            s << c->label << '|' << c->detail << '|' << (int) c->colour.getARGB() << '|' << (int) c->missing << '|' << c->item.index << '|'
              << c->item.slot << '\n';
        return s;
    }

    juce::String selectionKey() const
    {
        if (! juce::isPositiveAndBelow (selected, (int) rows.size()))
            return {};
        const auto& n = *rows[(std::size_t) selected];
        if (n.kind != Kind::item)
            return "f:" + n.file.getFullPathName() + n.label;
        return "i:" + juce::String ((int) n.item.kind) + ":" + juce::String (n.item.index) + ":" + juce::String (n.item.slot) + ":"
               + juce::String::fromUTF8 (n.item.path.c_str()) + (n.history ? "h" : "");
    }

    void restoreSelection (const juce::String& key)
    {
        if (key.isEmpty())
            return;
        const auto keep = selected;
        selected = -1;
        for (int i = 0; i < (int) rows.size(); ++i)
        {
            selected = i;
            if (selectionKey() == key)
                return;
        }
        selected = -1;
        juce::ignoreUnused (keep);
    }

    void itemClicked (Node& n)
    {
        auto& engine = browser.engine;
        const auto& item = n.item;

        if (n.history)
        {
            engine.jumpToHistory (item.index);
            return;
        }
        if (n.initial)
            return;

        switch (item.kind)
        {
            case projectcontents::Kind::pattern: // FL: clicking a pattern makes it the current one
                if (item.index != engine.getSong().currentPattern && item.index < (int) engine.getSong().patterns.size())
                    engine.editSong ([index = item.index] (Song& s) { s.currentPattern = index; }, false);
                break;
            case projectcontents::Kind::generator:
                if (item.index < (int) engine.getSong().channels.size())
                    engine.setSelectedChannel (item.index);
                break;
            case projectcontents::Kind::sample:
            case projectcontents::Kind::effect:
            case projectcontents::Kind::automation:
                break;
        }
    }

    ui::Hint itemHint (const Node& n) const
    {
        ui::Hint h;
        h.hasMenu = true;
        const auto& item = n.item;

        if (n.initial)
        {
            h.text = n.label + ": " + tr ("reset to this value when the song starts  [RMB] delete the initial value");
            h.value = n.detail;
            return h;
        }
        if (n.history)
        {
            h.text = tr ("Undo history: [LMB] go back to this step");
            h.value = tr ("Level {0}/{1}", { juce::String (item.index + 1), juce::String (browser.engine.getHistorySize()) });
            return h;
        }

        switch (item.kind)
        {
            case projectcontents::Kind::pattern:
                h.text = n.label + ": " + tr ("[LMB] make it the current pattern  [2xLMB] open in the Piano Roll  drag into the Playlist  [RMB] pattern menu");
                h.value = item.uses == 0 ? tr ("not in the Playlist") : tr ("{0} clips", { juce::String (item.uses) });
                break;
            case projectcontents::Kind::sample:
                h.text = juce::String::fromUTF8 (item.path.c_str()) + "  "
                         + (n.missing ? tr ("(missing: File > Missing files... finds it)")
                                      : tr ("[LMB] preview  [2xLMB] new channel  drag to the Playlist or the Channel Rack  [RMB] menu"));
                h.value = tr ("used {0}x", { juce::String (item.uses) });
                break;
            case projectcontents::Kind::generator:
                h.text = n.label + (n.detail.isNotEmpty() ? " (" + n.detail + ")" : juce::String()) + ": "
                         + tr ("[LMB] select the channel  [2xLMB] open its settings  [RMB] menu");
                break;
            case projectcontents::Kind::effect:
                h.text = n.label + " (" + n.detail + "): " + tr ("[2xLMB] open its editor  [RMB] menu");
                h.value = tr ("slot {0}", { juce::String (item.slot + 1) });
                break;
            case projectcontents::Kind::automation:
                h.text = n.label + ": " + tr ("[2xLMB] open the automation editor");
                h.value = item.uses == 0 ? tr ("not in the Playlist") : tr ("{0} clips", { juce::String (item.uses) });
                break;
        }
        return h;
    }

    // --- round 166f (issue #16): the user's Plugin database folders (mixx's folders, shown as headings in the slot menus)
    void setPluginFolder (const std::string& key, bool instruments, const std::string& path)
    {
        auto& host = browser.engine.getPluginHost();
        auto folders = host.databaseFolders();
        plugincatalog::moveToFolder (folders, instruments, key, path);
        host.setDatabaseFolders (folders);
        browser.rebuildTree();
    }

    void askFolderName (const juce::String& title, const juce::String& initial, std::function<void (const std::string&)> done)
    {
        auto* window = new juce::AlertWindow (title, tr ("Folders hold plugins in the Plugin database; the mixer slot and the Channel Rack menus list each folder under its own heading. A / makes a subfolder (\"Stock/EQ\")."),
                                              juce::MessageBoxIconType::NoIcon);
        window->addTextEditor ("name", initial);
        window->addButton (tr ("OK"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        window->enterModalState (true, juce::ModalCallbackFunction::create ([window, done] (int result) {
                                     const auto name = plugincatalog::cleanFolder (window->getTextEditorContents ("name").toStdString());
                                     if (result == 1 && ! name.empty() && done) done (name);
                                 }),
                                 true);
    }

    void addFolderItems (juce::PopupMenu& menu, Node& n)
    {
        auto safe = juce::Component::SafePointer<FileTree> (this);
        const bool instruments = n.folderKind == 1;
        const auto path = n.userFolder;
        auto update = [safe, instruments] (std::function<void (plugincatalog::Folders&)> change) {
            if (safe == nullptr) return;
            auto& host = safe->browser.engine.getPluginHost();
            auto folders = host.databaseFolders();
            change (folders);
            host.setDatabaseFolders (folders);
            safe->browser.rebuildTree();
        };
        menu.addSeparator();
        menu.addItem (path.empty() ? tr ("New folder...") : tr ("New subfolder..."), [safe, update, instruments, path] {
            if (safe != nullptr)
                safe->askFolderName (tr ("New folder"), {}, [update, instruments, path] (const std::string& name) {
                    update ([=] (plugincatalog::Folders& f) { plugincatalog::addFolder (f, instruments, path.empty() ? name : path + "/" + name); });
                });
        });
        if (! path.empty())
        {
            menu.addItem (tr ("Rename folder..."), [safe, update, instruments, path] {
                if (safe != nullptr)
                    safe->askFolderName (tr ("Rename folder"), juce::String::fromUTF8 (path.c_str()), [update, instruments, path] (const std::string& name) {
                        update ([=] (plugincatalog::Folders& f) { plugincatalog::renameFolder (f, instruments, path, name); });
                    });
            });
            menu.addItem (tr ("Delete folder (its plugins go back to their usual folder)"), [safe, update, instruments, path] {
                if (safe == nullptr) return;
                std::vector<std::string> keys;
                if (instruments) for (const auto& e : quickpick::generatorEntries (safe->browser.engine)) keys.push_back (e.key);
                else for (const auto& e : quickpick::effectEntries (safe->browser.engine)) keys.push_back (e.key);
                update ([=] (plugincatalog::Folders& f) { plugincatalog::removeFolder (f, instruments, path, keys); });
            });
        }
        else
        {
            // mixx's own arrangement: the folders of mixx's Plugin database (Effects / Generators), when FL is here
            const auto fl = findFlStudio();
            const auto base = fl.userData.getChildFile ("Presets").getChildFile ("Plugin database").getChildFile (instruments ? "Generators" : "Effects");
            menu.addItem (tr ("Folders from imported Plugin database"), base.isDirectory(), false, [safe, update, instruments, base] {
                if (safe == nullptr) return;
                std::vector<std::string> files;
                for (const auto& entry : juce::RangedDirectoryIterator (base, true, "*.fst", juce::File::findFiles))
                    files.push_back (entry.getFile().getRelativePathFrom (base).replaceCharacter ('\\', '/').toStdString());
                std::vector<std::pair<std::string, std::string>> names;
                auto& engine = safe->browser.engine;
                if (instruments) for (const auto& e : quickpick::generatorEntries (engine)) names.push_back ({ e.key, e.label.toStdString() });
                else for (const auto& e : quickpick::effectEntries (engine)) names.push_back ({ e.key, e.label.toStdString() });
                int placed = 0;
                update ([&] (plugincatalog::Folders& f) { placed = plugincatalog::importFlFolders (f, instruments, files, names); });
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, tr ("Plugin database"),
                                                        tr ("{0} plugins placed in the folders of imported Plugin database.", { juce::String (placed) }));
            });
        }
    }

    // mixx's "Delete file..." on a Plugin database entry (round 190bf): to the recycle bin after asking; the plugin leaves
    // the menus' folders and the picker (it stays installed), as when the file is deleted in the file manager
    void deleteDatabaseEntry (const juce::File& entry)
    {
        auto safe = juce::Component::SafePointer<FileTree> (this);
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, tr ("Delete file"),
                                            tr ("Move \"{0}\" to the recycle bin?", { entry.getFileName() }), tr ("Delete"), tr ("Cancel"), nullptr,
                                            juce::ModalCallbackFunction::create ([safe, entry] (int result) {
                                                if (result == 0 || safe == nullptr)
                                                    return;
                                                if (! entry.moveToTrash())
                                                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Delete file"),
                                                                                            tr ("The file could not be deleted."));
                                                quickpick::refreshPluginDatabase (safe->browser.engine, true);
                                                safe->browser.rebuildTree();
                                            }));
    }

public:
    void renamePlugin (const std::string& key, const juce::String& original)
    {
        auto safe = juce::Component::SafePointer<FileTree> (this);
        quickpick::rename (browser.engine, key, original, [safe] {
            if (safe != nullptr)
                safe->browser.rebuildTree();
        });
    }

    bool renameSelectedPlugin()
    {
        if (! juce::isPositiveAndBelow (selected, (int) rows.size()))
            return false;
        const auto& n = *rows[(std::size_t) selected];
        if (n.kind != Kind::plugin || n.pluginKey.empty())
            return false;
        renamePlugin (n.pluginKey, n.original);
        return true;
    }

    // --snapshot (round 190bf): the menu a right-click on that row shows (the Plugin database's), without showing it
    juce::PopupMenu menuForSnapshot (int row)
    {
        juce::PopupMenu out;
        if (! juce::isPositiveAndBelow (row, (int) rows.size()))
            return out;
        captured = &out;
        showMenu (*rows[(std::size_t) row]);
        captured = nullptr;
        return out;
    }
    int firstRowOfKind (bool plugin) const
    {
        for (int i = 0; i < (int) rows.size(); ++i)
            if (rows[(std::size_t) i]->kind == (plugin ? Kind::plugin : Kind::plugins) && (plugin || rows[(std::size_t) i]->folderKind >= 0))
                return i;
        return -1;
    }

private:
    juce::PopupMenu* captured = nullptr;
    void present (juce::PopupMenu& menu)
    {
        if (captured != nullptr)
            *captured = menu;
        else
            menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

    void showMenu (Node& n)
    {
        auto& engine = browser.engine;
        juce::PopupMenu menu;
        auto safe = juce::Component::SafePointer<FileTree> (this);
        auto expandItems = [&menu, safe, &n] {
            Node* target = &n;
            while (target != nullptr && target->kind == Kind::item)
                target = target->parent;
            menu.addItem (tr ("Expand all"), [safe, target] {
                if (safe != nullptr && target != nullptr)
                    safe->expandAll (*target);
            });
            menu.addItem (tr ("Collapse all"), [safe] {
                if (safe != nullptr)
                    safe->collapseAll();
            });
        };

        // (issue #104: the items below act on the Plugin database folder as it is on disk now)
        if (n.kind == Kind::plugin || n.kind == Kind::plugins)
            quickpick::refreshPluginDatabase (engine, true);
        if (n.kind == Kind::plugin)
        {
            menu.addSectionHeader (n.label);
            menu.addItem (tr ("Add"), [act = n.activate] {
                if (act)
                    act();
            });
            if (! n.pluginKey.empty()) // mixx's renamed plugins (issue #11): "1_EQ" is then picked by typing 1 on an empty slot
            {
                menu.addSeparator();
                menu.addItem (tr ("Rename...") + "\tF2", [safe, key = n.pluginKey, original = n.original] {
                    if (safe != nullptr)
                        safe->renamePlugin (key, original);
                });
                menu.addItem (tr ("Original name"), n.label != n.original, false, [safe, key = n.pluginKey] {
                    if (safe != nullptr)
                    {
                        safe->browser.engine.getPluginHost().setPluginName (key, {});
                        safe->browser.rebuildTree();
                    }
                });
                // round 166f (issue #16): mixx's Plugin database folders — the slot menus list each folder under a heading
                const bool instruments = (bool) n.generator;
                const auto& folders = engine.getPluginHost().databaseFolders();
                const auto it = folders.of.find (n.pluginKey);
                const auto now = it != folders.of.end() && folders.kind (instruments).count (it->second) ? it->second : std::string();
                juce::PopupMenu move;
                for (const auto& path : folders.kind (instruments))
                    move.addItem (juce::String::fromUTF8 (plugincatalog::groupHeading (path).c_str()), true, path == now, [safe, key = n.pluginKey, instruments, path] {
                        if (safe != nullptr) safe->setPluginFolder (key, instruments, path);
                    });
                if (! folders.kind (instruments).empty()) move.addSeparator();
                move.addItem (tr ("New folder..."), [safe, key = n.pluginKey, instruments] {
                    if (safe != nullptr)
                        safe->askFolderName (tr ("New folder"), {}, [safe, key, instruments] (const std::string& name) {
                            if (safe != nullptr) safe->setPluginFolder (key, instruments, name);
                        });
                });
                move.addItem (tr ("No folder"), ! now.empty(), now.empty(), [safe, key = n.pluginKey, instruments] {
                    if (safe != nullptr) safe->setPluginFolder (key, instruments, {});
                });
                menu.addSubMenu (tr ("Move to folder"), move);
            }
            if (const auto item = itemOf (n); ! item.empty()) // round 190ce: the collections take Plugin database entries too
                browser.addCollectionItems (menu, item);
            // mixx's "System" group on an entry (round 190bf, fl190be q1-entry-menu.png): its file in the Plugin database
            // folder (the Installed one for a plugin in no folder). mixx's "Windows shell menu" is left out: mixx has no
            // shell context menu of its own.
            {
                const auto entry = n.pluginKey.empty() ? juce::File() : quickpick::pluginDatabaseEntry (n.pluginKey, (bool) n.generator);
                const auto ok = entry.existsAsFile();
                menu.addSectionHeader (tr ("System"));
                menu.addItem (tr ("Open parent folder"), ok, false, [entry] { entry.getParentDirectory().startAsProcess(); });
                menu.addItem (tr ("Locate file"), ok, false, [entry] { entry.revealToUser(); });
                menu.addItem (tr ("Delete file..."), ok, false, [safe, entry] {
                    if (safe != nullptr)
                        safe->deleteDatabaseEntry (entry);
                });
            }
            present (menu);
            return;
        }
        if (n.kind == Kind::collection)
        {
            auto safeBrowser = juce::Component::SafePointer<BrowserComponent> (&browser);
            ui::addItemHeader (menu, tr ("Collection"), n.label, n.colour);
            menu.addItem (tr ("Rename..."), [safeBrowser, c = n.collection] {
                if (safeBrowser != nullptr)
                    safeBrowser->renameCollection (c);
            });
            menu.addItem (tr ("Hide this collection"), n.collection != 0 || BrowserComponent::collectionStore().shown().size() > 1, false, [safeBrowser, c = n.collection] {
                if (safeBrowser != nullptr)
                    safeBrowser->setCollectionShown (c, false);
            });
            // the collections the STARRED tab lists (round 190cy: here, as Live's Collections › Edit, since the
            // Clip-launch workflow's row menu has only the labels)
            juce::PopupMenu show;
            for (int c = 0; c < collections::count; ++c)
                show.addItem (BrowserComponent::collectionName (c), true, BrowserComponent::collectionStore().isShown (c), [safeBrowser, c] {
                    if (safeBrowser != nullptr)
                        safeBrowser->setCollectionShown (c, ! BrowserComponent::collectionStore().isShown (c));
                });
            menu.addSubMenu (tr ("Show in the STARRED tab"), show);
            present (menu);
            return;
        }
        if (n.kind == Kind::project || n.kind == Kind::category || n.kind == Kind::plugins)
        {
            menu.addSectionHeader (n.label);
            expandItems();
            juce::File databaseDir; // (a Plugin database folder: its place on disk)
            if (n.kind == Kind::plugins && n.folderKind >= 0) // round 166f (issue #16): the user's folders
                addFolderItems (menu, n);
            if (n.kind == Kind::plugins)
            {
                // round 190ba (issue #104): the Plugin database is a folder the user can arrange in the file manager, as
                // mixx's (its Browser opens the folder from this menu too). The database itself, Effects / Generators, one
                // of the user's folders; mixx's own groups (mixx, FL engines, Installed) open the Installed entries
                juce::File dir = quickpick::pluginDatabaseFolder();
                if (n.folderKind >= 0)
                    dir = quickpick::pluginDatabaseFolder (n.folderKind == 1, n.userFolder);
                else if (n.isGroup && n.parent != nullptr && n.parent->kind == Kind::plugins && n.parent->folderKind >= 0)
                    dir = juce::File (juce::String::fromUTF8 (plugindb::groupFolder (dir.getFullPathName().toStdString(), n.parent->folderKind == 1, n.group).c_str()));
                databaseDir = dir;
            }
            if ((n.kind == Kind::project || n.kind == Kind::plugins) && n.parent == nullptr && browser.tab == allTab) // round 163
            {
                menu.addSeparator();
                browser.addHideItem (menu, n.kind == Kind::project ? browserview::projectRootId : browserview::pluginsRootId, n.label);
            }
            if (n.kind == Kind::plugins)
            {
                // mixx's "System" group at the end of a folder's menu (round 190bf, fl190be q1-folder-menu.png): "Open"
                // (mixx's "Windows shell menu" is left out: mixx has no shell context menu of its own)
                menu.addSectionHeader (tr ("System"));
                menu.addItem (tr ("Open"), databaseDir.isDirectory(), false, [dir = databaseDir] { dir.startAsProcess(); });
            }
            present (menu);
            return;
        }

        if (n.kind != Kind::item)
        {
            if (n.folder)
                browser.showFolderMenu (n.file, [safe, node = &n] {
                    if (safe != nullptr)
                        safe->expandFolder (*node, 3);
                });
            else
                browser.showFileMenu (n.file);
            return;
        }

        const auto item = n.item;
        if (n.history)
            return;
        if (n.initial)
        {
            const auto& values = engine.getSong().initialValues;
            if (! juce::isPositiveAndBelow (item.index, (int) values.size()))
                return;
            menu.addSectionHeader (n.label + ": " + n.detail);
            menu.addItem (tr ("Delete initial value"), [&engine, target = values[(std::size_t) item.index].target] {
                engine.editSong ([target] (Song& s) { s.removeInitialValue (target); });
            });
            menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
            return;
        }

        switch (item.kind)
        {
            case projectcontents::Kind::pattern: // FL: the right-click makes it the current pattern, then its menu
                itemClicked (n);
                if (browser.onPatternMenu)
                    browser.onPatternMenu (item.index);
                return;
            case projectcontents::Kind::sample:
            {
                const auto file = n.file;
                const auto ok = ! n.missing;
                ui::addItemHeader (menu, tr ("Audio file"), n.label, n.colour);
                menu.addItem (tr ("Send to the selected channel"), ok && browser.onLoadIntoChannel != nullptr, false, [safe, file] {
                    if (safe != nullptr && safe->browser.onLoadIntoChannel)
                        safe->browser.onLoadIntoChannel (file);
                });
                menu.addItem (tr ("Open in a new channel"), ok, false, [safe, file] {
                    if (safe != nullptr)
                        safe->browser.openFile (file);
                });
                menu.addItem (tr ("Send to the Playlist as an audio clip"), ok && browser.onSendToPlaylist != nullptr, false, [safe, file] {
                    if (safe != nullptr && safe->browser.onSendToPlaylist)
                        safe->browser.onSendToPlaylist (file);
                });
                menu.addSeparator();
                menu.addItem (tr ("Edit in the audio editor..."), ok, false, [&engine, file] { openAudioEditor (engine, file); });
                if (item.index >= 0)
                    menu.addItem (tr ("Show its channel"), [safe, channel = item.index] {
                        if (safe != nullptr && channel < (int) safe->browser.engine.getSong().channels.size())
                            safe->browser.engine.setSelectedChannel (channel);
                    });
                menu.addSeparator();
                menu.addItem (tr ("Show in the file manager"), ok, false, [file] { file.revealToUser(); });
                break;
            }
            case projectcontents::Kind::generator:
                ui::addItemHeader (menu, tr ("Generator"), n.label, n.colour);
                menu.addItem (tr ("Open settings"), [safe, channel = item.index] {
                    if (safe != nullptr && safe->browser.onOpenChannel)
                        safe->browser.onOpenChannel (channel);
                });
                if (engine.getSong().channels[(std::size_t) item.index].mixerTrack > 0)
                    menu.addItem (tr ("Show its mixer insert"), [safe, track = engine.getSong().channels[(std::size_t) item.index].mixerTrack] {
                        if (safe != nullptr && safe->browser.onShowInsert)
                            safe->browser.onShowInsert (track);
                    });
                break;
            case projectcontents::Kind::effect:
                ui::addItemHeader (menu, tr ("Effect") + " - " + n.detail, n.label, n.colour);
                menu.addItem (tr ("View editor"), [safe, track = item.index, slot = item.slot] {
                    if (safe != nullptr && safe->browser.onOpenEffect)
                        safe->browser.onOpenEffect (track, slot);
                });
                menu.addItem (tr ("Show its mixer insert"), [safe, track = item.index] {
                    if (safe != nullptr && safe->browser.onShowInsert)
                        safe->browser.onShowInsert (track);
                });
                break;
            case projectcontents::Kind::automation:
                ui::addItemHeader (menu, tr ("Automation clip"), n.label, n.colour);
                menu.addItem (tr ("Open the automation editor"), [safe, index = item.index] {
                    if (safe != nullptr && safe->browser.onOpenAutomation)
                        safe->browser.onOpenAutomation (index);
                });
                break;
        }

        menu.addSeparator();
        expandItems();
        menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

    void addRows (Node& n)
    {
        for (auto& c : n.children)
        {
            rows.push_back (c.get());
            if (c->folder && c->expanded)
                addRows (*c);
        }
    }

    void toggle (Node& n)
    {
        const auto keep = selectionKey();
        n.expanded = ! n.expanded;
        if (n.kind == Kind::plugins) // (remembered: the database is built again with the tree)
        {
            const auto key = (n.parent != nullptr && n.parent->kind == Kind::plugins ? n.parent->label + "/" : juce::String()) + n.label;
            if (n.expanded)
                browser.openPluginFolders.insert (key);
            else
                browser.openPluginFolders.erase (key);
        }
        if (n.kind == Kind::collection)
        {
            if (n.expanded)
                browser.closedCollections.erase (n.collection);
            else
                browser.closedCollections.insert (n.collection);
        }
        if (n.expanded)
            load (n);
        rebuild();
        restoreSelection (keep);

        if (n.expanded) // show what opened
            for (int i = 0; i < (int) rows.size(); ++i)
                if (rows[(std::size_t) i] == &n)
                    scrollToRow (juce::jmin ((int) rows.size() - 1, i + juce::jmin ((int) n.children.size(), 6)));
    }

    void scrollToRow (int row)
    {
        if (row < 0)
            return;
        if (auto* view = findParentComponentOfClass<juce::Viewport>())
        {
            const auto top = row * rowHeight, bottom = top + rowHeight;
            const auto y = view->getViewPositionY(), h = view->getViewHeight();
            if (top < y)
                view->setViewPosition (0, top);
            else if (bottom > y + h)
                view->setViewPosition (0, bottom - h);
        }
    }

    void repaintRow (int row)
    {
        if (row >= 0)
            repaint (0, row * rowHeight, getWidth(), rowHeight);
    }

    juce::Image dragImage (const Node& n) const
    {
        const auto name = n.label.isNotEmpty() ? n.label : n.file.getFileNameWithoutExtension();
        const auto font = juce::Font (theme::font (theme::type::body));
        const auto width = juce::jlimit (80, 260, juce::GlyphArrangement::getStringWidthInt (font, name) + 36);
        const auto colour = n.colour.isTransparent() ? theme::colour::accent : readable (n.colour);
        juce::Image image (juce::Image::ARGB, width, 24, true);
        juce::Graphics g (image);
        g.setColour (theme::colour::bg4.withAlpha (0.92f));
        g.fillRect (0.5f, 0.5f, (float) width - 1.0f, 23.0f);
        g.setColour (colour);
        g.drawRect (0.5f, 0.5f, (float) width - 1.0f, 23.0f, 1.0f);
        icons::draw (g, n.icon != Icon::none ? n.icon : iconFor (n.file, false), { 6.0f, 4.0f, 16.0f, 16.0f }, colour);
        g.setColour (theme::colour::textPrimary);
        g.setFont (font);
        g.drawText (name, 28, 0, width - 32, 24, juce::Justification::centredLeft, true);
        return image;
    }

    BrowserComponent& browser;
    const bool flat;
    std::unique_ptr<Node> root;
    std::vector<std::unique_ptr<Node>> flatNodes;
    std::vector<Node*> rows;
    juce::Array<juce::File> bases;
    juce::String status, pendingKey;
    int selected = -1, hovered = -1, pressedRow = -1;
    int dropRow = -1; // the folder files dragged in from the system would be copied to
    bool dragStarted = false;
};

// --- the tabs: ALL / PROJECT ------------------------------------------------------------------------

class BrowserComponent::TabBar final : public juce::Component,
                                       public ui::HintSource
{
public:
    explicit TabBar (BrowserComponent& b) : browser (b) { setRepaintsOnMouseActivity (true); }

    static constexpr int slotOrder[tabCount] = { allTab, starredTab, projectTab };

    juce::Rectangle<int> slotBounds (int slot) const
    {
        const auto w = getWidth() / tabCount;
        return { slot * w, 0, slot == tabCount - 1 ? getWidth() - slot * w : w, getHeight() };
    }

    static juce::String name (int t) { return t == allTab ? tr ("Library") : t == projectTab ? tr ("Project") : juce::String ("vibez"); }

    void paint (juce::Graphics& g) override
    {
        using namespace theme;
        const auto mouse = isMouseOver() ? getMouseXYRelative() : juce::Point<int> (-1, -1);
        for (int s = 0; s < tabCount; ++s)
        {
            const int t = slotOrder[s];
            const auto r = slotBounds (s);
            const auto on = browser.tab == t;
            if (on || r.contains (mouse))
            {
                g.setColour (on ? colour::bg4 : colour::bg3);
                g.fillRect (r.reduced (2, 2).toFloat());
            }
            if (on)
            {
                g.setColour (colour::accent);
                g.fillRect (r.reduced (10, 0).removeFromBottom (2).toFloat());
            }
            g.setColour (on ? colour::textPrimary : colour::textSecondary);
            g.setFont (font (type::caption, true));
            g.drawText (name (t), r, juce::Justification::centred, false);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        for (int s = 0; s < tabCount; ++s)
            if (slotBounds (s).contains (e.getPosition()))
                browser.setTab (slotOrder[s]);
    }

    ui::Hint hintAt (juce::Point<int> p) override
    {
        ui::Hint h;
        const auto s = juce::jlimit (0, tabCount - 1, p.x * tabCount / juce::jmax (1, getWidth()));
        const auto t = slotOrder[s];
        h.text = t == allTab       ? tr ("Browser: LIBRARY - plugins, presets, scores and sample folders")
                 : t == projectTab ? tr ("Browser: PROJECT - only what the current project uses (patterns, effects, generators, audio files...)")
                                   : tr ("Browser: VIBEZ - discover sounds by genre plus your synced vibez Likes & Purchases");
        return h;
    }

private:
    BrowserComponent& browser;
};

// --- the preview strip: waveform of the selected sample ----------------------------------------------

class BrowserComponent::PreviewStrip final : public juce::Component,
                                             public ui::HintSource,
                                             private juce::Timer,
                                             private juce::ChangeListener
{
public:
    explicit PreviewStrip (BrowserComponent& b) : browser (b) { ui::WaveformCache::getInstance()->addChangeListener (this); }

    ~PreviewStrip() override
    {
        if (auto* cache = ui::WaveformCache::getInstanceWithoutCreating())
            cache->removeChangeListener (this);
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); } // the spectral waveform is ready

    // FL 2026's preview strip (audit round 165z-a): over the waveform, bottom left, a Play / Stop toggle and the preview
    // volume slider; they show while the mouse is over the strip or a sample plays
    void adoptControls()
    {
        addChildComponent (browser.stopButton);
        addChildComponent (browser.previewVolume);
        updateControls();
    }

    void updateControls()
    {
        const auto playing = isPlaying();
        const auto show = getHeight() > 40 && isAudio (file) && (playing || isMouseOver (true));
        if (playing != shownPlaying) // (only on a change: this runs on every timer tick)
        {
            shownPlaying = playing;
            browser.stopButton.setIcon (playing ? Icon::stop : Icon::play);
            browser.stopButton.setPrimary (playing);
            const auto text = playing ? tr ("Stop the sample preview") : tr ("Play the sample preview");
            browser.stopButton.setTooltip (text);
            ui::setHint (browser.stopButton, text, true);
        }
        if (browser.stopButton.isVisible() != show)
        {
            browser.stopButton.setVisible (show);
            browser.previewVolume.setVisible (show);
        }
        if (show && ! isTimerRunning())
            startTimerHz (30); // (hides them again when the mouse leaves)
    }

    void resized() override
    {
        if (getHeight() <= 40)
        {
            auto row = getLocalBounds().reduced (6, 4).withTrimmedTop (1);
            browser.stopButton.setBounds (row.removeFromLeft (20).withSizeKeepingCentre (20, 16));
            row.removeFromLeft (6);
            browser.previewVolume.setBounds (row.removeFromLeft (72).withSizeKeepingCentre (72, 16));
            return;
        }
        auto row = getLocalBounds().reduced (8, 6).removeFromBottom (14);
        browser.stopButton.setBounds (row.removeFromLeft (20));
        row.removeFromLeft (6);
        browser.previewVolume.setBounds (row.removeFromLeft (juce::jmin (90, juce::jmax (40, row.getWidth() / 2))));
    }

    void mouseEnter (const juce::MouseEvent&) override { updateControls(); }
    void mouseExit (const juce::MouseEvent&) override { updateControls(); }

    void togglePlay()
    {
        if (isPlaying())
            browser.stopPreview();
        else if (isAudio (file))
            browser.fileSelected (file, true);
    }

    void applyLoadedSample (const std::shared_ptr<const SampleData>& sample, bool playing)
    {
        peaks.clear();
        seconds = 0.0;
        info.clear();

        if (sample != nullptr && sample->frames() > 0)
        {
            const auto frames = sample->frames();
            constexpr std::size_t count = 256;
            peaks.assign (count, 0.0f);
            const auto* l = sample->leftData();
            const auto* r = sample->rightData();
            const auto stride = std::max<std::size_t> (1, frames / (count * 64));

            for (std::size_t i = 0; i < count; ++i)
            {
                const auto from = frames * i / count, to = juce::jmax (from + 1, frames * (i + 1) / count);
                float m = 0.0f;
                for (auto k = from; k < to && k < frames; k += stride)
                    m = juce::jmax (m, std::abs (l[k]), std::abs (r[k]));
                peaks[i] = m;
            }

            const auto top = *std::max_element (peaks.begin(), peaks.end());
            if (top > 1.0e-6f)
                for (auto& p : peaks)
                    p /= top;

            seconds = (double) frames / juce::jmax (1.0, sample->sampleRate);
            info = juce::String (seconds, seconds < 10.0 ? 2 : 1) + " s  " + juce::String (juce::roundToInt (sample->sampleRate / 100.0) / 10.0, 1)
                   + " kHz  " + (sample->isStereo() ? tr ("stereo") : tr ("mono"));
        }

        if (playing && seconds > 0.0)
        {
            startedAt = juce::Time::getMillisecondCounterHiRes();
            startTimerHz (30);
        }
        updateControls();
        repaint();
    }

    void show (const juce::File& f, bool playing)
    {
        if (f != file)
        {
            file = f;
            ui::setHint (*this, f.existsAsFile() ? f.getFileNameWithoutExtension() : juce::String());
            ++loadSerial;
            peaks.clear();
            seconds = 0.0;
            info.clear();

            if (isAudio (f))
            {
                const auto path = f.getFullPathName();
                if (const auto cached = browser.engine.getSampleLibrary().findLoaded (path); cached != nullptr)
                {
                    applyLoadedSample (cached, playing);
                    return;
                }
                if (f.existsAsFile())
                {
                    const auto serial = loadSerial;
                    auto safe = juce::Component::SafePointer<PreviewStrip> (this);
                    auto* lib = &browser.engine.getSampleLibrary();
                    std::thread ([safe, lib, serial, path, playing] {
                        auto loaded = lib->load (path);
                        juce::MessageManager::callAsync ([safe, serial, playing, loaded = std::move (loaded)] {
                            if (safe == nullptr || safe->loadSerial != serial)
                                return;
                            safe->applyLoadedSample (loaded, playing);
                        });
                    }).detach();
                }
            }
        }

        if (playing && seconds > 0.0)
        {
            startedAt = juce::Time::getMillisecondCounterHiRes();
            startTimerHz (30);
        }
        updateControls();
        repaint();
    }

    std::uint64_t loadSerial = 0;

    void paint (juce::Graphics& g) override
    {
        using namespace theme::colour;
        g.fillAll (bg1);
        g.setColour (border);
        g.fillRect (0, 0, getWidth(), 1);
        auto area = getLocalBounds().reduced (6, 4).withTrimmedTop (1);

        if (file == juce::File() || ! isAudio (file))
        {
            g.setColour (textDisabled);
            g.setFont (theme::font (theme::type::small));
            g.drawFittedText (tr ("Click a sample to hear it; its waveform shows here"), area, juce::Justification::centred, 2);
            return;
        }

        if (getHeight() <= 40)
        {
            // Single-row compact horizontal preview strip: [name] [waveform] [info]
            auto nameBox = area.removeFromLeft (juce::jmin (180, area.getWidth() / 3));
            g.setFont (theme::font (theme::type::caption, true));
            g.setColour (textPrimary);
            g.drawText (file.getFileNameWithoutExtension(), nameBox, juce::Justification::centredLeft, true);
            area.removeFromLeft (8);
            const auto meta = info + tempoText();
            if (meta.isNotEmpty() && area.getWidth() > 160)
            {
                auto metaBox = area.removeFromRight (juce::jmin (130, area.getWidth() / 3));
                g.setFont (theme::font (theme::type::caption));
                g.setColour (textSecondary);
                g.drawText (meta, metaBox, juce::Justification::centredRight, true);
                area.removeFromRight (8);
            }
        }
        else
        {
            auto top = area.removeFromTop (14);
            g.setFont (theme::font (theme::type::caption, true));
            g.setColour (textPrimary);
            g.drawText (file.getFileNameWithoutExtension(), top, juce::Justification::centredLeft, true);
            g.setFont (theme::font (theme::type::caption));
            g.setColour (textSecondary);
            g.drawText (info + tempoText(), top, juce::Justification::centredRight, true);
            area.removeFromTop (2);
        }

        g.setColour (bg0);
        g.fillRect (area.toFloat());

        if (peaks.empty())
            return;

        const auto wave = area.toFloat().reduced (2.0f, 2.0f);
        const auto mid = wave.getCentreY();
        const auto progress = position();
        const auto playedX = wave.getX() + wave.getWidth() * (float) progress;

        // the detailed, frequency-coloured waveform (ui/WaveformView) once analysed; the quick peaks until then
        const auto path = file.getFullPathName();
        if (const auto summary = ui::WaveformCache::getInstance()->find (path, [this, path] { return browser.engine.getSampleLibrary().load (path); }))
        {
            ui::paintWaveform (g, wave, *summary, 0.0, (double) summary->frames / juce::jmax (1.0f, wave.getWidth()),
                               ui::currentWaveStyle (textSecondary, ui::normalisingGain (*summary)));
            if (progress > 0.0)
            {
                g.setColour (accent.withAlpha (0.22f)); // the part already heard
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (wave.getX(), wave.getY(), playedX, wave.getBottom()));
                g.setColour (textPrimary);
                g.fillRect (playedX, wave.getY(), 1.0f, wave.getHeight());
            }
            return;
        }

        for (int x = 0; x < (int) wave.getWidth(); ++x)
        {
            const auto p = peaks[(std::size_t) (x * (int) peaks.size() / juce::jmax (1, (int) wave.getWidth()))];
            const auto h = juce::jmax (0.5f, p * wave.getHeight() * 0.5f);
            const auto px = wave.getX() + (float) x;
            g.setColour (progress > 0.0 && px <= playedX ? accent : textSecondary.withAlpha (0.75f));
            g.fillRect (px, mid - h, 1.0f, h * 2.0f);
        }

        if (progress > 0.0)
        {
            g.setColour (textPrimary);
            g.fillRect (playedX, wave.getY(), 1.0f, wave.getHeight());
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (isAudio (file) && e.mods.isLeftButtonDown())
            browser.fileSelected (file, true); // hear it again
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging && isAudio (file) && e.getDistanceFromDragStart() > 5)
        {
            dragging = true;
            if (! requireVibezSignIn (file, &browser))
                return;
            if (vibezlikes::isFileLocked (file))
            {
                showVibezPurchasePrompt (file, &browser);
                return;
            }
            if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
                container->startDragging (juce::String (dragDescription) + "|" + file.getFullPathName(), this, juce::ScaledImage(), true);
        }
    }

    void mouseUp (const juce::MouseEvent&) override { dragging = false; }

    ui::Hint hintAt (juce::Point<int>) override
    {
        ui::Hint h;
        h.text = isAudio (file) ? tr ("Sample preview: [LMB] hear it again  drag it like a file in the list") : tr ("Sample preview");
        h.value = info;
        return h;
    }

    bool isPlaying() const { return position() > 0.0 && position() < 1.0; }

    // "Preview in time" (round 190aq): the tempo found in the file and the project's, after the file's details
    juce::String tempoText() const
    {
        const auto& timing = browser.engine.getPreviewTiming();
        if (! browser.engine.isPreviewInTime() || timing.path != file.getFullPathName() || ! (timing.fileBpm > 0.0))
            return {};
        auto bpm = [] (double v) { return juce::String (v, std::abs (v - std::round (v)) < 0.05 ? 0 : 1); };
        // "120 BPM" at the project's tempo already, else "120 → 140 BPM" (what it is stretched to)
        return "  " + tr ("{0} BPM", { timing.ratio == 1.0 ? bpm (timing.fileBpm)
                                                             : bpm (timing.fileBpm) + juce::String::fromUTF8 (" \xe2\x86\x92 ") + bpm (timing.fileBpm / timing.ratio) });
    }

    void stop()
    {
        startedAt = 0.0;
        if (! isMouseOver (true))
            stopTimer();
        updateControls();
        repaint();
    }

private:
    double position() const
    {
        if (startedAt <= 0.0 || seconds <= 0.0)
            return 0.0;
        // "Preview in time" (round 190aq): the stretched preview starts later (its stretch, then its beat) and lasts
        // another time, so the engine says where it is
        if (const auto& timing = browser.engine.getPreviewTiming(); timing.path == file.getFullPathName() && (timing.pending || timing.inTime))
        {
            const auto p = browser.engine.getPreviewInTimeProgress();
            return p < 0.0 ? 1.0 : juce::jlimit (1.0e-6, 1.0 - 1.0e-6, p);
        }
        return juce::jlimit (0.0, 1.0, (juce::Time::getMillisecondCounterHiRes() - startedAt) / 1000.0 / seconds);
    }

    void timerCallback() override
    {
        if (startedAt > 0.0 && position() >= 1.0)
        {
            stop();
            browser.tree->repaint(); // the "playing" colour goes
            browser.results->repaint();
        }
        updateControls();
        if (startedAt <= 0.0 && ! browser.stopButton.isVisible())
            stopTimer();
        repaint();
    }

    BrowserComponent& browser;
    juce::File file;
    std::vector<float> peaks;
    double seconds = 0.0, startedAt = 0.0;
    juce::String info;
    bool dragging = false;
    std::optional<bool> shownPlaying; // the Play / Stop state the button shows
};

// --- the browser -------------------------------------------------------------------------------------

bool BrowserComponent::isPreviewPlaying() const
{
    return strip != nullptr && strip->isPlaying();
}

// mixx's Browser details box (REA round 134/139): what is selected — a column of labels (Date, Size, Version for a
// project FL saved, Path) and their values, the path wrapping over the last lines. Hidden while nothing is selected.
class BrowserComponent::DetailsBox final : public juce::Component,
                                           public ui::HintSource
{
public:
    static constexpr int preferredHeight = 70;

    void show (const juce::File& f)
    {
        file = f;
        rows.clear();
        if (file != juce::File())
        {
            rows.push_back ({ tr ("Date"), file.getLastModificationTime().formatted ("%Y-%m-%d %H:%M:%S") });
            if (file.existsAsFile())
            {
                rows.push_back ({ tr ("Size"), juce::File::descriptionOfSizeInBytes (file.getSize()) });
                if (file.hasFileExtension (".flp"))
                {
                    juce::MemoryBlock head;
                    if (juce::FileInputStream in (file); in.openedOk())
                        in.readIntoMemoryBlock (head, 4096);
                    const auto version = flp::readSavedVersion ({ (const std::uint8_t*) head.getData(), head.getSize() });
                    if (! version.empty())
                        rows.push_back ({ tr ("Version"), juce::String (version) });
                }
            }
            rows.push_back ({ tr ("Path"), file.getFullPathName() });
        }
        repaint();
    }

    bool hasFile() const noexcept { return file != juce::File(); }

    ui::Hint hintAt (juce::Point<int>) override
    {
        ui::Hint h;
        if (file != juce::File())
            h.text = tr ("Selected: {0}", { file.getFullPathName() });
        return h;
    }

    void paint (juce::Graphics& g) override
    {
        using namespace theme::colour;
        g.fillAll (bg1);
        g.setColour (border);
        g.fillRect (0, 0, getWidth(), 1);
        auto area = getLocalBounds().reduced (6, 3).withTrimmedTop (1);
        g.setFont (theme::font (theme::type::caption));
        constexpr int line = 13, labelWidth = 48;
        for (std::size_t i = 0; i < rows.size() && area.getHeight() >= line; ++i)
        {
            const auto last = i + 1 == rows.size();
            // the path (last row) takes the lines left and wraps, as mixx's box does
            auto r = last ? area : area.removeFromTop (line);
            g.setColour (textDisabled);
            g.drawText (rows[i].first, r.removeFromLeft (labelWidth).withHeight (line), juce::Justification::centredLeft, false);
            g.setColour (textSecondary);
            if (last)
                g.drawFittedText (rows[i].second, r, juce::Justification::topLeft, juce::jmax (1, r.getHeight() / line), 1.0f);
            else
                g.drawText (rows[i].second, r, juce::Justification::centredLeft, true);
        }
    }

private:
    juce::File file;
    std::vector<std::pair<juce::String, juce::String>> rows;
};

// --- Hot-swap (round 190ce): the bar -------------------------------------------------------------------
// The bar over the tabs while the Browser is linked to a device: what it is linked to, and an X that ends the link
// (the reference shows a coloured banner at the top of its browser with a close button).
class BrowserComponent::HotSwapBar final : public juce::Component, public ui::HintSource
{
public:
    explicit HotSwapBar (BrowserComponent& b) : browser (b) { setRepaintsOnMouseActivity (true); }

    static constexpr int height = 22;

    void paint (juce::Graphics& g) override
    {
        using namespace theme;
        g.setColour (colour::accent);
        g.fillRect (getLocalBounds().toFloat());
        auto r = getLocalBounds().reduced (6, 0);
        const auto x = closeBounds();
        r.setRight (x.getX() - 4);
        g.setColour (juce::Colours::white);
        g.setFont (font (type::caption, true));
        g.drawText (tr ("Swapping {0}", { browser.hotSwapTargetName() }), r, juce::Justification::centredLeft, true); // (the reference: "Swapping Instrument")
        const auto over = isMouseOver() && x.contains (getMouseXYRelative());
        if (over)
        {
            g.setColour (juce::Colours::white.withAlpha (0.22f));
            g.fillRect (x.toFloat());
        }
        g.setColour (juce::Colours::white);
        const auto c = x.toFloat().reduced (5.0f);
        g.drawLine (c.getX(), c.getY(), c.getRight(), c.getBottom(), 1.6f);
        g.drawLine (c.getX(), c.getBottom(), c.getRight(), c.getY(), 1.6f);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (closeBounds().contains (e.getPosition()))
            browser.endHotSwap();
    }

    ui::Hint hintAt (juce::Point<int> p) override
    {
        if (closeBounds().contains (p))
            return { tr ("End hot-swap (Esc)"), {}, false, false };
        return { tr ("Hot-swap: Enter or a double-click loads the selected plugin, preset or sample in place of this device"), browser.hotSwapTargetName(), false, false };
    }

private:
    juce::Rectangle<int> closeBounds() const { return getLocalBounds().removeFromRight (height).reduced (2); }
    BrowserComponent& browser;
};

namespace
{
// Center-crops any non-square image to an exact 1:1 square (CSS object-fit: cover) before scaling — never stretches!
juce::Image centerCropSquare (const juce::Image& src, int maxSize = 220)
{
    if (! src.isValid())
        return {};
    const int w = src.getWidth(), h = src.getHeight();
    if (w <= 0 || h <= 0)
        return {};
    const int side = juce::jmin (w, h);
    auto cropped = (w == h) ? src : src.getClippedImage ({ (w - side) / 2, (h - side) / 2, side, side }).createCopy();
    if (side > maxSize)
        return cropped.rescaled (maxSize, maxSize, juce::Graphics::highResamplingQuality);
    return cropped;
}

// Extracts embedded cover art from MP3 (ID3v2 APIC/PIC), M4A/MP4 (covr), or FLAC (PICTURE).
// Returns invalid juce::Image if none is embedded.
juce::Image extractEmbeddedCoverArt (const juce::File& file)
{
    if (! file.existsAsFile())
        return {};
    const auto ext = file.getFileExtension().toLowerCase();
    if (ext != ".mp3" && ext != ".m4a" && ext != ".mp4" && ext != ".flac" && ext != ".aac")
        return {};

    juce::FileInputStream in (file);
    if (! in.openedOk())
        return {};

    auto be32 = [] (const std::uint8_t* p) -> std::uint32_t {
        return ((std::uint32_t) p[0] << 24) | ((std::uint32_t) p[1] << 16) | ((std::uint32_t) p[2] << 8) | (std::uint32_t) p[3];
    };
    auto syncsafe32 = [] (const std::uint8_t* p) -> std::uint32_t {
        return (((std::uint32_t) p[0] & 0x7fu) << 21) | (((std::uint32_t) p[1] & 0x7fu) << 14)
             | (((std::uint32_t) p[2] & 0x7fu) << 7) | ((std::uint32_t) p[3] & 0x7fu);
    };

    if (ext == ".mp3")
    {
        std::uint8_t hdr[10] {};
        if (in.read (hdr, 10) != 10 || hdr[0] != 'I' || hdr[1] != 'D' || hdr[2] != '3')
            return {};
        const int ver = hdr[3];
        const auto tagSize = std::min<std::uint32_t> (syncsafe32 (hdr + 6), 4u * 1024u * 1024u);
        std::vector<std::uint8_t> buf (tagSize);
        const auto got = (std::size_t) in.read (buf.data(), (int) tagSize);
        std::size_t pos = 0;
        if ((hdr[5] & 0x40) != 0 && pos + 4 <= got) // extended header
            pos += (ver >= 4 ? syncsafe32 (buf.data() + pos) : be32 (buf.data() + pos) + 4);

        while (pos + (ver == 2 ? 6u : 10u) <= got)
        {
            if (buf[pos] == 0)
                break;
            bool isPic = false;
            std::uint32_t fsize = 0;
            std::size_t fstart = 0;
            if (ver == 2)
            {
                isPic = (buf[pos] == 'P' && buf[pos + 1] == 'I' && buf[pos + 2] == 'C');
                fsize = ((std::uint32_t) buf[pos + 3] << 16) | ((std::uint32_t) buf[pos + 4] << 8) | buf[pos + 5];
                fstart = pos + 6;
            }
            else
            {
                isPic = (buf[pos] == 'A' && buf[pos + 1] == 'P' && buf[pos + 2] == 'I' && buf[pos + 3] == 'C');
                fsize = ver >= 4 ? syncsafe32 (buf.data() + pos + 4) : be32 (buf.data() + pos + 4);
                fstart = pos + 10;
            }
            if (fsize == 0 || fstart + fsize > got)
                break;
            if (isPic && fsize > 8)
            {
                const auto* p = buf.data() + fstart;
                const std::size_t end = fsize;
                const auto enc = p[0];
                std::size_t k = 1;
                if (ver == 2)
                    k += 3; // 3-char format ("JPG"/"PNG")
                else
                {
                    while (k < end && p[k] != 0) ++k;
                    ++k; // skip NUL after MIME
                }
                if (k < end) ++k; // picture type
                // skip description
                if (enc == 1 || enc == 2) // UTF-16
                {
                    while (k + 1 < end && ! (p[k] == 0 && p[k + 1] == 0)) k += 2;
                    k += 2;
                }
                else
                {
                    while (k < end && p[k] != 0) ++k;
                    ++k;
                }
                if (k < end)
                {
                    auto img = juce::ImageFileFormat::loadFrom (p + k, end - k);
                    if (img.isValid())
                        return centerCropSquare (img, 220);
                }
            }
            pos = fstart + fsize;
        }
        return {};
    }

    if (ext == ".flac")
    {
        std::uint8_t magic[4] {};
        if (in.read (magic, 4) != 4 || std::memcmp (magic, "fLaC", 4) != 0)
            return {};
        for (int guard = 0; guard < 64; ++guard)
        {
            std::uint8_t bh[4] {};
            if (in.read (bh, 4) != 4)
                break;
            const bool last = (bh[0] & 0x80) != 0;
            const int type = bh[0] & 0x7f;
            const std::uint32_t len = ((std::uint32_t) bh[1] << 16) | ((std::uint32_t) bh[2] << 8) | bh[3];
            if (type == 6 && len > 32 && len < 8u * 1024u * 1024u)
            {
                std::vector<std::uint8_t> buf (len);
                if ((std::uint32_t) in.read (buf.data(), (int) len) == len)
                {
                    std::size_t k = 4; // pic type
                    if (k + 4 <= len) { k += 4 + be32 (buf.data() + k); } // mime
                    if (k + 4 <= len) { k += 4 + be32 (buf.data() + k); } // desc
                    k += 16; // w, h, depth, colors
                    if (k + 4 <= len)
                    {
                        const auto dlen = be32 (buf.data() + k);
                        k += 4;
                        if (k + dlen <= len)
                        {
                            auto img = juce::ImageFileFormat::loadFrom (buf.data() + k, dlen);
                            if (img.isValid())
                                return centerCropSquare (img, 220);
                        }
                    }
                }
                break;
            }
            in.setPosition (in.getPosition() + len);
            if (last) break;
        }
        return {};
    }

    // M4A / MP4: scan first 512 KB for 'covr' -> 'data' atom
    const auto scanSize = (int) std::min<juce::int64> (in.getTotalLength(), 512 * 1024);
    std::vector<std::uint8_t> buf ((std::size_t) scanSize);
    const auto got = (std::size_t) in.read (buf.data(), scanSize);
    for (std::size_t i = 0; i + 24 < got; ++i)
    {
        if (buf[i] == 'c' && buf[i + 1] == 'o' && buf[i + 2] == 'v' && buf[i + 3] == 'r')
        {
            for (std::size_t j = i + 4; j + 16 < got && j < i + 32; ++j)
            {
                if (buf[j] == 'd' && buf[j + 1] == 'a' && buf[j + 2] == 't' && buf[j + 3] == 'a' && j >= 4)
                {
                    const auto atomSize = be32 (buf.data() + j - 4);
                    if (atomSize > 16 && j - 4 + atomSize <= got)
                    {
                        auto img = juce::ImageFileFormat::loadFrom (buf.data() + j + 12, atomSize - 16);
                        if (img.isValid())
                            return centerCropSquare (img, 220);
                    }
                }
            }
        }
    }
    return {};
}
} // namespace

void BrowserComponent::RefreshIconButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    theme::fillRoundRect (g, r, theme::radius::sm, down ? theme::colour::bg5 : over ? theme::colour::bg4 : theme::colour::bg3);
    g.setColour (over ? theme::colour::borderStrong : theme::colour::border);
    g.drawRect (r, 1.0f);
    icons::drawGoogle (g, 0xe5d5, r.withSizeKeepingCentre (15.0f, 15.0f),
                       over ? theme::colour::textPrimary : theme::colour::textSecondary);
}

static bool& favAutoFilterState()
{
    static bool loaded = false;
    static bool on = true;
    if (! loaded)
    {
        loaded = true;
        const auto f = PluginHost::settingsFolder().getChildFile ("fav-autofilter.txt");
        if (f.existsAsFile())
            on = f.loadFileAsString().trim() != "0";
    }
    return on;
}

static void setFavAutoFilterOn (bool v)
{
    favAutoFilterState() = v;
    const auto f = PluginHost::settingsFolder().getChildFile ("fav-autofilter.txt");
    f.getParentDirectory().createDirectory();
    f.replaceWithText (v ? "1" : "0");
}

class BrowserComponent::CoverShelf final : public juce::Component
{
public:
    static constexpr int cardW = 86;
    static constexpr int cardH = 106;
    static constexpr int gap = 8;

    using Node = BrowserComponent::FileTree::Node;
    using Kind = BrowserComponent::FileTree::Kind;

    explicit CoverShelf (BrowserComponent& b) : browser (b)
    {
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
    }

    enum class VibezPage { home, explore, library, detail };
    struct VibezNavState
    {
        VibezPage page = VibezPage::home;
        juce::String detailTitle;
        juce::String detailGenre;
        juce::File detailDir;
        juce::Colour detailColour { 0xff1db974 };
    };
    struct VibezHitItem
    {
        enum class Kind { navPill, filterToggle, tagPill, backBtn, viewAllLib, viewAllGenres, createBtn, signInBtn, track, genreHero, genreTile, folder };
        Kind kind = Kind::track;
        juce::Rectangle<int> bounds;
        juce::Rectangle<int> badgeBounds;
        juce::File file;
        juce::String title, subtitle, ext, genreName, coverUrl, licenseTitle, licenseTerms, purchaseUrl;
        juce::Colour colour { 0xff1db974 };
        juce::Colour paletteStart, paletteEnd;
        juce::juce_wchar iconCode = 0;
        VibezPage navTarget = VibezPage::home;
        bool isPurchased = false;
        bool isFreeDownload = false;
        bool isLocked = false;
    };

    bool isVibezMode() const noexcept { return browser.tab == BrowserComponent::starredTab; }
    bool isSearching() const noexcept { return searchMode; }
    bool showingVibezHome() const noexcept { return isVibezMode() && ! searchMode; }

    void setSearchFiles (const juce::Array<juce::File>& files, const juce::String& emptyMsg)
    {
        searchMode = true;
        searchEmptyText = emptyMsg;
        ownedSearchNodes.clear();
        cards.clear();
        selectedIdx = -1;
        hoverIdx = -1;
        hoverBadgeIdx = -1;

        const auto vRoot = vibezlikes::rootFolder();
        const auto purchasedDir = vRoot.getChildFile ("Purchased");
        std::set<juce::String> purchasedNames;
        if (purchasedDir.isDirectory())
            for (const auto& pe : juce::RangedDirectoryIterator (purchasedDir, true, "*", juce::File::findFiles))
                purchasedNames.insert (pe.getFile().getFileName().toLowerCase());

        std::map<juce::String, juce::var> licMap;
        if (const auto licJson = juce::JSON::parse (vRoot.getChildFile (".licenses.json")); auto* lo = licJson.getDynamicObject())
            for (const auto& kv : lo->getProperties())
                licMap[kv.name.toString().toLowerCase()] = kv.value;

        for (const auto& f : files)
        {
            Card c;
            c.file = f;
            c.isFolder = f.isDirectory();
            c.name = c.isFolder ? f.getFileName() : f.getFileNameWithoutExtension();
            const auto ext = f.getFileExtension().toLowerCase();
            c.ext = ext.trimCharactersAtStart (".").toUpperCase();
            c.isAudio = ! c.isFolder && (ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg"
                                         || ext == ".aif" || ext == ".aiff" || ext == ".m4a" || ext == ".wv");
            if (c.isAudio && f.isAChildOf (vRoot))
            {
                const auto key = f.getFileName().toLowerCase();
                juce::var entry;
                if (auto it = licMap.find (key); it != licMap.end())
                    entry = it->second;
                if (entry.isObject())
                    c.coverUrl = entry["coverUrl"].toString().trim();
                const auto entryType = entry.isObject() ? entry["type"].toString().toLowerCase() : juce::String();
                if (purchasedNames.count (key) > 0 || entryType == "purchased")
                {
                    c.isPurchased = true;
                    c.licenseTitle = entry.isObject() && entry["title"].toString().isNotEmpty()
                                         ? entry["title"].toString() : tr ("Purchased License");
                    c.licenseTerms = entry.isObject() && entry["terms"].toString().isNotEmpty()
                                         ? entry["terms"].toString() : tr ("Full purchased license rights.");
                }
                else if (entryType == "locked")
                {
                    c.isLocked = true;
                    c.licenseTitle = entry["title"].toString().isNotEmpty() ? entry["title"].toString() : tr ("License Required");
                    c.licenseTerms = entry["terms"].toString().isNotEmpty() ? entry["terms"].toString() : tr ("Purchase on vibez to drag into mixx.");
                }
                else if (entryType == "free" || entryType == "own")
                {
                    c.isFreeDownload = true;
                    c.licenseTitle = entry["title"].toString().isNotEmpty() ? entry["title"].toString() : tr ("Free Download");
                    c.licenseTerms = entry["terms"].toString().isNotEmpty() ? entry["terms"].toString() : tr ("Free to use in mixx.");
                }
            }
            cards.push_back (std::move (c));
        }

        updateLayout();
        if (browser.coverView != nullptr)
            browser.coverView->setViewPosition (0, 0);
        repaint();
    }

    void setSearchNodes (std::vector<std::unique_ptr<Node>> nodes, const juce::String& emptyMsg)
    {
        searchMode = true;
        searchEmptyText = emptyMsg;
        ownedSearchNodes = std::move (nodes);
        cards.clear();
        selectedIdx = -1;
        hoverIdx = -1;
        hoverBadgeIdx = -1;
        for (const auto& up : ownedSearchNodes)
        {
            auto* n = up.get();
            if (n == nullptr) continue;
            Card c;
            c.node = n;
            c.file = n->file;
            c.name = n->label.isNotEmpty() ? n->label : n->file.getFileNameWithoutExtension();
            c.colour = n->colour;
            c.icon = n->icon;
            c.isFolder = n->folder;
            if (! c.isFolder && n->file != juce::File())
            {
                const auto ext = n->file.getFileExtension().toLowerCase();
                c.ext = ext.trimCharactersAtStart (".").toUpperCase();
                c.isAudio = ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg"
                         || ext == ".aif" || ext == ".aiff" || ext == ".m4a" || ext == ".wv";
            }
            cards.push_back (std::move (c));
        }
        updateLayout();
        if (browser.coverView != nullptr)
            browser.coverView->setViewPosition (0, 0);
        repaint();
    }

    void clearSearchMode()
    {
        if (! std::exchange (searchMode, false))
            return;
        searchEmptyText.clear();
        ownedSearchNodes.clear();
        if (isVibezMode())
        {
            rebuildVibezPage (false);
            return;
        }
        auto* target = currentNode;
        if (target == nullptr && browser.tree != nullptr)
        {
            target = browser.tree->rootNode();
            if (target != nullptr && target->children.size() == 1 && target->children[0]->kind == Kind::project)
                target = target->children[0].get();
        }
        showNode (target, false);
    }

    bool canGoBack() const { return isVibezMode() ? ! vibezBack.empty() : ! backStack.empty(); }
    bool canGoForward() const { return isVibezMode() ? ! vibezFwd.empty() : ! forwardStack.empty(); }
    void goBack()
    {
        if (isVibezMode())
        {
            if (vibezBack.empty()) return;
            vibezFwd.push_back (vibezState);
            vibezState = vibezBack.back();
            vibezBack.pop_back();
            vibezActiveTag = {};
            rebuildVibezPage (false);
            return;
        }
        if (backStack.empty())
            return;
        if (currentNode != nullptr)
            forwardStack.push_back (currentNode);
        auto* target = backStack.back();
        backStack.pop_back();
        showNode (target, false);
    }
    void goForward()
    {
        if (isVibezMode())
        {
            if (vibezFwd.empty()) return;
            vibezBack.push_back (vibezState);
            vibezState = vibezFwd.back();
            vibezFwd.pop_back();
            vibezActiveTag = {};
            rebuildVibezPage (false);
            return;
        }
        if (forwardStack.empty())
            return;
        if (currentNode != nullptr)
            backStack.push_back (currentNode);
        auto* target = forwardStack.back();
        forwardStack.pop_back();
        showNode (target, false);
    }
    void clearTreePointers()
    {
        currentNode = nullptr;
        backStack.clear();
        forwardStack.clear();
        if (! searchMode)
        {
            cards.clear();
            selectedIdx = -1;
            hoverIdx = -1;
            hoverBadgeIdx = -1;
        }
    }

    void resetToTreeRoot()
    {
        searchMode = false;
        searchEmptyText.clear();
        ownedSearchNodes.clear();
        clearTreePointers();
        if (isVibezMode())
        {
            vibezBack.clear();
            vibezFwd.clear();
            vibezState = {};
            vibezActiveTag = {};
            rebuildVibezPage (true);
            return;
        }
        auto* r = browser.tree != nullptr ? browser.tree->rootNode() : nullptr;
        if (r != nullptr && r->children.size() == 1 && r->children[0]->kind == Kind::project)
            r = r->children[0].get();
        showNode (r, false);
    }

    struct SavedLocation
    {
        bool valid = false;
        bool isRoot = false;
        Kind kind = Kind::fsFolder;
        juce::File file;
        juce::String label;
        int collection = -1;
    };

    SavedLocation captureLocation() const
    {
        SavedLocation loc;
        if (currentNode == nullptr)
            return loc;
        loc.valid = true;
        loc.isRoot = (browser.tree != nullptr && currentNode == browser.tree->rootNode());
        loc.kind = currentNode->kind;
        loc.file = currentNode->file;
        loc.label = currentNode->label;
        loc.collection = currentNode->collection;
        return loc;
    }

    Node* findNodeForLocation (Node* start, const SavedLocation& loc, std::vector<Node*>& trail) const
    {
        if (start == nullptr || browser.tree == nullptr || ! loc.valid)
            return nullptr;
        if (loc.isRoot || loc.kind == Kind::project)
            return start;
        browser.tree->ensureChildrenLoaded (*start);
        for (const auto& up : start->children)
        {
            auto* n = up.get();
            if (n == nullptr) continue;
            if (loc.kind == Kind::collection && n->kind == Kind::collection && n->collection == loc.collection)
                { trail.push_back (start); return n; }
            if (loc.kind == Kind::plugins && n->kind == Kind::plugins)
                { trail.push_back (start); return n; }
            if (loc.kind == Kind::category && n->kind == Kind::category && n->label == loc.label)
                { trail.push_back (start); return n; }
            if (loc.file != juce::File() && n->file == loc.file)
                { trail.push_back (start); return n; }
        }
        if (loc.file.isDirectory())
        {
            for (const auto& up : start->children)
            {
                auto* n = up.get();
                if (n != nullptr && n->file.isDirectory() && loc.file.isAChildOf (n->file))
                {
                    trail.push_back (start);
                    if (auto* deep = findNodeForLocation (n, loc, trail))
                        return deep;
                    trail.pop_back();
                }
            }
        }
        if (loc.kind == Kind::category && loc.label.isNotEmpty())
        {
            for (const auto& up : start->children)
            {
                auto* n = up.get();
                if (n != nullptr && (n->kind == Kind::plugins || n->kind == Kind::category || n->kind == Kind::collection))
                {
                    trail.push_back (start);
                    if (auto* deep = findNodeForLocation (n, loc, trail))
                        return deep;
                    trail.pop_back();
                }
            }
        }
        return nullptr;
    }

    void restoreAfterTreeRebuild (const SavedLocation& loc)
    {
        clearTreePointers();
        if (isVibezMode())
        {
            if (searchMode)
                repaint();
            else
                rebuildVibezPage (false);
            return;
        }
        auto* r = browser.tree != nullptr ? browser.tree->rootNode() : nullptr;
        if (r != nullptr && r->children.size() == 1 && r->children[0]->kind == Kind::project)
            r = r->children[0].get();
        std::vector<Node*> trail;
        auto* target = findNodeForLocation (r, loc, trail);
        if (target != nullptr)
            backStack = std::move (trail);
        else
            target = r;
        if (searchMode)
        {
            currentNode = target;
            repaint();
            return;
        }
        showNode (target, false);
    }

    void navigateVibez (VibezNavState next, bool recordHistory = true)
    {
        if (recordHistory)
        {
            vibezBack.push_back (vibezState);
            vibezFwd.clear();
        }
        vibezState = std::move (next);
        vibezActiveTag = {};
        rebuildVibezPage (true);
    }

    static std::pair<juce::String, juce::String> splitArtistTitle (const juce::String& stem)
    {
        const int sep = stem.indexOf (" - ");
        if (sep > 0)
            return { stem.substring (0, sep).trim(), stem.substring (sep + 3).trim() };
        return { juce::String ("vibez"), stem.trim() };
    }

    static bool isAudioExt (const juce::String& extLower)
    {
        return extLower == ".wav" || extLower == ".mp3" || extLower == ".flac" || extLower == ".ogg"
            || extLower == ".aif" || extLower == ".aiff" || extLower == ".m4a" || extLower == ".wv";
    }

    void populateTrackMeta (VibezHitItem& item, const juce::File& f, const std::set<juce::String>& purchasedNames, const juce::var& licJson) const
    {
        item.file = f;
        auto [artist, title] = splitArtistTitle (f.getFileNameWithoutExtension());
        item.title = title.isNotEmpty() ? title : f.getFileNameWithoutExtension();
        item.subtitle = artist;
        item.ext = f.getFileExtension().trimCharactersAtStart (".").toUpperCase();
        const auto key = f.getFileName().toLowerCase();
        const auto entry = licJson.isObject() ? licJson.getProperty (juce::Identifier (key), juce::var()) : juce::var();
        if (entry.isObject())
        {
            if (const auto origTitle = entry["trackTitle"].toString().trim(); origTitle.isNotEmpty())
                item.title = origTitle;
            if (const auto origArtist = entry["trackArtist"].toString().trim(); origArtist.isNotEmpty())
                item.subtitle = origArtist;
            item.coverUrl = entry["coverUrl"].toString().trim();
            item.purchaseUrl = entry["url"].toString().trim();
            auto parseHex = [] (juce::String s) -> juce::Colour {
                s = s.trim().trimCharactersAtStart ("#");
                if (s.length() == 6)
                    return juce::Colour (0xff000000u | (juce::uint32) s.getHexValue32());
                return {};
            };
            item.paletteStart = parseHex (entry["paletteStart"].toString());
            item.paletteEnd = parseHex (entry["paletteEnd"].toString());
        }
        const bool signedIn = vibezapi::loadSession().signedIn;
        const auto entryType = entry.isObject() ? entry["type"].toString().toLowerCase() : juce::String();
        if (! signedIn)
        {
            const bool needBuy = (entryType == "locked" || entryType == "purchased" || entryType == "own");
            item.isLocked = needBuy;
            item.isFreeDownload = ! needBuy;
            item.licenseTitle = needBuy ? tr ("Sign in to Purchase") : tr ("Sign in to Download");
            item.licenseTerms = tr ("Preview only. Sign in to vibez.audio to drag, download, or purchase tracks.");
        }
        else if (purchasedNames.count (key) > 0 || entryType == "purchased")
        {
            item.isPurchased = true;
            item.licenseTitle = entry.isObject() && entry["title"].toString().isNotEmpty()
                                    ? entry["title"].toString() : tr ("Purchased License");
            item.licenseTerms = entry.isObject() && entry["terms"].toString().isNotEmpty()
                                    ? entry["terms"].toString()
                                    : tr ("Commercial license purchased on vibez. Credit producer per license agreement.");
        }
        else if (entryType == "locked")
        {
            item.isLocked = true;
            item.licenseTitle = entry.isObject() && entry["title"].toString().isNotEmpty()
                                    ? entry["title"].toString() : tr ("Purchase Required");
            item.licenseTerms = entry.isObject() && entry["terms"].toString().isNotEmpty()
                                    ? entry["terms"].toString()
                                    : tr ("Preview only. Purchase a license on vibez to drag into your project.");
        }
        else
        {
            item.isFreeDownload = true;
            item.licenseTitle = entry.isObject() && entry["title"].toString().isNotEmpty()
                                    ? entry["title"].toString() : tr ("Free Download");
            item.licenseTerms = entry.isObject() && entry["terms"].toString().isNotEmpty()
                                    ? entry["terms"].toString()
                                    : tr ("Non-profit / demo use only. Credit producer. Purchase a license on vibez for commercial release.");
        }
    }

    static juce::File firstAudioIn (const juce::File& dir)
    {
        if (! dir.isDirectory()) return {};
        for (const auto& e : juce::RangedDirectoryIterator (dir, true, "*", juce::File::findFiles))
            if (isAudioExt (e.getFile().getFileExtension().toLowerCase()))
                return e.getFile();
        return {};
    }

    void rebuildVibezPage (bool scrollToTop)
    {
        vibezItems.clear();
        vibezSections.clear();
        vibezHoverIdx = -1;
        vibezHoverBadgeIdx = -1;
        vibezSelectedIdx = -1;
        vibezDragCandidate = -1;

        const int viewW = getParentComponent() != nullptr ? juce::jmax (360, getParentComponent()->getWidth()) : 900;
        const int rawViewH = getParentComponent() != nullptr ? juce::jmax (104, getParentComponent()->getHeight()) : 124;
        const bool homeFit = (vibezState.page == VibezPage::home);
        const int viewH = homeFit ? rawViewH : juce::jmax (96, rawViewH - 11);
        const int padX = homeFit ? 8 : 12;

        const bool signedIn = vibezapi::loadSession().signedIn;
        const auto vRoot = vibezlikes::rootFolder();
        if (! signedIn)
        {
            vibezlikes::clearAccountCacheIfPresent();
            if (vibezState.page == VibezPage::library
                || (vibezState.page == VibezPage::detail && ! vibezState.detailDir.isAChildOf (vibezlikes::genresRootFolder())))
            {
                vibezState = { VibezPage::home, {}, {}, {}, {} };
            }
        }
        const auto purchasedDir = vRoot.getChildFile ("Purchased");
        std::set<juce::String> purchasedNames;
        if (signedIn && purchasedDir.isDirectory())
            for (const auto& pe : juce::RangedDirectoryIterator (purchasedDir, true, "*", juce::File::findFiles))
                purchasedNames.insert (pe.getFile().getFileName().toLowerCase());
        const auto licJson = juce::JSON::parse (vRoot.getChildFile (".licenses.json"));

        // Pre-warm the public catalog in the background so genre clicks open fast & stale/privated covers prune!
        vibezlikes::warmGenreCatalogAsync ([safe = juce::Component::SafePointer<CoverShelf> (this)] {
            if (safe != nullptr && safe->isVibezMode())
                safe->rebuildVibezPage (false);
        });

        const int secY = homeFit ? 3 : 6;
        const int cardsY = homeFit ? 25 : 32;
        const int availH = juce::jmax (74, viewH - cardsY - (homeFit ? 4 : 6));
        int sqH = juce::jlimit (76, 130, availH);
        int sqW = juce::jlimit (58, 102, sqH - 26);
        int gapX = homeFit ? 4 : 8;

        auto isFileUsable = [&] (const juce::File& f) {
            const auto key = f.getFileName().toLowerCase();
            if (purchasedNames.count (key) > 0)
                return true;
            const auto entry = licJson.isObject() ? licJson.getProperty (juce::Identifier (key), juce::var()) : juce::var();
            if (entry.isObject() && entry["type"].toString().toLowerCase() == "locked")
                return false;
            return true;
        };

        auto collectAudioFiles = [&] (const juce::File& dir, int maxCount) {
            juce::Array<juce::File> out;
            if (! dir.isDirectory()) return out;
            for (const auto& e : juce::RangedDirectoryIterator (dir, false, "*", juce::File::findFiles))
            {
                const auto f = e.getFile();
                if (! f.getFileName().startsWithChar ('.') && isAudioExt (f.getFileExtension().toLowerCase()))
                {
                    if (vibezUsableOnly && ! isFileUsable (f))
                        continue;
                    out.add (f);
                }
            }
            std::sort (out.begin(), out.end(), [] (const juce::File& a, const juce::File& b) {
                return a.getLastModificationTime() > b.getLastModificationTime();
            });
            if (maxCount > 0 && out.size() > maxCount)
                out.resize (maxCount);
            return out;
        };

        auto addSquareTrack = [&] (int xPos, const juce::File& f) {
            VibezHitItem it;
            it.kind = VibezHitItem::Kind::track;
            populateTrackMeta (it, f, purchasedNames, licJson);
            it.bounds = { xPos, cardsY, sqW, sqH };
            const int pad = sqW <= 76 ? 3 : 5;
            const int artSize = sqW - pad * 2;
            const int bSz = sqW <= 72 ? 14 : 16;
            it.badgeBounds = { xPos + pad + artSize - bSz - 2, cardsY + pad + 2, bSz, bSz };
            vibezItems.push_back (std::move (it));
        };

        int curX = padX;
        vibezAllGenresX = 0;

        auto addGenresYouLikeSection = [&] () {
            const int secStart = curX;
            const auto& specs = vibezlikes::genreSpecs();

            // Count genre affinity strictly from the user's liked / recent / purchased tracks (not unrelated browse cache)
            std::map<juce::String, int> genreCounts;
            const auto rotJson = juce::JSON::parse (vRoot.getChildFile (".rotation.json"));
            if (auto* lgObj = rotJson["likedGenres"].getDynamicObject())
            {
                for (const auto& kv : lgObj->getProperties())
                {
                    const int v = (int) kv.value;
                    if (v > 0)
                        genreCounts[kv.name.toString().trim().toLowerCase()] += v;
                }
            }
            if (genreCounts.empty())
            {
                auto tallyDir = [&] (const juce::File& dir) {
                    if (! dir.isDirectory() || ! licJson.isObject()) return;
                    for (const auto& e : juce::RangedDirectoryIterator (dir, false, "*", juce::File::findFiles))
                    {
                        const auto entry = licJson.getProperty (juce::Identifier (e.getFile().getFileName().toLowerCase()), juce::var());
                        if (entry.isObject())
                            if (const auto g = entry["genre"].toString().trim().toLowerCase(); g.isNotEmpty())
                                genreCounts[g] += 2;
                    }
                };
                tallyDir (vRoot.getChildFile ("All"));
                tallyDir (purchasedDir);
            }

            // Weighted random selection of 3 distinct genres based on what the user likes (stable per session, re-rolled on Refresh)
            if (vibezGenreSeed == 0)
                vibezGenreSeed = (juce::int64) juce::Random::getSystemRandom().nextInt64() | 1;
            juce::Random rng (vibezGenreSeed);

            std::vector<double> weights (specs.size(), 0.0);
            bool anyLikedGenre = false;
            for (std::size_t i = 0; i < specs.size(); ++i)
            {
                const auto nameLower = juce::String (specs[i].name).toLowerCase();
                const auto nameCompact = nameLower.removeCharacters (" -_&");
                int hit = 0;
                for (const auto& [gk, gv] : genreCounts)
                {
                    const auto gCompact = gk.removeCharacters (" -_&");
                    if (gk == nameLower || (nameCompact.length() >= 3 && gCompact.contains (nameCompact)))
                        hit += gv;
                }
                if (hit > 0)
                    anyLikedGenre = true;
                // Heavily bias toward liked genres while allowing light discovery across complementary genres
                weights[i] = hit > 0 ? (4.0 + (double) hit * 3.0) : (nameLower == "trending" ? 0.8 : 0.45);
            }
            if (! anyLikedGenre)
            {
                for (std::size_t i = 0; i < specs.size(); ++i)
                {
                    const juce::String s (specs[i].name);
                    weights[i] = (s == "Hip-Hop" || s == "Soul" || s == "Hyperpop" || s == "Indie" || s == "Edm" || s == "Cloud Rap") ? 3.0 : 1.0;
                }
            }

            std::vector<int> picked;
            std::set<int> usedIdx;
            while (picked.size() < 3 && usedIdx.size() < specs.size())
            {
                double totalW = 0.0;
                for (std::size_t i = 0; i < specs.size(); ++i)
                    if (usedIdx.count ((int) i) == 0)
                        totalW += weights[i];
                if (totalW <= 0.0)
                    break;
                double r = rng.nextDouble() * totalW;
                int chosen = -1;
                for (std::size_t i = 0; i < specs.size(); ++i)
                {
                    if (usedIdx.count ((int) i) > 0) continue;
                    r -= weights[i];
                    if (r <= 0.0) { chosen = (int) i; break; }
                }
                if (chosen < 0)
                    for (std::size_t i = 0; i < specs.size(); ++i)
                        if (usedIdx.count ((int) i) == 0) { chosen = (int) i; break; }
                if (chosen >= 0)
                {
                    usedIdx.insert (chosen);
                    picked.push_back (chosen);
                }
            }

            const int heroW = homeFit ? sqW : sqH;
            const auto gRoot = vibezlikes::genresRootFolder();
            juce::StringArray titlePool { "First Listen", "New Favorites", "Underground Picks", "Fresh Finds", "Deep Cuts", "Next Up", "Top Picks" };
            for (int i = titlePool.size() - 1; i > 0; --i)
            {
                const int j = rng.nextInt (i + 1);
                if (i != j)
                    titlePool.getReference (i).swapWith (titlePool.getReference (j));
            }
            std::set<juce::String> usedHeroCovers;
            std::set<juce::String> usedHeroFiles;
            auto pickUniqueCoverForGenre = [&] (const juce::String& genreName, juce::File& outFile, juce::String& outCover) {
                auto tryDir = [&] (const juce::File& dir, bool requireGenreMatch) -> bool {
                    if (! dir.isDirectory()) return false;
                    const auto gLower = genreName.toLowerCase();
                    std::vector<std::pair<juce::File, juce::String>> withCover, fallbackList;
                    for (const auto& e : juce::RangedDirectoryIterator (dir, false, "*", juce::File::findFiles))
                    {
                        const auto f = e.getFile();
                        if (f.getFileName().startsWithChar ('.') || ! isAudioExt (f.getFileExtension().toLowerCase()))
                            continue;
                        const auto key = f.getFileName().toLowerCase();
                        if (usedHeroFiles.count (key) > 0)
                            continue;
                        const auto entry = licJson.isObject() ? licJson.getProperty (juce::Identifier (key), juce::var()) : juce::var();
                        const auto cov = entry.isObject() ? entry["coverUrl"].toString().trim() : juce::String();
                        if (requireGenreMatch && gLower != "trending")
                        {
                            const auto tg = entry.isObject() ? entry["genre"].toString().toLowerCase() : juce::String();
                            if (! tg.contains (gLower))
                                continue;
                        }
                        if (cov.isNotEmpty() && usedHeroCovers.count (cov) == 0)
                            withCover.push_back ({ f, cov });
                        else if (cov.isEmpty() || usedHeroCovers.count (cov) == 0)
                            fallbackList.push_back ({ f, cov });
                    }
                    const auto& pool = ! withCover.empty() ? withCover : fallbackList;
                    if (pool.empty())
                        return false;
                    const auto& choice = pool[(std::size_t) rng.nextInt ((int) pool.size())];
                    outFile = choice.first;
                    outCover = choice.second;
                    if (outCover.isNotEmpty()) usedHeroCovers.insert (outCover);
                    usedHeroFiles.insert (outFile.getFileName().toLowerCase());
                    return true;
                };
                if (tryDir (gRoot.getChildFile (genreName), false)) return;
                if (tryDir (vRoot.getChildFile ("All"), true)) return;
                tryDir (vRoot.getChildFile ("All"), false);
            };
            for (int k = 0; k < 3 && k < (int) picked.size(); ++k)
            {
                const auto& gs = specs[(std::size_t) picked[(std::size_t) k]];
                VibezHitItem it;
                it.kind = VibezHitItem::Kind::genreHero;
                it.genreName = gs.name;
                it.subtitle = juce::String (gs.name).toUpperCase();
                it.title = tr (titlePool[k % titlePool.size()]);
                it.colour = juce::Colour (gs.colour);
                it.iconCode = gs.iconCode;
                pickUniqueCoverForGenre (gs.name, it.file, it.coverUrl);
                it.bounds = { curX, cardsY, heroW, sqH };
                vibezItems.push_back (std::move (it));
                curX += heroW + gapX;
            }

            {
                VibezHitItem more;
                more.kind = VibezHitItem::Kind::viewAllGenres;
                more.title = tr ("View all genres");
                more.subtitle = tr ("15 genres");
                more.colour = juce::Colour (0xff00e5a0);
                more.iconCode = 0xe5c3; // apps grid
                more.bounds = { curX, cardsY, sqW, sqH };
                vibezItems.push_back (std::move (more));
                curX += sqW + gapX;
            }

            vibezSections.push_back ({ signedIn ? tr ("Genres you like") : tr ("Explore genres"),
                                       signedIn ? tr ("Playlists based on tracks you like") : tr ("Preview public tracks — sign in to drag or purchase"),
                                       secStart, secY, curX - secStart - gapX });
            curX += homeFit ? 10 : 18;
        };

        if (vibezState.page == VibezPage::home)
        {
            if (! signedIn)
            {
                lastAutoSyncedUid.clear();
                const auto gRoot = vibezlikes::genresRootFolder();
                juce::Array<juce::File> pubTracks;
                std::set<juce::String> seenPub;
                auto addPubTrack = [&] (const juce::File& f) {
                    if (pubTracks.size() >= 4 || ! f.existsAsFile() || ! isAudioExt (f.getFileExtension().toLowerCase()))
                        return;
                    if (vibezUsableOnly && ! isFileUsable (f))
                        return;
                    if (seenPub.insert (f.getFileName().toLowerCase()).second)
                        pubTracks.add (f);
                };
                for (const auto& f : collectAudioFiles (gRoot.getChildFile ("Trending"), 8))
                    addPubTrack (f);
                if (pubTracks.size() < 4)
                    for (const auto& gs : vibezlikes::genreSpecs())
                    {
                        if (pubTracks.size() >= 4) break;
                        for (const auto& f : collectAudioFiles (gRoot.getChildFile (gs.name), 4))
                            addPubTrack (f);
                    }
                if (pubTracks.isEmpty())
                {
                    vibezlikes::syncGenreAsync ("Trending", [safe = juce::Component::SafePointer<CoverShelf> (this)] {
                        if (safe != nullptr && safe->isVibezMode())
                            safe->rebuildVibezPage (false);
                    });
                }

                const auto& allSpecs = vibezlikes::genreSpecs();
                const int browseCount = juce::jmin (8, (int) allSpecs.size());
                const int totalCards = 1 + pubTracks.size() + 4 + browseCount + 1;
                const int secCount = pubTracks.isEmpty() ? 4 : 5;
                int secExtra = 10;
                gapX = 5;
                const int fixedOverhead = padX * 2 + (totalCards - 1) * gapX + (secCount - 1) * secExtra;
                const int fitW = (viewW - fixedOverhead) / juce::jmax (1, totalCards);
                const int maxWForHeight = juce::jmax (50, availH - 22);
                sqW = juce::jlimit (48, maxWForHeight, fitW);
                sqH = juce::jmin (availH, sqW + 25);

                int rem = viewW - padX * 2 - totalCards * sqW - (totalCards - 1) * gapX - (secCount - 1) * secExtra;
                if (rem > 0 && totalCards > 1)
                {
                    const int addGap = juce::jmin (12 - gapX, rem / (totalCards - 1));
                    if (addGap > 0)
                    {
                        gapX += addGap;
                        rem -= addGap * (totalCards - 1);
                    }
                }
                if (rem > 0 && secCount > 1)
                {
                    const int addSec = rem / (secCount - 1);
                    secExtra += addSec;
                    rem -= addSec * (secCount - 1);
                }
                const int homeSecExtra = secExtra;
                int trailingRem = juce::jmax (0, rem);

                {
                    const int secStart = curX;
                    VibezHitItem signIn;
                    signIn.kind = VibezHitItem::Kind::signInBtn;
                    signIn.title = tr ("Sign in");
                    signIn.subtitle = "vibez.audio";
                    signIn.colour = juce::Colour (0xff00e5a0);
                    signIn.iconCode = 0xea77;
                    signIn.bounds = { curX, cardsY, sqW, sqH };
                    vibezItems.push_back (std::move (signIn));
                    curX += sqW;
                    vibezSections.push_back ({ tr ("Sign in to vibez"), tr ("Drag, download & purchase"), secStart, secY, sqW });
                    curX += homeSecExtra + (trailingRem > 0 ? (--trailingRem, 1) : 0);
                }

                if (! pubTracks.isEmpty())
                {
                    const int secStart = curX;
                    for (int i = 0; i < pubTracks.size(); ++i)
                    {
                        addSquareTrack (curX, pubTracks[i]);
                        curX += sqW + gapX;
                    }
                    vibezSections.push_back ({ tr ("Trending on vibez"), tr ("Click to listen \u00b7 sign in to drag"), secStart, secY, curX - secStart - gapX });
                    curX += homeSecExtra + (trailingRem > 0 ? (--trailingRem, 1) : 0);
                }

                addGenresYouLikeSection();
                curX += (homeSecExtra - 10) + (trailingRem > 0 ? (--trailingRem, 1) : 0);

                if (browseCount > 0)
                {
                    const int secStart = curX;
                    for (int i = 0; i < browseCount; ++i)
                    {
                        const auto& gs = allSpecs[(std::size_t) i];
                        VibezHitItem it;
                        it.kind = VibezHitItem::Kind::folder;
                        it.genreName = gs.name;
                        it.file = gRoot.getChildFile (gs.name);
                        it.title = tr (gs.name);
                        it.subtitle = tr ("Genre");
                        it.colour = juce::Colour (gs.colour);
                        it.iconCode = gs.iconCode;
                        it.bounds = { curX, cardsY, sqW, sqH };
                        vibezItems.push_back (std::move (it));
                        curX += sqW + gapX;
                    }
                    vibezSections.push_back ({ tr ("Browse genres"), tr ("Public catalogs"), secStart, secY, curX - secStart - gapX });
                    curX += homeSecExtra + (trailingRem > 0 ? (--trailingRem, 1) : 0);
                }

                {
                    const int flushX = juce::jmax (curX, viewW - padX - sqW);
                    const int secStart = flushX;
                    VibezHitItem create;
                    create.kind = VibezHitItem::Kind::createBtn;
                    create.title = tr ("Create");
                    create.subtitle = tr ("Sign in");
                    create.colour = juce::Colour (0xff00e5a0);
                    create.iconCode = 0xe145;
                    create.bounds = { flushX, cardsY, sqW, sqH };
                    vibezItems.push_back (std::move (create));
                    curX = flushX + sqW;
                    vibezSections.push_back ({ tr ("Create"), tr ("Online"), secStart, secY, sqW });
                }
            }
            else
            {
            // --- 1. Your rotation: exact top 3 from your account rotation at vibez.audio (.vibez-recent.json -> .rotation.json) ---
            juce::Array<juce::File> rotFiles;
            std::set<juce::String> seenRot;
            const auto allDir = vRoot.getChildFile ("All");
            auto addRotFile = [&] (const juce::File& f) {
                if (rotFiles.size() >= 3 || ! f.existsAsFile() || ! isAudioExt (f.getFileExtension().toLowerCase()))
                    return;
                if (vibezUsableOnly && ! isFileUsable (f))
                    return;
                if (seenRot.insert (f.getFileName().toLowerCase()).second)
                    rotFiles.add (f);
            };
            // Build slug -> local file lookup from .licenses.json so live webview recent slugs resolve immediately
            std::map<juce::String, juce::File> fileBySlug;
            if (auto* licObj = licJson.getDynamicObject())
            {
                for (const auto& kv : licObj->getProperties())
                    if (kv.value.isObject())
                        if (const auto sl = kv.value["slug"].toString().trim(); sl.isNotEmpty())
                        {
                            const auto fname = kv.name.toString();
                            auto cand = allDir.getChildFile (fname);
                            if (! cand.existsAsFile()) cand = purchasedDir.getChildFile (fname);
                            if (cand.existsAsFile())
                                fileBySlug[sl] = cand;
                        }
            }
            if (const auto recVar = juce::JSON::parse (vRoot.getChildFile (".vibez-recent.json")); recVar.isArray())
                for (const auto& sv : *recVar.getArray())
                    if (auto it = fileBySlug.find (sv.toString().trim()); it != fileBySlug.end())
                        addRotFile (it->second);

            if (const auto rotJson = juce::JSON::parse (vRoot.getChildFile (".rotation.json")); rotJson.isObject())
            {
                if (auto* arr = rotJson["rotation"].getArray())
                    for (const auto& fv : *arr)
                    {
                        const auto fname = fv.toString().trim();
                        if (fname.isEmpty()) continue;
                        auto f = allDir.getChildFile (fname);
                        if (! f.existsAsFile()) f = purchasedDir.getChildFile (fname);
                        addRotFile (f);
                    }
                if (rotFiles.size() < 3)
                    if (auto* sarr = rotJson["slugs"].getArray())
                        for (const auto& sv : *sarr)
                            if (auto it = fileBySlug.find (sv.toString().trim()); it != fileBySlug.end())
                                addRotFile (it->second);
            }
            // Fallback only if account rotation hasn't synced yet or has fewer than 3 local tracks
            if (rotFiles.size() < 3)
                for (const auto& f : collectAudioFiles (allDir, 12))
                    addRotFile (f);
            if (rotFiles.size() < 3)
                for (const auto& f : collectAudioFiles (purchasedDir, 6))
                    addRotFile (f);
            if (rotFiles.isEmpty())
            {
                const auto curUid = vibezapi::loadSession().uid;
                if (curUid.isNotEmpty() && lastAutoSyncedUid != curUid)
                {
                    lastAutoSyncedUid = curUid;
                    vibezlikes::syncAsync ([safe = juce::Component::SafePointer<CoverShelf> (this)] {
                        if (safe != nullptr && safe->isVibezMode())
                            safe->rebuildVibezPage (false);
                    });
                }
            }

            // Fit ALL 4 Home sections (Your rotation + Genres you like + From your likes + Create) flush from padX to viewW - padX!
            const int totalCards = rotFiles.size() + 4 + 9 + 1;
            const int secCount = (rotFiles.isEmpty() ? 3 : 4);
            int secExtra = 10; // extra space between sections (on top of gapX)
            gapX = 5;
            const int fixedOverhead = padX * 2 + (totalCards - 1) * gapX + (secCount - 1) * secExtra;
            const int fitW = (viewW - fixedOverhead) / juce::jmax (1, totalCards);
            const int maxWForHeight = juce::jmax (50, availH - 22);
            sqW = juce::jlimit (48, maxWForHeight, fitW);
            sqH = juce::jmin (availH, sqW + 25);

            // Distribute remaining horizontal width evenly across card & section gaps so the last card ends flush with right edge!
            int rem = viewW - padX * 2 - totalCards * sqW - (totalCards - 1) * gapX - (secCount - 1) * secExtra;
            if (rem > 0 && totalCards > 1)
            {
                const int addGap = rem / (totalCards - 1);
                gapX += addGap;
                rem -= addGap * (totalCards - 1);
            }
            if (rem > 0 && secCount > 1)
            {
                const int addSec = rem / (secCount - 1);
                secExtra += addSec;
                rem -= addSec * (secCount - 1);
            }
            const int homeSecExtra = secExtra;
            int trailingRem = juce::jmax (0, rem);

            if (! rotFiles.isEmpty())
            {
                const int secStart = curX;
                for (int i = 0; i < rotFiles.size(); ++i)
                {
                    addSquareTrack (curX, rotFiles[i]);
                    curX += sqW + gapX;
                }
                vibezSections.push_back ({ tr ("Your rotation"), tr ("Liked, saved & recently played"), secStart, secY, curX - secStart - gapX });
                curX += homeSecExtra + (trailingRem > 0 ? (--trailingRem, 1) : 0);
            }

            // --- 2. Genres you like (top 3 listened genres + 4th "View all genres" box) ---
            addGenresYouLikeSection();
            // Adjust gap after Genres you like to match exact homeSecExtra
            curX += (homeSecExtra - 10) + (trailingRem > 0 ? (--trailingRem, 1) : 0);

            // --- 3. From your likes (9 categories including Purchased with shopping-bag icon) ---
            {
                const int secStart = curX;
                struct LikeCat { const char* dir; const char* label; juce::uint32 col; juce::juce_wchar icon; };
                static constexpr LikeCat cats[] = {
                    { "All",         "All",         0xfff43f5e, 0xe87d }, // heart
                    { "Tracks",      "Tracks",      0xff00e5a0, 0xe405 }, // music_note
                    { "Playlists",   "Playlists",   0xff38bdf8, 0xe03d }, // queue_music
                    { "Albums",      "Albums",      0xffa855f7, 0xe019 }, // album
                    { "EPs",         "EPs",         0xfff59e0b, 0xe030 }, // library_music
                    { "Collections", "Collections", 0xff2dd4bf, 0xe53b }, // layers
                    { "Packs",       "Packs",       0xffec4899, 0xe149 }, // archive / inventory
                    { "Kits",        "Kits",        0xff84cc16, 0xe1b8 }, // graphic_eq
                    { "Purchased",   "Purchased",   0xff00e5a0, 0xe8cb }, // shopping_bag
                };
                for (const auto& cat : cats)
                {
                    VibezHitItem it;
                    it.kind = VibezHitItem::Kind::folder;
                    it.file = vRoot.getChildFile (cat.dir);
                    it.title = tr (cat.label);
                    it.subtitle = tr ("Likes");
                    it.colour = juce::Colour (cat.col);
                    it.iconCode = cat.icon;
                    it.bounds = { curX, cardsY, sqW, sqH };
                    vibezItems.push_back (std::move (it));
                    curX += sqW + gapX;
                }
                vibezSections.push_back ({ tr ("From your likes"), tr ("Playlists, kits & releases"), secStart, secY, curX - secStart - gapX });
                curX += homeSecExtra + (trailingRem > 0 ? (--trailingRem, 1) : 0);
            }

            // --- 4. Create (+) button flush with right edge ---
            {
                const int flushX = juce::jmax (curX, viewW - padX - sqW);
                const int secStart = flushX;
                VibezHitItem create;
                create.kind = VibezHitItem::Kind::createBtn;
                create.title = tr ("Create");
                create.subtitle = tr ("Projects");
                create.colour = juce::Colour (0xff00e5a0);
                create.iconCode = 0xe145; // Material '+' add icon
                create.bounds = { flushX, cardsY, sqW, sqH };
                vibezItems.push_back (std::move (create));
                curX = flushX + sqW;
                vibezSections.push_back ({ tr ("Create"), tr ("Online"), secStart, secY, sqW });
            }
            }
        }
        else if (vibezState.page == VibezPage::explore)
        {
            vibezAllGenresX = curX;
            const int secStart = curX;
            const auto& specs = vibezlikes::genreSpecs();
            const int rows = 2;
            const int rowGap = 8;
            const int tileH = juce::jmax (46, (sqH - rowGap) / rows);
            const int tileW = 148;
            const int cols = ((int) specs.size() + rows - 1) / rows;
            for (int i = 0; i < (int) specs.size(); ++i)
            {
                const int col = i / rows;
                const int row = i % rows;
                VibezHitItem it;
                it.kind = VibezHitItem::Kind::genreTile;
                it.genreName = specs[(std::size_t) i].name;
                it.title = tr (specs[(std::size_t) i].name);
                it.colour = juce::Colour (specs[(std::size_t) i].colour);
                it.iconCode = specs[(std::size_t) i].iconCode;
                it.bounds = { secStart + col * (tileW + gapX), cardsY + row * (tileH + rowGap), tileW, tileH };
                vibezItems.push_back (std::move (it));
            }
            curX = secStart + cols * (tileW + gapX);
            vibezSections.push_back ({ tr ("Browse genres"), tr ("Discover sounds, loops, and beats on vibez"), secStart, secY, curX - secStart - gapX });
        }
        else if (vibezState.page == VibezPage::library)
        {
            // Likes categories in 2 rows x 4 cols, then All synced tracks as square cards to the right!
            const int catStart = curX;
            struct LibCat { const char* dir; juce::uint32 col; juce::juce_wchar icon; };
            static constexpr LibCat cats[] = {
                { "All",         0xfff43f5e, 0xe87d },
                { "Tracks",      0xff00e5a0, 0xe405 },
                { "Playlists",   0xff38bdf8, 0xe03d },
                { "Albums",      0xffa855f7, 0xe019 },
                { "EPs",         0xfff59e0b, 0xe030 },
                { "Collections", 0xff2dd4bf, 0xe53b },
                { "Packs",       0xffec4899, 0xe149 },
                { "Kits",        0xff84cc16, 0xe1b8 },
                { "Purchased",   0xff00e5a0, 0xe8cb },
            };
            const int rows = 2;
            const int rowGap = 8;
            const int cH = juce::jmax (46, (sqH - rowGap) / rows);
            const int cW = 136;
            const int cCols = ((int) std::size (cats) + rows - 1) / rows;
            for (int i = 0; i < (int) std::size (cats); ++i)
            {
                const int col = i / rows;
                const int row = i % rows;
                VibezHitItem it;
                it.kind = VibezHitItem::Kind::folder;
                it.file = vRoot.getChildFile (cats[i].dir);
                it.title = tr (cats[i].dir);
                it.subtitle = tr ("Likes");
                it.colour = juce::Colour (cats[i].col);
                it.iconCode = cats[i].icon;
                it.bounds = { catStart + col * (cW + gapX), cardsY + row * (cH + rowGap), cW, cH };
                vibezItems.push_back (std::move (it));
            }
            curX = catStart + cCols * (cW + gapX);
            vibezSections.push_back ({ tr ("From your likes"), tr ("Categories & collections"), catStart, secY, curX - catStart - gapX });
            curX += 18;

            const auto allTracks = collectAudioFiles (vRoot.getChildFile ("All"), 120);
            if (! allTracks.isEmpty())
            {
                const int tStart = curX;
                for (int i = 0; i < allTracks.size(); ++i)
                {
                    addSquareTrack (curX, allTracks[i]);
                    curX += sqW + gapX;
                }
                const auto trackSub = vibezUsableOnly
                                          ? (juce::String (allTracks.size()) + " " + tr ("free / purchased tracks ready to drag"))
                                          : (juce::String (allTracks.size()) + " " + tr ("tracks - click to preview, drag free/purchased into project"));
                vibezSections.push_back ({ tr ("All tracks"), trackSub, tStart, secY, curX - tStart - gapX });
            }
        }
        else if (vibezState.page == VibezPage::detail)
        {
            const int secStart = curX;
            juce::Array<juce::File> subDirs;
            if (vibezState.detailDir.isDirectory())
                for (const auto& e : juce::RangedDirectoryIterator (vibezState.detailDir, false, "*", juce::File::findDirectories))
                    if (! e.getFile().getFileName().startsWithChar ('.'))
                        subDirs.add (e.getFile());
            auto tracks = collectAudioFiles (vibezState.detailDir, 200);
            if (vibezState.detailGenre.isNotEmpty() && ! vibezUsableOnly && tracks.size() > 1)
            {
                juce::Array<juce::File> usableList, paidList;
                for (const auto& f : tracks)
                {
                    if (isFileUsable (f))
                        usableList.add (f);
                    else
                        paidList.add (f);
                }
                juce::Array<juce::File> mixed;
                int ui = 0, pi = 0;
                while (ui < usableList.size() || pi < paidList.size())
                {
                    for (int k = 0; k < 3 && ui < usableList.size(); ++k)
                        mixed.add (usableList[ui++]);
                    if (pi < paidList.size())
                        mixed.add (paidList[pi++]);
                    else if (ui >= usableList.size())
                        break;
                }
                tracks = std::move (mixed);
            }

            // Hashtag filter bar for Likes / detail tracks (top hashtags across the user's liked tracks in this view)
            auto tagsForFile = [&licJson] (const juce::File& f) {
                juce::StringArray out;
                const auto key = f.getFileName().toLowerCase();
                if (licJson.isObject())
                {
                    const auto entry = licJson.getProperty (juce::Identifier (key), juce::var());
                    if (entry.isObject())
                    {
                        if (auto* ta = entry["tags"].getArray())
                            for (const auto& tv : *ta)
                                if (auto s = tv.toString().trim().toLowerCase(); s.isNotEmpty())
                                    out.addIfNotAlreadyThere (s.startsWithChar ('#') ? s : ("#" + s));
                        if (const auto g = entry["genre"].toString().trim().toLowerCase(); g.isNotEmpty())
                            out.addIfNotAlreadyThere ("#" + g);
                    }
                }
                return out;
            };
            std::map<juce::String, int> tagCounts;
            for (const auto& f : tracks)
                for (const auto& tg : tagsForFile (f))
                    tagCounts[tg] += 1;
            std::vector<std::pair<juce::String, int>> topTags (tagCounts.begin(), tagCounts.end());
            std::sort (topTags.begin(), topTags.end(), [] (const auto& a, const auto& b) {
                if (a.second != b.second) return a.second > b.second;
                return a.first < b.first;
            });
            if (topTags.size() > 14)
                topTags.resize (14);

            if (vibezActiveTag.isNotEmpty())
            {
                juce::Array<juce::File> filtered;
                for (const auto& f : tracks)
                    if (tagsForFile (f).contains (vibezActiveTag))
                        filtered.add (f);
                tracks = std::move (filtered);
            }

            // Place clickable hashtag pills in the detail header bar (sharp square pills matching vibez)
            int tagRightX = secStart;
            if (! topTags.empty() && vibezState.detailGenre.isEmpty())
            {
                const int headerReserve = juce::jmax (170, juce::roundToInt (theme::font (13.0f, true).getStringWidthFloat (vibezState.detailTitle)) + 160);
                int tx = secStart + headerReserve;
                const int pillH = 22;
                const int pillY = secY + 2;
                const auto tagFont = theme::font (10.5f, true);
                for (const auto& [tg, cnt] : topTags)
                {
                    juce::ignoreUnused (cnt);
                    const int pw = juce::jmax (54, juce::roundToInt (tagFont.getStringWidthFloat (tg)) + 20);
                    VibezHitItem pill;
                    pill.kind = VibezHitItem::Kind::tagPill;
                    pill.title = tg;
                    pill.bounds = { tx, pillY, pw, pillH };
                    vibezItems.push_back (std::move (pill));
                    tx += pw + 6;
                }
                tagRightX = tx;
            }

            for (int i = 0; i < subDirs.size(); ++i)
            {
                VibezHitItem it;
                it.kind = VibezHitItem::Kind::folder;
                it.file = subDirs[i];
                it.title = subDirs[i].getFileName();
                it.subtitle = vibezState.detailTitle;
                it.colour = vibezState.detailColour;
                const auto fSample = firstAudioIn (subDirs[i]);
                if (fSample.existsAsFile())
                {
                    const auto key = fSample.getFileName().toLowerCase();
                    const auto entry = licJson.isObject() ? licJson.getProperty (juce::Identifier (key), juce::var()) : juce::var();
                    if (entry.isObject())
                        it.coverUrl = entry["coverUrl"].toString().trim();
                }
                it.bounds = { curX, cardsY, sqW, sqH };
                vibezItems.push_back (std::move (it));
                curX += sqW + gapX;
            }
            for (int i = 0; i < tracks.size(); ++i)
            {
                addSquareTrack (curX, tracks[i]);
                curX += sqW + gapX;
            }
            curX = juce::jmax (curX, tagRightX);

            const bool genreStillLoading = vibezState.detailGenre.isNotEmpty()
                                        && (vibezlikes::isGenreSyncing (vibezState.detailGenre)
                                            || (tracks.isEmpty() && subDirs.isEmpty() && vibezSyncedGenres.count (vibezState.detailGenre) == 0));
            const auto tagSuffix = vibezActiveTag.isNotEmpty() ? (" · " + vibezActiveTag) : juce::String();
            const auto subText = genreStillLoading
                                     ? tr ("Loading tracks from vibez...")
                                     : juce::String (tracks.size() + subDirs.size()) + " "
                                           + (vibezUsableOnly ? tr ("free / purchased items") : tr ("items")) + tagSuffix;
            vibezSections.push_back ({ vibezState.detailTitle, subText, secStart, secY, juce::jmax (170, juce::jmin (260, curX - secStart - gapX)) });

            if (vibezState.detailGenre.isNotEmpty() && vibezSyncedGenres.count (vibezState.detailGenre) == 0)
            {
                const auto gName = vibezState.detailGenre;
                vibezSyncedGenres.insert (gName);
                vibezlikes::syncGenreAsync (gName, [safe = juce::Component::SafePointer<CoverShelf> (this), gName] {
                    if (safe != nullptr && safe->isVibezMode() && safe->vibezState.page == VibezPage::detail
                        && safe->vibezState.detailGenre == gName)
                        safe->rebuildVibezPage (false);
                });
            }
        }

        const int finalW = (homeFit && curX + padX <= viewW + 4) ? viewW : juce::jmax (viewW, curX + padX);
        if (browser.coverView != nullptr)
            browser.coverView->setScrollBarsShown (false, finalW > viewW);
        setSize (finalW, viewH);
        if ((scrollToTop || finalW <= viewW) && browser.coverView != nullptr)
            browser.coverView->setViewPosition (0, 0);
        if (onNavChanged) onNavChanged();
        repaint();
    }

    void refresh()
    {
        if (isVibezMode())
        {
            vibezSyncedGenres.clear();
            vibezGenreSeed = (juce::int64) juce::Random::getSystemRandom().nextInt64() | 1;
            rebuildVibezPage (false);
            return;
        }
        if (currentNode != nullptr && browser.tree != nullptr)
            showNode (currentNode, false);
        else
            resetToTreeRoot();
    }
    std::function<void()> onNavChanged;

    struct Card
    {
        Node* node = nullptr;
        juce::File file;
        juce::String name;
        juce::String ext;
        juce::Colour colour;
        Icon icon = Icon::none;
        bool isFolder = false;
        bool isAudio = false;
        bool isHeart = false;
        bool isAutoFilterToggle = false;
        bool isVibezLikes = false;
        bool isGenreTile = false;
        juce::juce_wchar glyphCode = 0;
        bool isPurchased = false;
        bool isFreeDownload = false;
        bool isLocked = false;
        juce::String licenseTitle;
        juce::String licenseTerms;
        juce::String coverUrl;
    };

    void showNode (Node* parent, bool recordHistory = true)
    {
        if (recordHistory && currentNode != nullptr && parent != currentNode)
        {
            backStack.push_back (currentNode);
            forwardStack.clear();
        }
        currentNode = parent;
        cards.clear();
        selectedIdx = -1;
        hoverIdx = -1;
        hoverBadgeIdx = -1;
        if (parent != nullptr && browser.tree != nullptr)
        {
            const auto vRoot = vibezlikes::rootFolder();
            const auto purchasedDir = vRoot.getChildFile ("Purchased");
            std::set<juce::String> purchasedNames;
            if (purchasedDir.isDirectory())
            {
                for (const auto& pe : juce::RangedDirectoryIterator (purchasedDir, true, "*", juce::File::findFiles))
                    purchasedNames.insert (pe.getFile().getFileName().toLowerCase());
            }
            const auto licJson = juce::JSON::parse (vRoot.getChildFile (".licenses.json"));
            const auto gRoot = vibezlikes::genresRootFolder();
            if (parent->file.isDirectory() && parent->file.getParentDirectory() == gRoot)
            {
                const auto gName = parent->file.getFileName();
                vibezlikes::syncGenreAsync (gName, [safe = juce::Component::SafePointer<CoverShelf> (this), parent] {
                    if (safe != nullptr && safe->currentNode == parent && parent != nullptr)
                    {
                        parent->loaded = false;
                        parent->children.clear();
                        safe->showNode (parent, false);
                    }
                });
            }
            browser.tree->ensureChildrenLoaded (*parent);
            if (parent->kind == Kind::collection && parent->collection == 0)
            {
                Card toggle;
                toggle.isAutoFilterToggle = true;
                toggle.isFolder = true;
                const bool on = favAutoFilterState();
                toggle.name = on ? tr ("Auto filter: On") : tr ("Auto filter: Off");
                toggle.colour = on ? theme::colour::accent : theme::colour::textSecondary;
                toggle.glyphCode = 0xe152; // filter_list
                cards.push_back (std::move (toggle));
            }
            for (const auto& up : parent->children)
            {
                auto* n = up.get();
                if (n == nullptr)
                    continue;
                Card c;
                c.node = n;
                c.file = n->file;
                c.name = n->label.isNotEmpty() ? n->label : (n->file != juce::File() ? (n->folder ? n->file.getFileName() : n->file.getFileNameWithoutExtension()) : juce::String());
                c.colour = n->colour;
                c.icon = n->icon;
                c.isFolder = n->folder || n->kind == Kind::fsFolder || n->kind == Kind::collection || n->kind == Kind::category || n->kind == Kind::plugins || n->kind == Kind::project;
                c.isHeart = (n->kind == Kind::collection && n->collection == 0);
                if (c.isFolder && n->file == vRoot && c.name == tr ("Likes"))
                    c.isVibezLikes = true;
                else if (c.isFolder && n->file == gRoot)
                    c.glyphCode = 0xe5c3; // apps / genres grid
                else if (c.isFolder && n->file.getParentDirectory() == gRoot)
                {
                    for (const auto& gs : vibezlikes::genreSpecs())
                        if (n->file.getFileName().equalsIgnoreCase (gs.name))
                        {
                            c.isGenreTile = true;
                            c.colour = juce::Colour (gs.colour);
                            c.glyphCode = gs.iconCode;
                            break;
                        }
                }
                if (! c.isFolder && n->file != juce::File())
                {
                    const auto ext = n->file.getFileExtension().toLowerCase();
                    c.ext = ext.trimCharactersAtStart (".").toUpperCase();
                    c.isAudio = ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg" || ext == ".aif" || ext == ".aiff" || ext == ".m4a" || ext == ".wv";
                    if (c.isAudio && n->file.isAChildOf (vRoot))
                    {
                        const auto key = n->file.getFileName().toLowerCase();
                        const auto entry = licJson.isObject() ? licJson.getProperty (juce::Identifier (key), juce::var()) : juce::var();
                        if (entry.isObject())
                            c.coverUrl = entry["coverUrl"].toString().trim();
                        const auto entryType = entry.isObject() ? entry["type"].toString().toLowerCase() : juce::String();
                        if (purchasedNames.count (key) > 0 || entryType == "purchased")
                        {
                            c.isPurchased = true;
                            c.licenseTitle = entry.isObject() && entry["title"].toString().isNotEmpty()
                                                 ? entry["title"].toString() : tr ("Purchased License");
                            c.licenseTerms = entry.isObject() && entry["terms"].toString().isNotEmpty()
                                                 ? entry["terms"].toString()
                                                 : tr ("Commercial license purchased on vibez. Credit producer per license agreement.");
                        }
                        else if (entryType == "locked")
                        {
                            c.isLocked = true;
                            c.licenseTitle = entry.isObject() && entry["title"].toString().isNotEmpty()
                                                 ? entry["title"].toString() : tr ("Purchase Required");
                            c.licenseTerms = entry.isObject() && entry["terms"].toString().isNotEmpty()
                                                 ? entry["terms"].toString()
                                                 : tr ("Preview only. Purchase a license on vibez to drag into your project.");
                        }
                        else
                        {
                            c.isFreeDownload = true;
                            c.licenseTitle = entry.isObject() && entry["title"].toString().isNotEmpty()
                                                 ? entry["title"].toString() : tr ("Free Download");
                            c.licenseTerms = entry.isObject() && entry["terms"].toString().isNotEmpty()
                                                 ? entry["terms"].toString()
                                                 : tr ("Non-profit / demo use only. Credit producer. Purchase a license on vibez for commercial release.");
                        }
                    }
                }
                cards.push_back (std::move (c));
            }
        }
        updateLayout();
        if (onNavChanged) onNavChanged();
        repaint();
    }

    struct GridMetrics
    {
        int rows = 2;
        int tileW = 64;
        int tileH = 64;
        int gapX = 6;
        int gapY = 5;
        int padX = 8;
        int y0 = 4;
        bool compactRow = false;
    };

    GridMetrics gridMetrics() const
    {
        const int viewW = getParentComponent() != nullptr ? getParentComponent()->getWidth() : 800;
        const int viewH = getParentComponent() != nullptr ? getParentComponent()->getHeight() : getHeight();
        const int usableH = juce::jmax (110, viewH - 10); // leave room for horizontal scrollbar
        const int n = (int) cards.size();

        // Adaptive grid density: 1x1 -> 2x2 -> 3x3 -> 4x4 max based on file count & viewport capacity
        const int tile1 = juce::jlimit (76, 108, usableH - 6);
        const int fit1 = juce::jmax (1, (viewW - 16) / (tile1 + 8));

        const int tile2 = juce::jlimit (50, 96, (usableH - 5 - 6) / 2);
        const int fit2 = juce::jmax (fit1 + 1, 2 * juce::jmax (1, (viewW - 16) / (tile2 + 6)));

        const int tile3H = juce::jlimit (32, 80, (usableH - 8 - 4) / 3);
        const bool compact3 = (tile3H < 40);
        const int tile3W = compact3 ? 156 : tile3H;
        const int fit3 = juce::jmax (fit2 + 24, 3 * juce::jmax (1, (viewW - 16) / (tile3W + 5)));

        if (n <= fit1)
        {
            const int y0 = juce::jmax (3, (usableH - tile1) / 2);
            return { 1, tile1, tile1, 8, 6, 8, y0, false };
        }
        if (n <= fit2)
        {
            constexpr int rows = 2;
            constexpr int gapX = 6, gapY = 5, padX = 8;
            const int totalH = rows * tile2 + (rows - 1) * gapY;
            const int y0 = juce::jmax (3, (usableH - totalH) / 2);
            return { rows, tile2, tile2, gapX, gapY, padX, y0, false };
        }
        if (n <= fit3)
        {
            constexpr int rows = 3;
            constexpr int gapX = 5, gapY = 4, padX = 8;
            const int totalH = rows * tile3H + (rows - 1) * gapY;
            const int y0 = juce::jmax (2, (usableH - totalH) / 2);
            return { rows, tile3W, tile3H, gapX, gapY, padX, y0, compact3 };
        }
        {
            constexpr int rows = 4;
            constexpr int gapX = 5, gapY = 3, padX = 8;
            const int tileH = juce::jlimit (24, 72, (usableH - gapY * (rows - 1) - 4) / rows);
            const bool compact = (tileH < 40);
            const int tileW = compact ? 152 : tileH;
            const int totalH = rows * tileH + (rows - 1) * gapY;
            const int y0 = juce::jmax (2, (usableH - totalH) / 2);
            return { rows, tileW, tileH, gapX, gapY, padX, y0, compact };
        }
    }

    juce::Rectangle<int> cardRect (int idx) const
    {
        const auto m = gridMetrics();
        const int col = idx / m.rows;
        const int row = idx % m.rows;
        return { m.padX + col * (m.tileW + m.gapX), m.y0 + row * (m.tileH + m.gapY), m.tileW, m.tileH };
    }

    void ensureCardVisible (int idx)
    {
        if (browser.coverView == nullptr || idx < 0 || idx >= (int) cards.size())
            return;
        const auto r = cardRect (idx);
        const int viewX = browser.coverView->getViewPositionX();
        const int viewW = browser.coverView->getWidth();
        const int maxX = juce::jmax (0, getWidth() - viewW);
        int targetX = viewX;
        if (r.getX() - 8 < viewX)
            targetX = juce::jmax (0, r.getX() - 8);
        else if (r.getRight() + 8 > viewX + viewW)
            targetX = juce::jmin (maxX, r.getRight() + 8 - viewW);
        if (targetX != viewX)
            browser.coverView->setViewPosition (targetX, 0);
    }

    // Keyboard navigation on the 2-row horizontal square grid:
    // dCol (-1/+1) moves Left/Right across columns; dRow (-1/+1) moves Up/Down between rows (wrapping to adjacent column at ends).
    bool navigateGrid (int dCol, int dRow, bool loadIntoChannel)
    {
        if (showingVibezHome())
        {
            std::vector<int> trackIndices;
            for (int i = 0; i < (int) vibezItems.size(); ++i)
                if (vibezItems[(std::size_t) i].kind == VibezHitItem::Kind::track)
                    trackIndices.push_back (i);
            if (trackIndices.empty())
                return false;
            const int stepDir = (dCol != 0 ? dCol : dRow);
            int pos = -1;
            for (int i = 0; i < (int) trackIndices.size(); ++i)
                if (trackIndices[(std::size_t) i] == vibezSelectedIdx) { pos = i; break; }
            pos = pos < 0 ? (stepDir >= 0 ? 0 : (int) trackIndices.size() - 1)
                          : juce::jlimit (0, (int) trackIndices.size() - 1, pos + stepDir);
            vibezSelectedIdx = trackIndices[(std::size_t) pos];
            const auto& it = vibezItems[(std::size_t) vibezSelectedIdx];
            if (browser.coverView != nullptr)
            {
                const int vx = browser.coverView->getViewPositionX();
                const int vw = browser.coverView->getWidth();
                const int maxX = juce::jmax (0, getWidth() - vw);
                if (it.bounds.getX() - 10 < vx)
                    browser.coverView->setViewPosition (juce::jmax (0, it.bounds.getX() - 10), 0);
                else if (it.bounds.getRight() + 10 > vx + vw)
                    browser.coverView->setViewPosition (juce::jmin (maxX, it.bounds.getRight() + 10 - vw), 0);
            }
            if (it.file.existsAsFile())
            {
                browser.fileSelected (it.file, true);
                if (loadIntoChannel && browser.onLoadIntoChannel && requireVibezSignIn (it.file, &browser))
                    browser.onLoadIntoChannel (it.file);
            }
            repaint();
            return true;
        }

        const int count = (int) cards.size();
        if (count == 0)
            return false;
        const auto m = gridMetrics();
        int next = selectedIdx;
        if (next < 0 || next >= count)
        {
            next = (dCol < 0 || dRow < 0) ? (count - 1) : 0;
        }
        else if (dCol != 0)
        {
            const int cand = next + dCol * m.rows;
            next = juce::jlimit (0, count - 1, cand);
        }
        else if (dRow != 0)
        {
            next = juce::jlimit (0, count - 1, next + dRow);
        }
        if (loadIntoChannel)
        {
            // Shift+Arrow skips folders and lands on the next loadable file
            const int dir = (dCol < 0 || dRow < 0) ? -1 : 1;
            int probe = next;
            for (int guard = 0; guard < count; ++guard)
            {
                if (! cards[(std::size_t) probe].isFolder && cards[(std::size_t) probe].file.existsAsFile())
                { next = probe; break; }
                probe += dir;
                if (probe < 0 || probe >= count) break;
            }
        }
        selectedIdx = next;
        ensureCardVisible (selectedIdx);
        const auto& c = cards[(std::size_t) selectedIdx];
        if (! c.isFolder && c.file.existsAsFile())
        {
            browser.fileSelected (c.file, true);
            if (loadIntoChannel && browser.onLoadIntoChannel && requireVibezSignIn (c.file, &browser))
                browser.onLoadIntoChannel (c.file);
        }
        repaint();
        return true;
    }

    bool activateSelectedCard()
    {
        if (showingVibezHome())
        {
            if (vibezSelectedIdx >= 0 && vibezSelectedIdx < (int) vibezItems.size())
            {
                const auto& it = vibezItems[(std::size_t) vibezSelectedIdx];
                if (it.kind == VibezHitItem::Kind::track && it.file.existsAsFile())
                {
                    if (! requireVibezSignIn (it.file, &browser))
                        return true;
                    if (! browser.onLoadIntoChannel || ! browser.onLoadIntoChannel (it.file))
                        browser.openFile (it.file);
                    return true;
                }
            }
            return false;
        }
        if (selectedIdx < 0 || selectedIdx >= (int) cards.size())
            return false;
        const auto& c = cards[(std::size_t) selectedIdx];
        if (c.isAutoFilterToggle)
        {
            setFavAutoFilterOn (! favAutoFilterState());
            browser.rebuildTree();
            return true;
        }
        if (c.isFolder && c.node != nullptr)
        {
            showNode (c.node, true);
            if (! cards.empty())
            {
                selectedIdx = 0;
                ensureCardVisible (0);
                repaint();
            }
            return true;
        }
        if (c.node != nullptr && c.node->kind == Kind::plugin && c.node->activate)
        {
            c.node->activate();
            return true;
        }
        if (! c.isFolder && c.file.existsAsFile())
        {
            if (! requireVibezSignIn (c.file, &browser))
                return true;
            if (! browser.onLoadIntoChannel || ! browser.onLoadIntoChannel (c.file))
                browser.openFile (c.file);
            return true;
        }
        return false;
    }

    void updateLayout()
    {
        if (showingVibezHome())
        {
            rebuildVibezPage (false);
            return;
        }
        const auto m = gridMetrics();
        const int parentW = getParentComponent() != nullptr ? getParentComponent()->getWidth() : 200;
        const int viewH = getParentComponent() != nullptr ? getParentComponent()->getHeight() : (m.rows * m.tileH + 16);
        const int cols = ((int) cards.size() + m.rows - 1) / m.rows;
        const int totalW = juce::jmax (parentW, m.padX * 2 + cols * (m.tileW + m.gapX));
        const int minH = m.y0 * 2 + m.rows * m.tileH + (m.rows - 1) * m.gapY;
        setSize (totalW, juce::jmax (minH, viewH));
    }

    void paintVibezMode (juce::Graphics& g)
    {
        using namespace theme;
        const auto clip = g.getClipBounds();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff0e1b14), 0.0f, 0.0f,
                                                 juce::Colour (0xff080c0a), 0.0f, (float) getHeight(), false));
        g.fillRect (clip);

        // Side-by-side section headers (with subtle divider between horizontal sections)
        const bool compactHome = (vibezState.page == VibezPage::home);
        for (int s = 0; s < (int) vibezSections.size(); ++s)
        {
            const auto& sec = vibezSections[(std::size_t) s];
            if (s > 0)
            {
                g.setColour (juce::Colour (0xff1c2b22));
                g.fillRect (sec.x - (compactHome ? 8 : 12), sec.y + 2, 1, juce::jmax (40, getHeight() - sec.y - 6));
            }
            if (sec.x + sec.w + 80 < clip.getX() || sec.x > clip.getRight())
                continue;
            const int titleW = juce::jmax (compactHome ? sec.w : 140, sec.w);
            g.setColour (juce::Colours::white.withAlpha (0.95f));
            g.setFont (font (compactHome ? 11.0f : 13.0f, true));
            g.drawText (sec.title, sec.x, sec.y, titleW, compactHome ? 12 : 15, juce::Justification::centredLeft, true);
            if (sec.subtitle.isNotEmpty())
            {
                g.setColour (juce::Colour (0xff8ca095));
                g.setFont (font (compactHome ? 8.0f : 9.0f, false));
                g.drawText (sec.subtitle, sec.x, sec.y + (compactHome ? 11 : 14), titleW, compactHome ? 10 : 12, juce::Justification::centredLeft, true);
            }
        }

        for (int i = 0; i < (int) vibezItems.size(); ++i)
        {
            const auto& it = vibezItems[(std::size_t) i];
            if (! it.bounds.intersects (clip))
                continue;
            const bool hov = (i == vibezHoverIdx);
            const bool sel = (i == vibezSelectedIdx);
            const auto rf = it.bounds.toFloat();

            if (it.kind == VibezHitItem::Kind::navPill)
            {
                const bool active = (vibezState.page == it.navTarget);
                g.setColour (active ? juce::Colour (0xff1a2e22) : hov ? juce::Colour (0xff142019) : juce::Colours::transparentBlack);
                g.fillRect (rf);
                if (active)
                {
                    g.setColour (juce::Colour (0xff00e5a0).withAlpha (0.55f));
                    g.drawRect (rf.reduced (0.5f), 1.0f);
                }
                g.setColour (active ? juce::Colours::white : juce::Colour (0xff9ab0a3));
                g.setFont (font (10.5f, active));
                g.drawText (it.title, it.bounds, juce::Justification::centred);
            }
            else if (it.kind == VibezHitItem::Kind::tagPill)
            {
                const bool on = (vibezActiveTag == it.title);
                g.setColour (on ? juce::Colour (0xff123326) : hov ? juce::Colour (0xff1c2920) : juce::Colour (0xff151e17));
                g.fillRect (rf);
                g.setColour (on ? juce::Colour (0xff00e5a0) : hov ? juce::Colour (0xff3c5243) : juce::Colour (0xff2b3c2f));
                g.drawRect (rf.reduced (0.5f), on ? 1.2f : 1.0f);
                g.setColour (on ? juce::Colour (0xff00e5a0) : juce::Colour (0xffcfdcd3));
                g.setFont (font (10.5f, true));
                g.drawText (it.title, it.bounds, juce::Justification::centred);
            }
            else if (it.kind == VibezHitItem::Kind::filterToggle)
            {
                const bool on = vibezUsableOnly;
                g.setColour (on ? juce::Colour (0xff123326) : hov ? juce::Colour (0xff16241d) : juce::Colour (0xff101814));
                g.fillRect (rf);
                g.setColour (on ? juce::Colour (0xff00e5a0) : hov ? juce::Colour (0xff344e40) : juce::Colour (0xff24362c));
                g.drawRect (rf.reduced (0.5f), on ? 1.1f : 0.9f);
                const auto dot = juce::Rectangle<float> (rf.getX() + 7.0f, rf.getCentreY() - 3.0f, 6.0f, 6.0f);
                g.setColour (on ? juce::Colour (0xff00e5a0) : juce::Colour (0xff567063));
                g.fillRect (dot);
                g.setColour (on ? juce::Colour (0xff00e5a0) : juce::Colour (0xffb4c7bc));
                g.setFont (font (10.0f, on));
                g.drawText (it.title, it.bounds.withTrimmedLeft (16), juce::Justification::centredLeft);
            }
            else if (it.kind == VibezHitItem::Kind::backBtn)
            {
                g.setColour (hov ? juce::Colour (0xff1b2a22) : juce::Colour (0xff121b16));
                g.fillRect (rf);
                g.setColour (juce::Colour (0xff2b3f34));
                g.drawRect (rf.reduced (0.5f), 0.9f);
                g.setColour (juce::Colours::white.withAlpha (0.9f));
                g.setFont (font (10.0f, true));
                g.drawText (it.title, it.bounds, juce::Justification::centred);
            }
            else if (it.kind == VibezHitItem::Kind::viewAllLib)
            {
                g.setColour (hov ? juce::Colour (0xff4effc4) : juce::Colour (0xff00e5a0));
                g.setFont (font (10.5f, true));
                g.drawText (it.title, it.bounds, juce::Justification::centredRight);
            }
            else if (it.kind == VibezHitItem::Kind::viewAllGenres || it.kind == VibezHitItem::Kind::createBtn
                     || it.kind == VibezHitItem::Kind::signInBtn)
            {
                const bool isCreate = (it.kind == VibezHitItem::Kind::createBtn || it.kind == VibezHitItem::Kind::signInBtn);
                const float pad = rf.getWidth() <= 76.0f ? 3.0f : 5.0f;
                g.setColour (hov ? juce::Colour (0xff192c22) : juce::Colour (0xff111b16));
                g.fillRect (rf);
                g.setColour (hov ? juce::Colour (0xff00e5a0) : isCreate ? juce::Colour (0xff00e5a0).withAlpha (0.55f) : juce::Colour (0xff263a2f));
                g.drawRect (rf.reduced (0.5f), (hov || isCreate) ? 1.2f : 1.0f);
                const float artSz = rf.getWidth() - pad * 2.0f;
                const auto artBox = juce::Rectangle<float> (rf.getX() + pad, rf.getY() + pad, artSz, artSz);
                g.setColour (juce::Colour (0xff00e5a0).withAlpha (hov ? 0.22f : isCreate ? 0.14f : 0.10f));
                g.fillRect (artBox);
                const float iconSz = juce::jlimit (18.0f, 30.0f, artSz * 0.44f);
                icons::drawGoogle (g, it.iconCode != 0 ? it.iconCode : (juce::juce_wchar) (isCreate ? 0xe145 : 0xe5c3),
                                   artBox.withSizeKeepingCentre (iconSz, iconSz), juce::Colour (0xff00e5a0));
                const bool tight = rf.getWidth() <= 76.0f;
                g.setColour (juce::Colours::white.withAlpha (0.95f));
                g.setFont (font (tight ? 8.5f : 10.0f, true));
                g.drawFittedText (it.title, { it.bounds.getX() + (int) pad, (int) artBox.getBottom() + 2, it.bounds.getWidth() - (int) (pad * 2), 11 },
                                  juce::Justification::centredLeft, 1, 0.72f);
                g.setColour (juce::Colour (0xff00e5a0).withAlpha (0.85f));
                g.setFont (font (tight ? 7.5f : 8.5f, false));
                g.drawFittedText (it.subtitle, { it.bounds.getX() + (int) pad, (int) artBox.getBottom() + 13, it.bounds.getWidth() - (int) (pad * 2), 10 },
                                  juce::Justification::centredLeft, 1, 0.75f);
            }
            else if (it.kind == VibezHitItem::Kind::genreTile)
            {
                g.setGradientFill (juce::ColourGradient (it.colour.brighter (hov ? 0.14f : 0.04f), rf.getTopLeft(),
                                                         it.colour.darker (0.22f), rf.getBottomRight(), false));
                g.fillRect (rf);
                if (hov)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.35f));
                    g.drawRect (rf.reduced (0.5f), 1.2f);
                }
                g.setColour (juce::Colours::white);
                g.setFont (font (12.0f, true));
                g.drawFittedText (it.title, it.bounds.reduced (10, 8), juce::Justification::topLeft, 1, 0.85f);
                icons::drawGoogle (g, it.iconCode != 0 ? it.iconCode : (juce::juce_wchar) 0xe405,
                                   juce::Rectangle<float> (rf.getRight() - 28.0f, rf.getBottom() - 28.0f, 20.0f, 20.0f),
                                   juce::Colours::white.withAlpha (0.90f));
            }
            else if (it.kind == VibezHitItem::Kind::genreHero)
            {
                juce::Image art;
                if (it.file.existsAsFile())
                    art = getOrRequestArt (it.file, it.coverUrl);
                if (art.isValid())
                {
                    juce::Graphics::ScopedSaveState ss (g);
                    juce::Path clipP;
                    clipP.addRectangle (rf);
                    g.reduceClipRegion (clipP);
                    g.drawImage (art, rf, juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
                    g.setGradientFill (juce::ColourGradient (it.colour.withAlpha (0.12f), rf.getTopLeft(),
                                                             it.colour.darker (0.65f).withAlpha (0.88f), rf.getBottomLeft(), false));
                    g.fillRect (rf);
                }
                else
                {
                    g.setGradientFill (juce::ColourGradient (it.colour.brighter (0.08f), rf.getTopLeft(),
                                                             it.colour.darker (0.55f), rf.getBottomRight(), false));
                    g.fillRect (rf);
                    icons::drawGoogle (g, it.iconCode != 0 ? it.iconCode : (juce::juce_wchar) 0xe405,
                                       rf.withSizeKeepingCentre (38.0f, 38.0f).translated (0.0f, -10.0f),
                                       juce::Colours::white.withAlpha (0.28f));
                }
                g.setColour (hov ? juce::Colours::white.withAlpha (0.45f) : juce::Colours::white.withAlpha (0.10f));
                g.drawRect (rf.reduced (0.5f), hov ? 1.3f : 0.8f);

                const bool tight = rf.getWidth() <= 76.0f;
                const int txPad = tight ? 4 : 8;
                g.setColour (juce::Colours::white.withAlpha (0.82f));
                g.setFont (font (tight ? 7.5f : 8.5f, true));
                g.drawFittedText (it.subtitle, { it.bounds.getX() + txPad, it.bounds.getBottom() - (tight ? 23 : 30), it.bounds.getWidth() - txPad * 2, 10 },
                                  juce::Justification::centredLeft, 1, 0.75f);
                g.setColour (juce::Colours::white);
                g.setFont (font (tight ? 9.0f : 11.5f, true));
                g.drawFittedText (it.title, juce::Rectangle<int> (it.bounds.getX() + txPad, it.bounds.getBottom() - (tight ? 13 : 19), it.bounds.getWidth() - txPad * 2, tight ? 12 : 16),
                                  juce::Justification::centredLeft, 1, 0.75f);
            }
            else if (it.kind == VibezHitItem::Kind::folder)
            {
                const bool compactRow = it.bounds.getHeight() <= 68;
                g.setColour (hov ? juce::Colour (0xff19261f) : juce::Colour (0xff111915));
                g.fillRect (rf);
                g.setColour (hov ? it.colour.withAlpha (0.65f) : juce::Colour (0xff1f2d25));
                g.drawRect (rf.reduced (0.5f), 1.0f);
                if (compactRow)
                {
                    const int iSz = juce::jmax (28, it.bounds.getHeight() - 12);
                    const auto iconBox = juce::Rectangle<float> (rf.getX() + 6.0f, rf.getY() + 6.0f, (float) iSz, (float) iSz);
                    g.setColour (it.colour.withAlpha (0.16f));
                    g.fillRect (iconBox);
                    if (it.iconCode != 0)
                        icons::drawGoogle (g, it.iconCode, iconBox.withSizeKeepingCentre (20.0f, 20.0f), it.colour);
                    else
                        icons::draw (g, Icon::folder, iconBox.withSizeKeepingCentre (18.0f, 18.0f), it.colour);
                    const int tx = (int) iconBox.getRight() + 8;
                    const int tw = juce::jmax (30, it.bounds.getRight() - tx - 6);
                    g.setColour (juce::Colours::white.withAlpha (0.94f));
                    g.setFont (font (11.0f, true));
                    g.drawFittedText (it.title, { tx, it.bounds.getY() + 8, tw, 16 }, juce::Justification::centredLeft, 1, 0.85f);
                    g.setColour (juce::Colour (0xff8ca095));
                    g.setFont (font (9.0f, false));
                    g.drawFittedText (it.subtitle, { tx, it.bounds.getY() + 24, tw, 14 }, juce::Justification::centredLeft, 1, 0.85f);
                }
                else
                {
                    const bool tight = rf.getWidth() <= 76.0f;
                    const float pad = tight ? 3.0f : 5.0f;
                    const float artSz = rf.getWidth() - pad * 2.0f;
                    const auto artBox = juce::Rectangle<float> (rf.getX() + pad, rf.getY() + pad, artSz, artSz);
                    juce::Image art;
                    if (it.coverUrl.isNotEmpty())
                        art = getOrRequestArt (it.file, it.coverUrl);
                    if (art.isValid())
                    {
                        juce::Graphics::ScopedSaveState ss (g);
                        juce::Path cp; cp.addRectangle (artBox);
                        g.reduceClipRegion (cp);
                        g.drawImage (art, artBox, juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
                    }
                    else
                    {
                        g.setGradientFill (juce::ColourGradient (it.colour.withAlpha (0.28f), artBox.getTopLeft(),
                                                                 juce::Colour (0xff0c130f), artBox.getBottomRight(), false));
                        g.fillRect (artBox);
                        const float iconSz = juce::jlimit (18.0f, 30.0f, artSz * 0.44f);
                        if (it.iconCode != 0)
                            icons::drawGoogle (g, it.iconCode, artBox.withSizeKeepingCentre (iconSz, iconSz), it.colour);
                        else
                            icons::draw (g, Icon::folder, artBox.withSizeKeepingCentre (iconSz, iconSz), it.colour);
                    }
                    g.setColour (juce::Colours::white.withAlpha (0.94f));
                    g.setFont (font (tight ? 8.5f : 10.0f, true));
                    g.drawFittedText (it.title, { it.bounds.getX() + (int) pad, (int) artBox.getBottom() + 2, it.bounds.getWidth() - (int) (pad * 2), 11 },
                                      juce::Justification::centredLeft, 1, 0.75f);
                    g.setColour (juce::Colour (0xff8ca095));
                    g.setFont (font (tight ? 7.5f : 8.5f, false));
                    g.drawFittedText (it.subtitle, { it.bounds.getX() + (int) pad, (int) artBox.getBottom() + 13, it.bounds.getWidth() - (int) (pad * 2), 10 },
                                      juce::Justification::centredLeft, 1, 0.78f);
                }
            }
            else if (it.kind == VibezHitItem::Kind::track)
            {
                // Square cover-art track card
                g.setColour (sel ? juce::Colour (0xff1c2e24) : hov ? juce::Colour (0xff17241d) : juce::Colour (0xff111915));
                g.fillRect (rf);
                g.setColour (sel ? juce::Colour (0xff00e5a0) : hov ? juce::Colour (0xff2e4438) : juce::Colour (0xff1f2d25));
                g.drawRect (rf.reduced (0.5f), sel ? 1.2f : 0.9f);

                const bool tight = rf.getWidth() <= 76.0f;
                const float pad = tight ? 3.0f : 5.0f;
                const float artSz = rf.getWidth() - pad * 2.0f;
                const auto artBox = juce::Rectangle<float> (rf.getX() + pad, rf.getY() + pad, artSz, artSz);
                auto art = getOrRequestArt (it.file, it.coverUrl);
                if (art.isValid())
                {
                    juce::Graphics::ScopedSaveState ss (g);
                    juce::Path cp; cp.addRectangle (artBox);
                    g.reduceClipRegion (cp);
                    g.drawImage (art, artBox, juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
                }
                else if (! it.paletteStart.isTransparent() || ! it.paletteEnd.isTransparent())
                {
                    const auto c1 = ! it.paletteStart.isTransparent() ? it.paletteStart : it.paletteEnd;
                    const auto c2 = ! it.paletteEnd.isTransparent() ? it.paletteEnd : c1.darker (0.35f);
                    g.setGradientFill (juce::ColourGradient (c1, artBox.getTopLeft(), c2, artBox.getBottomRight(), false));
                    g.fillRect (artBox);
                }
                else
                {
                    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1a2c22), artBox.getTopLeft(),
                                                             juce::Colour (0xff0d1511), artBox.getBottomRight(), false));
                    g.fillRect (artBox);
                    icons::drawGoogle (g, 0xe405, artBox.withSizeKeepingCentre (26.0f, 26.0f), juce::Colour (0xff00e5a0).withAlpha (0.85f));
                }

                // Purchased ($) or Free Download (↓) badge in top-right corner of cover art
                const auto badge = it.badgeBounds.toFloat();
                if (it.isPurchased)
                {
                    g.setColour (juce::Colour (0xe00b2a1e));
                    g.fillEllipse (badge);
                    g.setColour (colour::accent);
                    g.drawEllipse (badge.reduced (0.5f), 1.1f);
                    g.setFont (font (10.0f, true));
                    g.drawText ("$", it.badgeBounds, juce::Justification::centred);
                }
                else if (it.isFreeDownload)
                {
                    g.setColour (juce::Colour (0xc80d141c));
                    g.fillEllipse (badge);
                    g.setColour (colour::vibezAqua.withAlpha (0.85f));
                    g.drawEllipse (badge.reduced (0.5f), 1.0f);
                    const float cx = badge.getCentreX(), cy = badge.getCentreY();
                    juce::Path dl;
                    dl.startNewSubPath (cx, cy - 3.8f);
                    dl.lineTo (cx, cy + 1.4f);
                    dl.startNewSubPath (cx - 2.4f, cy - 0.8f);
                    dl.lineTo (cx, cy + 1.6f);
                    dl.lineTo (cx + 2.4f, cy - 0.8f);
                    dl.startNewSubPath (cx - 3.0f, cy + 3.4f);
                    dl.lineTo (cx + 3.0f, cy + 3.4f);
                    g.setColour (colour::vibezAqua);
                    g.strokePath (dl, juce::PathStrokeType (1.3f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
                }
                else if (it.isLocked)
                {
                    g.setColour (juce::Colour (0xe0281906));
                    g.fillEllipse (badge);
                    g.setColour (juce::Colour (0xfff59e0b));
                    g.drawEllipse (badge.reduced (0.5f), 1.0f);
                    icons::drawGoogle (g, 0xe897, badge.withSizeKeepingCentre (10.0f, 10.0f), juce::Colour (0xfffbbf24));
                }

                if (it.ext.isNotEmpty())
                {
                    const auto pill = juce::Rectangle<float> (artBox.getRight() - 25.0f, artBox.getBottom() - 13.0f, 22.0f, 11.0f);
                    g.setColour (juce::Colour (0xb8000000));
                    g.fillRect (pill);
                    g.setColour (juce::Colours::white);
                    g.setFont (font (7.0f, true));
                    g.drawText (it.ext, pill.toNearestInt(), juce::Justification::centred);
                }

                g.setColour (juce::Colours::white.withAlpha (0.95f));
                g.setFont (font (tight ? 8.5f : 10.0f, true));
                g.drawFittedText (it.title, { it.bounds.getX() + (int) pad, (int) artBox.getBottom() + 2, it.bounds.getWidth() - (int) (pad * 2), tight ? 11 : 13 },
                                  juce::Justification::centredLeft, 1, 0.78f);

                g.setColour (juce::Colour (0xff8ca095));
                g.setFont (font (tight ? 7.5f : 8.5f, false));
                g.drawFittedText (it.subtitle, { it.bounds.getX() + (int) pad, (int) artBox.getBottom() + (tight ? 13 : 15), it.bounds.getWidth() - (int) (pad * 2), tight ? 10 : 12 },
                                  juce::Justification::centredLeft, 1, 0.80f);
            }
        }

        // License terms hover overlay in Vibez mode
        if (vibezHoverBadgeIdx >= 0 && vibezHoverBadgeIdx < (int) vibezItems.size())
        {
            const auto& hc = vibezItems[(std::size_t) vibezHoverBadgeIdx];
            if (hc.isPurchased || hc.isFreeDownload || hc.isLocked)
            {
                const int popW = 224;
                const int popH = 74;
                int px = hc.bounds.getRight() - 4;
                if (px + popW > getWidth() - 6)
                    px = juce::jmax (6, hc.bounds.getX() - popW + 4);
                const int py = juce::jlimit (6, juce::jmax (6, getHeight() - popH - 6), hc.bounds.getY() + 2);
                const auto pop = juce::Rectangle<float> ((float) px, (float) py, (float) popW, (float) popH);

                g.setColour (juce::Colours::black.withAlpha (0.50f));
                g.fillRect (pop.translated (0.0f, 2.0f));
                g.setColour (juce::Colour (0xf4101a15));
                g.fillRect (pop);
                const auto accentCol = hc.isPurchased ? colour::accent
                                     : hc.isLocked    ? juce::Colour (0xfff59e0b)
                                                      : colour::vibezAqua;
                g.setColour (accentCol.withAlpha (0.85f));
                g.drawRect (pop.reduced (0.5f), 1.1f);

                g.setColour (accentCol);
                g.setFont (font (10.5f, true));
                const auto titlePrefix = hc.isPurchased ? juce::String ("$ ")
                                       : hc.isLocked    ? juce::String ("Locked - ")
                                                        : (juce::String::charToString (0x2193) + " ");
                g.drawFittedText (titlePrefix + hc.licenseTitle, { px + 8, py + 6, popW - 16, 16 }, juce::Justification::centredLeft, 1, 0.85f);

                g.setColour (juce::Colours::white.withAlpha (0.88f));
                g.setFont (font (9.5f, false));
                g.drawFittedText (hc.licenseTerms, { px + 8, py + 24, popW - 16, popH - 30 }, juce::Justification::topLeft, 4, 0.88f);
            }
        }
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (browser.coverView != nullptr)
        {
            const float delta = (std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY);
            if (delta != 0.0f)
            {
                const int curX = browser.coverView->getViewPositionX();
                const int maxX = juce::jmax (0, getWidth() - browser.coverView->getWidth());
                browser.coverView->setViewPosition (juce::jlimit (0, maxX, curX - juce::roundToInt (delta * 240.0f)), 0);
                return;
            }
        }
        juce::Component::mouseWheelMove (e, wheel);
    }

    int vibezItemAt (juce::Point<int> p) const
    {
        for (int i = (int) vibezItems.size() - 1; i >= 0; --i)
            if (vibezItems[(std::size_t) i].bounds.contains (p))
                return i;
        return -1;
    }

    int vibezBadgeAt (juce::Point<int> p) const
    {
        for (int i = (int) vibezItems.size() - 1; i >= 0; --i)
        {
            const auto& it = vibezItems[(std::size_t) i];
            if (it.kind == VibezHitItem::Kind::track && (it.isPurchased || it.isFreeDownload || it.isLocked) && it.badgeBounds.expanded (3).contains (p))
                return i;
        }
        return -1;
    }

    void paint (juce::Graphics& g) override
    {
        using namespace theme;
        if (showingVibezHome())
        {
            paintVibezMode (g);
            return;
        }
        g.fillAll (colour::bg1);
        const auto clip = g.getClipBounds();
        if (cards.empty() && searchMode && searchEmptyText.isNotEmpty())
        {
            const int viewX = browser.coverView != nullptr ? browser.coverView->getViewPositionX() : 0;
            const int viewW = browser.coverView != nullptr ? browser.coverView->getWidth() : getWidth();
            g.setColour (colour::textSecondary);
            g.setFont (font (12.0f, false));
            g.drawText (searchEmptyText, juce::Rectangle<int> (viewX + 12, 0, juce::jmax (100, viewW - 24), getHeight()),
                        juce::Justification::centred, true);
            return;
        }
        const auto m = gridMetrics();
        const int labelH = m.tileH >= 78 ? 20 : (m.tileH >= 54 ? 15 : 12);
        const float badgeSz = m.tileW >= 74 ? 15.0f : (m.tileW >= 54 ? 13.0f : 11.0f);

        for (int i = 0; i < (int) cards.size(); ++i)
        {
            const juce::Rectangle<int> r = cardRect (i);
            if (! r.intersects (clip))
                continue;
            const auto& c = cards[(std::size_t) i];
            const bool sel = i == selectedIdx;
            const bool hov = i == hoverIdx;

            const bool toggleActive = c.isAutoFilterToggle && favAutoFilterState();
            g.setColour (toggleActive ? colour::accent.withAlpha (hov ? 0.24f : 0.16f)
                                      : sel ? colour::bg4 : hov ? colour::bg3 : colour::bg2);
            g.fillRect (r);
            g.setColour ((sel || toggleActive) ? colour::accent : hov ? colour::borderStrong : colour::border.withAlpha (0.75f));
            g.drawRect (r.toFloat().reduced (0.5f), (sel || toggleActive) ? 1.5f : 1.0f);

            const auto tint = c.colour.isTransparent() ? colour::accent : c.colour;
            if (m.compactRow)
            {
                const int boxSz = juce::jmax (16, r.getHeight() - 6);
                const auto artBox = juce::Rectangle<float> ((float) r.getX() + 3.0f, (float) r.getY() + 3.0f, (float) boxSz, (float) boxSz);
                const float iconSz = juce::jlimit (12.0f, 18.0f, (float) boxSz * 0.70f);
                if (c.isFolder)
                {
                    g.setColour (colour::bg0.withAlpha (0.55f));
                    g.fillRect (artBox);
                    if (c.isHeart)
                        icons::drawGoogle (g, 0xe838, artBox.withSizeKeepingCentre (iconSz, iconSz), tint);
                    else if (c.isVibezLikes)
                        icons::drawGoogle (g, 0xe87d, artBox.withSizeKeepingCentre (iconSz, iconSz), juce::Colour (0xfff43f5e));
                    else if (c.glyphCode != 0)
                        icons::drawGoogle (g, c.glyphCode, artBox.withSizeKeepingCentre (iconSz, iconSz), tint);
                    else if (c.icon != Icon::none)
                        icons::draw (g, c.icon, artBox.withSizeKeepingCentre (iconSz, iconSz), tint);
                    else
                        icons::draw (g, Icon::folder, artBox.withSizeKeepingCentre (iconSz, iconSz), tint);
                }
                else
                {
                    juce::Image art;
                    if (c.isAudio)
                        art = getOrRequestArt (c.file, c.coverUrl);
                    if (art.isValid())
                    {
                        g.drawImage (art, artBox, juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
                    }
                    else
                    {
                        g.setColour (colour::bg4);
                        g.fillRect (artBox);
                        if (c.node != nullptr && c.node->kind == Kind::plugin)
                            icons::drawGoogle (g, 0xe63c, artBox.withSizeKeepingCentre (iconSz, iconSz), tint.withAlpha (0.90f));
                        else if (c.file.hasFileExtension ("mixx;lynx;dawproject;flp;als;flm") || isProjectZip (c.file))
                            icons::draw (g, Icon::project, artBox.withSizeKeepingCentre (iconSz, iconSz), tint.withAlpha (0.90f));
                        else
                            icons::drawGoogle (g, 0xe405, artBox.withSizeKeepingCentre (iconSz, iconSz), tint.withAlpha (0.90f));
                    }
                }
                int rightReserve = 4;
                const auto starSpot = juce::Rectangle<float> ((float) r.getRight() - 16.0f, (float) r.getCentreY() - 6.5f, 13.0f, 13.0f);
                if (! c.isFolder)
                {
                    if (c.node != nullptr && c.node->kind == Kind::plugin && ! c.node->pluginKey.empty())
                    {
                        const auto item = collections::pluginItem (c.node->pluginKey);
                        const bool starred = (BrowserComponent::collectionStore().mask (item) & 1u) != 0
                                             || browser.engine.getPluginHost().favourites().count (c.node->pluginKey) > 0;
                        if (starred || hov)
                        {
                            drawHeart (g, starSpot.withSizeKeepingCentre (9.5f, 9.5f),
                                       starred ? juce::Colour (0xfffbbf24) : colour::textSecondary.withAlpha (0.85f), starred);
                            rightReserve = 18;
                        }
                    }
                    else if (c.file.existsAsFile() && ! c.isPurchased && ! c.isFreeDownload && ! c.isLocked)
                    {
                        const bool starred = browser.isStarred (c.file);
                        if (starred || hov)
                        {
                            drawHeart (g, starSpot.withSizeKeepingCentre (9.5f, 9.5f),
                                       starred ? juce::Colour (0xfffbbf24) : colour::textSecondary.withAlpha (0.85f), starred);
                            rightReserve = 18;
                        }
                    }
                    else if (c.isPurchased || c.isFreeDownload || c.isLocked)
                    {
                        g.setColour (c.isPurchased ? colour::accent : c.isLocked ? juce::Colour (0xfff59e0b) : colour::vibezAqua);
                        g.setFont (font (9.0f, true));
                        g.drawText (c.isPurchased ? "$" : c.isLocked ? "L" : juce::String::charToString (0x2193),
                                    starSpot.toNearestInt(), juce::Justification::centred);
                        rightReserve = 18;
                    }
                }
                const int textX = (int) artBox.getRight() + 5;
                const int textW = juce::jmax (10, r.getRight() - rightReserve - textX);
                g.setColour (sel ? colour::textPrimary : colour::textPrimary.withAlpha (0.92f));
                g.setFont (font (10.0f, sel));
                g.drawFittedText (c.name, juce::Rectangle<int> (textX, r.getY() + 1, textW, r.getHeight() - 2),
                                  juce::Justification::centredLeft, 1, 0.85f);
                continue;
            }

            const auto artBox = juce::Rectangle<float> ((float) r.getX() + 4.0f, (float) r.getY() + 4.0f,
                                                        (float) (r.getWidth() - 8),
                                                        (float) juce::jmax (16, r.getHeight() - labelH - 6));
            const float iconSz = juce::jlimit (14.0f, 32.0f, juce::jmin (artBox.getWidth(), artBox.getHeight()) * 0.64f);
            if (c.isFolder)
            {
                if (c.isGenreTile)
                {
                    g.setGradientFill (juce::ColourGradient (tint.brighter (0.10f), artBox.getTopLeft(),
                                                             tint.darker (0.22f), artBox.getBottomRight(), false));
                    g.fillRect (artBox);
                    icons::drawGoogle (g, c.glyphCode != 0 ? c.glyphCode : (juce::juce_wchar) 0xe405,
                                       artBox.withSizeKeepingCentre (iconSz, iconSz), juce::Colours::white.withAlpha (0.94f));
                }
                else
                {
                    g.setColour (colour::bg0.withAlpha (0.55f));
                    g.fillRect (artBox);
                    if (c.isHeart)
                        icons::drawGoogle (g, 0xe838, artBox.withSizeKeepingCentre (iconSz, iconSz), tint);
                    else if (c.isVibezLikes)
                        icons::drawGoogle (g, 0xe87d, artBox.withSizeKeepingCentre (iconSz, iconSz), juce::Colour (0xfff43f5e));
                    else if (c.glyphCode != 0)
                        icons::drawGoogle (g, c.glyphCode, artBox.withSizeKeepingCentre (iconSz, iconSz), tint);
                    else if (c.icon != Icon::none)
                        icons::draw (g, c.icon, artBox.withSizeKeepingCentre (iconSz, iconSz), tint);
                    else
                        icons::draw (g, Icon::folder, artBox.withSizeKeepingCentre (iconSz, iconSz), tint);
                }
            }
            else
            {
                juce::Image art;
                if (c.isAudio)
                    art = getOrRequestArt (c.file, c.coverUrl);

                if (art.isValid())
                {
                    juce::Graphics::ScopedSaveState ss (g);
                    juce::Path clipP;
                    clipP.addRectangle (artBox);
                    g.reduceClipRegion (clipP);
                    g.drawImage (art, artBox, juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
                }
                else
                {
                    g.setGradientFill (juce::ColourGradient (colour::bg4.brighter (0.06f), artBox.getTopLeft(),
                                                             colour::bg0.brighter (0.04f), artBox.getBottomRight(), false));
                    g.fillRect (artBox);
                    if (c.node != nullptr && c.node->kind == Kind::plugin)
                        icons::drawGoogle (g, 0xe63c, artBox.withSizeKeepingCentre (iconSz * 0.92f, iconSz * 0.92f), tint.withAlpha (0.88f));
                    else if (c.file.hasFileExtension ("mixx;lynx;dawproject;flp;als;flm") || isProjectZip (c.file))
                        icons::draw (g, Icon::project, artBox.withSizeKeepingCentre (iconSz * 0.92f, iconSz * 0.92f), tint.withAlpha (0.88f));
                    else
                        icons::drawGoogle (g, 0xe405, artBox.withSizeKeepingCentre (iconSz * 0.92f, iconSz * 0.92f), tint.withAlpha (0.88f));
                }
                const auto topBadge = juce::Rectangle<float> (artBox.getRight() - badgeSz - 2.0f, artBox.getY() + 2.0f, badgeSz, badgeSz);
                if (c.node != nullptr && c.node->kind == Kind::plugin && ! c.node->pluginKey.empty())
                {
                    const auto item = collections::pluginItem (c.node->pluginKey);
                    const bool starred = (BrowserComponent::collectionStore().mask (item) & 1u) != 0
                                         || browser.engine.getPluginHost().favourites().count (c.node->pluginKey) > 0;
                    g.setColour (starred ? juce::Colour (0xd8241a06) : juce::Colour (0x88101418));
                    g.fillEllipse (topBadge);
                    g.setColour (starred ? juce::Colour (0xfffbbf24) : colour::border.withAlpha (0.75f));
                    g.drawEllipse (topBadge.reduced (0.5f), 0.9f);
                    drawHeart (g, topBadge.withSizeKeepingCentre (badgeSz * 0.66f, badgeSz * 0.66f),
                               starred ? juce::Colour (0xfffbbf24) : colour::textSecondary.withAlpha (0.85f), starred);
                }
                else if (c.file.existsAsFile() && ! c.isPurchased && ! c.isFreeDownload && ! c.isLocked)
                {
                    const bool starred = browser.isStarred (c.file);
                    if (starred || hov)
                    {
                        g.setColour (starred ? juce::Colour (0xd8241a06) : juce::Colour (0x88101418));
                        g.fillEllipse (topBadge);
                        g.setColour (starred ? juce::Colour (0xfffbbf24) : colour::border.withAlpha (0.75f));
                        g.drawEllipse (topBadge.reduced (0.5f), 0.9f);
                        drawHeart (g, topBadge.withSizeKeepingCentre (badgeSz * 0.66f, badgeSz * 0.66f),
                                   starred ? juce::Colour (0xfffbbf24) : colour::textSecondary.withAlpha (0.85f), starred);
                    }
                }
                if (c.isPurchased)
                {
                    g.setColour (juce::Colour (0xe00b2a1e));
                    g.fillEllipse (topBadge);
                    g.setColour (colour::accent);
                    g.drawEllipse (topBadge.reduced (0.5f), 1.1f);
                    g.setFont (font (9.0f, true));
                    g.drawText ("$", topBadge.toNearestInt(), juce::Justification::centred);
                }
                else if (c.isFreeDownload)
                {
                    g.setColour (juce::Colour (0xc80d141c));
                    g.fillEllipse (topBadge);
                    g.setColour (colour::vibezAqua.withAlpha (0.85f));
                    g.drawEllipse (topBadge.reduced (0.5f), 1.0f);
                    const float cx = topBadge.getCentreX(), cy = topBadge.getCentreY();
                    juce::Path dl;
                    dl.startNewSubPath (cx, cy - 3.5f);
                    dl.lineTo (cx, cy + 1.2f);
                    dl.startNewSubPath (cx - 2.3f, cy - 0.8f);
                    dl.lineTo (cx, cy + 1.5f);
                    dl.lineTo (cx + 2.3f, cy - 0.8f);
                    dl.startNewSubPath (cx - 2.9f, cy + 3.1f);
                    dl.lineTo (cx + 2.9f, cy + 3.1f);
                    g.setColour (colour::vibezAqua);
                    g.strokePath (dl, juce::PathStrokeType (1.25f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
                }
                else if (c.isLocked)
                {
                    g.setColour (juce::Colour (0xe0281906));
                    g.fillEllipse (topBadge);
                    g.setColour (juce::Colour (0xfff59e0b));
                    g.drawEllipse (topBadge.reduced (0.5f), 1.0f);
                    icons::drawGoogle (g, 0xe897, topBadge.withSizeKeepingCentre (9.0f, 9.0f), juce::Colour (0xfffbbf24));
                }
                if (c.ext.isNotEmpty())
                {
                    const auto pill = juce::Rectangle<float> (artBox.getRight() - 22.0f, artBox.getBottom() - 11.0f, 20.0f, 10.0f);
                    g.setColour (juce::Colour (0xb8000000));
                    g.fillRect (pill);
                    g.setColour (juce::Colours::white);
                    g.setFont (font (6.8f, true));
                    g.drawText (c.ext, pill.toNearestInt(), juce::Justification::centred);
                }
            }

            g.setColour (sel ? colour::textPrimary : colour::textPrimary.withAlpha (0.90f));
            g.setFont (font (m.tileH >= 74 ? 9.5f : (m.tileH >= 54 ? 8.5f : 7.8f), sel));
            g.drawFittedText (c.name, juce::Rectangle<int> (r.getX() + 3, (int) artBox.getBottom() + 2, r.getWidth() - 6, labelH),
                              m.tileH >= 78 ? juce::Justification::centredTop : juce::Justification::centred,
                              m.tileH >= 78 ? 2 : 1, 0.82f);
        }

        // License terms hover overlay when cursor is over a card's Purchased ($) or Free Download (↓) icon
        if (hoverBadgeIdx >= 0 && hoverBadgeIdx < (int) cards.size())
        {
            const auto& hc = cards[(std::size_t) hoverBadgeIdx];
            if (hc.isPurchased || hc.isFreeDownload || hc.isLocked)
            {
                const auto hr = cardRect (hoverBadgeIdx);
                const int popW = 216;
                const int popH = 76;
                const int maxRight = juce::jmax (popW + 8, getWidth() - 6);
                int px = hr.getRight() - 6;
                if (px + popW > maxRight)
                    px = juce::jmax (6, hr.getX() - popW + 6);
                const int py = juce::jlimit (4, juce::jmax (4, getHeight() - popH - 4), hr.getY() + 2);
                const auto pop = juce::Rectangle<float> ((float) px, (float) py, (float) popW, (float) popH);

                g.setColour (juce::Colours::black.withAlpha (0.45f));
                g.fillRect (pop.translated (0.0f, 2.0f));
                g.setColour (juce::Colour (0xf2161b22));
                g.fillRect (pop);
                const auto accentCol = hc.isPurchased ? colour::accent
                                     : hc.isLocked    ? juce::Colour (0xfff59e0b)
                                                      : colour::vibezAqua;
                g.setColour (accentCol.withAlpha (0.80f));
                g.drawRect (pop.reduced (0.5f), 1.1f);

                g.setColour (accentCol);
                g.setFont (font (10.5f, true));
                const auto titlePrefix = hc.isPurchased ? juce::String ("$ ")
                                       : hc.isLocked    ? juce::String ("Locked - ")
                                                        : (juce::String::charToString (0x2193) + " ");
                g.drawFittedText (titlePrefix + hc.licenseTitle,
                                  juce::Rectangle<int> (px + 8, py + 6, popW - 16, 16),
                                  juce::Justification::centredLeft, 1, 0.85f);

                g.setColour (colour::textPrimary.withAlpha (0.88f));
                g.setFont (font (9.5f, false));
                g.drawFittedText (hc.licenseTerms,
                                  juce::Rectangle<int> (px + 8, py + 24, popW - 16, popH - 30),
                                  juce::Justification::topLeft, 4, 0.88f);
            }
        }
        else if (hoverIdx >= 0 && hoverIdx < (int) cards.size())
        {
            // When hovering a card whose filename is truncated inside the tile, show a crisp full-name overlay
            const auto& hc = cards[(std::size_t) hoverIdx];
            const auto hr = cardRect (hoverIdx);
            const auto labelFont = font (m.compactRow ? 10.0f : (m.tileH >= 74 ? 9.5f : (m.tileH >= 54 ? 8.5f : 7.8f)), hoverIdx == selectedIdx);
            const int availW = m.compactRow ? juce::jmax (10, hr.getWidth() - hr.getHeight() - 22)
                                            : juce::jmax (10, hr.getWidth() - 6);
            juce::GlyphArrangement ga;
            ga.addLineOfText (labelFont, hc.name, 0.0f, 0.0f);
            const float textW = ga.getBoundingBox (0, -1, false).getWidth();
            const bool truncated = (! m.compactRow && m.tileH >= 78) ? (textW > (float) availW * 1.85f) : (textW > (float) availW);
            if (truncated && hc.name.isNotEmpty())
            {
                const auto tipFont = font (10.5f, true);
                juce::GlyphArrangement tga;
                tga.addLineOfText (tipFont, hc.name, 0.0f, 0.0f);
                const int rawTipW = juce::roundToInt (tga.getBoundingBox (0, -1, false).getWidth()) + 16;
                const int viewX = browser.coverView != nullptr ? browser.coverView->getViewPositionX() : 0;
                const int viewW = browser.coverView != nullptr ? browser.coverView->getWidth() : getWidth();
                const int tipW = juce::jmin (juce::jmax (80, viewW - 16), rawTipW);
                const int tipH = 20;
                const int minX = viewX + 6;
                const int maxX = juce::jmax (minX, viewX + viewW - tipW - 6);
                const int tx = juce::jlimit (minX, maxX, hr.getCentreX() - tipW / 2);
                const int row = hoverIdx % m.rows;
                const int ty = row < (m.rows + 1) / 2
                                   ? juce::jmin (juce::jmax (2, getHeight() - tipH - 2), hr.getBottom() + 2)
                                   : juce::jmax (2, hr.getY() - tipH - 2);
                const auto tipRect = juce::Rectangle<float> ((float) tx, (float) ty, (float) tipW, (float) tipH);
                g.setColour (juce::Colours::black.withAlpha (0.50f));
                g.fillRect (tipRect.translated (0.0f, 1.5f));
                g.setColour (juce::Colour (0xf4161b22));
                g.fillRect (tipRect);
                g.setColour (colour::accent.withAlpha (0.85f));
                g.drawRect (tipRect.reduced (0.5f), 1.0f);
                g.setColour (juce::Colours::white);
                g.setFont (tipFont);
                g.drawFittedText (hc.name, tipRect.reduced (6.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.90f);
            }
        }
    }

    int pluginStarAt (juce::Point<int> p) const
    {
        const int idx = cardAt (p);
        if (idx < 0 || idx >= (int) cards.size())
            return -1;
        const auto& c = cards[(std::size_t) idx];
        const bool hasPluginStar = c.node != nullptr && c.node->kind == Kind::plugin && ! c.node->pluginKey.empty();
        const bool hasFileStar = ! c.isFolder && c.file.existsAsFile() && ! c.isPurchased && ! c.isFreeDownload && ! c.isLocked;
        if (! hasPluginStar && ! hasFileStar)
            return -1;
        const auto r = cardRect (idx);
        const auto m = gridMetrics();
        const auto starHit = m.compactRow ? juce::Rectangle<int> (r.getRight() - 22, r.getY(), 22, r.getHeight())
                                          : juce::Rectangle<int> (r.getRight() - 22, r.getY(), 22, 22);
        return starHit.contains (p) ? idx : -1;
    }

    int badgeCardAt (juce::Point<int> p) const
    {
        const int idx = cardAt (p);
        if (idx < 0 || idx >= (int) cards.size())
            return -1;
        const auto& c = cards[(std::size_t) idx];
        if (! c.isPurchased && ! c.isFreeDownload && ! c.isLocked)
            return -1;
        const auto r = cardRect (idx);
        const auto m = gridMetrics();
        const auto badgeHit = m.compactRow ? juce::Rectangle<int> (r.getRight() - 22, r.getY(), 22, r.getHeight())
                                           : juce::Rectangle<int> (r.getRight() - 22, r.getY(), 22, 22);
        return badgeHit.contains (p) ? idx : -1;
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        if (showingVibezHome())
        {
            const int idx = vibezItemAt (e.getPosition());
            const int bIdx = vibezBadgeAt (e.getPosition());
            if (idx != vibezHoverIdx || bIdx != vibezHoverBadgeIdx)
            {
                vibezHoverIdx = idx;
                vibezHoverBadgeIdx = bIdx;
                setMouseCursor (idx >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
                repaint();
            }
            return;
        }
        const int idx = cardAt (e.getPosition());
        const int bIdx = badgeCardAt (e.getPosition());
        if (idx != hoverIdx || bIdx != hoverBadgeIdx)
        {
            hoverIdx = idx;
            hoverBadgeIdx = bIdx;
            repaint();
        }
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        bool changed = false;
        if (vibezHoverIdx != -1 || vibezHoverBadgeIdx != -1)
        {
            vibezHoverIdx = -1;
            vibezHoverBadgeIdx = -1;
            setMouseCursor (juce::MouseCursor::NormalCursor);
            changed = true;
        }
        if (hoverIdx != -1 || hoverBadgeIdx != -1)
        {
            hoverIdx = -1;
            hoverBadgeIdx = -1;
            changed = true;
        }
        if (changed)
            repaint();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (showingVibezHome())
        {
            const int idx = vibezItemAt (e.getPosition());
            if (idx < 0 || idx >= (int) vibezItems.size())
                return;
            const auto it = vibezItems[(std::size_t) idx];
            if (it.kind == VibezHitItem::Kind::navPill)
            {
                if (vibezState.page != it.navTarget)
                    navigateVibez ({ it.navTarget, {}, {}, {}, {} }, true);
                return;
            }
            if (it.kind == VibezHitItem::Kind::tagPill)
            {
                vibezActiveTag = (vibezActiveTag == it.title) ? juce::String() : it.title;
                rebuildVibezPage (false);
                return;
            }
            if (it.kind == VibezHitItem::Kind::filterToggle)
            {
                vibezUsableOnly = ! vibezUsableOnly;
                rebuildVibezPage (false);
                return;
            }
            if (it.kind == VibezHitItem::Kind::backBtn)
            {
                if (! vibezBack.empty())
                    goBack();
                else
                    navigateVibez ({ VibezPage::home, {}, {}, {}, {} }, false);
                return;
            }
            if (it.kind == VibezHitItem::Kind::viewAllLib)
            {
                navigateVibez ({ VibezPage::library, {}, {}, {}, {} }, true);
                return;
            }
            if (it.kind == VibezHitItem::Kind::signInBtn)
            {
                if (auto& fn = vibezSignInHandler())
                    fn();
                return;
            }
            if (it.kind == VibezHitItem::Kind::createBtn)
            {
                if (! vibezapi::loadSession().signedIn)
                {
                    if (auto& fn = vibezSignInHandler())
                        fn();
                    return;
                }
                if (auto& fn = vibezCreateHandler())
                    fn();
                return;
            }
            if (it.kind == VibezHitItem::Kind::viewAllGenres)
            {
                if (vibezState.page != VibezPage::explore)
                    navigateVibez ({ VibezPage::explore, {}, {}, {}, {} }, true);
                if (browser.coverView != nullptr && vibezAllGenresX > 0)
                {
                    const int maxX = juce::jmax (0, getWidth() - browser.coverView->getWidth());
                    browser.coverView->setViewPosition (juce::jlimit (0, maxX, vibezAllGenresX - 14), 0);
                }
                return;
            }
            if (it.kind == VibezHitItem::Kind::genreTile || it.kind == VibezHitItem::Kind::genreHero)
            {
                VibezNavState next;
                next.page = VibezPage::detail;
                next.detailTitle = it.genreName;
                next.detailGenre = it.genreName;
                next.detailDir = vibezlikes::genresRootFolder().getChildFile (it.genreName);
                next.detailColour = it.colour;
                navigateVibez (std::move (next), true);
                return;
            }
            if (it.kind == VibezHitItem::Kind::folder)
            {
                VibezNavState next;
                next.page = VibezPage::detail;
                next.detailTitle = it.title;
                next.detailGenre = it.genreName;
                next.detailDir = it.file;
                next.detailColour = it.colour;
                navigateVibez (std::move (next), true);
                return;
            }
            if (it.kind == VibezHitItem::Kind::track)
            {
                vibezSelectedIdx = idx;
                repaint();
                if (e.mods.isPopupMenu() && it.file.existsAsFile())
                {
                    browser.showFileMenu (it.file);
                    return;
                }
                if (it.file.existsAsFile() && vibezBadgeAt (e.getPosition()) == idx)
                {
                    if (! requireVibezSignIn (it.file, &browser))
                        return;
                    if (it.isLocked || vibezlikes::isFileLocked (it.file))
                    {
                        showVibezPurchasePrompt (it.file, &browser);
                        return;
                    }
                }
                vibezDragCandidate = idx;
                dragStart = e.getPosition();
                if (it.file.existsAsFile())
                    browser.fileSelected (it.file, true);
            }
            return;
        }
        const int idx = cardAt (e.getPosition());
        if (idx < 0 || idx >= (int) cards.size())
            return;
        selectedIdx = idx;
        repaint();
        const auto& c = cards[(std::size_t) idx];
        if (c.isAutoFilterToggle)
        {
            setFavAutoFilterOn (! favAutoFilterState());
            browser.rebuildTree();
            return;
        }
        if (c.isFolder && c.node != nullptr)
        {
            showNode (c.node, true);
            return;
        }
        if (e.mods.isPopupMenu() && c.file != juce::File())
        {
            browser.showFileMenu (c.file);
            return;
        }
        if (pluginStarAt (e.getPosition()) == idx)
        {
            if (c.node != nullptr && c.node->kind == Kind::plugin && ! c.node->pluginKey.empty())
            {
                const std::string key = c.node->pluginKey;
                const auto item = collections::pluginItem (key);
                const bool starred = (BrowserComponent::collectionStore().mask (item) & 1u) != 0
                                     || browser.engine.getPluginHost().favourites().count (key) > 0;
                browser.engine.getPluginHost().setFavourite (key, ! starred);
                browser.setInCollection (item, 0, ! starred);
                repaint();
                return;
            }
            if (! c.isFolder && c.file.existsAsFile() && ! c.isPurchased && ! c.isFreeDownload && ! c.isLocked)
            {
                const juce::File f = c.file;
                browser.setStarred (f, ! browser.isStarred (f));
                repaint();
                return;
            }
        }
        if (c.file != juce::File() && badgeCardAt (e.getPosition()) == idx)
        {
            if (isVibezFile (c.file) && ! vibezapi::loadSession().signedIn)
            {
                requireVibezSignIn (c.file, &browser);
                return;
            }
            if (c.isLocked || vibezlikes::isFileLocked (c.file))
            {
                showVibezPurchasePrompt (c.file, &browser);
                return;
            }
        }
        dragCandidate = idx;
        dragStart = e.getPosition();
        if (c.file != juce::File())
            browser.fileSelected (c.file, true);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (showingVibezHome())
        {
            if (vibezDragCandidate < 0 || vibezDragCandidate >= (int) vibezItems.size())
                return;
            if (e.getPosition().getDistanceFrom (dragStart) < 6)
                return;
            const auto& it = vibezItems[(std::size_t) vibezDragCandidate];
            vibezDragCandidate = -1;
            if (it.kind == VibezHitItem::Kind::track && it.file.existsAsFile())
            {
                if (! requireVibezSignIn (it.file, &browser))
                    return;
                if (it.isLocked || vibezlikes::isFileLocked (it.file))
                {
                    showVibezPurchasePrompt (it.file, &browser);
                    return;
                }
                if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
                    container->startDragging (juce::String (BrowserComponent::dragDescription) + "|" + it.file.getFullPathName(), this, juce::ScaledImage(), true);
            }
            return;
        }
        if (dragCandidate < 0 || dragCandidate >= (int) cards.size())
            return;
        if (e.getPosition().getDistanceFrom (dragStart) < 6)
            return;
        const auto& c = cards[(std::size_t) dragCandidate];
        dragCandidate = -1;
        if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
        {
            if (c.node != nullptr && c.node->kind == Kind::plugin && (c.node->generator || c.node->effect))
            {
                draggedPlugin() = { c.node->generator, c.node->effect };
                container->startDragging (juce::String (c.node->generator ? BrowserComponent::generatorDragDescription : BrowserComponent::effectDragDescription) + "|" + c.name, this, juce::ScaledImage(), true);
            }
            else if (! c.isFolder && c.file != juce::File())
            {
                if (! requireVibezSignIn (c.file, &browser))
                    return;
                if (c.isLocked || vibezlikes::isFileLocked (c.file))
                {
                    showVibezPurchasePrompt (c.file, &browser);
                    return;
                }
                container->startDragging (juce::String (BrowserComponent::dragDescription) + "|" + c.file.getFullPathName(), this, juce::ScaledImage(), true);
            }
        }
    }

    void mouseUp (const juce::MouseEvent&) override { dragCandidate = -1; vibezDragCandidate = -1; }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (isVibezMode())
        {
            const int idx = vibezItemAt (e.getPosition());
            if (idx < 0 || idx >= (int) vibezItems.size())
                return;
            const auto& it = vibezItems[(std::size_t) idx];
            if (it.kind == VibezHitItem::Kind::track && it.file.existsAsFile())
            {
                if (! requireVibezSignIn (it.file, &browser))
                    return;
                if (it.isLocked || vibezlikes::isFileLocked (it.file))
                    showVibezPurchasePrompt (it.file, &browser);
                else
                    browser.openFile (it.file);
            }
            return;
        }
        const int idx = cardAt (e.getPosition());
        if (idx < 0 || idx >= (int) cards.size())
            return;
        const auto& c = cards[(std::size_t) idx];
        if (c.node != nullptr && c.node->kind == Kind::plugin && c.node->activate)
            c.node->activate();
        else if (! c.isFolder && c.file != juce::File())
        {
            if (! requireVibezSignIn (c.file, &browser))
                return;
            browser.openFile (c.file);
        }
    }

private:
    int cardAt (juce::Point<int> p) const
    {
        const auto m = gridMetrics();
        if (p.x < m.padX || p.y < m.y0)
            return -1;
        const int col = (p.x - m.padX) / (m.tileW + m.gapX);
        const int row = (p.y - m.y0) / (m.tileH + m.gapY);
        if (col < 0 || row < 0 || row >= m.rows)
            return -1;
        const int idx = col * m.rows + row;
        if (idx < 0 || idx >= (int) cards.size())
            return -1;
        return cardRect (idx).contains (p) ? idx : -1;
    }

    static juce::Image loadOrDownloadCover (const juce::File& file, const juce::String& coverUrl)
    {
        const auto cacheDir = vibezlikes::rootFolder().getChildFile (".covers");
        const auto urlHash = coverUrl.trim().isNotEmpty()
                                 ? ("_" + juce::String::toHexString ((juce::uint32) coverUrl.trim().hashCode()))
                                 : juce::String();
        const auto cachePng = cacheDir.getChildFile ("v3_" + juce::File::createLegalFileName (file.getFileNameWithoutExtension().toLowerCase()) + urlHash + ".png");
        if (cachePng.existsAsFile() && cachePng.getSize() > 0)
        {
            if (auto cached = juce::ImageFileFormat::loadFrom (cachePng); cached.isValid())
                return cached;
        }
        if (coverUrl.isNotEmpty())
        {
            juce::String fullUrl = coverUrl.trim();
            if (fullUrl.startsWith ("./"))
                fullUrl = "https://vibez.audio/" + fullUrl.substring (2);
            else if (fullUrl.startsWith ("/"))
                fullUrl = "https://vibez.audio" + fullUrl;
            const auto lower = fullUrl.upToFirstOccurrenceOf ("?", false, false).toLowerCase();
            const bool isVideo = lower.endsWith (".mp4") || lower.endsWith (".webm") || lower.endsWith (".mov") || lower.endsWith (".m4v");
            if (fullUrl.startsWith ("https://") || fullUrl.startsWith ("http://"))
            {
                int code = 0;
                auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                .withConnectionTimeoutMs (15000)
                                .withStatusCode (&code);
                if (auto stream = juce::URL::createWithoutParsing (fullUrl).createInputStream (opts); stream != nullptr && code >= 200 && code < 300)
                {
                    juce::MemoryBlock bytes;
                    stream->readIntoMemoryBlock (bytes, 24 * 1024 * 1024);
                    if (bytes.getSize() > 0)
                    {
                        cacheDir.createDirectory();
                        juce::Image img;
                        if (isVideo)
                        {
                           #if JUCE_MAC
                            // Extract video cover art thumbnail natively on macOS via qlmanage
                            const auto tmpDir = cacheDir.getChildFile ("vtmp_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
                            tmpDir.createDirectory();
                            const auto ext = lower.endsWith (".mov") ? ".mov" : lower.endsWith (".m4v") ? ".m4v" : ".mp4";
                            const auto tmpVid = tmpDir.getChildFile (juce::String ("cover") + ext);
                            if (tmpVid.replaceWithData (bytes.getData(), bytes.getSize()))
                            {
                                juce::ChildProcess proc;
                                if (proc.start (juce::StringArray { "/usr/bin/qlmanage", "-t", "-s", "260",
                                                                    "-o", tmpDir.getFullPathName(), tmpVid.getFullPathName() }))
                                    proc.waitForProcessToFinish (8000);
                                const auto thumb = tmpDir.getChildFile (tmpVid.getFileName() + ".png");
                                if (thumb.existsAsFile() && thumb.getSize() > 0)
                                    img = juce::ImageFileFormat::loadFrom (thumb);
                            }
                            tmpDir.deleteRecursively();
                           #endif
                        }
                        else
                        {
                            img = juce::ImageFileFormat::loadFrom (bytes.getData(), bytes.getSize());
                            if (! img.isValid())
                            {
                               #if JUCE_MAC
                                // Decode WebP / HEIC / AVIF cover art natively via macOS sips
                                const auto tmpIn = cacheDir.getChildFile ("tmp_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()) + ".img");
                                const auto tmpOut = cacheDir.getChildFile ("tmp_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()) + ".png");
                                if (tmpIn.replaceWithData (bytes.getData(), bytes.getSize()))
                                {
                                    juce::ChildProcess proc;
                                    if (proc.start (juce::StringArray { "/usr/bin/sips", "-s", "format", "png", "-Z", "320",
                                                                        tmpIn.getFullPathName(), "--out", tmpOut.getFullPathName() }))
                                        proc.waitForProcessToFinish (8000);
                                    if (tmpOut.existsAsFile() && tmpOut.getSize() > 0)
                                        img = juce::ImageFileFormat::loadFrom (tmpOut);
                                    tmpIn.deleteFile();
                                    tmpOut.deleteFile();
                                }
                               #endif
                            }
                        }
                        if (img.isValid())
                        {
                            img = centerCropSquare (img, 220);
                            cachePng.deleteFile();
                            juce::FileOutputStream out (cachePng);
                            if (out.openedOk())
                            {
                                juce::PNGImageFormat pngFmt;
                                pngFmt.writeImageToStream (img, out);
                            }
                            return img;
                        }
                    }
                }
            }
        }
        return extractEmbeddedCoverArt (file);
    }

    juce::Image getOrRequestArt (const juce::File& file, const juce::String& coverUrl = {})
    {
        const auto key = (file.getFullPathName() + "|" + coverUrl).toStdString();
        {
            std::lock_guard<std::mutex> lock (artMutex);
            if (auto it = artCache.find (key); it != artCache.end())
                return it->second;
            if (pendingArt.count (key) != 0)
                return {};
            pendingArt.insert (key);
        }
        std::thread ([safe = juce::Component::SafePointer<CoverShelf> (this), file, coverUrl, key] {
            auto img = loadOrDownloadCover (file, coverUrl);
            {
                std::lock_guard<std::mutex> lock (artMutex);
                artCache[key] = img;
                pendingArt.erase (key);
            }
            if (img.isValid())
                juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->repaint(); });
        }).detach();
        return {};
    }

    BrowserComponent& browser;
    Node* currentNode = nullptr;
    std::vector<Node*> backStack, forwardStack;
    std::vector<Card> cards;
    struct VibezSection { juce::String title, subtitle; int x = 0, y = 0, w = 200; };
    VibezNavState vibezState;
    std::vector<VibezNavState> vibezBack, vibezFwd;
    std::vector<VibezHitItem> vibezItems;
    std::vector<VibezSection> vibezSections;
    int vibezSelectedIdx = -1, vibezHoverIdx = -1, vibezHoverBadgeIdx = -1, vibezDragCandidate = -1;
    bool vibezUsableOnly = false;
    int vibezAllGenresX = 0;
    juce::int64 vibezGenreSeed = 0;
    juce::String vibezActiveTag;
    juce::String lastAutoSyncedUid;
    std::set<juce::String> vibezSyncedGenres;
    int selectedIdx = -1, hoverIdx = -1, hoverBadgeIdx = -1, dragCandidate = -1;
    bool searchMode = false;
    juce::String searchEmptyText;
    std::vector<std::unique_ptr<Node>> ownedSearchNodes;
    juce::Point<int> dragStart;
    inline static std::mutex artMutex;
    inline static std::unordered_map<std::string, juce::Image> artCache;
    inline static std::set<std::string> pendingArt;
};

BrowserComponent::BrowserComponent (AudioEngine& e, Role r)
    : engine (e), role (r)
{
    tabs = std::make_unique<TabBar> (*this);
    addAndMakeVisible (*tabs);
    swapBar = std::make_unique<HotSwapBar> (*this);
    addChildComponent (*swapBar);
    liveBrowsers().push_back (this);

    // the search index (round 162): a background pass over every folder a few seconds after start (mixx's automatic
    // indexing: only the folders that changed since the last session are listed again)
    searcher = SearchShared::get();
    searcher->statusChanged.addChangeListener (this);
    searcher->indexChanged.addChangeListener (this);
    juce::Timer::callAfterDelay (4000, [safe = juce::Component::SafePointer<BrowserComponent> (this)] {
        if (safe != nullptr && safe->role == Role::main && ! safe->allRoots.isEmpty())
            safe->searcher->refreshInBackground (toPaths (safe->withMerged (safe->allRoots))); // (round 190hd: the indexer process)
    });
    // "Find similar samples" (round 190as): once it was used (its index file exists), the folders are checked for new
    // samples in the background a while after start; before that nothing is analysed
    similar = SimilarShared::get (engine);
    similar->statusChanged.addChangeListener (this);
    juce::Timer::callAfterDelay (20000, [safe = juce::Component::SafePointer<BrowserComponent> (this)] {
        if (safe != nullptr && safe->role == Role::main && ! safe->allRoots.isEmpty() && SimilarShared::file().existsAsFile()
            && ! std::exchange (safe->similar->passAsked, true))
            safe->similar->service->refresh (toPaths (safe->withMerged (safe->allRoots)));
    });
    focusWatcher = std::make_unique<FocusWatcher> (*this);

    searchBox.setTextToShowWhenEmpty (tr ("Search"), theme::colour::textDisabled);
    searchBox.addListener (this);
    searchBox.setEscapeAndReturnKeysConsumed (true);
    ui::setHint (searchBox, tr ("Search the selected folder (or every folder) and below; in PROJECT, the project's items: words must all match; "
                                "OR, -word (not), \"exact phrase\", * and ? wildcards  [Enter] to the results  [Esc] clear"));
    addAndMakeVisible (searchBox);

    // mixx's Browser has a way to silence the preview too (issue #9): a Play / Stop toggle on the preview strip, beside
    // the preview volume, as in FL 2026 (audit round 165z-a); the strip adopts both below
    stopButton.setFlat (true);
    stopButton.setWantsKeyboardFocus (false);
    stopButton.setMouseClickGrabsKeyboardFocus (false);
    stopButton.onClick = [this] {
        if (strip != nullptr)
            strip->togglePlay();
    };

    // what this Browser shows (round 163): content filter, folders shown, the Sample browser window
    viewButton.setFlat (true);
    viewButton.setWantsKeyboardFocus (false);
    viewButton.setMouseClickGrabsKeyboardFocus (false);
    viewButton.setClickingTogglesState (false);
    viewButton.onClick = [this] { showViewMenu(); };
    addAndMakeVisible (viewButton);

    // the sample preview volume (mixx's Browser has one too): a slider on the preview strip, as in FL 2026
    previewVolume.setSliderStyle (juce::Slider::LinearHorizontal);
    previewVolume.setRange (0.0, controls::maxUtilityVolume, 0.01);
    previewVolume.setDoubleClickReturnValue (true, 1.0);
    previewVolume.textFromValueFunction = [] (double v) { return ui::utilityVolumeText (v); };
    previewVolume.valueFromTextFunction = [] (const juce::String& t) { return t.retainCharacters ("0123456789.").getDoubleValue() / 100.0; };
    previewVolume.setValue (engine.getPreviewVolume(), juce::dontSendNotification);
    previewVolume.setMouseClickGrabsKeyboardFocus (false);
    previewVolume.setWantsKeyboardFocus (false);
    previewVolume.onValueChange = [this] {
        engine.setPreviewVolume (previewVolume.getValue());
        refreshPreviewVolume();
        if (onPreviewVolumeChanged != nullptr)
            onPreviewVolumeChanged();
    };
    refreshPreviewVolume();

    tree = std::make_unique<FileTree> (*this, false);
    results = std::make_unique<FileTree> (*this, true);

    for (auto [view, list] : { std::pair { &treeView, tree.get() }, std::pair { &resultsView, results.get() } })
    {
        *view = std::make_unique<juce::Viewport>();
        (*view)->setViewedComponent (list, false);
        (*view)->setScrollBarsShown (true, false);
        (*view)->setScrollBarThickness (10);
        (*view)->setWantsKeyboardFocus (false);
    }

    addAndMakeVisible (*treeView);
    addChildComponent (*resultsView);

    coverShelf = std::make_unique<CoverShelf> (*this);
    PluginHost::setOnFavouritesChanged ([safe = juce::Component::SafePointer<BrowserComponent> (this)] {
        juce::MessageManager::callAsync ([safe] {
            if (safe != nullptr)
                safe->collectionsChanged();
        });
    });
    coverView = std::make_unique<juce::Viewport>();
    coverView->setViewedComponent (coverShelf.get(), false);
    coverView->setScrollBarsShown (false, true);
    coverView->setScrollBarThickness (10);
    coverView->setWantsKeyboardFocus (false);
    addChildComponent (*coverView);

    shelfBackButton.setWantsKeyboardFocus (false);
    shelfBackButton.setMouseClickGrabsKeyboardFocus (false);
    shelfBackButton.onClick = [this] { if (coverShelf != nullptr) coverShelf->goBack(); };
    addChildComponent (shelfBackButton);

    shelfFwdButton.setWantsKeyboardFocus (false);
    shelfFwdButton.setMouseClickGrabsKeyboardFocus (false);
    shelfFwdButton.onClick = [this] { if (coverShelf != nullptr) coverShelf->goForward(); };
    addChildComponent (shelfFwdButton);

    shelfRefreshButton.setWantsKeyboardFocus (false);
    shelfRefreshButton.setMouseClickGrabsKeyboardFocus (false);
    shelfRefreshButton.setTooltip (tr ("Refresh"));
    shelfRefreshButton.onClick = [this] {
        rebuildRoots();
        if (coverShelf != nullptr)
            coverShelf->refresh();
        vibezlikes::syncAsync ([safe = juce::Component::SafePointer<BrowserComponent> (this)] {
            if (safe != nullptr)
            {
                safe->rebuildRoots();
                if (safe->coverShelf != nullptr)
                    safe->coverShelf->refresh();
            }
        });
    };
    addChildComponent (shelfRefreshButton);

    coverShelf->onNavChanged = [this] {
        if (coverShelf == nullptr) return;
        shelfBackButton.setEnabled (coverShelf->canGoBack());
        shelfFwdButton.setEnabled (coverShelf->canGoForward());
    };

    strip = std::make_unique<PreviewStrip> (*this);
    addAndMakeVisible (*strip);
    strip->adoptControls();
    details = std::make_unique<DetailsBox>();
    addChildComponent (*details);

    browserStartupMark ("  browser: search index, widgets");
    rebuildRoots();
    coverShelf->resetToTreeRoot();
    browserStartupMark ("  browser: roots and tree");
    engine.addChangeListener (this);
    constructing = false;
}

void BrowserComponent::browserStartupMark (const char* step) const
{
    if (constructing && role == Role::main && startupMark != nullptr)
        startupMark (step);
}

juce::File BrowserComponent::userFoldersFile()
{
    return PluginHost::settingsFolder().getChildFile ("browser-folders.txt");
}

juce::File BrowserComponent::starredFile()
{
    return PluginHost::settingsFolder().getChildFile ("browser-starred.txt");
}

void BrowserComponent::setStarred (const juce::File& file, bool on)
{
    setInCollection (file.getFullPathName().toStdString(), 0, on);
}

// --- Collections (round 190ce) ------------------------------------------------------------------------

juce::File BrowserComponent::collectionsFile()
{
    return PluginHost::settingsFolder().getChildFile ("browser-collections.txt");
}

collections::Store& BrowserComponent::collectionStore()
{
    static collections::Store store;
    return store;
}

std::vector<BrowserComponent*>& BrowserComponent::liveBrowsers()
{
    static std::vector<BrowserComponent*> all;
    return all;
}

void BrowserComponent::loadCollections()
{
    if (const auto file = collectionsFile(); file.existsAsFile())
    {
        collectionStore() = collections::Store::fromText (file.loadFileAsString().toStdString());
        return;
    }
    // before round 190ce: one starred path per line
    std::vector<std::string> paths;
    for (const auto& line : juce::StringArray::fromLines (starredFile().loadFileAsString()))
        if (line.trim().isNotEmpty() && juce::File::isAbsolutePath (line.trim()))
            paths.push_back (line.trim().toStdString());
    collectionStore() = collections::Store::fromStarred (paths);
}

void BrowserComponent::saveCollections()
{
    const auto& store = collectionStore();
    collectionsFile().getParentDirectory().createDirectory();
    collectionsFile().replaceWithText (juce::String::fromUTF8 (store.toText().c_str()));
    juce::String starredText; // (an older mixx reads this one)
    for (const auto& path : store.starredPaths())
        starredText << juce::String::fromUTF8 (path.c_str()) << "\n";
    starredFile().replaceWithText (starredText);
}

juce::String BrowserComponent::collectionName (int collection)
{
    const auto& store = collectionStore();
    if (store.hasOwnName (collection))
        return juce::String::fromUTF8 (store.name (collection).c_str());
    switch (collection)
    {
        case 0: return tr ("Favourites");
        case 1: return tr ("Orange");
        case 2: return tr ("Yellow");
        case 3: return tr ("Green");
        case 4: return tr ("Blue");
        case 5: return tr ("Purple");
        case 6: return tr ("Gray");
        default: return {};
    }
}

juce::Colour BrowserComponent::collectionColour (int collection)
{
    if (collection == 0)
        return juce::Colour (0xfffacc15); // warm gold star for Favourites
    return juce::Colour (collections::colourArgb (collection));
}

void BrowserComponent::collectionsChanged()
{
    for (auto* b : liveBrowsers())
    {
        if (b->tab == allTab)
        {
            const auto row = b->tree->getSelectedRow();
            const auto scroll = b->treeView->getViewPosition();
            b->rebuildTree();
            if (row >= 0 && b->tree->numRows() > 0)
                b->tree->select (juce::jmin (row, b->tree->numRows() - 1), false);
            b->treeView->setViewPosition (scroll);
        }
        b->tree->repaint();
        b->results->repaint();
    }
}

void BrowserComponent::setInCollection (const std::string& item, int collection, bool on)
{
    if (! collectionStore().label (item, collection, on)) // (a hidden collection shows itself: round 190cy)
        return;
    saveCollections();
    collectionsChanged();
}

void BrowserComponent::toggleCollectionOnSelection (int collection)
{
    auto& list = activeList();
    const auto item = list.selectedItem();
    if (item.empty())
    {
        ui::postHint ({ tr ("Select a file, a folder or a plugin in the Browser first"), {} }, 2500);
        return;
    }
    const auto label = list.selectedLabel();
    const auto on = ! collectionStore().has (item, collection);
    setInCollection (item, collection, on);
    ui::postHint ({ on ? tr ("Added to the collection {0}", { collectionName (collection) }) : tr ("Removed from the collection {0}", { collectionName (collection) }), label }, 2500);
}

void BrowserComponent::clearCollectionsOnSelection()
{
    auto& list = activeList();
    const auto item = list.selectedItem();
    if (item.empty())
        return;
    const auto label = list.selectedLabel();
    if (! collectionStore().clear (item))
        return;
    saveCollections();
    collectionsChanged();
    ui::postHint ({ tr ("Removed from every collection"), label }, 2500);
}

void BrowserComponent::setCollectionShown (int collection, bool shown)
{
    auto& store = collectionStore();
    store.setShown (collection, shown);
    if (store.shown().empty()) // (one stays: Starred)
        store.setShown (0, true);
    saveCollections();
    collectionsChanged();
}

void BrowserComponent::renameCollection (int collection)
{
    auto* window = new juce::AlertWindow (tr ("Rename collection"), tr ("Name of the collection (empty: its default name):"), juce::MessageBoxIconType::NoIcon, this);
    window->addTextEditor ("name", juce::String::fromUTF8 (collectionStore().labels[(std::size_t) juce::jlimit (0, collections::count - 1, collection)].name.c_str()));
    window->addButton (tr ("OK"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<BrowserComponent> safe (this);
    window->enterModalState (true, juce::ModalCallbackFunction::create ([window, safe, collection] (int result) {
        if (result != 1 || safe == nullptr)
            return;
        collectionStore().rename (collection, window->getTextEditorContents ("name").toStdString());
        saveCollections();
        safe->collectionsChanged();
    }), true);
}

// The collections in a row's menu. Clip-launch workflow (round 190cy, Live 12.4.16 live check 190cw shot 05): a flat
// list in the menu itself, "Clear all colours" (0) then the seven with their keys (1-7), ticked when the item is in
// one; renaming and showing / hiding are on a collection's heading. Pattern workflow: as round 190ce built it, a
// "Collections" sub-menu with the seven, "Remove from all", which collections the STARRED tab lists and their names.
void BrowserComponent::addCollectionItems (juce::PopupMenu& menu, const std::string& item)
{
    if (item.empty())
        return;
    juce::Component::SafePointer<BrowserComponent> safe (this);
    const auto& store = collectionStore();
    if (liveItemMenus)
    {
        menu.addSeparator();
        menu.addItem (tr ("Clear all colours") + "\t0", store.mask (item) != 0, false, [safe, item] {
            if (safe == nullptr || ! collectionStore().clear (item))
                return;
            saveCollections();
            safe->collectionsChanged();
        });
        for (int c = 0; c < collections::count; ++c)
        {
            juce::PopupMenu::Item entry (collectionName (c) + "\t" + juce::String (c + 1));
            entry.setTicked (store.has (item, c));
            entry.setColour (collectionColour (c).brighter (0.25f));
            entry.setAction ([safe, item, c] {
                if (safe != nullptr)
                    safe->setInCollection (item, c, ! collectionStore().has (item, c));
            });
            menu.addItem (entry);
        }
        menu.addSeparator();
        return;
    }
    juce::PopupMenu sub;
    for (int c = 0; c < collections::count; ++c)
    {
        juce::PopupMenu::Item entry (collectionName (c) + "\t" + juce::String (c + 1));
        entry.setTicked (store.has (item, c));
        entry.setColour (collectionColour (c).brighter (0.25f));
        entry.setAction ([safe, item, c] {
            if (safe != nullptr)
                safe->setInCollection (item, c, ! collectionStore().has (item, c));
        });
        sub.addItem (entry);
    }
    sub.addSeparator();
    sub.addItem (tr ("Remove from all") + "\t0", store.mask (item) != 0, false, [safe, item] {
        if (safe == nullptr || ! collectionStore().clear (item))
            return;
        saveCollections();
        safe->collectionsChanged();
    });
    sub.addSeparator();
    juce::PopupMenu show, rename;
    for (int c = 0; c < collections::count; ++c)
    {
        show.addItem (collectionName (c), true, store.isShown (c), [safe, c] {
            if (safe != nullptr)
                safe->setCollectionShown (c, ! collectionStore().isShown (c));
        });
        rename.addItem (collectionName (c), [safe, c] {
            if (safe != nullptr)
                safe->renameCollection (c);
        });
    }
    sub.addSubMenu (tr ("Show in the STARRED tab"), show);
    sub.addSubMenu (tr ("Rename"), rename);
    menu.addSubMenu (tr ("Collections"), sub);
}

juce::PopupMenu BrowserComponent::collectionsMenuForSnapshot (const std::string& item)
{
    juce::PopupMenu menu;
    addCollectionItems (menu, item);
    // (the shot shows the sub-menu's own items: a picture of a menu does not open its sub-menus)
    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        if (it.getItem().subMenu != nullptr)
            return *it.getItem().subMenu;
    return menu;
}

void BrowserComponent::selectRowForSnapshot (const juce::String& label)
{
    auto& list = activeList();
    for (int i = 0; i < list.numRows(); ++i)
    {
        list.select (i, false);
        if (list.selectedLabel() == label)
            return;
    }
}

// --- Hot-swap (round 190ce) ---------------------------------------------------------------------------

juce::String BrowserComponent::hotSwapTargetName() const
{
    const auto& song = engine.getSong();
    const auto& t = swapSession.target;
    if (t.kind == hotswap::Kind::effect)
    {
        if (const auto at = hotswap::findEffect (song, t.instance); at.found())
            return quickpick::slotName (engine, song.mixer[(std::size_t) at.track].effects[(std::size_t) at.slot]);
    }
    else if (t.kind == hotswap::Kind::channel)
    {
        if (const auto c = hotswap::findChannel (song, t.instance); c >= 0)
            return juce::String::fromUTF8 (song.channels[(std::size_t) c].name.c_str());
    }
    return {};
}

void BrowserComponent::beginHotSwap (const hotswap::Target& target)
{
    const auto& song = engine.getSong();
    if (! hotswap::exists (song, target))
        return;
    swapSession.begin (target, tab, searchBox.getText().toStdString());
    if (searchBox.getText().isNotEmpty())
    {
        searchBox.setText ({}, false);
        runSearch();
    }
    // the Browser goes to what can take the device's place: a sample channel's own sample in its folder, else the
    // Plugin database's effects or generators
    bool shown = false;
    if (target.kind == hotswap::Kind::channel)
        if (const auto c = hotswap::findChannel (song, target.instance); c >= 0 && hotswap::playsSample (song.channels[(std::size_t) c]))
        {
            const juce::File sample (juce::String::fromUTF8 (song.channels[(std::size_t) c].samplePath.c_str()));
            setTab (allTab);
            if (sample.existsAsFile())
                if (const auto row = tree->revealFile (sample); row >= 0)
                {
                    tree->select (row, false);
                    shown = true;
                }
            shown = shown || sample == juce::File() || ! sample.existsAsFile(); // (no sample yet: the folders as they are)
        }
    // an effect with a preset: that preset, as Live starts hot-swap on the device's current preset (round 190cy)
    if (! shown && target.kind == hotswap::Kind::effect)
        shown = revealCurrentPreset (target);
    if (! shown)
        showPluginDatabase ({}, target.kind == hotswap::Kind::channel ? 1 : 0);
    swapBar->setVisible (true);
    swapBar->repaint();
    resized();
    if (onHotSwapChanged != nullptr)
        onHotSwapChanged();
}

bool BrowserComponent::revealCurrentPreset (const hotswap::Target& target)
{
    const auto& song = engine.getSong();
    const auto at = hotswap::findEffect (song, target.instance);
    if (! at.found())
        return false;
    const auto& fx = song.mixer[(std::size_t) at.track].effects[(std::size_t) at.slot];
    if (fx.presetName.empty())
        return false;
    // the files the effect's presets come from: mixx's preset folders of the plugin it stands for (the editor's preset
    // list, round 168r) and mixx's own saved presets of the effect
    juce::Array<juce::File> files, folders;
    if (const auto roots = findFlStudioRoots(); ! roots.data.empty())
        for (const auto& plugin : flPluginsForEffect (fx.kind))
        {
            const auto paths = presetcycle::pluginPresetFolders (roots, false, plugin);
            for (const auto& folder : paths)
                folders.addIfNotAlreadyThere (juce::File (juce::String::fromUTF8 (folder.c_str())));
            for (const auto& p : presetcycle::listPresets (paths))
                files.add (juce::File (juce::String::fromUTF8 (p.path.c_str())));
        }
    folders.add (pluginheader::userFolder (fx.kind));
    files.addArray (pluginheader::userPresets (fx.kind));
    const auto name = juce::String::fromUTF8 (fx.presetName.c_str());
    const auto current = std::find_if (files.begin(), files.end(), [&name] (const juce::File& f) { return f.getFileNameWithoutExtension() == name; });
    if (current == files.end())
        return false;
    const auto file = *current;
    setTab (allTab);
    if (const auto row = tree->revealFile (file); row >= 0)
    {
        tree->select (row, false);
        return true;
    }
    resultsView->setVisible (true);
    treeView->setVisible (false);
    results->setFiles (files, folders, tr ("Presets of {0}", { hotSwapTargetName() }));
    results->select (files.indexOf (file), false);
    presetsListed = true;
    return true;
}

void BrowserComponent::endHotSwap()
{
    if (! swapSession.active())
        return;
    const auto back = swapSession.end();
    swapBar->setVisible (false);
    setTab (back.tab);
    if (std::exchange (presetsListed, false) || searchBox.getText() != juce::String::fromUTF8 (back.search.c_str()))
    {
        searchBox.setText (juce::String::fromUTF8 (back.search.c_str()), false);
        runSearch();
    }
    resized();
    if (onHotSwapChanged != nullptr)
        onHotSwapChanged();
}

void BrowserComponent::hotSwapRefused()
{
    ui::postHint ({ tr ("Hot-swap: this can't take the place of {0}", { hotSwapTargetName() }), {} }, 3000);
}

bool BrowserComponent::hotSwapLoadSelected()
{
    if (! swapSession.active())
        return false;
    const auto* n = activeList().selectedNode();
    if (n == nullptr || n->folder)
        return true; // (the mode keeps Enter: nothing is added to the project while it is on)
    if (n->kind == FileTree::Kind::plugin)
    {
        if (! hotSwapLoadPlugin (n->generator, n->effect))
            hotSwapRefused();
        return true;
    }
    if (n->kind == FileTree::Kind::file && n->file.existsAsFile())
    {
        if (! hotSwapLoadFile (n->file))
            hotSwapRefused();
        return true;
    }
    hotSwapRefused();
    return true;
}

bool BrowserComponent::hotSwapLoadPlugin (const std::function<std::optional<ChannelDef>()>& generator, const std::function<std::optional<EffectSlot>()>& effect)
{
    const auto target = swapSession.target;
    hotswap::Target now;
    if (target.kind == hotswap::Kind::effect && effect)
    {
        auto fx = effect();
        if (! fx)
            return false;
        engine.editSong ([&now, target, fx = std::move (*fx)] (Song& song) mutable { now = hotswap::swapEffect (song, target, std::move (fx)); });
    }
    else if (target.kind == hotswap::Kind::channel && generator)
    {
        auto c = generator();
        if (! c)
            return false;
        if (const auto channel = hotswap::findChannel (engine.getSong(), target.instance); channel >= 0 && onHotSwapWillReplaceInstrument != nullptr)
            onHotSwapWillReplaceInstrument (channel);
        engine.editSong ([&now, target, c = std::move (*c)] (Song& song) mutable { now = hotswap::swapInstrument (song, target, std::move (c)); });
    }
    else
        return false;
    if (! now.active())
        return false;
    swapSession.retarget (now);
    swapBar->repaint();
    if (onHotSwapChanged != nullptr)
        onHotSwapChanged();
    return true;
}

bool BrowserComponent::hotSwapLoadFile (const juce::File& file)
{
    const auto target = swapSession.target;
    const auto& song = engine.getSong();
    const auto loaded = [this] {
        swapSession.loaded();
        swapBar->repaint();
        return true;
    };

    // a hosted plugin's own preset into the linked plugin (as its window's preset menu loads it)
    if (pluginpresetui::isPresetFile (file) && (! file.hasFileExtension ("lynxpreset") || pluginpresetui::readLynxPreset (file).has_value()))
    {
        juce::AudioPluginInstance* plugin = nullptr;
        if (target.kind == hotswap::Kind::effect)
        {
            if (const auto at = hotswap::findEffect (song, target.instance); at.found())
                if (auto* p = dynamic_cast<PluginEffect*> (engine.getEffect (at.track, at.slot).get()))
                    plugin = &p->getInstance();
        }
        else if (const auto c = hotswap::findChannel (song, target.instance); c >= 0)
            if (auto* p = dynamic_cast<PluginInstrument*> (engine.getChannelInstrument (c).get()))
                plugin = &p->getInstance();
        juce::String error;
        if (plugin == nullptr || ! pluginpresetui::load (*plugin, file, error))
            return false;
        engine.markModified();
        // the device comes in on, as the preset loads it (round 190cy, Live 12.4.16)
        if (const auto at = hotswap::findEffect (song, target.instance); at.found() && ! song.mixer[(std::size_t) at.track].effects[(std::size_t) at.slot].enabled)
            engine.editSong ([target] (Song& s) { hotswap::presetLoadedInto (s, target); });
        return loaded();
    }

    switch (hotswap::candidateFor (song, target, file.getFileName().toStdString()))
    {
        case hotswap::Candidate::effectPreset:
        {
            const auto at = hotswap::findEffect (song, target.instance);
            if (file.hasFileExtension ("lynxpreset")) // one of mixx's presets of this very effect: its settings only
            {
                const auto kind = song.mixer[(std::size_t) at.track].effects[(std::size_t) at.slot].kind;
                const auto preset = presets::fromText (kind, file.loadFileAsString().toStdString());
                if (! preset)
                    return false;
                const auto name = preset->name.empty() ? file.getFileNameWithoutExtension().toStdString() : preset->name;
                bool ok = false;
                engine.editSong ([&ok, target, kind, &preset, &name] (Song& s) {
                    ok = hotswap::swapEffectPreset (s, target, kind, preset->params, preset->hasState ? &preset->state : nullptr, name);
                });
                return ok && loaded();
            }
            juce::MemoryBlock data;
            if (! file.loadFileAsData (data))
                return false;
            const auto* bytes = static_cast<const std::uint8_t*> (data.getData());
            auto fx = effectFromFlPreset (std::vector<std::uint8_t> (bytes, bytes + data.getSize()), song.bpm, natives::flDataReader (flStudioAccess()));
            if (! fx)
                return false;
            hotswap::Target now;
            engine.editSong ([&now, target, fx = std::move (*fx)] (Song& s) mutable { now = hotswap::swapEffect (s, target, std::move (fx)); });
            if (! now.active())
                return false;
            swapSession.retarget (now);
            swapBar->repaint();
            if (onHotSwapChanged != nullptr)
                onHotSwapChanged();
            return true;
        }
        case hotswap::Candidate::synthPreset:
        {
            juce::MemoryBlock data;
            if (! file.loadFileAsData (data))
                return false;
            const auto* bytes = static_cast<const std::uint8_t*> (data.getData());
            const auto synth = synthFromFlPreset (std::vector<std::uint8_t> (bytes, bytes + data.getSize()));
            if (! synth)
                return false;
            ChannelDef c;
            c.name = file.getFileNameWithoutExtension().toStdString();
            c.instrument = InstrumentKind::synth;
            c.synth = *synth;
            return hotSwapLoadPlugin ([c] { return std::optional<ChannelDef> (c); }, {});
        }
        case hotswap::Candidate::sample:
        {
            const auto channel = hotswap::findChannel (song, target.instance);
            if (channel < 0 || onHotSwapSample == nullptr)
                return false;
            onHotSwapSample (channel, file); // (the Channel Rack's own sample load: .speech files ask first)
            return loaded();
        }
        default: break;
    }
    return false;
}

// --- what this Browser shows (round 163) ------------------------------------------------------------

juce::File BrowserComponent::viewFile (Role r)
{
    return PluginHost::settingsFolder().getChildFile (r == Role::samples ? "sample-browser-view.txt" : "browser-view.txt");
}

bool BrowserComponent::sampleBrowserWasOpen()
{
    return browserview::View::fromText (viewFile (Role::samples).loadFileAsString().toStdString()).open;
}

juce::Rectangle<int> BrowserComponent::sampleBrowserBounds()
{
    const auto v = browserview::View::fromText (viewFile (Role::samples).loadFileAsString().toStdString());
    return { v.x, v.y, v.width, v.height };
}

void BrowserComponent::loadView()
{
    viewLoaded = true;
    const auto file = viewFile (role);
    viewFromFile = file.existsAsFile();
    if (viewFromFile)
    {
        view = browserview::View::fromText (file.loadFileAsString().toStdString());
        return;
    }
    view = {};
    if (role == Role::samples)
    {
        // the Sample browser starts with only the places samples live, listing samples and SoundFonts
        view.filter = browserview::ContentFilter::samples;
        view.setShown (browserview::projectRootId, false);
        view.setShown (browserview::pluginsRootId, false);
        for (int i = 0; i < allRoots.size(); ++i)
            if (! browserview::sampleBrowserShowsByDefault (allRootKinds[(std::size_t) i]))
                view.setShown (allRoots[i].getFullPathName().toStdString(), false);
    }
}

void BrowserComponent::saveView() const
{
    if (! viewLoaded)
        return;
    const auto file = viewFile (role);
    auto v = view;
    if (role == Role::samples) // the window's open state and bounds are the window's to write
    {
        const auto old = browserview::View::fromText (file.loadFileAsString().toStdString());
        v.open = old.open;
        v.x = old.x, v.y = old.y, v.width = old.width, v.height = old.height;
    }
    file.getParentDirectory().createDirectory();
    file.replaceWithText (juce::String::fromUTF8 (v.toText().c_str()));
}

bool BrowserComponent::lists (const juce::File& file) const
{
    if (file.isDirectory())
        return true;
    if (file.hasFileExtension ("zip"))
        return (view.filter == browserview::ContentFilter::all || view.filter == browserview::ContentFilter::projects)
            && isProjectZip (file);
    return browserview::listed (file.getFileName().toStdString(), view.filter);
}

std::shared_ptr<const search::FolderMatches> BrowserComponent::filterMatches() const
{
    if (view.filter == browserview::ContentFilter::all || searcher == nullptr)
        return nullptr;
    const auto filter = view.filter;
    return searcher->service->folderMatches ((int) filter, [filter] (const std::string& name) {
        if (filter == browserview::ContentFilter::projects && juce::String::fromUTF8 (name.c_str()).endsWithIgnoreCase (".zip"))
            return true;
        return browserview::listed (name, filter);
    });
}

bool BrowserComponent::filterHides (const juce::File& folder) const
{
    // from the search index (cached; never waits for it): a folder it doesn't know yet stays listed
    const auto matches = filterMatches();
    return matches != nullptr && matches->of (folder.getFullPathName().toStdString()) == search::FolderMatches::Contents::none;
}

void BrowserComponent::applyFilterToTree()
{
    const auto matches = filterMatches();
    if (matches == nullptr || matches->generation == prunedGeneration)
        return;
    prunedGeneration = matches->generation;
    if (tree->pruneFolders ([this] (const juce::File& f) { return filterHides (f); }))
        treeView->setViewPosition (treeView->getViewPosition()); // (keeps the scroll inside the shorter list)
}

void BrowserComponent::setContentFilter (browserview::ContentFilter filter)
{
    if (filter == view.filter)
        return;
    view.filter = filter;
    saveView();
    refreshViewButton();
    prunedGeneration = 0;
    rebuildTree();
    refreshFoldersPanel();
    if (searchBox.getText().trim().isNotEmpty())
        runSearch();
}

void BrowserComponent::setRootShown (const juce::String& id, bool shown)
{
    if (view.shows (id.toStdString()) == shown)
        return;
    view.setShown (id.toStdString(), shown);
    saveView();
    rebuildRoots();
    if (searchBox.getText().trim().isNotEmpty())
        runSearch();
}

void BrowserComponent::showAllRoots()
{
    view.hidden.clear();
    view.excluded.clear(); // (and every folder of the merged roots, round 178a)
    saveView();
    rebuildRoots();
}

juce::String BrowserComponent::rootId (const juce::File& folder) const
{
    return allRoots.contains (folder) ? folder.getFullPathName() : juce::String();
}

void BrowserComponent::refreshViewButton()
{
    const auto filtered = view.filter != browserview::ContentFilter::all;
    int hidden = 0;
    for (const auto& id : view.hidden)
        hidden += id == browserview::projectRootId || id == browserview::pluginsRootId
                          || allRoots.contains (juce::File (juce::String::fromUTF8 (id.c_str())))
                      ? 1 : 0;
    viewButton.setToggleState (filtered || hidden > 0, juce::dontSendNotification);
    juce::String text = tr ("Browser options: what to list, which folders to show");
    if (filtered)
        text << "  (" << tr (browserview::contentFilterLabel (view.filter)) << ")";
    if (hidden > 0)
        text << "  (" << (hidden == 1 ? tr ("1 folder hidden") : tr ("{0} folders hidden", { juce::String (hidden) })) << ")";
    viewButton.setTooltip (text);
    ui::setHint (viewButton, text, true);
}

void BrowserComponent::addHideItem (juce::PopupMenu& menu, const juce::String& id, const juce::String& label)
{
    menu.addItem (tr ("Hide \"{0}\" from this Browser", { label }), [safe = juce::Component::SafePointer<BrowserComponent> (this), id] {
        if (safe != nullptr)
            safe->setRootShown (id, false);
    });
}

void BrowserComponent::addViewItems (juce::PopupMenu& menu)
{
    juce::Component::SafePointer<BrowserComponent> safe (this);
    // what is listed (folders are always listed)
    juce::PopupMenu filters;
    for (int i = 0; i < browserview::contentFilterCount; ++i)
    {
        const auto f = (browserview::ContentFilter) i;
        filters.addItem (tr (browserview::contentFilterLabel (f)), true, view.filter == f, [safe, f] {
            if (safe != nullptr)
                safe->setContentFilter (f);
        });
    }
    menu.addSubMenu (tr ("Show") + ": " + tr (browserview::contentFilterLabel (view.filter)), filters);

    // which top-level entries are shown and the user's own folders: a window (round 164; a checklist sub-menu before)
    menu.addItem (tr ("Show folders..."), [safe] {
        if (safe != nullptr)
            safe->showFoldersDialog();
    });
}

// --- the "Show folders" window (round 164) --------------------------------------------------------------

// Which top-level entries this Browser shows, as a checklist (ticks apply at once), the user's own folders with a
// Remove button, Add folder..., Show all. Each entry says where it is and, under a content filter, whether it holds
// anything to list (those folders are left out of the tree while the filter is on).
class BrowserComponent::FoldersPanel final : public juce::Component
{
public:
    using Entry = FolderEntry;

    explicit FoldersPanel (BrowserComponent* b) : browser (b)
    {
        title.setFont (theme::font (theme::type::body, true));
        title.setColour (juce::Label::textColourId, theme::colour::textPrimary);
        addAndMakeVisible (title);
        note.setFont (theme::font (theme::type::small));
        note.setColour (juce::Label::textColourId, theme::colour::textSecondary);
        note.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (note);
        list.setViewedComponent (&rows, false);
        list.setScrollBarsShown (true, false);
        list.setScrollBarThickness (10);
        addAndMakeVisible (list);

        addFolder.setButtonText (tr ("Add folder..."));
        addFolder.setTooltip (tr ("Add one of your own folders to the Browsers (samples, projects, SoundFonts...)"));
        addFolder.onClick = [this] { if (browser != nullptr) browser->addUserFolder(); };
        showAll.setButtonText (tr ("Show all"));
        showAll.setTooltip (tr ("Tick every folder"));
        showAll.onClick = [this] { if (browser != nullptr) browser->showAllRoots(); };
        close.setButtonText (tr ("Close"));
        close.setColour (juce::TextButton::buttonColourId, theme::colour::accent);
        close.setColour (juce::TextButton::textColourOffId, theme::colour::onAccent);
        close.onClick = [this] { closeToolWindowOf (*this); };
        for (auto* button : { &addFolder, &showAll, &close })
            addAndMakeVisible (button);
        refresh();
        setSize (520, 470);
    }

    // the browser's entries again (a tick, an added / removed folder, the filter changed)
    void refresh()
    {
        if (browser == nullptr)
            return;
        setEntries (browser->folderEntries(), browser->role == Role::samples,
                    browser->view.filter == browserview::ContentFilter::all ? juce::String() : tr (browserview::contentFilterLabel (browser->view.filter)));
    }

    void setEntries (std::vector<Entry> newEntries, bool sampleBrowser, const juce::String& filterName)
    {
        entries = std::move (newEntries);
        title.setText (sampleBrowser ? tr ("Folders shown in the Sample browser") : tr ("Folders shown in the Browser"), juce::dontSendNotification);
        auto text = tr ("Untick what you don't use: it leaves this Browser and its searches. Nothing is deleted.");
        if (filterName.isNotEmpty())
            text << "\n" << tr ("Listing \"{0}\": folders with nothing of that kind are left out of the tree.", { filterName });
        note.setText (text, juce::dontSendNotification);
        int shown = 0;
        for (const auto& e : entries)
            shown += e.shown ? 1 : 0;
        showAll.setEnabled (shown < (int) entries.size());

        rows.deleteAllChildren();
        for (int i = 0; i < (int) entries.size(); ++i)
            rows.addAndMakeVisible (new Row (*this, i));
        layoutRows();
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (14, 12);
        title.setBounds (area.removeFromTop (22));
        note.setBounds (area.removeFromTop (note.getText().containsChar ('\n') ? 36 : 20));
        area.removeFromTop (6);
        auto bottom = area.removeFromBottom (28);
        close.setBounds (bottom.removeFromRight (90));
        addFolder.setBounds (bottom.removeFromLeft (120));
        bottom.removeFromLeft (8);
        showAll.setBounds (bottom.removeFromLeft (90));
        area.removeFromBottom (10);
        list.setBounds (area);
        layoutRows();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::colour::bg2);
        g.setColour (theme::colour::border);
        g.drawRect (list.getBounds().expanded (1), 1);
    }

    static constexpr int rowHeight = 34;

private:
    struct Row final : public juce::Component
    {
        Row (FoldersPanel& p, int i) : panel (p), index (i)
        {
            const auto& e = panel.entries[(std::size_t) i];
            tick.setToggleState (e.shown, juce::dontSendNotification);
            tick.setTooltip (e.shown ? tr ("Shown: untick to hide it from this Browser") : tr ("Hidden: tick to show it"));
            tick.onClick = [this] { panel.toggle (index, tick.getToggleState()); };
            addAndMakeVisible (tick);
            if (e.user)
            {
                remove.setTooltip (tr ("Remove this folder from the Browsers (the folder itself stays on the disk)"));
                remove.setFlat (true);
                remove.onClick = [this] { panel.remove (index); };
                addAndMakeVisible (remove);
            }
        }

        void resized() override
        {
            auto area = getLocalBounds().reduced (6, 0);
            tick.setBounds (area.removeFromLeft (26).withSizeKeepingCentre (24, 24));
            if (remove.isVisible())
                remove.setBounds (area.removeFromRight (26).withSizeKeepingCentre (22, 22));
        }

        void paint (juce::Graphics& g) override
        {
            const auto& e = panel.entries[(std::size_t) index];
            if (index % 2 == 1)
                g.fillAll (theme::colour::bg2.brighter (0.06f));
            auto area = getLocalBounds().reduced (6, 2).withTrimmedLeft (32).withTrimmedRight (remove.isVisible() ? 30 : 0);
            auto top = area.removeFromTop (area.getHeight() / 2 + 1);
            g.setFont (theme::font (theme::type::body, e.shown));
            g.setColour (e.shown ? theme::colour::textPrimary : theme::colour::textDisabled);
            juce::String name = e.name;
            if (e.user)
                name << "  " << tr ("(your folder)");
            g.drawText (name, top, juce::Justification::bottomLeft, true);
            g.setFont (theme::font (theme::type::small));
            g.setColour (theme::colour::textDisabled);
            auto detail = e.path;
            if (e.empty)
                detail = tr ("nothing to list under the filter") + "  ·  " + detail;
            g.drawFittedText (detail, area, juce::Justification::topLeft, 1, 0.9f);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (e.mouseWasClicked() && ! e.mods.isPopupMenu())
                tick.triggerClick(); // the whole row ticks
        }

        FoldersPanel& panel;
        int index;
        juce::ToggleButton tick;
        IconButton remove { "remove folder", Icon::close };
    };

    void layoutRows()
    {
        const auto width = list.getWidth() - (entries.size() * (std::size_t) rowHeight > (std::size_t) list.getHeight() ? 10 : 0);
        rows.setSize (juce::jmax (0, width), (int) entries.size() * rowHeight);
        for (int i = 0; i < rows.getNumChildComponents(); ++i)
            rows.getChildComponent (i)->setBounds (0, i * rowHeight, rows.getWidth(), rowHeight);
    }

    void toggle (int index, bool shown)
    {
        if (browser != nullptr && juce::isPositiveAndBelow (index, (int) entries.size()))
        {
            const auto id = entries[(std::size_t) index].id;
            juce::MessageManager::callAsync ([safe = browser, id, shown] { // (rebuilds the rows: not inside a row's click)
                if (safe != nullptr)
                    safe->setRootShown (id, shown);
            });
        }
    }

    void remove (int index)
    {
        if (browser != nullptr && juce::isPositiveAndBelow (index, (int) entries.size()))
        {
            const juce::File folder (entries[(std::size_t) index].path);
            juce::MessageManager::callAsync ([safe = browser, folder] {
                if (safe != nullptr)
                    safe->removeUserFolder (folder);
            });
        }
    }

    juce::Component::SafePointer<BrowserComponent> browser;
    std::vector<Entry> entries;
    juce::Label title, note;
    juce::Viewport list;
    juce::Component rows;
    juce::TextButton addFolder, showAll, close;
};

std::vector<BrowserComponent::FolderEntry> BrowserComponent::folderEntries() const
{
    std::vector<FolderEntry> out;
    out.push_back ({ browserview::projectRootId, tr ("Current project"), tr ("the project's patterns, channels, samples and history"),
                     view.shows (browserview::projectRootId), false, false });
    out.push_back ({ browserview::pluginsRootId, tr ("Plugin database"), tr ("mixx's, built-in and your installed plugins"),
                     view.shows (browserview::pluginsRootId), false, false });
    for (int i = 0; i < allRoots.size(); ++i)
    {
        FolderEntry e;
        e.id = e.path = allRoots[i].getFullPathName();
        e.name = allRootNames[i];
        e.shown = view.shows (e.id.toStdString());
        e.user = allRootKinds[(std::size_t) i] == browserview::RootKind::user;
        const auto merged = withMerged ({ allRoots[i] });
        e.empty = std::all_of (merged.begin(), merged.end(), [this] (const juce::File& f) { return filterHides (f); });
        out.push_back (std::move (e));
    }
    return out;
}

void BrowserComponent::refreshFoldersPanel()
{
    if (auto* panel = dynamic_cast<FoldersPanel*> (foldersPanel.getComponent()))
        panel->refresh();
}

void BrowserComponent::showFoldersDialog()
{
    auto panel = std::make_unique<FoldersPanel> (this);
    foldersPanel = panel.get();
    openToolWindow (std::move (panel), role == Role::samples ? tr ("Sample browser folders") : tr ("Browser folders"),
                    role == Role::samples ? "sample-browser-folders" : "browser-folders");
}

std::unique_ptr<juce::Component> BrowserComponent::makeFoldersPanelForSnapshot()
{
    auto panel = std::make_unique<FoldersPanel> (this);
    // a user folder (with its Remove button) and one hidden entry, whatever this machine has
    auto entries = folderEntries();
    entries.push_back ({ "D:\\Samples\\Drums", "Drums", "D:\\Samples\\Drums", true, true, false });
    if (entries.size() > 3)
        entries[2].shown = false;
    panel->setEntries (std::move (entries), false, {});
    return panel;
}

void BrowserComponent::showViewMenu()
{
    buildViewMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&viewButton));
}

juce::PopupMenu BrowserComponent::buildViewMenu()
{
    juce::PopupMenu menu;
    addViewItems (menu);
    juce::Component::SafePointer<BrowserComponent> safe (this);
    menu.addSeparator();
    // round 190ce (the reference's preview switch): off = a selected file is shown, not played; Play on the strip plays it
    menu.addItem (tr ("Preview files when they are selected"), true, autoPreview, [safe] {
        autoPreview = ! autoPreview;
        if (! autoPreview && safe != nullptr)
            safe->stopPreview();
        if (safe != nullptr && safe->onPreviewVolumeChanged != nullptr)
            safe->onPreviewVolumeChanged(); // (saved with the preview volume)
    });
    // mixx's own (round 190aq, off by default): loops are auditioned at the project's tempo, starting on the beat
    menu.addItem (tr ("Preview in time (loops play at the project's tempo, on the beat)"), true, engine.isPreviewInTime(), [safe] {
        if (safe == nullptr)
            return;
        safe->engine.setPreviewInTime (! safe->engine.isPreviewInTime());
        if (safe->onPreviewVolumeChanged != nullptr)
            safe->onPreviewVolumeChanged(); // (saved with the preview volume)
    });
    menu.addSeparator();
    menu.addItem (tr ("Refresh"), [safe] { if (safe != nullptr) safe->rebuildRoots(); });
    menu.addItem (tr ("Refresh search index"), [safe] { if (safe != nullptr) safe->refreshSearchIndex (false); });
    return menu;
}

namespace
{
// The Sample browser window's content: a drag container (samples dragged out of this window reach the Channel Rack,
// the Playlist and the Mixer of the main window) holding the Browser; it keeps the window's bounds and whether the
// user closed it.
class SampleBrowserHost final : public juce::Component,
                                public juce::DragAndDropContainer
{
public:
    SampleBrowserHost (AudioEngine& engine, const std::function<void (BrowserComponent&)>& wire)
        : browser (engine, BrowserComponent::Role::samples)
    {
        if (wire != nullptr)
            wire (browser);
        addAndMakeVisible (browser);
        setSize (340, 620);
    }

    ~SampleBrowserHost() override
    {
        // a window the user closed is hidden first (ToolWindow::closeSoon); one deleted while visible goes with mixx
        // and opens again at the next start
        auto* window = getTopLevelComponent();
        auto v = browser.getView();
        v.open = window != this && window->isVisible();
        if (window != this)
        {
            const auto b = window->getBounds();
            v.x = b.getX();
            v.y = b.getY();
            v.width = b.getWidth();
            v.height = b.getHeight();
        }
        file().getParentDirectory().createDirectory();
        file().replaceWithText (juce::String::fromUTF8 (v.toText().c_str()));
    }

    void resized() override { browser.setBounds (getLocalBounds()); }

    // issue #174: a sample dragged from this window onto a plugin's own editor (or out of mixx) goes on as a file drag
    bool shouldDropFilesWhenDraggedExternally (const juce::DragAndDropTarget::SourceDetails& details, juce::StringArray& files,
                                               bool& canMoveFiles) override
    {
        return externaldrag::shouldDropFiles (details, nullptr, files, canMoveFiles);
    }

    static juce::File file() { return PluginHost::settingsFolder().getChildFile ("sample-browser-view.txt"); }

    BrowserComponent browser;
};
} // namespace

std::unique_ptr<juce::Component> BrowserComponent::makeSampleBrowserContent (AudioEngine& engine, const std::function<void (BrowserComponent&)>& wire)
{
    auto host = std::make_unique<SampleBrowserHost> (engine, wire);
    auto v = host->browser.getView();
    v.open = true; // (written at once: a crash keeps it open next time too)
    SampleBrowserHost::file().getParentDirectory().createDirectory();
    SampleBrowserHost::file().replaceWithText (juce::String::fromUTF8 (v.toText().c_str()));
    return host;
}

juce::File BrowserComponent::firstSampleFolder() const
{
    using browserview::RootKind;
    for (auto wanted : { RootKind::flSamples, RootKind::user, RootKind::music })
        for (int i = 0; i < allRoots.size() && i < (int) allRootKinds.size(); ++i)
            if (allRootKinds[(std::size_t) i] == wanted && allRoots[i].isDirectory())
                return allRoots[i];
    return {};
}

void BrowserComponent::rebuildRoots()
{
    roots.clear();
    rootNames.clear();
    allRoots.clear();
    allRootNames.clear();
    allRootKinds.clear();
    rootAlso.clear();
    using browserview::RootKind;

    // FL folders (if installed) and user folders. Round 190bj (QA: the FL folders were listed with MIXX_NO_FL=1): the
    // installation comes from findFlStudio, as everywhere else (mixx's own install path, Program Files\Image-Line, Wine,
    // MIXX_FL_INSTALL; none with MIXX_NO_FL)
    const auto flInstall = findFlStudio();
    const auto fl = flInstall.installDir;

    auto add = [this] (const juce::String& name, const juce::File& folder, RootKind kind) {
        if (folder.isDirectory() && ! allRoots.contains (folder))
        {
            allRoots.add (folder);
            allRootNames.add (name);
            allRootKinds.push_back (kind);
        }
    };
    // one root for several folders, as mixx's Browser shows its Scores and Mixer presets (the user's Presets folder and
    // its own Data\\Patches one, round 178a): the first folder that exists is the root, the others are merged into it
    auto addMerged = [this, &add] (const juce::String& name, juce::Array<juce::File> folders, RootKind kind) {
        folders.removeIf ([] (const juce::File& f) { return ! f.isDirectory(); });
        if (folders.isEmpty())
            return;
        const auto root = folders.removeAndReturn (0);
        add (name, root, kind);
        if (! folders.isEmpty() && allRoots.contains (root))
            rootAlso[root.getFullPathName()] = folders;
    };

    const auto data = fl.getChildFile ("Data");
    const auto userData = flInstall.userData;
    auto userPresets = [&userData] (const char* folder) {
        return userData.isDirectory() ? userData.getChildFile ("Presets").getChildFile (folder) : juce::File();
    };
    speechui::userSpeechFolder().createDirectory(); // (the Speech properties save there; round 168b)
    const auto mixxMixerPresets = platform::settingsFile ("Presets").getChildFile ("Mixer presets");
    mixxMixerPresets.createDirectory();
    pluginpresetui::presetsRoot().createDirectory(); // (the plugin window saves presets there; round 162d)

    // Seed built-in factory presets (Mixer chains, Generator banks, Effect banks, Speech) once so Browser folders are rich out of the box
    {
        const auto stamp = platform::settingsFile ("Presets").getChildFile (".factory-presets-v1");
        if (! stamp.existsAsFile())
        {
            // 1. Mixer presets (.mixxtrack) from chains::factory()
            for (const auto& preset : chains::factory())
            {
                const auto catDir = mixxMixerPresets.getChildFile (juce::String::fromUTF8 (preset.category));
                catDir.createDirectory();
                const auto file = catDir.getChildFile (juce::String::fromUTF8 (presets::fileNameFor (preset.name).c_str()) + ProjectFile::mixerTrackStateExtension);
                if (! file.existsAsFile())
                {
                    MixerTrack trk;
                    trk.name = preset.name;
                    trk.chainPreset = preset.name;
                    trk.chainBlend = preset.blend;
                    trk.effects = chains::slots (preset);
                    file.replaceWithText (ProjectFile::mixerTrackStateToJson (trk), false, false, "\n");
                }
            }

            // 2. Plugin presets -> Generators (.lynxpreset) from synthPresets() and banks::kindsWithBanks()
            {
                const auto synthDir = genpresetui::folderFor (InstrumentKind::synth);
                synthDir.createDirectory();
                for (const auto& [name, settings] : synthPresets())
                {
                    const auto file = synthDir.getChildFile (juce::String::fromUTF8 (genpresets::fileNameFor (name).c_str()) + genpresets::extension);
                    if (! file.existsAsFile())
                    {
                        ChannelDef ch;
                        ch.name = name;
                        ch.instrument = InstrumentKind::synth;
                        ch.synth = settings;
                        file.replaceWithText (juce::String::fromUTF8 (genpresets::toText (name, ch).c_str()), false, false, "\n");
                    }
                }
                for (const auto kind : banks::kindsWithBanks())
                {
                    const auto engineDir = genpresetui::folderFor (kind);
                    for (const auto& p : banks::bankOf (kind))
                    {
                        const auto targetDir = p.category.empty()
                                                   ? engineDir
                                                   : engineDir.getChildFile (juce::String::fromUTF8 (presets::fileNameFor (p.category).c_str()));
                        targetDir.createDirectory();
                        const auto file = targetDir.getChildFile (juce::String::fromUTF8 (genpresets::fileNameFor (p.name).c_str()) + genpresets::extension);
                        if (! file.existsAsFile())
                        {
                            ChannelDef ch;
                            ch.name = p.name;
                            ch.instrument = kind;
                            if (p.apply)
                                p.apply (ch);
                            file.replaceWithText (juce::String::fromUTF8 (genpresets::toText (p.name, ch).c_str()), false, false, "\n");
                        }
                    }
                }
            }

            // 3. Plugin presets -> Effects (.lynxpreset) from presets::kindsWithFactoryPresets()
            {
                const auto fxRoot = pluginpresetui::presetsRoot().getChildFile ("Effects");
                for (const auto kind : presets::kindsWithFactoryPresets())
                {
                    const auto engineDir = fxRoot.getChildFile (juce::String::fromUTF8 (presets::fileNameFor (effectInfo (kind).name).c_str()));
                    for (const auto& p : presets::factory (kind))
                    {
                        const auto targetDir = p.folder.empty()
                                                   ? engineDir
                                                   : engineDir.getChildFile (juce::String::fromUTF8 (presets::fileNameFor (p.folder).c_str()));
                        targetDir.createDirectory();
                        const auto file = targetDir.getChildFile (juce::String::fromUTF8 (presets::fileNameFor (p.name).c_str()) + ".lynxpreset");
                        if (! file.existsAsFile())
                        {
                            const auto params = presets::apply (kind, p);
                            const auto* st = p.state.empty() ? nullptr : &p.state;
                            file.replaceWithText (juce::String::fromUTF8 (presets::toText (kind, p.name, params, st).c_str()), false, false, "\n");
                        }
                    }
                }
            }

            // 4. Speech presets (.speech)
            {
                struct SpeechSeed { const char* file; int personality; int pitch; int rate; speech::Voicing voicing; speech::Style style; const char* text; };
                static const SpeechSeed seeds[] = {
                    { "Countdown 4-3-2-1.speech", 11, 65, 130, speech::Voicing::normal, speech::Style::monotone, "four three two one" },
                    { "Drop The Bass.speech", 11, 58, 125, speech::Voicing::normal, speech::Style::monotone, "drop the bass" },
                    { "Vibez Mixx Tag.speech", 1, 140, 145, speech::Voicing::breathy, speech::Style::natural, "mixx" },
                    { "Let's Go.speech", 0, 110, 160, speech::Voicing::normal, speech::Style::natural, "let's go" },
                    { "Hands Up.speech", 2, 130, 140, speech::Voicing::normal, speech::Style::natural, "hands up" },
                    { "Turn It Up.speech", 11, 72, 138, speech::Voicing::normal, speech::Style::monotone, "turn it up" },
                    { "Robot System Online.speech", 12, 82, 135, speech::Voicing::normal, speech::Style::monotone, "system online" },
                    { "Robot Future Sound.speech", 12, 92, 130, speech::Voicing::normal, speech::Style::monotone, "future sound" },
                    { "Whisper Midnight.speech", 1, 155, 115, speech::Voicing::whispered, speech::Style::monotone, "midnight" },
                    { "Whisper Run It Back.speech", 1, 160, 135, speech::Voicing::whispered, speech::Style::natural, "run it back" },
                    { "Choir Aah Harmony.speech", 19, 220, 90, speech::Voicing::breathy, speech::Style::sing, "aah(0) aah(4) aah(7) aah(12)" },
                    { "Vocoder Melody.speech", 12, 130, 110, speech::Voicing::normal, speech::Style::sing, "feel(0) the(3) beat(7) now(5)" },
                    { "Check One Two.speech", 0, 105, 142, speech::Voicing::normal, speech::Style::natural, "check one two" },
                    { "Welcome To The Studio.speech", 6, 98, 132, speech::Voicing::normal, speech::Style::natural, "welcome to the studio" },
                    { "Acid House.speech", 11, 65, 128, speech::Voicing::normal, speech::Style::monotone, "acid house" },
                    { "We Back.speech", 0, 95, 150, speech::Voicing::normal, speech::Style::natural, "we back" },
                };
                const auto speechDir = speechui::userSpeechFolder();
                for (const auto& s : seeds)
                {
                    const auto file = speechDir.getChildFile (s.file);
                    if (! file.existsAsFile())
                    {
                        speech::Settings st;
                        st.personality = s.personality;
                        st.pitch = s.pitch;
                        st.rate = s.rate;
                        st.voicing = s.voicing;
                        st.style = s.style;
                        st.text = s.text;
                        file.replaceWithText (juce::String::fromUTF8 (speech::write (st).c_str()), false, false, "\r\n");
                    }
                }
            }

            stamp.replaceWithText ("v1\n");
        }
    }

    add (tr ("Plugin presets"), pluginpresetui::presetsRoot(), RootKind::pluginPresets);
    // mixx's Browser folder "Mixer presets" (REA round 167q, FUN_009db5b0: mixx's own, the user's and mixx's installation, one root)
    addMerged (tr ("Mixer presets"), mixerpresets::folders(), RootKind::flPresets);
    addMerged (tr ("Scores"), { userPresets ("Scores"), data.getChildFile ("Patches").getChildFile ("Scores") }, RootKind::flMidi);
    audioclipboard::folder().createDirectory(); // (Tools › Clipboard saves there; round 181b)
    if (audioclipboard::folder().getNumberOfChildFiles (juce::File::findFiles) > 0)
        add (tr ("Clipboard files"), audioclipboard::folder(), RootKind::clipboardFiles);
    add (tr ("Music"), juce::File::getSpecialLocation (juce::File::userMusicDirectory), RootKind::music);
    add (tr ("Documents"), juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), RootKind::documents);
    add (tr ("Desktop"), juce::File::getSpecialLocation (juce::File::userDesktopDirectory), RootKind::desktop);
    add (tr ("Downloads"), juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads"), RootKind::downloads);

    for (const auto& line : juce::StringArray::fromLines (userFoldersFile().loadFileAsString()))
        if (line.trim().isNotEmpty())
            add (juce::File (line.trim()).getFileName(), juce::File (line.trim()), RootKind::user);

    if (! viewLoaded)
        loadView();
    bool migrated = false; // (round 178a: the old "FL MIDI" / "Mixer presets (FL)" roots' hidden state)
    for (const auto& [rootPath, folders] : rootAlso)
        migrated = browserview::migrateMergedRoot (view, rootPath.toStdString(), toPaths (folders)) || migrated;
    if (migrated && viewFromFile)
        saveView();
    for (int i = 0; i < allRoots.size(); ++i)
        if (view.shows (allRoots[i].getFullPathName().toStdString()))
        {
            roots.add (allRoots[i]);
            rootNames.add (allRootNames[i]);
        }
    refreshViewButton();
    refreshFoldersPanel();

    loadCollections();

    rebuildTree();
}

void BrowserComponent::rebuildTree()
{
    std::vector<std::unique_ptr<FileTree::Node>> top;
    if (tab == starredTab)
    {
        // VIBEZ tab: Likes (your synced vibez likes/purchases) + Genres (live vibez.audio discovery)
        const bool signedIn = vibezapi::loadSession().signedIn;
        const auto vRoot = vibezlikes::rootFolder();
        vRoot.createDirectory();
        if (signedIn)
        {
            auto likesFolder = FileTree::makeFolder (vRoot, tr ("Likes"), juce::Colour (0xfff43f5e));
            likesFolder->loaded = true;
            for (const char* sub : { "All", "Tracks", "Playlists", "Albums", "EPs", "Collections", "Packs", "Kits", "Purchased" })
            {
                const auto dir = vRoot.getChildFile (sub);
                dir.createDirectory();
                auto child = FileTree::makeFolder (dir, tr (sub), theme::colour::vibezAqua);
                child->parent = likesFolder.get();
                child->depth = 1;
                likesFolder->children.push_back (std::move (child));
            }
            top.push_back (std::move (likesFolder));
        }
        else
        {
            vibezlikes::clearAccountCacheIfPresent();
        }

        const auto gRoot = vibezlikes::genresRootFolder();
        auto genresFolder = FileTree::makeFolder (gRoot, tr ("Genres"), juce::Colour (0xffa855f7));
        genresFolder->loaded = true;
        for (const auto& gs : vibezlikes::genreSpecs())
        {
            const auto dir = gRoot.getChildFile (gs.name);
            dir.createDirectory();
            auto child = FileTree::makeFolder (dir, tr (gs.name), juce::Colour (gs.colour));
            child->parent = genresFolder.get();
            child->depth = 1;
            genresFolder->children.push_back (std::move (child));
        }
        top.push_back (std::move (genresFolder));

        tree->setTopLevel (std::move (top));
        treeView->setViewPosition (0, 0);
        if (coverShelf != nullptr)
            coverShelf->rebuildVibezPage (false);
        return;
    }
    if (tab == projectTab)
        top.push_back (FileTree::makeProject (true));
    if (tab == allTab)
    {
        // Local Likes / Favourites folder(s) inside LIBRARY
        const auto& store = collectionStore();
        const auto gens = quickpick::generatorEntries (engine);
        const auto fxs = quickpick::effectEntries (engine);
        auto makeFavPluginNode = [this, &gens, &fxs] (const std::string& key) -> std::unique_ptr<FileTree::Node> {
            auto safe = juce::Component::SafePointer<BrowserComponent> (this);
            for (const auto& e : gens)
                if (e.key == key)
                {
                    auto n = std::make_unique<FileTree::Node>();
                    n->kind = FileTree::Kind::plugin;
                    n->pluginKey = key;
                    n->label = quickpick::shownName (engine, e.key, e.label);
                    n->original = e.label;
                    n->detail = e.detail;
                    n->icon = e.folder == 3 ? Icon::plugin : Icon::keyboard;
                    n->generator = e.make;
                    n->activate = [safe, make = e.make] {
                        if (auto c = make(); c && safe != nullptr && safe->onAddInstrument)
                            safe->onAddInstrument (std::move (*c));
                    };
                    return n;
                }
            for (const auto& e : fxs)
                if (e.key == key)
                {
                    auto n = std::make_unique<FileTree::Node>();
                    n->kind = FileTree::Kind::plugin;
                    n->pluginKey = key;
                    n->label = quickpick::shownName (engine, e.key, e.label);
                    n->original = e.label;
                    n->detail = e.detail;
                    n->icon = e.folder == 3 ? Icon::plugin : Icon::mixer;
                    n->effect = e.make;
                    n->activate = [safe, make = e.make] {
                        if (auto fx = make(); fx && safe != nullptr && safe->onAddEffect)
                            safe->onAddEffect (std::move (*fx));
                    };
                    return n;
                }
            return nullptr;
        };
        const auto itemsOf = [this, &store, &makeFavPluginNode] (int collection) {
            std::vector<std::unique_ptr<FileTree::Node>> out;
            juce::Array<juce::File> folders, files;
            std::vector<std::unique_ptr<FileTree::Node>> plugins;
            std::set<std::string> seenPlugins;
            for (const auto& item : store.itemsOf (collection))
            {
                if (collections::isPluginItem (item))
                {
                    const auto key = collections::pluginKeyOf (item);
                    if (seenPlugins.insert (key).second)
                        if (auto n = makeFavPluginNode (key))
                            plugins.push_back (std::move (n));
                    continue;
                }
                if (const juce::File f (juce::String::fromUTF8 (item.c_str())); f.isDirectory())
                    folders.add (f);
                else if (f.existsAsFile())
                    files.add (f);
            }
            // Include plugins starred via PluginHost (Plugin Manager, QuickPick, Plugin Picker) in Favourites (collection 0)
            if (collection == 0)
            {
                for (const auto& key : engine.getPluginHost().favourites())
                    if (seenPlugins.insert (key).second)
                        if (auto n = makeFavPluginNode (key))
                            plugins.push_back (std::move (n));
            }
            const auto byName = [] (const juce::File& a, const juce::File& b) { return a.getFileName().compareNatural (b.getFileName()) < 0; };
            std::sort (folders.begin(), folders.end(), byName);
            std::sort (files.begin(), files.end(), byName);
            std::sort (plugins.begin(), plugins.end(), [] (const auto& a, const auto& b) { return a->label.compareNatural (b->label) < 0; });
            for (const auto& f : folders)
                out.push_back (FileTree::makeFolder (f, f.getFileName(), collectionColour (collection)));

            if (collection == 0 && favAutoFilterState() && (! files.isEmpty() || ! plugins.empty()))
            {
                // Auto-sort favourited sounds into clean drum/instrument folders (808s, Kicks, Claps, Snares, Hi-Hats, Open Hats, Percs, FX, Vocals, Loops, Sounds) + Plugins
                struct SoundCatDef { const char* name; juce::uint32 col; };
                static constexpr SoundCatDef kCats[] = {
                    { "808s",      0xffef4444 },
                    { "Kicks",     0xfff97316 },
                    { "Claps",     0xfff59e0b },
                    { "Snares",    0xffeab308 },
                    { "Hi-Hats",   0xff22c55e },
                    { "Open Hats", 0xff10b981 },
                    { "Cymbals",   0xff14b8a6 },
                    { "Percs",     0xff06b6d4 },
                    { "FX",        0xff3b82f6 },
                    { "Vocals",    0xff8b5cf6 },
                    { "Loops",     0xffa855f7 },
                    { "Sounds",    0xff64748b },
                };
                auto classifySoundByDsp = [this] (const juce::File& f) -> int {
                    static std::mutex cacheMu;
                    static std::unordered_map<std::string, std::pair<juce::int64, int>> dspCache;
                    static bool cacheLoaded = false;
                    const auto cacheFile = PluginHost::settingsFolder().getChildFile ("sound-categories-v2.json");
                    {
                        std::lock_guard<std::mutex> lk (cacheMu);
                        if (! cacheLoaded)
                        {
                            cacheLoaded = true;
                            if (const auto parsed = juce::JSON::parse (cacheFile); auto* obj = parsed.getDynamicObject())
                                for (const auto& kv : obj->getProperties())
                                    if (auto* entry = kv.value.getDynamicObject())
                                        dspCache[kv.name.toString().toStdString()] = {
                                            (juce::int64) entry->getProperty ("m"),
                                            (int) entry->getProperty ("c")
                                        };
                        }
                        const auto key = f.getFullPathName().toStdString();
                        const auto mtime = f.getLastModificationTime().toMilliseconds();
                        if (auto it = dspCache.find (key); it != dspCache.end() && it->second.first == mtime)
                            return it->second.second;
                    }

                    int result = 11; // Sounds fallback (only classify when high confidence!)
                    const auto data = engine.getSampleLibrary().load (f.getFullPathName());
                    if (data != nullptr && data->frames() > 64 && data->sampleRate > 8000.0)
                    {
                        const double sr = data->sampleRate;
                        const int totalFrames = data->frames();
                        const int maxFrames = juce::jmin (totalFrames, (int) (sr * 6.0));
                        const float* L = data->left.data();
                        const float* R = data->right.size() == data->left.size() ? data->right.data() : L;

                        float peak = 0.0f;
                        int peakFrame = 0;
                        for (int i = 0; i < maxFrames; ++i)
                        {
                            const float s = 0.5f * (L[i] + R[i]);
                            const float a = std::abs (s);
                            if (a > peak) { peak = a; peakFrame = i; }
                        }
                        if (peak > 1.0e-5f)
                        {
                            const float startThresh = peak * 0.015f;
                            const float endThresh = peak * 0.02f;
                            int firstActive = 0, lastActive = peakFrame;
                            for (int i = 0; i < maxFrames; ++i)
                                if (std::abs (0.5f * (L[i] + R[i])) >= startThresh) { firstActive = i; break; }
                            for (int i = maxFrames - 1; i >= firstActive; --i)
                                if (std::abs (0.5f * (L[i] + R[i])) >= endThresh) { lastActive = i; break; }

                            const double effDur = (double) (lastActive - firstActive + 1) / sr;
                            const double fullDur = (double) totalFrames / sr;
                            const double attackSec = (double) juce::jmax (0, peakFrame - firstActive) / sr;

                            const double a120  = 1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi * 120.0  / sr);
                            const double a400  = 1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi * 400.0  / sr);
                            const double a3500 = 1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi * 3500.0 / sr);
                            double lp120a = 0.0, lp120b = 0.0;
                            double lp400a = 0.0, lp400b = 0.0;
                            double lp3500a = 0.0, lp3500b = 0.0;
                            double eSub = 0.0, eLowMid = 0.0, eMid = 0.0, eHigh = 0.0;
                            double earlyE = 0.0, sustainE = 0.0;
                            int earlyN = 0, sustainN = 0;
                            int zeroCrossings = 0;
                            float prevS = 0.0f;

                            const int earlyEnd = juce::jmin (lastActive + 1, firstActive + (int) (sr * 0.10));
                            const int susStart = juce::jmin (lastActive + 1, firstActive + (int) (sr * 0.16));
                            const int susEnd   = juce::jmin (lastActive + 1, firstActive + (int) (sr * 0.65));

                            int onsetCount = 0;
                            const int winN = juce::jmax (1, (int) (sr * 0.10));
                            double prevWinRms = 0.0;
                            double curWinSum = 0.0;
                            int curWinCount = 0;

                            for (int i = firstActive; i <= lastActive; ++i)
                            {
                                const float s = 0.5f * (L[i] + R[i]);
                                if (i > firstActive && ((s >= 0.0f && prevS < 0.0f) || (s < 0.0f && prevS >= 0.0f)))
                                    ++zeroCrossings;
                                prevS = s;

                                const double d = (double) s;
                                lp120a  += a120  * (d - lp120a);
                                lp120b  += a120  * (lp120a - lp120b);
                                lp400a  += a400  * (d - lp400a);
                                lp400b  += a400  * (lp400a - lp400b);
                                lp3500a += a3500 * (d - lp3500a);
                                lp3500b += a3500 * (lp3500a - lp3500b);

                                const double bSub    = lp120b;
                                const double bLowMid = lp400b - lp120b;
                                const double bMid    = lp3500b - lp400b;
                                const double bHigh   = d - lp3500b;
                                eSub    += bSub * bSub;
                                eLowMid += bLowMid * bLowMid;
                                eMid    += bMid * bMid;
                                eHigh   += bHigh * bHigh;

                                if (i < earlyEnd) { earlyE += d * d; ++earlyN; }
                                if (i >= susStart && i < susEnd) { sustainE += d * d; ++sustainN; }

                                curWinSum += d * d;
                                if (++curWinCount >= winN)
                                {
                                    const double rms = std::sqrt (curWinSum / (double) curWinCount);
                                    if (rms > peak * 0.14 && rms > prevWinRms * 1.65)
                                        ++onsetCount;
                                    prevWinRms = rms;
                                    curWinSum = 0.0;
                                    curWinCount = 0;
                                }
                            }

                            const double totalE = eSub + eLowMid + eMid + eHigh + 1.0e-12;
                            const double subFrac    = eSub / totalE;
                            const double lowMidFrac = eLowMid / totalE;
                            const double midFrac    = eMid / totalE;
                            const double highFrac   = eHigh / totalE;
                            const double zcr        = (double) zeroCrossings / (double) juce::jmax (1, lastActive - firstActive);
                            const double earlyRms   = earlyN > 0 ? std::sqrt (earlyE / (double) earlyN) : 0.0;
                            const double susRms     = sustainN > 0 ? std::sqrt (sustainE / (double) sustainN) : 0.0;
                            const double susRatio   = earlyRms > 1.0e-6 ? (susRms / earlyRms) : 0.0;

                            // High-confidence acoustic rules only; ambiguous/melodic sounds stay in "Sounds"
                            if (fullDur >= 4.0 && (onsetCount >= 6 || data->acidBeats >= 4.0f))
                                result = 10; // Loops
                            else if ((subFrac >= 0.56 || (subFrac >= 0.36 && subFrac + lowMidFrac >= 0.76))
                                     && highFrac < 0.12 && attackSec < 0.08 && effDur >= 0.42 && effDur <= 4.5 && susRatio >= 0.15 && onsetCount <= 1)
                                result = 0; // 808s
                            else if (subFrac >= 0.35 && subFrac + lowMidFrac >= 0.70
                                     && highFrac < 0.18 && attackSec < 0.04 && effDur < 0.36 && susRatio < 0.12 && onsetCount <= 1)
                                result = 1; // Kicks
                            else if (highFrac >= 0.58 && subFrac < 0.04 && lowMidFrac < 0.08 && attackSec < 0.03)
                            {
                                if (effDur < 0.18)       result = 4; // Hi-Hats
                                else if (effDur < 1.05)  result = 5; // Open Hats
                                else if (effDur <= 5.0)  result = 6; // Cymbals
                            }
                            else if (attackSec < 0.035 && effDur >= 0.06 && effDur < 0.55
                                     && highFrac >= 0.25 && midFrac >= 0.30 && subFrac < 0.08 && zcr >= 0.10 && onsetCount <= 1)
                            {
                                if (lowMidFrac < 0.08 && subFrac < 0.02)
                                    result = 2; // Claps
                                else if (lowMidFrac >= 0.12)
                                    result = 3; // Snares
                            }
                        }
                    }

                    {
                        std::lock_guard<std::mutex> lk (cacheMu);
                        const auto key = f.getFullPathName().toStdString();
                        const auto mtime = f.getLastModificationTime().toMilliseconds();
                        dspCache[key] = { mtime, result };
                        auto* rootObj = new juce::DynamicObject();
                        for (const auto& [k, v] : dspCache)
                        {
                            auto* e = new juce::DynamicObject();
                            e->setProperty ("m", v.first);
                            e->setProperty ("c", v.second);
                            rootObj->setProperty (juce::Identifier (juce::String::fromUTF8 (k.c_str())), juce::var (e));
                        }
                        cacheFile.getParentDirectory().createDirectory();
                        cacheFile.replaceWithText (juce::JSON::toString (juce::var (rootObj), true));
                    }
                    return result;
                };

                auto classifySound = [&classifySoundByDsp] (const juce::File& f) -> int {
                    const auto name = f.getFileNameWithoutExtension().toLowerCase();
                    const auto parent = f.getParentDirectory().getFileName().toLowerCase();
                    const auto grandParent = f.getParentDirectory().getParentDirectory().getFileName().toLowerCase();
                    const auto text = " " + name.replaceCharacters ("_-[]().", "       ") + " ";
                    const auto ptext = " " + parent.replaceCharacters ("_-[]().", "       ") + " "
                                     + grandParent.replaceCharacters ("_-[]().", "       ") + " ";
                    auto has = [&] (std::initializer_list<const char*> words) {
                        for (const char* w : words)
                            if (text.contains (w) || ptext.contains (w))
                                return true;
                        return false;
                    };
                    auto hasInName = [&] (std::initializer_list<const char*> words) {
                        for (const char* w : words)
                            if (text.contains (w))
                                return true;
                        return false;
                    };
                    if (has ({ "808", "sub bass", "subbass", "reese", "spinz", "zay" })) return 0; // 808s
                    if (has ({ "open hat", "openhat", "op hat", "ophat", "ohat", " oh " })) return 5; // Open Hats
                    if (has ({ "hi hat", "hihat", "closed hat", " hh ", " ch ", "hat" })) return 4; // Hi-Hats
                    if (has ({ "kick", " kck ", " bd " })) return 1; // Kicks
                    if (has ({ "clap", " clp " })) return 2; // Claps
                    if (has ({ "snare", " snr ", "rimshot" })) return 3; // Snares
                    if (has ({ "crash", "cymbal", "ride", "china" })) return 6; // Cymbals
                    if (has ({ "perc", "shaker", "tamb", "bongo", "conga", "tom", "cowbell", "triangle", "bell", "snap", "rim", "wood", "clave", "zap", "laser" })) return 7; // Percs
                    if (has ({ " fx ", "riser", "sweep", "impact", "downlifter", "uplifter", "transition", "whoosh", "woosh", "siren", "producer tag", " tag ", "foley", "vinyl" })) return 8; // FX
                    if (has ({ "vox", "vocal", "chant", "acapella", "adlib", "choir" })) return 9; // Vocals
                    if (hasInName ({ "loop", "melody", "bpm", "guitar", "piano", "synth", "pad", "arp", "chord", "keys", "flute", "strings", "brass", "sample" })
                        || has ({ "loops", "melodies", "samples" })) return 10; // Loops
                    // Fallback: analyze the actual audio waveform (frequency bands, duration, sustain, ZCR, onsets)
                    if (SampleLibrary::isSampleFile (f))
                        return classifySoundByDsp (f);
                    return 11; // Sounds
                };
                std::vector<std::vector<juce::File>> buckets (std::size (kCats));
                for (const auto& f : files)
                    buckets[(std::size_t) classifySound (f)].push_back (f);
                for (std::size_t i = 0; i < std::size (kCats); ++i)
                {
                    if (buckets[i].empty())
                        continue;
                    auto cat = std::make_unique<FileTree::Node>();
                    cat->kind = FileTree::Kind::category;
                    cat->folder = cat->loaded = true;
                    cat->label = tr (kCats[i].name);
                    cat->detail = juce::String ((int) buckets[i].size());
                    cat->colour = juce::Colour (kCats[i].col);
                    cat->icon = Icon::folder;
                    for (const auto& f : buckets[i])
                    {
                        auto n = std::make_unique<FileTree::Node>();
                        n->file = f;
                        cat->children.push_back (std::move (n));
                    }
                    out.push_back (std::move (cat));
                }
                if (! plugins.empty())
                {
                    std::vector<std::unique_ptr<FileTree::Node>> genPlugins, fxPlugins;
                    for (auto& n : plugins)
                    {
                        if (n->generator != nullptr)
                            genPlugins.push_back (std::move (n));
                        else
                            fxPlugins.push_back (std::move (n));
                    }
                    if (! genPlugins.empty())
                    {
                        auto gCat = std::make_unique<FileTree::Node>();
                        gCat->kind = FileTree::Kind::category;
                        gCat->folder = gCat->loaded = true;
                        gCat->label = tr ("Generators");
                        gCat->detail = juce::String ((int) genPlugins.size());
                        gCat->colour = juce::Colour (0xfff59e0b);
                        gCat->icon = Icon::keyboard;
                        gCat->children = std::move (genPlugins);
                        out.push_back (std::move (gCat));
                    }
                    if (! fxPlugins.empty())
                    {
                        auto eCat = std::make_unique<FileTree::Node>();
                        eCat->kind = FileTree::Kind::category;
                        eCat->folder = eCat->loaded = true;
                        eCat->label = tr ("Effects");
                        eCat->detail = juce::String ((int) fxPlugins.size());
                        eCat->colour = juce::Colour (0xff38bdf8);
                        eCat->icon = Icon::mixer;
                        eCat->children = std::move (fxPlugins);
                        out.push_back (std::move (eCat));
                    }
                }
            }
            else
            {
                for (const auto& f : files)
                {
                    auto n = std::make_unique<FileTree::Node>();
                    n->file = f;
                    out.push_back (std::move (n));
                }
                std::stable_sort (plugins.begin(), plugins.end(), [] (const auto& a, const auto& b) {
                    return (a->generator != nullptr) && (b->generator == nullptr);
                });
                for (auto& n : plugins)
                    out.push_back (std::move (n));
            }
            return out;
        };
        for (const auto c : store.shown())
        {
            auto items = itemsOf (c);
            auto heading = FileTree::makeCollection (c, (int) items.size(), closedCollections.count (c) == 0);
            if (c == 0 && ! store.hasOwnName (0))
                heading->label = tr ("Favourites");
            heading->children = std::move (items);
            top.push_back (std::move (heading));
        }
    }


    // mixx's Plugin database, under the project (round 142); always while hot-swap is on (round 190ce: it is what the
    // linked device is replaced from, also when the user's view leaves it out)
    if (tab == allTab && (view.shows (browserview::pluginsRootId) || swapSession.active()))
    {
        browserStartupMark ("  browser: roots (FL folders, user folders, view, collections)");
        top.push_back (FileTree::makePluginDatabase (*this, openPluginFolders));
        browserStartupMark ("  browser: the Plugin database tree");
    }
    if (tab == allTab)
        for (int i = 0; i < allRoots.size(); ++i)
        {
            if (! roots.contains (allRoots[i]))
                continue; // hidden from this Browser (round 163)
            if (const auto merged = withMerged ({ allRoots[i] });
                std::all_of (merged.begin(), merged.end(), [this] (const juce::File& f) { return filterHides (f); }))
                continue; // nothing in it is listed under the content filter (round 164)
            // the FL folders keep their colour by position; the user's own folders share one
            auto colour = rootColour (i < 9 ? i : 99);
            auto n = FileTree::makeFolder (allRoots[i], allRootNames[i], colour);
            n->also = mergedInto (allRoots[i]);
            if (allRootKinds[(std::size_t) i] == browserview::RootKind::flMidi)
                n->icon = Icon::note; // (mixx's Scores folder has a note)
            top.push_back (std::move (n));
        }

    const auto prevLoc = coverShelf != nullptr ? coverShelf->captureLocation() : CoverShelf::SavedLocation {};
    const auto prevScrollY = treeView->getViewPositionY();
    // Clear raw FileTree::Node* pointers in CoverShelf BEFORE setTopLevel destroys the old tree,
    // so switching Library -> vibez -> Library can never dereference a freed Node*.
    if (coverShelf != nullptr)
        coverShelf->clearTreePointers();
    tree->setTopLevel (std::move (top));
    treeView->setViewPosition (0, prevScrollY);
    if (coverShelf != nullptr)
        coverShelf->restoreAfterTreeRebuild (prevLoc);
}

void BrowserComponent::setTab (int newTab)
{
    newTab = juce::jlimit (0, tabCount - 1, newTab);
    if (newTab == tab)
        return;
    tab = newTab;
    searchBox.setTextToShowWhenEmpty (tab == starredTab  ? tr ("Search vibez")
                                    : tab == projectTab  ? tr ("Search Project")
                                                         : tr ("Search Library"),
                                      theme::colour::textDisabled);
    rebuildTree();
    if (coverShelf != nullptr)
        coverShelf->resetToTreeRoot();
    tabs->repaint();
    resized();
    if (searchBox.getText().isNotEmpty())
        runSearch();
}

void BrowserComponent::setProjectFile (const juce::File& file)
{
    if (file == projectFile)
        return;
    projectFile = file;
    rebuildTree(); // the "Project folder" entry follows the project
}

void BrowserComponent::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (source == &searcher->statusChanged)
    {
        indexStatusChanged();
        return;
    }
    if (source == &similar->statusChanged)
    {
        similarStatusChanged();
        return;
    }
    if (source == &searcher->indexChanged)
    {
        applyFilterToTree();
        // the background check found changed folders: the results shown are searched again, in place
        const bool showingSearch = resultsView->isVisible() || (coverShelf != nullptr && coverShelf->isSearching());
        if (showingSearch && tab != projectTab && searchBox.getText().trim().isNotEmpty())
            runSearch (true);
        return;
    }

    // round 190ce: the device the Browser is linked to was deleted (or the project replaced): the link ends
    if (swapSession.active())
    {
        if (! swapSession.stillValid (engine.getSong()))
            endHotSwap();
        else
            swapBar->repaint();
    }
    // the project changed: its sections are listed again a moment later (not on every knob step)
    projectDirty = true;
    if (! isTimerRunning())
        startTimer (300);
}

void BrowserComponent::addUserFolder()
{
    chooser = mixx::ui::makeFileChooser (tr ("Add a folder to the Browser"), juce::File::getSpecialLocation (juce::File::userMusicDirectory));
    mixx::ui::launchChooser (chooser, juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc) {
        const auto folder = fc.getResult();
        if (! folder.isDirectory())
            return;

        auto lines = juce::StringArray::fromLines (userFoldersFile().loadFileAsString());
        lines.removeEmptyStrings();
        lines.addIfNotAlreadyThere (folder.getFullPathName());
        userFoldersFile().replaceWithText (lines.joinIntoString ("\n"));
        setTab (allTab);
        rebuildRoots();
    });
}

void BrowserComponent::removeUserFolder (const juce::File& folder)
{
    auto lines = juce::StringArray::fromLines (userFoldersFile().loadFileAsString());
    lines.removeEmptyStrings();
    for (int i = lines.size(); --i >= 0;)
        if (juce::File (lines[i].trim()) == folder)
            lines.remove (i);
    userFoldersFile().replaceWithText (lines.joinIntoString ("\n"));
    if (view.hidden.erase (folder.getFullPathName().toStdString()) > 0) // (a hidden mark of a folder no longer listed)
        saveView();
    rebuildRoots();
}

void BrowserComponent::setOpenVibezCreateHandler (std::function<void()> fn)
{
    vibezCreateHandler() = std::move (fn);
}

void BrowserComponent::setOpenVibezSignInHandler (std::function<void()> fn)
{
    vibezSignInHandler() = std::move (fn);
}

void BrowserComponent::attachHeaderTrailing (BrowserComponent* browser, juce::Component* comp)
{
    if (browser == nullptr || comp == nullptr)
        return;
    browserHeaderTrailing()[browser] = comp;
    browser->addAndMakeVisible (*comp);
    browser->resized();
}

BrowserComponent::~BrowserComponent()
{
    browserHeaderTrailing().erase (this);
    browserLogoRects().erase (this);
    std::erase (liveBrowsers(), this);
    engine.removeChangeListener (this);
    searcher->statusChanged.removeChangeListener (this);
    searcher->indexChanged.removeChangeListener (this);
    searcher->service->cancelSearch();
    similar->statusChanged.removeChangeListener (this);
    if (similarId != 0)
        similar->service->cancel();
    focusWatcher.reset();
    engine.previewFile ({});
}

void BrowserComponent::waitForListing (int)
{
    // the tree lists folders synchronously when they open
}

void BrowserComponent::syncCoverShelfFromFolder (const juce::File&)
{
    if (coverShelf != nullptr)
        coverShelf->refresh();
}

void BrowserComponent::resized()
{
    auto area = getLocalBounds().reduced (4);
    if (swapBar->isVisible()) // round 190ce: the hot-swap bar over the tabs
    {
        swapBar->setBounds (area.removeFromTop (HotSwapBar::height));
        area.removeFromTop (3);
    }

    const bool horizontal = getWidth() > getHeight() + 80;
    if (horizontal)
    {
        auto topBar = area.removeFromTop (28);
        const bool searching = searchBox.getText().trim().isNotEmpty() || similarTo != juce::File();

        // Far left: mixx logo
        browserLogoRects()[this] = topBar.removeFromLeft (62).reduced (2, 1);
        topBar.removeFromLeft (6);

        // Far right: attached avatar label (vibezStrip)
        if (auto it = browserHeaderTrailing().find (this); it != browserHeaderTrailing().end() && it->second != nullptr)
        {
            if (topBar.getWidth() >= 520)
            {
                it->second->setVisible (true);
                it->second->setBounds (topBar.removeFromRight (210));
                topBar.removeFromRight (8);
            }
            else
            {
                it->second->setVisible (false);
            }
        }

        // Left to right: [mixx]  < > Refresh  -  Library | vibez | Project  -  Search  -  [Sample Preview]  [@avatar]
        shelfBackButton.setVisible (! searching);
        shelfFwdButton.setVisible (! searching);
        if (! searching)
        {
            if (coverShelf != nullptr)
            {
                shelfBackButton.setEnabled (coverShelf->canGoBack());
                shelfFwdButton.setEnabled (coverShelf->canGoForward());
            }
            shelfBackButton.setBounds (topBar.removeFromLeft (26).reduced (0, 3));
            topBar.removeFromLeft (3);
            shelfFwdButton.setBounds (topBar.removeFromLeft (26).reduced (0, 3));
            topBar.removeFromLeft (3);
        }

        // Right beside >: crisp Material Refresh button
        shelfRefreshButton.setVisible (true);
        shelfRefreshButton.setBounds (topBar.removeFromLeft (26).reduced (0, 3));
        topBar.removeFromLeft (8);

        tabs->setBounds (topBar.removeFromLeft (200).reduced (0, 2));
        topBar.removeFromLeft (8);

        viewButton.setVisible (false);
        searchBox.setBounds (topBar.removeFromLeft (juce::jmin (170, topBar.getWidth() / 4)).reduced (0, 2));
        topBar.removeFromLeft (8);

        // Remaining right side of top bar: inline sample preview strip
        statusArea = {};
        details->setVisible (false);
        strip->setBounds (topBar);
        area.removeFromTop (4);

        // Horizontal browser always renders both folders and search results inside CoverShelf's adaptive grid (1x1..4x4)
        treeView->setVisible (false);
        resultsView->setVisible (false);
        coverView->setVisible (true);
        coverView->setScrollBarsShown (false, true);
        coverView->setBounds (area);
        coverShelf->updateLayout();
        return;
    }

    shelfBackButton.setVisible (false);
    shelfFwdButton.setVisible (false);
    shelfRefreshButton.setVisible (false);
    treeView->setVisible (true);
    if (coverView != nullptr)
        coverView->setVisible (false);
    tabs->setBounds (area.removeFromTop (26));
    area.removeFromTop (4);
    {
        auto row = area.removeFromTop (24);
        viewButton.setVisible (false);
        searchBox.setBounds (row);
    }
    // indexing progress / what the search found (round 162)
    statusArea = statusLine.isNotEmpty() ? area.removeFromTop (16).withTrimmedLeft (2) : juce::Rectangle<int>();
    area.removeFromTop (4);
    strip->setBounds (getLocalBounds().removeFromBottom (juce::jmin (64, getHeight() / 4)));
    area.setBottom (strip->getY() - 2);
    // mixx's details box (date, size / version, folder) just above the preview strip, while something is selected
    details->setVisible (details->hasFile() && area.getHeight() > 120);
    if (details->isVisible())
        details->setBounds (area.removeFromBottom (DetailsBox::preferredHeight).withX (0).withWidth (getWidth()));
    treeView->setBounds (area);
    resultsView->setBounds (area);

    for (auto* list : { tree.get(), results.get() })
    {
        list->setSize (area.getWidth() - 10, list->getHeight());
        list->updateSize();
    }
}

void BrowserComponent::refreshPreviewVolume()
{
    previewVolume.setValue (engine.getPreviewVolume(), juce::dontSendNotification);
    const auto text = tr ("Sample preview volume: {0}", { ui::utilityVolumeText (engine.getPreviewVolume()) });
    previewVolume.setTooltip (text);
    ui::setHint (previewVolume, text + "  " + tr ("[LMB] drag  [Wheel] step  [2xLMB] 100%  [RMB] type a value"), true);
}

void BrowserComponent::paint (juce::Graphics& g)
{
    const uitrace::Scope trace ("BrowserComponent paint", true, g.getClipBounds());
    g.fillAll (theme::colour::bg2);
    if (auto it = browserLogoRects().find (this); it != browserLogoRects().end() && ! it->second.isEmpty())
    {
        static const auto mixxLogo = juce::ImageCache::getFromMemory (vibezassets::mixx_png, vibezassets::mixx_pngSize);
        if (mixxLogo.isValid())
            g.drawImageWithin (mixxLogo, it->second.getX(), it->second.getY(), it->second.getWidth(), it->second.getHeight(),
                               juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize);
    }
    if (! statusArea.isEmpty())
    {
        g.setFont (theme::font (theme::type::caption));
        g.setColour (theme::colour::textDisabled);
        g.drawText (statusLine, statusArea, juce::Justification::centredLeft, true);
    }
}

void BrowserComponent::showPreviewForSnapshot (const juce::File& file)
{
    strip->show (file, false);
}

void BrowserComponent::fileSelected (const juce::File& file, bool preview)
{
    if (file.isDirectory())
        syncCoverShelfFromFolder (file);
    preview = previewWanted (preview); // (round 190ce: the automatic preview can be switched off)
    if (details != nullptr && file != juce::File())
    {
        const auto wasVisible = details->hasFile();
        details->show (file);
        if (! wasVisible)
            resized();
    }

    if (preview && file.hasFileExtension ("sf2;sf3;sfz") && file.existsAsFile())
    {
        int bank = 0, program = 0;
        if (firstSoundFontPreset (file.getFullPathName().toStdString(), bank, program))
            previewSoundFontPreset (engine, file.getFullPathName().toStdString(), bank, program);
        return;
    }
    if (! isAudio (file))
        return;

    if (preview && file.existsAsFile())
    {
        engine.previewFile (file);
        previewedFile = file;
        vibezanalytics::recordPreviewPlay (file);
    }

    strip->show (file, preview);
    tree->repaint();
    results->repaint();
}

// mixx's Browser menus (REA round 143b, [EXEC] FL 2026: right-click on a sample, a folder, a plugin): the file's actions
// first, then a "System" section (open the parent folder, locate the file, delete it) and a "Tags" section (Favorite);
// a folder: Expand all / Collapse all, then System (Open). mixx keeps its own "Add folder..." and "Refresh".
// Round 163 (user feedback: "this sort of UI has a ton of wasted space"): no "System" / "Tags" titles any more; the
// rarely used system actions sit in one "File" sub-menu, Starred stays one click away.
void BrowserComponent::addSystemItems (juce::PopupMenu& menu, const juce::File& file)
{
    menu.addSeparator();
    menu.addItem (tr ("Favourite"), true, isStarred (file), [this, file] { setStarred (file, ! isStarred (file)); });
    addCollectionItems (menu, file.getFullPathName().toStdString());
    if ((resultsView->isVisible() || (coverShelf != nullptr && coverShelf->isSearching())) && tab != projectTab) // round 190ce: from a search result to its place in the folders
        menu.addItem (tr ("Show in its folder"), [safe = juce::Component::SafePointer<BrowserComponent> (this), file] {
            if (safe == nullptr)
                return;
            safe->searchBox.setText ({}, false);
            safe->runSearch();
            safe->setTab (allTab);
            if (const auto row = safe->tree->revealFile (file); row >= 0)
                safe->tree->select (row, false);
            else
                safe->showNote (tr ("This file is not in a folder the Browser shows"));
        });
    juce::PopupMenu system;
    system.addItem (tr ("Open parent folder"), [file] { file.getParentDirectory().startAsProcess(); });
    system.addItem (tr ("Locate file"), [file] { file.revealToUser(); });
    system.addItem (tr ("Copy the file path"), [file] { juce::SystemClipboard::copyTextToClipboard (file.getFullPathName()); });
    system.addSeparator();
    system.addItem (tr ("Delete file..."), file.existsAsFile(), false, [this, file] { confirmDeleteFile (file); });
    menu.addSubMenu (tr ("File"), system);
}

void BrowserComponent::showNote (const juce::String& text)
{
    const auto relayout = text.isEmpty() != statusLine.isEmpty();
    statusLine = text;
    if (relayout)
        resized();
    repaint();
    // it goes away by itself (unless something else wrote there meanwhile)
    juce::Timer::callAfterDelay (5000, [safe = juce::Component::SafePointer<BrowserComponent> (this), text] {
        if (safe != nullptr && safe->statusLine == text)
            safe->showNote ({});
    });
}

void BrowserComponent::confirmDeleteFile (const juce::File& file)
{
    juce::Component::SafePointer<BrowserComponent> safe (this);
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, tr ("Delete file"),
                                        tr ("Move \"{0}\" to the recycle bin?", { file.getFileName() }), tr ("Delete"), tr ("Cancel"), nullptr,
                                        juce::ModalCallbackFunction::create ([safe, file] (int result) {
                                            if (result == 0 || safe == nullptr)
                                                return;
                                            if (! file.moveToTrash())
                                                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Delete file"),
                                                                                        tr ("The file could not be deleted."));
                                            safe->rebuildRoots();
                                        }));
}

void BrowserComponent::showFileMenu (const juce::File& file)
{
    juce::PopupMenu menu;
    menu.addSectionHeader (file.getFileName());

    if (isAudio (file))
    {
        if (isVibezFile (file) && ! vibezapi::loadSession().signedIn)
        {
            menu.addItem (tr ("Listen / Preview"), [this, file] { fileSelected (file, true); });
            menu.addItem (tr ("Sign in to vibez to drag, download, or purchase..."), [this] {
                if (auto& fn = vibezSignInHandler())
                    fn();
                else
                    showNote (tr ("Sign in to vibez.audio to drag, download, or purchase tracks."));
            });
            menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
            return;
        }
        if (vibezlikes::isFileLocked (file))
        {
            menu.addItem (tr ("Purchase on vibez..."), [this, file] { showVibezPurchasePrompt (file, this); });
        }
        else
        {
            menu.addItem (tr ("Send to the selected channel"), onLoadIntoChannel != nullptr, false, [this, file] { onLoadIntoChannel (file); });
            menu.addItem (tr ("Open in a new channel"), [this, file] { openFile (file); });
            menu.addSeparator();
            menu.addItem (tr ("Send to the Playlist as an audio clip"), onSendToPlaylist != nullptr, false, [this, file] { onSendToPlaylist (file); });
            menu.addSeparator();
            menu.addItem (tr ("Edit in the audio editor..."), [this, file] { openAudioEditor (engine, file); });
            menu.addItem (tr ("Extract stems..."), [this, file] { openStemExtractor (engine, file); });
            // mixx's Sounds tab menu: "Open/Edit in...", then "Find similar samples" (FL asks mixx Cloud; mixx looks through
            // the Browser's own folders, round 190as)
            if (! file.hasFileExtension ("speech"))
                menu.addItem (tr ("Find similar samples"), [this, file] { findSimilar (file); });
        }
    }
    else if (file.hasFileExtension ("mixx;lynx;dawproject;flp;als;flm") || isProjectZip (file))
        menu.addItem (tr ("Open project"), onOpenProject != nullptr, false, [this, file] { onOpenProject (file); });
    else if (file.hasFileExtension ("mid;midi"))
        menu.addItem (tr ("Open MIDI file"), onOpenProject != nullptr, false, [this, file] { onOpenProject (file); });
    else if (file.hasFileExtension ("fst;gmsynth") || genpresetui::isPresetFile (file))
        menu.addItem (tr ("Open in a new channel"), [this, file] { openFile (file); });
    else if (file.hasFileExtension ("sf2;sf3;sfz"))
    {
        const auto selected = engine.getSelectedChannel();
        const auto& song = engine.getSong();
        const auto selectedIsFont = selected >= 0 && selected < (int) song.channels.size()
                                    && song.channels[(std::size_t) selected].instrument == InstrumentKind::soundfont;
        menu.addItem (tr ("Open in a new channel"), [this, file] { openSoundFontFile (engine, file); });
        menu.addItem (tr ("Send to the selected channel"), selectedIsFont, false, [this, file, selected] { openSoundFontFile (engine, file, selected); });
    }

    addSystemItems (menu, file);
    menu.addItem (tr ("Collapse all folders"), [this] { tree->collapseAll(); });
    juce::PopupMenu browserMenu;
    addViewItems (browserMenu);
    menu.addSubMenu (tr ("Browser"), browserMenu);
    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

void BrowserComponent::showFolderMenu (const juce::File& folder, std::function<void()> expandAll)
{
    // compact (round 163): the folder's name as the only title, its actions, then the Browser's own options
    juce::PopupMenu menu;
    menu.addSectionHeader (folder.getFileName());
    menu.addItem (tr ("Expand all"), expandAll != nullptr, false, [expandAll] { expandAll(); });
    menu.addItem (tr ("Collapse all"), [this] { tree->collapseAll(); });
    menu.addItem (tr ("Favourite"), folder.isDirectory(), isStarred (folder), [this, folder] { setStarred (folder, ! isStarred (folder)); });
    if (folder.isDirectory())
        addCollectionItems (menu, folder.getFullPathName().toStdString());
    menu.addItem (tr ("Open in the file manager"), [folder] { folder.startAsProcess(); });
    menu.addItem (tr ("Copy the file path"), [folder] { juce::SystemClipboard::copyTextToClipboard (folder.getFullPathName()); });
    menu.addSeparator();
    if (const auto id = rootId (folder); id.isNotEmpty() && tab == allTab)
    {
        addHideItem (menu, id, allRootNames[allRoots.indexOf (folder)]);
        if (allRootKinds[(std::size_t) allRoots.indexOf (folder)] == browserview::RootKind::user)
            menu.addItem (tr ("Remove this folder from the Browsers"), [safe = juce::Component::SafePointer<BrowserComponent> (this), folder] {
                if (safe != nullptr)
                    safe->removeUserFolder (folder);
            });
        if (const auto merged = rootAlso.find (folder.getFullPathName()); merged != rootAlso.end())
        {
            // a mixx extra (FL has no exclusion; round 178a): the folders this root merges, each one ticked in or out;
            // the root's own folder stays (Hide... hides the root)
            juce::PopupMenu folders;
            folders.addItem (folder.getFullPathName(), false, true, nullptr);
            for (const auto& f : merged->second)
            {
                const auto path = f.getFullPathName().toStdString();
                folders.addItem (f.getFullPathName(), true, view.excluded.count (path) == 0,
                                 [safe = juce::Component::SafePointer<BrowserComponent> (this), path] {
                                     if (safe == nullptr)
                                         return;
                                     if (safe->view.excluded.erase (path) == 0)
                                         safe->view.excluded.insert (path);
                                     safe->saveView();
                                     safe->rebuildRoots();
                                     safe->searcher->service->refresh (toPaths (safe->withMerged (safe->allRoots)));
                                     if (safe->searchBox.getText().trim().isNotEmpty())
                                         safe->runSearch();
                                 });
            }
            menu.addSubMenu (tr ("Folders"), folders);
        }
    }
    juce::PopupMenu browserMenu;
    addViewItems (browserMenu);
    browserMenu.addSeparator();
    browserMenu.addItem (tr ("Refresh"), [this] { rebuildRoots(); });
    browserMenu.addItem (tr ("Refresh search index"), [this] { refreshSearchIndex (false); });
    menu.addSubMenu (tr ("Browser"), browserMenu);
    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

BrowserComponent::FileTree& BrowserComponent::activeList() const
{
    return resultsView->isVisible() ? *results : *tree;
}

// --- search ------------------------------------------------------------------------------------------

void BrowserComponent::focusSearch()
{
    searchBox.grabKeyboardFocus();
    searchBox.selectAll();
}

juce::Array<juce::File> BrowserComponent::searchRoots() const
{
    if (tab == starredTab) // vibez tab: search only vibez synced folders (Likes + Genres)
    {
        juce::Array<juce::File> folders;
        const auto vRoot = vibezlikes::rootFolder();
        if (vRoot.isDirectory())
            folders.add (vRoot);
        return folders;
    }
    // Library tab: the top-level folder holding the selection; nothing selected there: every Library folder
    if (const auto root = tree->selectedRoot(); root.isDirectory())
        return withMerged ({ root });
    return withMerged (roots);
}

juce::Array<juce::File> BrowserComponent::mergedInto (const juce::File& root) const
{
    const auto it = rootAlso.find (root.getFullPathName());
    if (it == rootAlso.end())
        return {};
    auto folders = it->second; // (less the folders this view leaves out: a hidden "FL MIDI" before round 178a)
    folders.removeIf ([this] (const juce::File& f) { return view.excluded.count (f.getFullPathName().toStdString()) > 0; });
    return folders;
}

juce::Array<juce::File> BrowserComponent::withMerged (const juce::Array<juce::File>& folders) const
{
    auto out = folders;
    for (const auto& f : folders)
        out.addArray (mergedInto (f));
    return out;
}

void BrowserComponent::setSearchForSnapshot (const juce::String& text)
{
    // synchronous: the snapshot is drawn before any message is dispatched
    searchBox.setText (text, juce::dontSendNotification);
    searcher->service->cancelSearch();
    const bool useShelf = getWidth() > getHeight() + 80;
    resultsView->setVisible (text.isNotEmpty());
    treeView->setVisible (! useShelf && text.isEmpty());
    if (coverView != nullptr)
        coverView->setVisible (useShelf && text.isEmpty());

    if (text.isEmpty() || roots.isEmpty())
        return;

    const juce::Array<juce::File> scope { roots[0] }; // the FL samples: the same results on every machine with FL
    auto answer = std::make_shared<std::pair<std::mutex, search::SearchResult>>();
    searcher->service->search (text.toStdString(), toPaths (scope), (std::size_t) maxResults, [answer] (const search::SearchResult& r) {
        const std::lock_guard<std::mutex> guard (answer->first);
        answer->second = r;
    });
    searcher->service->waitIdle (120000);
    auto found = collectionMatches (text); // (round 190ce: as searchAnswered, the collections' names first)
    {
        const std::lock_guard<std::mutex> guard (answer->first);
        for (const auto& path : answer->second.paths)
            found.addIfNotAlreadyThere (juce::File (juce::String::fromUTF8 (path.c_str())));
    }
    results->setFiles (found, scope, found.isEmpty() ? tr ("Nothing found for \"{0}\".", { text }) : juce::String());
    if (! found.isEmpty())
        results->select (0, false);
}

void BrowserComponent::selectFirstSampleForSnapshot()
{
    if (const auto row = tree->firstAudioRow(); row >= 0)
    {
        tree->select (row, false);
        strip->show (tree->selectedFile(), false);
        tree->setHovered (row + 1 < tree->numRows() ? row + 1 : -1);
    }
}

void BrowserComponent::showFilterForSnapshot (const juce::File& folder, browserview::ContentFilter filter)
{
    // a folder of the user's (not saved) listed under `filter` once the index knows it (nothing saved either)
    if (! allRoots.contains (folder))
    {
        allRoots.add (folder);
        allRootNames.add (folder.getFileName());
        allRootKinds.push_back (browserview::RootKind::user);
    }
    roots.clear();
    roots.add (folder);
    view.filter = filter;
    view.setShown (browserview::projectRootId, false);
    view.setShown (browserview::pluginsRootId, false);
    searcher->service->refresh (toPaths ({ folder }));
    searcher->service->waitIdle (60000);
    prunedGeneration = 0;
    setTab (allTab);
    rebuildTree();
    tree->expandTop (folder, 3);
    refreshViewButton();
}

void BrowserComponent::resetViewForSnapshot()
{
    viewLoaded = false; // (read again: the snapshot's changes were never saved)
    prunedGeneration = 0;
    rebuildRoots();
}

std::vector<juce::PopupMenu> BrowserComponent::pluginDatabaseMenusForSnapshot()
{
    // a folder of the user's (else Effects / Generators) and the first plugin entry shown, as a right-click opens them
    showPluginDatabaseForSnapshot();
    std::vector<juce::PopupMenu> out;
    out.push_back (tree->menuForSnapshot (tree->firstRowOfKind (false)));
    out.push_back (tree->menuForSnapshot (tree->firstRowOfKind (true)));
    return out;
}

void BrowserComponent::showPluginDatabaseForSnapshot()
{
    openPluginFolders = { tr ("Plugin database"), tr ("Plugin database") + "/" + tr ("Generators"), tr ("Generators") + "/" + tr ("mixx engines"),
                          tr ("Plugin database") + "/" + tr ("Effects"), tr ("Effects") + "/" + tr ("mixx engines") };
    setTab (allTab);
    rebuildTree();
}

void BrowserComponent::showPluginDatabase (const juce::String& folder, int generators)
{
    const auto db = tr ("Plugin database");
    openPluginFolders.insert (db);
    openPluginFolders.insert (db + "/" + tr ("Generators"));
    openPluginFolders.insert (db + "/" + tr ("Effects"));
    // the Plugin picker's tab clicked (round 171c, FL opens its Browser on that category): that folder of the user's,
    // else the Generators / Effects heading
    const auto kind = generators > 0 ? tr ("Generators") : tr ("Effects");
    if (generators >= 0 && folder.isNotEmpty())
        openPluginFolders.insert (kind + "/" + folder);
    setTab (allTab);
    rebuildTree();
    auto row = generators >= 0 && folder.isNotEmpty() ? tree->rowLabelled (folder) : -1;
    if (row < 0)
        row = tree->rowLabelled (generators >= 0 ? kind : db);
    if (row >= 0)
    {
        tree->select (row, false);
        tree->grabKeyboardFocus();
    }
}

bool BrowserComponent::locateFile (const juce::File& file)
{
    if (searchBox.getText().isNotEmpty())
    {
        searchBox.setText ({}, false);
        runSearch();
    }
    setTab (allTab);
    if (const auto row = tree->revealFile (file); row >= 0)
    {
        tree->select (row, false);
        tree->grabKeyboardFocus();
        return true;
    }
    showNote (tr ("This file is not in a folder the Browser shows"));
    return false;
}

juce::Rectangle<int> BrowserComponent::selectedRowScreenBounds() const
{
    if (tree == nullptr || ! tree->isShowing() || tree->getSelectedRow() < 0)
        return {};
    const auto row = tree->getSelectedRow();
    return tree->localAreaToGlobal (juce::Rectangle<int> (0, row * FileTree::rowHeight, tree->getWidth(), FileTree::rowHeight));
}

void BrowserComponent::showScores (const juce::String& subfolder)
{
    // the Piano roll's File › Browse scores (round 168g; FL: FUN_0123a580 opens its browser at the Scores folder): the
    // "Scores" root shown, opened and selected. With a subfolder (the Event editor's File › Browse automations: FL
    // opens Scores\\Automation, the user's when there is one; REA round 178a) that folder's row is selected
    for (int i = 0; i < allRoots.size(); ++i)
        if (i < (int) allRootKinds.size() && allRootKinds[(std::size_t) i] == browserview::RootKind::flMidi)
        {
            const auto folder = allRoots[i];
            if (const auto id = rootId (folder); id.isNotEmpty())
                setRootShown (id, true);
            setTab (allTab);
            rebuildTree();
            tree->expandTop (folder, 1);
            int row = -1;
            if (subfolder.isNotEmpty())
                for (const auto& f : withMerged ({ folder })) // (the merged row is the first folder's that has it)
                    if (row < 0)
                        row = tree->rowOfFile (f.getChildFile (subfolder));
            if (row < 0)
                row = tree->rowLabelled (allRootNames[i]);
            if (row >= 0)
            {
                tree->select (row, false);
                tree->grabKeyboardFocus();
            }
            return;
        }
    showNote (tr ("imported scores were not found (external DAW is not installed)"));
}

void BrowserComponent::showProjectForSnapshot()
{
    setTab (projectTab);
    if (const auto row = tree->openProjectSections ({ Category::patterns, Category::generators, Category::samples }); row >= 0)
    {
        tree->select (row, false);
        strip->show (tree->selectedFile(), false);
        tree->setHovered (row + 1 < tree->numRows() ? row + 1 : -1);
    }
}

void BrowserComponent::textEditorTextChanged (juce::TextEditor&)
{
    searchPending = true;
    startTimer (250); // search once typing pauses
}

void BrowserComponent::textEditorEscapeKeyPressed (juce::TextEditor&)
{
    // Esc: clears the search and gives the keyboard back (Space plays again)
    searchPending = false;
    searchBox.clear();
    runSearch();
    leaveSearchBox();
}

void BrowserComponent::textEditorReturnKeyPressed (juce::TextEditor&)
{
    // Enter: searches now and leaves the box, so Up / Down step through the results (and Space plays)
    searchPending = false;
    runSearch();
    leaveSearchBox();
}

bool BrowserComponent::isTypingInSearch() const
{
    return searchBox.hasKeyboardFocus (true);
}

void BrowserComponent::leaveSearchBox()
{
    if (! isTypingInSearch())
        return;
    // the window's first ancestor that takes keys (the main window's content: the shortcuts, the transport) gets them
    for (auto* p = getParentComponent(); p != nullptr; p = p->getParentComponent())
        if (p->getWantsKeyboardFocus() && p->isShowing())
        {
            p->grabKeyboardFocus();
            if (! isTypingInSearch())
                return;
        }
    searchBox.giveAwayKeyboardFocus();
}

void BrowserComponent::timerCallback()
{
    stopTimer();

    if (std::exchange (searchPending, false))
        runSearch();

    if (std::exchange (projectDirty, false))
    {
        tree->refreshProject();
        const bool showingSearch = resultsView->isVisible() || (coverShelf != nullptr && coverShelf->isSearching());
        if (tab == projectTab && showingSearch)
            runSearch();
    }
}

void BrowserComponent::runSearch (bool quiet)
{
    searcher->service->cancelSearch();
    searchId = 0;
    if (similarTo != juce::File())
    {
        // similar samples are listed while the box still says so; any other text is an ordinary search again
        if (tab != projectTab && searchBox.getText() == similarLabel())
        {
            runSimilar (quiet);
            return;
        }
        similarTo = juce::File();
        similarPartial = false;
        if (std::exchange (similarId, 0) != 0)
            similar->service->cancel();
    }
    const auto query = searchBox.getText().trim();
    const bool useShelf = getWidth() > getHeight() + 80;
    resultsView->setVisible (! useShelf && query.isNotEmpty());
    treeView->setVisible (! useShelf && query.isEmpty());
    if (coverView != nullptr)
        coverView->setVisible (useShelf);
    if (query.isEmpty() && coverShelf != nullptr)
        coverShelf->clearSearchMode();
    resized();

    if (query.isEmpty())
    {
        searchPartial = false;
        indexStatusChanged();
        return;
    }

    if (tab == projectTab) // the project's own items, at once
    {
        auto found = FileTree::projectMatches (engine.getSong(), query);
        const auto emptyMsg = found.empty() ? tr ("Nothing found in Project for \"{0}\".", { query }) : juce::String();
        if (useShelf && coverShelf != nullptr)
        {
            coverShelf->setSearchNodes (std::move (found), emptyMsg);
            results->setNodes ({}, emptyMsg);
        }
        else
        {
            results->setNodes (std::move (found), emptyMsg);
            results->updateSize();
            resultsView->setViewPosition (0, 0);
            resultsView->repaint();
        }
        return;
    }

    if (tab == starredTab) // vibez tab: search synced vibez tracks (All, Purchased, Genres, Playlists) by filename, title, artist, genre, tags
    {
        const auto vRoot = vibezlikes::rootFolder();
        const auto licJson = juce::JSON::parse (vRoot.getChildFile (".licenses.json"));
        std::map<juce::String, juce::var> licMap;
        if (auto* lo = licJson.getDynamicObject())
            for (const auto& kv : lo->getProperties())
                licMap[kv.name.toString().toLowerCase()] = kv.value;

        juce::StringArray tokens;
        tokens.addTokens (query.toLowerCase(), " \t", "\"");
        tokens.removeEmptyStrings (true);

        juce::Array<juce::File> found;
        std::set<juce::String> seenNames;
        auto scanVibezDir = [&] (const juce::File& dir, bool recursive) {
            if (! dir.isDirectory()) return;
            for (const auto& e : juce::RangedDirectoryIterator (dir, recursive, "*", juce::File::findFiles))
            {
                const auto f = e.getFile();
                const auto fname = f.getFileName();
                if (fname.startsWithChar ('.')) continue;
                const auto ext = f.getFileExtension().toLowerCase();
                const bool isMedia = ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg"
                                  || ext == ".aif" || ext == ".aiff" || ext == ".m4a" || ext == ".wv" || ext == ".zip";
                if (! isMedia) continue;
                const auto key = fname.toLowerCase();
                if (seenNames.count (key) > 0) continue;

                juce::String haystack = key + " " + f.getParentDirectory().getFileName().toLowerCase();
                if (auto it = licMap.find (key); it != licMap.end() && it->second.isObject())
                {
                    const auto& entry = it->second;
                    haystack << " " << entry["trackTitle"].toString().toLowerCase()
                             << " " << entry["trackArtist"].toString().toLowerCase()
                             << " " << entry["genre"].toString().toLowerCase()
                             << " " << entry["slug"].toString().toLowerCase();
                    if (auto* ta = entry["tags"].getArray())
                        for (const auto& tv : *ta)
                            haystack << " " << tv.toString().toLowerCase();
                }
                bool ok = true;
                for (const auto& tok : tokens)
                {
                    const auto cleanTok = tok.startsWithChar ('#') ? tok.substring (1) : tok;
                    if (! haystack.contains (tok) && (cleanTok.isEmpty() || ! haystack.contains (cleanTok)))
                    { ok = false; break; }
                }
                if (ok)
                {
                    seenNames.insert (key);
                    found.add (f);
                    if (found.size() >= maxResults)
                        return;
                }
            }
        };
        if (vibezapi::loadSession().signedIn)
        {
            scanVibezDir (vRoot.getChildFile ("Purchased"), true);
            scanVibezDir (vRoot.getChildFile ("All"), false);
            scanVibezDir (vibezlikes::genresRootFolder(), true);
            scanVibezDir (vRoot, true);
        }
        else
        {
            vibezlikes::clearAccountCacheIfPresent();
            scanVibezDir (vibezlikes::genresRootFolder(), true);
        }

        const juce::Array<juce::File> vScope { vRoot };
        const auto emptyMsg = found.isEmpty() ? tr ("Nothing found in vibez for \"{0}\".", { query }) : juce::String();
        results->setFiles (found, vScope, emptyMsg);
        results->updateSize();
        resultsView->setViewPosition (0, 0);
        resultsView->repaint();
        if (coverShelf != nullptr)
            coverShelf->setSearchFiles (found, emptyMsg);
        searchPartial = false;
        statusLine = found.isEmpty() ? juce::String()
                                     : (found.size() == 1 ? tr ("Found 1 vibez track")
                                                          : tr ("Found {0} vibez tracks", { juce::String (found.size()) }));
        repaint (statusArea);
        return;
    }

    const auto scope = searchRoots();
    if (scope.isEmpty())
    {
        // round 190ce: no folder to search, but the collections are still searched by their names
        const auto tagged = collectionMatches (query);
        const auto emptyMsg = tagged.isEmpty() ? tr ("Nothing found for \"{0}\".", { query }) : juce::String();
        results->setFiles (tagged, {}, emptyMsg);
        if (coverShelf != nullptr)
            coverShelf->setSearchFiles (tagged, emptyMsg);
        return;
    }

    if (! quiet)
    {
        const auto msg = tr ("Searching {0}...", { scope.size() == 1 ? scope[0].getFullPathName() : tr ("every folder") });
        results->setFiles ({}, scope, msg);
        resultsView->setViewPosition (0, 0);
        if (coverShelf != nullptr)
            coverShelf->setSearchFiles ({}, msg);
    }

    // the worker answers on its thread: the answer comes to the message thread (and is dropped if this Browser went)
    searchId = searcher->service->search (query.toStdString(), toPaths (scope), (std::size_t) maxResults,
                                          [safe = juce::Component::SafePointer<BrowserComponent> (this), query, scope] (const search::SearchResult& r) {
                                              juce::MessageManager::callAsync ([safe, query, scope, r] {
                                                  if (safe != nullptr)
                                                      safe->searchAnswered (r, query, scope);
                                              });
                                          });
}

juce::Array<juce::File> BrowserComponent::collectionMatches (const juce::String& query) const
{
    std::array<std::string, collections::count> names;
    for (int c = 0; c < collections::count; ++c)
        names[(std::size_t) c] = collectionName (c).toStdString();
    juce::Array<juce::File> out;
    for (const auto& item : collectionStore().search (query.toStdString(), &names))
        if (! collections::isPluginItem (item))
            if (const juce::File f (juce::String::fromUTF8 (item.c_str())); f.existsAsFile() && (view.filter == browserview::ContentFilter::all || lists (f)))
                out.add (f);
    return out;
}

void BrowserComponent::searchAnswered (const search::SearchResult& r, const juce::String& query, const juce::Array<juce::File>& scope)
{
    if (r.id != searchId || searchBox.getText().trim() != query)
        return;

    // round 190ce: first the files found through the name of a collection they are in ("starred kick"), then the
    // files found by their own names
    auto found = collectionMatches (query);
    for (const auto& path : r.paths)
        if (juce::File f (juce::String::fromUTF8 (path.c_str())); view.filter == browserview::ContentFilter::all || lists (f))
            found.addIfNotAlreadyThere (f);

    // (partial answers and re-searches keep the selection and the scroll position)
    const auto selected = results->selectedFile();
    const auto scroll = resultsView->getViewPosition();
    const auto emptyMsg = found.isEmpty() ? (r.partial ? tr ("Indexing the folders... nothing found for \"{0}\" yet.", { query })
                                                       : tr ("Nothing found for \"{0}\".", { query }))
                                          : juce::String();
    results->setFiles (found, scope, emptyMsg);
    if (selected != juce::File())
        if (const auto row = found.indexOf (selected); row >= 0)
            results->select (row, false);
    resultsView->setViewPosition (scroll);
    if (coverShelf != nullptr)
        coverShelf->setSearchFiles (found, emptyMsg);

    searchPartial = r.partial;
    if (! r.partial && ! found.isEmpty())
        // mixx's hint bar after a search: "Found 51 files" (REA round 134)
        ui::postHint ({ r.truncated ? tr ("Found more than {0} files", { juce::String (found.size()) })
                                    : found.size() == 1 ? tr ("Found 1 file") : tr ("Found {0} files", { juce::String (found.size()) }),
                        {}, false, false },
                      4000);

    // the line under the search box
    juce::String line;
    if (r.partial)
        line = tr ("Indexing... {0} found so far", { juce::String (found.size()) });
    else if (r.truncated)
        line = tr ("Showing the first {0} results.", { juce::String (maxResults) });
    else
        line = found.size() == 1 ? tr ("Found 1 file") : tr ("Found {0} files", { juce::String (found.size()) });
    const auto st = searcher->service->status();
    if (st.busy && ! r.partial)
        line << "  ·  " << tr ("checking the index...");
    if (line != statusLine)
    {
        const auto relayout = line.isEmpty() != statusLine.isEmpty();
        statusLine = line;
        if (relayout)
            resized();
        repaint (statusArea);
    }
}

void BrowserComponent::indexStatusChanged()
{
    applyFilterToTree(); // the index changed: folders found empty under the content filter go (round 164)
    const bool showingSearch = resultsView->isVisible() || (coverShelf != nullptr && coverShelf->isSearching());
    if (similarTo != juce::File() && showingSearch)
        return; // similar samples are listed: their own line stays
    const auto st = searcher->service->status();
    juce::String line;
    if (showingSearch && tab != projectTab && searchBox.getText().trim().isNotEmpty())
    {
        // a search is shown: its line stays; while the folders are indexed, the progress is added
        line = statusLine.upToFirstOccurrenceOf ("  ·  ", false, false);
        if (st.busy)
            line << "  ·  " << (searchPartial ? tr ("{0} folders indexed", { juce::String ((int) st.listed) }) : tr ("checking the index..."));
    }
    else if (st.busy && (st.rebuilding || st.listed > 0))
        line = tr ("Indexing the Browser's folders for search: {0} folders...", { juce::String ((int) st.listed) });

    if (line != statusLine)
    {
        const auto relayout = line.isEmpty() != statusLine.isEmpty();
        statusLine = line;
        if (relayout)
            resized();
        repaint();
    }
}

// --- "Find similar samples" (round 190as) ------------------------------------------------------------------------

juce::String BrowserComponent::similarLabel() const
{
    return tr ("Similar to {0}", { similarTo.getFileNameWithoutExtension() });
}

juce::Array<juce::File> BrowserComponent::similarScope() const
{
    return withMerged (roots); // every folder this Browser shows, wherever the sample itself is
}

void BrowserComponent::findSimilar (const juce::File& file)
{
    if (! file.existsAsFile())
        return;
    if (tab == projectTab)
        setTab (allTab);
    similarTo = file;
    searchPending = false;
    searchBox.setText (similarLabel(), juce::dontSendNotification);
    // the first use starts the analysis of the Browser's folders (the clicked file is analysed first, at once)
    if (! allRoots.isEmpty() && ! std::exchange (similar->passAsked, true))
        similar->service->refresh (toPaths (withMerged (allRoots)));
    runSearch();
}

void BrowserComponent::findSimilarSamples (const juce::File& file, std::function<void (juce::Array<juce::File>)> done)
{
    BrowserComponent* main = nullptr;
    for (auto* b : liveBrowsers())
        if (b->role == Role::main)
            main = b;
    if (main == nullptr || main->similar == nullptr || ! file.existsAsFile())
    {
        if (done)
            juce::MessageManager::callAsync ([done] { done ({}); });
        return;
    }
    if (! main->allRoots.isEmpty() && ! std::exchange (main->similar->passAsked, true))
        main->similar->service->refresh (toPaths (main->withMerged (main->allRoots)));
    main->similar->service->findSimilar (file.getFullPathName().toStdString(), toPaths (main->similarScope()), (std::size_t) maxSimilar,
                                         [done] (const similarity::Result& r) {
                                             juce::Array<juce::File> found;
                                             for (const auto& m : r.matches)
                                                 found.add (juce::File (juce::String::fromUTF8 (m.path.c_str())));
                                             juce::MessageManager::callAsync ([done, found] {
                                                 if (done)
                                                     done (found);
                                             });
                                         });
}

void BrowserComponent::runSimilar (bool quiet)
{
    const bool useShelf = getWidth() > getHeight() + 80;
    resultsView->setVisible (! useShelf);
    treeView->setVisible (false);
    if (coverView != nullptr)
        coverView->setVisible (useShelf);
    resized();
    const auto scope = similarScope();
    if (! quiet)
    {
        const auto msg = tr ("Listening to \"{0}\"...", { similarTo.getFileName() });
        results->setFiles ({}, scope, msg);
        resultsView->setViewPosition (0, 0);
        if (coverShelf != nullptr)
            coverShelf->setSearchFiles ({}, msg);
    }
    similarAskedAt = juce::Time::getMillisecondCounter();
    // the worker answers on its thread: the answer comes to the message thread (and is dropped if this Browser went)
    similarId = similar->service->findSimilar (similarTo.getFullPathName().toStdString(), toPaths (scope), (std::size_t) maxSimilar,
                                               [safe = juce::Component::SafePointer<BrowserComponent> (this)] (const similarity::Result& r) {
                                                   juce::MessageManager::callAsync ([safe, r] {
                                                       if (safe != nullptr)
                                                           safe->similarAnswered (r);
                                                   });
                                               });
}

void BrowserComponent::similarAnswered (const similarity::Result& r)
{
    if (r.id != similarId || similarTo == juce::File() || r.query != similarTo.getFullPathName().toStdString())
        return;

    juce::Array<juce::File> found;
    juce::StringArray details;
    for (const auto& m : r.matches)
        if (juce::File f (juce::String::fromUTF8 (m.path.c_str())); view.filter == browserview::ContentFilter::all || lists (f))
        {
            found.add (f);
            details.add (juce::String (similarity::percent (m.distance)) + "%");
        }

    const auto name = similarTo.getFileName();
    // (partial answers keep the selection and the scroll position)
    const auto selected = results->selectedFile();
    const auto scroll = resultsView->getViewPosition();
    const auto emptyMsg = r.failed ? tr ("\"{0}\" can't be compared: it is silent or can't be read.", { name })
                        : found.isEmpty() ? (r.partial ? tr ("Listening to the Browser's samples... nothing like \"{0}\" yet.", { name })
                                                       : tr ("No other samples to compare \"{0}\" with.", { name }))
                                          : juce::String();
    results->setFiles (found, similarScope(), emptyMsg, details);
    if (selected != juce::File())
        if (const auto row = found.indexOf (selected); row >= 0)
            results->select (row, false);
    resultsView->setViewPosition (scroll);
    if (coverShelf != nullptr)
        coverShelf->setSearchFiles (found, emptyMsg);

    similarPartial = r.partial && ! r.failed;
    juce::String line;
    if (! r.failed)
    {
        line = found.size() == 1 ? tr ("1 similar sample, most similar first") : tr ("{0} similar samples, most similar first", { juce::String (found.size()) });
        if (r.partial)
            line << "  ·  " << tr ("{0} samples analysed so far", { juce::String ((int) r.searched) });
        else if (! found.isEmpty())
            ui::postHint ({ tr ("Compared with {0} samples", { juce::String ((int) r.searched) }), {}, false, false }, 4000);
    }
    if (line != statusLine)
    {
        const auto relayout = line.isEmpty() != statusLine.isEmpty();
        statusLine = line;
        if (relayout)
            resized();
        repaint (statusArea);
    }
}

void BrowserComponent::similarStatusChanged()
{
    // the background analysis moved on: a list still marked "so far" is asked again (not more than every 3 s; the
    // last time when the pass ends)
    const bool showingSearch = resultsView->isVisible() || (coverShelf != nullptr && coverShelf->isSearching());
    if (similarTo == juce::File() || ! similarPartial || ! showingSearch)
        return;
    const auto busy = similar->service->status().busy;
    if (! busy || juce::Time::getMillisecondCounter() - similarAskedAt > 3000)
        runSimilar (true);
}

void BrowserComponent::findSimilarForSnapshot (const juce::File& file, const juce::File& folder)
{
    similar->passAsked = true;
    similar->service->refresh (toPaths ({ folder }));
    similar->service->waitIdle (300000);
    if (tab == projectTab)
        setTab (allTab);
    similarTo = file;
    searchBox.setText (similarLabel(), juce::dontSendNotification);
    resultsView->setVisible (true);
    treeView->setVisible (false);
    auto answer = std::make_shared<std::pair<std::mutex, similarity::Result>>();
    similarId = similar->service->findSimilar (file.getFullPathName().toStdString(), toPaths ({ folder }), (std::size_t) maxSimilar,
                                               [answer] (const similarity::Result& r) {
                                                   const std::lock_guard<std::mutex> hold (answer->first);
                                                   answer->second = r;
                                               });
    similar->service->waitIdle (120000);
    const std::lock_guard<std::mutex> hold (answer->first);
    similarAnswered (answer->second);
}

void BrowserComponent::refreshSearchIndex (bool rebuild)
{
    // the index is shared by every Browser: it covers every folder, hidden ones too
    if (! allRoots.isEmpty())
        searcher->service->refresh (toPaths (withMerged (allRoots)), rebuild);
    ui::postHint ({ rebuild ? tr ("Rebuilding the Browser's search index in the background...")
                            : tr ("Checking the Browser's search index in the background (only changed folders are read again)..."),
                    {}, false, false },
                  4000);
}

juce::String BrowserComponent::searchIndexStatus() const
{
    const auto st = searcher->service->status();
    if (! st.loaded)
        return tr ("Search index: loading...");
    auto text = tr ("Search index: {0} files in {1} folders", { juce::String ((juce::int64) st.files), juce::String ((juce::int64) st.folders) });
    if (st.busy)
        text << " (" << tr ("updating: {0} folders read", { juce::String ((int) st.listed) }) << ")";
    else if (st.checkedAt > 0)
        text << " (" << tr ("checked at {0}", { juce::Time (st.checkedAt).formatted ("%H:%M") }) << ")";
    return text;
}

bool BrowserComponent::renameSelectedPlugin()
{
    return activeList().renameSelectedPlugin();
}

void BrowserComponent::stopPreview()
{
    engine.previewFile ({});
    if (strip != nullptr)
        strip->stop();
    tree->repaint();
    results->repaint();
}

// --- keys --------------------------------------------------------------------------------------------

juce::File BrowserComponent::getSelectedFile() const
{
    return activeList().selectedFile();
}

void BrowserComponent::step (int delta, bool load)
{
    if (coverView != nullptr && coverView->isVisible() && coverShelf != nullptr)
    {
        coverShelf->navigateGrid (0, delta, load);
        return;
    }

    auto& list = activeList();
    const auto count = list.numRows();

    if (count == 0)
        return;

    // the next row in that direction, as in FL: Up / Down walk every row (folders too: Right opens one, Left closes
    // it), previewing each sample; Shift+Up / Down (loading each file into the channel) skips the folders
    auto row = list.getSelectedRow();
    for (int guard = 0; guard < count; ++guard)
    {
        row = row < 0 ? (delta > 0 ? 0 : count - 1) : row + delta;
        if (row < 0 || row >= count)
            return;
        list.select (row, false);
        if (! load || ! list.selectedIsFolder())
            break;
    }

    const auto file = list.selectedFile();

    if (file.existsAsFile())
        fileSelected (file, true);

    if (load && file.existsAsFile() && onLoadIntoChannel && requireVibezSignIn (file, this))
        onLoadIntoChannel (file);
}

void BrowserComponent::openFolder (bool open)
{
    if (coverView != nullptr && coverView->isVisible() && coverShelf != nullptr)
    {
        coverShelf->navigateGrid (open ? 1 : -1, 0, false);
        return;
    }
    if (! resultsView->isVisible())
        tree->openSelected (open);
}

void BrowserComponent::loadSelected()
{
    if (hotSwapLoadSelected()) // round 190ce: while linked, Enter replaces the linked device
        return;
    if (coverView != nullptr && coverView->isVisible() && coverShelf != nullptr)
    {
        coverShelf->activateSelectedCard();
        return;
    }
    const auto file = getSelectedFile();

    if (! file.existsAsFile())
        return;

    if (file.hasFileExtension ("sf2;sf3;sfz"))
    {
        // Enter: into the selected mixx Soundfont channel, else a new one
        if (! openSoundFontFile (engine, file, engine.getSelectedChannel()))
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Load SoundFont"), tr ("This file is not a SoundFont mixx can read."));
        return;
    }
    if (! requireVibezSignIn (file, this))
        return;

    if (! onLoadIntoChannel || ! onLoadIntoChannel (file))
        openFile (file);
}

bool BrowserComponent::isAudioFile (const juce::File& file)
{
    return isAudio (file);
}

bool BrowserComponent::isBrowserDrag (const juce::DragAndDropTarget::SourceDetails& details)
{
    const auto text = details.description.toString();
    return text == dragDescription || text.startsWith (juce::String (dragDescription) + "|");
}

juce::File BrowserComponent::draggedFile (const juce::DragAndDropTarget::SourceDetails& details)
{
    const auto text = details.description.toString();

    if (text.startsWith (juce::String (dragDescription) + "|"))
        return juce::File (text.fromFirstOccurrenceOf ("|", false, false));

    return {};
}

bool BrowserComponent::startPluginDrag (juce::Component& source, std::function<std::optional<ChannelDef>()> generator,
                                        std::function<std::optional<EffectSlot>()> effect, const juce::String& label, const juce::Image& image,
                                        juce::Component* containerOwner)
{
    // (`containerOwner`: the Plugin picker is its own window, outside the main window's drag container)
    // (findParentDragContainerFor looks from the parent up, so the owner itself is tried first)
    auto* container = dynamic_cast<juce::DragAndDropContainer*> (containerOwner);
    if (container == nullptr)
        container = juce::DragAndDropContainer::findParentDragContainerFor (containerOwner != nullptr ? containerOwner : &source);
    if (container == nullptr || (generator == nullptr && effect == nullptr))
        return false;
    const auto isGenerator = generator != nullptr;
    draggedPlugin() = { std::move (generator), std::move (effect) };
    container->startDragging (juce::String (isGenerator ? generatorDragDescription : effectDragDescription) + "|" + label, &source,
                              juce::ScaledImage (image), true);
    return true;
}

bool BrowserComponent::isGeneratorDrag (const juce::DragAndDropTarget::SourceDetails& details)
{
    return details.description.toString().startsWith (juce::String (generatorDragDescription) + "|") && draggedPlugin().generator != nullptr;
}

bool BrowserComponent::isEffectDrag (const juce::DragAndDropTarget::SourceDetails& details)
{
    return details.description.toString().startsWith (juce::String (effectDragDescription) + "|") && draggedPlugin().effect != nullptr;
}

std::optional<ChannelDef> BrowserComponent::draggedGenerator (const juce::DragAndDropTarget::SourceDetails& details)
{
    return isGeneratorDrag (details) ? draggedPlugin().generator() : std::nullopt;
}

std::optional<EffectSlot> BrowserComponent::draggedEffect (const juce::DragAndDropTarget::SourceDetails& details)
{
    return isEffectDrag (details) ? draggedPlugin().effect() : std::nullopt;
}

int BrowserComponent::draggedPattern (const juce::DragAndDropTarget::SourceDetails& details)
{
    const auto text = details.description.toString();
    if (text.startsWith (juce::String (patternDragDescription) + "|"))
        return text.fromFirstOccurrenceOf ("|", false, false).getIntValue();
    return -1;
}

void BrowserComponent::newSampleChannel (const juce::File& file)
{
    const auto path = file.getFullPathName().toStdString();
    const auto name = file.getFileNameWithoutExtension().toStdString();
    engine.editSong ([&] (Song& s) {
        ChannelDef c;
        c.name = name;
        c.instrument = InstrumentKind::sampler;
        c.samplePath = path;
        c.mixerTrack = s.claimFreeInsert();
        s.channels.push_back (c);
    });
    engine.setSelectedChannel ((int) engine.getSong().channels.size() - 1);
}

void BrowserComponent::openFile (const juce::File& file)
{
    if (! requireVibezSignIn (file, this))
        return;

    if (vibezlikes::isFileLocked (file))
    {
        showVibezPurchasePrompt (file, this);
        return;
    }
    // a user preset of one of mixx's generators (round 190fs): a new channel with that generator and sound
    if (genpresetui::isPresetFile (file))
    {
        juce::String error;
        if (! genpresetui::addChannel (engine, file, error) && error.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, tr ("Preset"), error);
        return;
    }
    // a built-in effect preset (.lynxpreset in Plugin presets/Effects): add that effect with the preset to the selected mixer track
    if (file.hasFileExtension ("lynxpreset") && onAddEffect)
    {
        const auto text = file.loadFileAsString().toStdString();
        if (text.rfind ("mixx preset", 0) == 0)
        {
            for (const auto kind : presets::kindsWithFactoryPresets())
            {
                if (auto loaded = presets::fromText (kind, text))
                {
                    auto slot = makeEffectSlot (kind);
                    slot.params = loaded->params;
                    if (loaded->hasState)
                        slot.state = std::move (loaded->state);
                    onAddEffect (std::move (slot));
                    return;
                }
            }
        }
    }
    // a hosted plugin's preset (round 162d, issue #8): into the plugin it belongs to
    if (pluginpresetui::isPresetFile (file) && (! file.hasFileExtension ("lynxpreset") || pluginpresetui::readLynxPreset (file).has_value()))
    {
        juce::String message;
        if (! pluginpresetui::applyFromBrowser (engine, file, message) && message.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, tr ("Plugin preset"), message);
        return;
    }
    if (file.hasFileExtension ("sf2;sf3;sfz"))
    {
        if (! openSoundFontFile (engine, file))
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Load SoundFont"), tr ("This file is not a SoundFont mixx can read."));
        return;
    }
    if (isAudio (file) && file.hasFileExtension ("speech"))
    {
        // mixx's .speech: the Speech properties first, then a new channel with the file it returns (round 168b)
        speechui::editThenLoad (engine, file, [safe = juce::Component::SafePointer<BrowserComponent> (this)] (const juce::File& f) {
            if (safe != nullptr && f.existsAsFile())
            {
                safe->newSampleChannel (f);
                safe->rebuildTree(); // (an edited copy appears in the Speech folder)
            }
        });
        return;
    }
    if (isAudio (file))
    {
        newSampleChannel (file);
        return;
    }

    // mixx's mixer preset (REA round 167q) or mixx's mixer track state: onto the selected mixer tracks
    if (file.hasFileExtension ("fst;mixxtrack;lynxtrack") && onOpenMixerPreset && onOpenMixerPreset (file))
        return;

    // preset of an FL synth that mixx converts (3x Osc, Sytrus, GMS...): new channel with the built-in synth
    if (file.hasFileExtension ("fst;gmsynth"))
    {
        // mixx's preset of a third-party plugin (round 190fs): into that plugin (an open window, or a new channel)
        if (pluginpresetui::isFlPresetOfPlugin (file))
        {
            juce::String message;
            if (! pluginpresetui::applyFlPresetFromBrowser (engine, file, message) && message.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, tr ("Preset"), message);
            return;
        }
        juce::MemoryBlock data;

        if (! file.loadFileAsData (data))
            return;

        const auto* bytes = static_cast<const std::uint8_t*> (data.getData());

        if (auto synth = synthFromFlPreset (std::vector<std::uint8_t> (bytes, bytes + data.getSize())))
        {
            const auto name = file.getFileNameWithoutExtension().toStdString();
            engine.editSong ([&] (Song& s) {
                ChannelDef c;
                c.name = name;
                c.instrument = InstrumentKind::synth;
                c.synth = *synth;
                c.mixerTrack = s.claimFreeInsert();
                s.channels.push_back (c);
            });
            engine.setSelectedChannel ((int) engine.getSong().channels.size() - 1);
        }
        else
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, tr ("Preset"),
                                                    tr ("mixx reads presets from mixx 3x Synth, Sytrus, Harmor, GMS, Harmless, MiniSynth, DX10, Fruit Kick, Ogun and Sakura."));
        return;
    }

    if ((file.hasFileExtension ("mixx;lynx;dawproject;flp;als;flm;mid;midi") || isProjectZip (file)) && onOpenProject)
        onOpenProject (file);
}
} // namespace mixx
