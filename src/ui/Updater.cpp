#include "ui/Updater.h"

#include "engine/PluginHost.h"
#include "ui/I18n.h"
#include "ui/Theme.h"

#include <atomic>
#include <mutex>
#include <thread>
#if JUCE_MAC
#include <unistd.h>
#endif

namespace mixx::updater
{
namespace
{
enum class Phase { idle, checking, available, downloading, ready, failed };

struct State final : public juce::ChangeBroadcaster
{
    std::mutex mu;
    Host host;
    Phase phase = Phase::idle;
    update::Release release;
    juce::String error;
    juce::File downloadedFile;
    float progress = -1.0f;
    std::atomic<bool> shuttingDown { false };
    std::atomic<bool> cancelDownload { false };
    std::atomic<bool> inFlight { false };
};

State& state()
{
    static State s;
    return s;
}

juce::File settingsFile()
{
    return PluginHost::settingsFolder().getChildFile ("updates.txt");
}

juce::File cacheFile()
{
    return PluginHost::settingsFolder().getChildFile ("updates-cache.json");
}

update::Settings loadSettings()
{
    const auto f = settingsFile();
    if (! f.existsAsFile())
        return {};
    return update::parseSettings (f.loadFileAsString().toStdString());
}

void saveSettings (const update::Settings& s)
{
    const auto f = settingsFile();
    f.getParentDirectory().createDirectory();
    f.replaceWithText (juce::String::fromUTF8 (update::formatSettings (s).c_str()));
}

update::Version runningVersion()
{
    const auto forced = juce::SystemStats::getEnvironmentVariable ("MIXX_UPDATE_VERSION", {});
    return update::parseVersion ((forced.isNotEmpty() ? forced : juce::String (JUCE_APPLICATION_VERSION_STRING)).toStdString());
}

juce::String releasesEndpoint()
{
    const auto forced = juce::SystemStats::getEnvironmentVariable ("MIXX_UPDATE_URL", {});
    return forced.isNotEmpty() ? forced : juce::String (update::releasesUrl);
}

bool httpGetText (const juce::String& url, juce::String& out, juce::String& err)
{
    int status = 0;
    auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                    .withConnectionTimeoutMs (8000)
                    .withNumRedirectsToFollow (5)
                    .withStatusCode (&status)
                    .withExtraHeaders ("User-Agent: mixx/" + juce::String (JUCE_APPLICATION_VERSION_STRING)
                                       + "\r\nAccept: application/vnd.github+json\r\n");
    auto stream = juce::URL::createWithoutParsing (url).createInputStream (opts);
    if (stream == nullptr || status < 200 || status >= 300)
    {
        err = status > 0 ? tr ("Server returned HTTP {0}", { juce::String (status) }) : tr ("Could not reach update server");
        return false;
    }
    out = stream->readEntireStreamAsString();
    return true;
}

void notifyUi()
{
    if (state().shuttingDown.load())
        return;
    juce::MessageManager::callAsync ([] {
        if (! state().shuttingDown.load())
            state().sendChangeMessage();
    });
}

void startCheck (bool manual)
{
    if (! offered() || state().shuttingDown.load())
        return;
    if (state().inFlight.exchange (true))
        return;

    const auto url = releasesEndpoint();
    if (url.isEmpty())
    {
        state().inFlight.store (false);
        return;
    }

    std::thread ([manual, url] {
        const juce::ScopeGuard done { [] { state().inFlight.store (false); } };
        auto settings = loadSettings();
        const auto nowMs = (std::int64_t) juce::Time::currentTimeMillis();

        juce::String jsonText;
        juce::String err;
        bool fromCache = false;
        if (! manual && update::cacheFresh (settings.lastCheckMs, nowMs) && cacheFile().existsAsFile())
        {
            jsonText = cacheFile().loadFileAsString();
            fromCache = jsonText.isNotEmpty();
        }
        if (! fromCache)
        {
            if (! httpGetText (url, jsonText, err))
            {
                if (manual && ! state().shuttingDown.load())
                    juce::MessageManager::callAsync ([err] {
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                                tr ("Check for updates"), err);
                    });
                return;
            }
            settings.lastCheckMs = nowMs;
            saveSettings (settings);
            cacheFile().getParentDirectory().createDirectory();
            cacheFile().replaceWithText (jsonText);
        }

        std::string parseErr;
        const auto releases = update::parseReleases (jsonText.toStdString(), &parseErr);
        if (! parseErr.empty() && releases.empty())
        {
            if (manual && ! state().shuttingDown.load())
                juce::MessageManager::callAsync ([msg = juce::String::fromUTF8 (parseErr.c_str())] {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                            tr ("Check for updates"), msg);
                });
            return;
        }

        const auto running = runningVersion();
        const int idx = update::newestIndex (releases, running);
        if (idx < 0)
        {
            if (manual && ! state().shuttingDown.load())
                juce::MessageManager::callAsync ([ver = juce::String::fromUTF8 (running.text().c_str())] {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
                                                            tr ("Check for updates"),
                                                            tr ("mixx {0} is up to date.", { ver }));
                });
            return;
        }

        const auto& rel = releases[(std::size_t) idx];
        if (! update::shouldShow (rel, settings, manual))
            return;

        {
            std::scoped_lock lk (state().mu);
            state().release = rel;
            state().phase = Phase::available;
            state().error.clear();
            state().progress = -1.0f;
        }
        notifyUi();
    }).detach();
}

void startDownload()
{
    update::Release rel;
    {
        std::scoped_lock lk (state().mu);
        if (state().phase != Phase::available && state().phase != Phase::failed)
            return;
        rel = state().release;
        state().phase = Phase::downloading;
        state().progress = 0.0f;
        state().error.clear();
    }
    state().cancelDownload.store (false);
    notifyUi();

    const auto fl = flavour();
    const int assetIdx = update::assetFor (fl, rel.assets);
    if (assetIdx < 0)
    {
        const auto page = rel.page.empty() ? juce::String (update::releasesPage) : juce::String::fromUTF8 (rel.page.c_str());
        juce::URL (page).launchInDefaultBrowser();
        {
            std::scoped_lock lk (state().mu);
            state().phase = Phase::idle;
        }
        notifyUi();
        return;
    }

    const auto asset = rel.assets[(std::size_t) assetIdx];
    const int sumsIdx = update::checksumsAsset (rel.assets);
    const std::string sumsUrl = sumsIdx >= 0 ? rel.assets[(std::size_t) sumsIdx].url : std::string();

    std::thread ([rel, asset, sumsUrl] {
        auto fail = [] (const juce::String& msg) {
            {
                std::scoped_lock lk (state().mu);
                state().phase = Phase::failed;
                state().error = msg;
                state().progress = -1.0f;
            }
            notifyUi();
        };

        std::string expectedHash;
        if (! sumsUrl.empty())
        {
            juce::String sumsText, sumsErr;
            if (httpGetText (juce::String::fromUTF8 (sumsUrl.c_str()), sumsText, sumsErr))
                expectedHash = update::checksumFor (sumsText.toStdString(), asset.name);
        }

        int status = 0;
        auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                        .withConnectionTimeoutMs (15000)
                        .withNumRedirectsToFollow (6)
                        .withStatusCode (&status)
                        .withExtraHeaders ("User-Agent: mixx/" + juce::String (JUCE_APPLICATION_VERSION_STRING) + "\r\n");
        auto stream = juce::URL::createWithoutParsing (juce::String::fromUTF8 (asset.url.c_str())).createInputStream (opts);
        if (stream == nullptr || status < 200 || status >= 300)
        {
            fail (status > 0 ? tr ("Download failed (HTTP {0})", { juce::String (status) }) : tr ("Could not download update"));
            return;
        }

        const auto downloadsDir = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads");
        downloadsDir.createDirectory();
        const auto target = downloadsDir.getChildFile (juce::File::createLegalFileName (juce::String::fromUTF8 (asset.name.c_str())));
        juce::TemporaryFile temp (target);
        auto out = temp.getFile().createOutputStream();
        if (out == nullptr)
        {
            fail (tr ("Could not write to Downloads folder"));
            return;
        }

        const auto totalBytes = asset.size > 0 ? asset.size : stream->getTotalLength();
        update::Sha256Stream hasher;
        std::vector<char> buf (65536);
        std::int64_t written = 0;
        int lastPct = -1;

        while (! stream->isExhausted())
        {
            if (state().shuttingDown.load() || state().cancelDownload.load())
            {
                out.reset();
                {
                    std::scoped_lock lk (state().mu);
                    state().phase = Phase::available;
                    state().progress = -1.0f;
                }
                notifyUi();
                return;
            }
            const int n = stream->read (buf.data(), (int) buf.size());
            if (n <= 0)
                break;
            if (! out->write (buf.data(), (size_t) n))
            {
                fail (tr ("Disk write failed while downloading update"));
                return;
            }
            hasher.add (buf.data(), (std::size_t) n);
            written += n;
            if (totalBytes > 0)
            {
                const int pct = juce::jlimit (0, 100, (int) ((written * 100) / totalBytes));
                if (pct != lastPct)
                {
                    lastPct = pct;
                    {
                        std::scoped_lock lk (state().mu);
                        state().progress = (float) pct / 100.0f;
                    }
                    notifyUi();
                }
            }
        }
        out->flush();
        out.reset();

        if (! expectedHash.empty())
        {
            const auto actual = hasher.finish();
            if (! update::checksumMatches (expectedHash, actual))
            {
                fail (tr ("Checksum verification failed"));
                return;
            }
        }

        if (! temp.overwriteTargetFileWithTemporary())
        {
            fail (tr ("Could not save update file"));
            return;
        }

        auto settings = update::afterUpdate (loadSettings(), runningVersion());
        saveSettings (settings);

        {
            std::scoped_lock lk (state().mu);
            state().downloadedFile = target;
            state().phase = Phase::ready;
            state().progress = 1.0f;
        }
        notifyUi();
    }).detach();
}

#if JUCE_MAC
juce::File findWritableAppBundle()
{
    for (auto f = juce::File::getSpecialLocation (juce::File::currentApplicationFile);
         f != juce::File() && f != f.getParentDirectory();
         f = f.getParentDirectory())
    {
        if (f.isDirectory() && f.hasFileExtension (".app"))
            return f.getParentDirectory().hasWriteAccess() ? f : juce::File();
    }
    return {};
}
#endif

bool canSelfInstallFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return false;
   #if JUCE_MAC
    return file.hasFileExtension (".dmg") && findWritableAppBundle().isDirectory();
   #elif JUCE_WINDOWS
    return file.hasFileExtension (".exe");
   #else
    return false;
   #endif
}

void installDownloadedUpdate (const juce::File& file)
{
    std::function<void (std::function<void()>)> confirmDiscard;
    {
        std::scoped_lock lk (state().mu);
        confirmDiscard = state().host.confirmDiscard;
    }

    if (! canSelfInstallFile (file))
    {
       #if JUCE_MAC || JUCE_WINDOWS
        file.startAsProcess();
       #endif
        file.revealToUser();
        return;
    }

    auto proceed = [file] {
       #if JUCE_MAC
        if (file.hasFileExtension (".dmg"))
        {
            const auto appBundle = findWritableAppBundle();
            if (appBundle.isDirectory())
            {
                const char* script =
                    "PID=\"$1\"; DMG=\"$2\"; APP=\"$3\"; "
                    "i=0; while kill -0 \"$PID\" 2>/dev/null && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done; "
                    "MNT=$(mktemp -d /tmp/mixx-update.XXXXXX) || exit 1; "
                    "if hdiutil attach \"$DMG\" -nobrowse -readonly -mountpoint \"$MNT\" -quiet; then "
                    "  SRC=\"$MNT/mixx.app\"; "
                    "  if [ ! -d \"$SRC\" ]; then "
                    "    for c in \"$MNT\"/*.app; do [ -d \"$c\" ] && SRC=\"$c\" && break; done; "
                    "  fi; "
                    "  if [ -d \"$SRC\" ]; then "
                    "    rm -rf \"$APP.old\"; "
                    "    if mv \"$APP\" \"$APP.old\"; then "
                    "      if ditto \"$SRC\" \"$APP\"; then "
                    "        xattr -dr com.apple.quarantine \"$APP\" 2>/dev/null || true; "
                    "        rm -rf \"$APP.old\"; "
                    "      else "
                    "        rm -rf \"$APP\"; mv \"$APP.old\" \"$APP\"; "
                    "      fi; "
                    "    fi; "
                    "  fi; "
                    "  hdiutil detach \"$MNT\" -quiet || true; "
                    "fi; "
                    "rmdir \"$MNT\" 2>/dev/null || true; "
                    "open -n \"$APP\"";
                juce::ChildProcess helper;
                if (helper.start (juce::StringArray { "/bin/sh", "-c", juce::String (script), "mixx-updater",
                                                      juce::String ((juce::int64) getpid()),
                                                      file.getFullPathName(), appBundle.getFullPathName() }))
                {
                    juce::JUCEApplicationBase::quit();
                    return;
                }
            }
        }
       #elif JUCE_WINDOWS
        if (file.hasFileExtension (".exe") && file.startAsProcess())
        {
            juce::JUCEApplicationBase::quit();
            return;
        }
       #endif
        file.startAsProcess();
        file.revealToUser();
    };

    if (confirmDiscard)
        confirmDiscard (std::move (proceed));
    else
        proceed();
}
} // namespace

update::Flavour flavour()
{
    update::Facts facts;
   #if JUCE_MAC
    facts.os = "macos";
   #elif JUCE_WINDOWS
    facts.os = "windows";
    const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    facts.uninstallerBesideExe = exe.getSiblingFile ("Uninstall.exe").existsAsFile();
   #else
    facts.os = "linux";
    facts.appImagePath = juce::SystemStats::getEnvironmentVariable ("APPIMAGE", {}).toStdString();
   #endif
    facts.forced = juce::SystemStats::getEnvironmentVariable ("MIXX_UPDATE_FLAVOUR", {}).toStdString();
    return update::detectFlavour (facts);
}

bool offered() { return update::checksForUpdates (flavour()); }
bool automatic() { return loadSettings().automatic; }

void setAutomatic (bool on)
{
    auto s = loadSettings();
    s.automatic = on;
    saveSettings (s);
}

void setHost (Host h)
{
    std::scoped_lock lk (state().mu);
    state().host = std::move (h);
}

void startAutomaticCheck()
{
    if (! offered() || ! automatic())
        return;
    startCheck (false);
}

void checkNow() { startCheck (true); }

juce::String previousVersion()
{
    return juce::String::fromUTF8 (loadSettings().previous.c_str());
}

void goBack()
{
    juce::URL (juce::String (update::releasesPage)).launchInDefaultBrowser();
}

void shutdown()
{
    state().shuttingDown.store (true);
    state().cancelDownload.store (true);
}

void afterStart() {}
bool runApplyHelper (const juce::StringArray&) { return false; }

UpdateBar::UpdateBar()
{
    setVisible (false);
    message.setJustificationType (juce::Justification::centredLeft);
    message.setFont (theme::font (12.0f, true));
    addAndMakeVisible (message);

    notesButton.setButtonText (tr ("What's new"));
    notesButton.onClick = [] { showReleaseNotes(); };
    addAndMakeVisible (notesButton);

    updateButton.setButtonText (tr ("Download"));
    updateButton.onClick = [] {
        Phase ph;
        juce::File f;
        {
            std::scoped_lock lk (state().mu);
            ph = state().phase;
            f = state().downloadedFile;
        }
        if (ph == Phase::available || ph == Phase::failed)
            startDownload();
        else if (ph == Phase::downloading)
            state().cancelDownload.store (true);
        else if (ph == Phase::ready && f.existsAsFile())
        {
            installDownloadedUpdate (f);
        }
    };
    addAndMakeVisible (updateButton);

    otherButton.setButtonText (tr ("Open releases"));
    otherButton.onClick = [] {
        juce::String page (update::releasesPage);
        {
            std::scoped_lock lk (state().mu);
            if (! state().release.page.empty())
                page = juce::String::fromUTF8 (state().release.page.c_str());
        }
        juce::URL (page).launchInDefaultBrowser();
    };
    addChildComponent (otherButton);

    closeButton.setTooltip (tr ("Dismiss"));
    closeButton.onClick = [this] {
        {
            std::scoped_lock lk (state().mu);
            if (state().phase == Phase::available && state().release.version.valid)
            {
                auto s = loadSettings();
                s.skipped = state().release.version.text();
                saveSettings (s);
            }
            state().phase = Phase::idle;
        }
        refresh();
    };
    addAndMakeVisible (closeButton);

    state().addChangeListener (this);
}

UpdateBar::~UpdateBar()
{
    state().removeChangeListener (this);
}

void UpdateBar::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setColour (theme::colour::bg3);
    g.fillRect (b);
    if (progress >= 0.0f && progress <= 1.0f)
    {
        g.setColour (theme::colour::accent.withAlpha (0.20f));
        g.fillRect (b.withWidth (b.getWidth() * progress));
    }
    g.setColour (theme::colour::accent.withAlpha (0.65f));
    g.fillRect (0.0f, b.getBottom() - 1.0f, b.getWidth(), 1.0f);
}

void UpdateBar::resized()
{
    auto r = getLocalBounds().reduced (10, 3);
    closeButton.setBounds (r.removeFromRight (22));
    r.removeFromRight (6);
    if (otherButton.isVisible())
    {
        otherButton.setBounds (r.removeFromRight (110));
        r.removeFromRight (6);
    }
    if (updateButton.isVisible())
    {
        updateButton.setBounds (r.removeFromRight (126));
        r.removeFromRight (6);
    }
    if (notesButton.isVisible())
    {
        notesButton.setBounds (r.removeFromRight (92));
        r.removeFromRight (8);
    }
    message.setBounds (r);
}

void UpdateBar::showForSnapshot (int) {}

void UpdateBar::changeListenerCallback (juce::ChangeBroadcaster*)
{
    refresh();
}

void UpdateBar::refresh()
{
    Phase ph;
    update::Release rel;
    juce::String err;
    juce::File downloaded;
    float prog = -1.0f;
    {
        std::scoped_lock lk (state().mu);
        ph = state().phase;
        rel = state().release;
        err = state().error;
        downloaded = state().downloadedFile;
        prog = state().progress;
    }

    const bool show = ph == Phase::available || ph == Phase::downloading || ph == Phase::ready || ph == Phase::failed;
    progress = ph == Phase::downloading ? prog : -1.0f;
    const auto ver = juce::String::fromUTF8 (rel.version.text().c_str());

    if (ph == Phase::available)
    {
        message.setText (tr ("mixx {0} is available", { ver }), juce::dontSendNotification);
        notesButton.setVisible (! rel.body.empty());
        updateButton.setButtonText (tr ("Download"));
        updateButton.setVisible (true);
        otherButton.setVisible (false);
    }
    else if (ph == Phase::downloading)
    {
        const int pct = prog >= 0.0f ? juce::roundToInt (prog * 100.0f) : 0;
        message.setText (tr ("Downloading mixx {0}... ({1}%)", { ver, juce::String (pct) }), juce::dontSendNotification);
        notesButton.setVisible (false);
        updateButton.setButtonText (tr ("Cancel"));
        updateButton.setVisible (true);
        otherButton.setVisible (false);
    }
    else if (ph == Phase::ready)
    {
        const bool selfInstall = canSelfInstallFile (downloaded);
        message.setText (selfInstall ? tr ("mixx {0} is ready to install", { ver })
                                     : tr ("mixx {0} downloaded to Downloads", { ver }),
                         juce::dontSendNotification);
        notesButton.setVisible (false);
        updateButton.setButtonText (selfInstall ? tr ("Install & Restart") : tr ("Open"));
        updateButton.setVisible (true);
        otherButton.setVisible (false);
    }
    else if (ph == Phase::failed)
    {
        message.setText (tr ("Update failed: {0}", { err }), juce::dontSendNotification);
        notesButton.setVisible (false);
        updateButton.setButtonText (tr ("Retry"));
        updateButton.setVisible (true);
        otherButton.setVisible (true);
    }

    message.setColour (juce::Label::textColourId, theme::colour::textPrimary);
    const bool changed = isVisible() != show;
    setVisible (show);
    resized();
    repaint();
    if (changed && onVisibilityChanged)
        onVisibilityChanged();
}

void showReleaseNotes()
{
    update::Release rel;
    {
        std::scoped_lock lk (state().mu);
        rel = state().release;
    }
    if (! rel.version.valid)
        return;
    const auto lines = update::releaseNotes (rel.body);
    const auto body = juce::String::fromUTF8 (update::releaseNotesText (lines).c_str());
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
                                            tr ("What's new in mixx {0}", { juce::String::fromUTF8 (rel.version.text().c_str()) }),
                                            body.isNotEmpty() ? body : tr ("See release notes on GitHub."));
}

std::unique_ptr<juce::Component> makeReleaseNotesForSnapshot()
{
    return std::make_unique<juce::Component>();
}
} // namespace mixx::updater
