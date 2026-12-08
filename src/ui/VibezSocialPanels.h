#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <VibezMixxAssets.h>
#include "ui/FileChoosers.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "ui/VibezCreateExplorer.h"
#include "ui/WindowOwner.h"

#include <algorithm>
#include <functional>
#include <map>
#include <thread>
#include <vector>

namespace mixx
{

#ifndef MIXX_HAS_MODERN_WEBVIEW
 #if JUCE_WEB_BROWSER && (! JUCE_WINDOWS || JUCE_USE_WIN_WEBVIEW2 || JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING)
  #define MIXX_HAS_MODERN_WEBVIEW 1
 #else
  #define MIXX_HAS_MODERN_WEBVIEW 0
 #endif
#endif

namespace vibezsocial
{
inline juce::Colour bgMint()    { return juce::Colour (0xffebfaee); }
inline juce::Colour cardBg()    { return juce::Colour (0xfff7fdf8); }
inline juce::Colour subtleBg()  { return juce::Colour (0xffe1f3e5); }
inline juce::Colour borderCol() { return juce::Colour (0xffc4dec9); }
inline juce::Colour inkDark()   { return juce::Colour (0xff0f1712); }
inline juce::Colour inkMuted()  { return juce::Colour (0xff5c6f62); }
inline juce::Colour greenBtn()  { return juce::Colour (0xff00ff88); }

inline juce::var obj (std::initializer_list<std::pair<juce::Identifier, juce::var>> props)
{
    auto* d = new juce::DynamicObject();
    for (const auto& p : props)
        d->setProperty (p.first, p.second);
    return juce::var (d);
}

inline juce::String displayName (const juce::var& p)
{
    const auto n = p["name"].toString();
    return n.isNotEmpty() ? n : p["handle"].toString();
}

inline juce::String threadTitle (const juce::var& thread, const juce::String& ownId)
{
    if (thread["title"].toString().isNotEmpty())
        return thread["title"].toString();
    juce::StringArray names;
    if (auto* people = thread["participants"].getArray())
        for (const auto& p : *people)
            if (p["auth_user_id"].toString() != ownId)
                names.add (displayName (p));
    return names.isEmpty() ? juce::String ("Conversation") : names.joinIntoString (", ");
}

inline juce::String formatIsoShort (const juce::String& iso)
{
    if (iso.isEmpty())
        return {};
    const auto t = juce::Time::fromISO8601 (iso);
    if (t.toMilliseconds() <= 0)
        return {};
    const auto now = juce::Time::getCurrentTime();
    if (now.getYear() == t.getYear() && now.getDayOfYear() == t.getDayOfYear())
        return t.formatted ("%H:%M");
    return t.formatted ("%b %d, %H:%M");
}

class GoogleBtn : public juce::Button
{
public:
    juce::juce_wchar icon = 0;
    juce::String label;
    bool primary = false;
    bool toggled = false;

    GoogleBtn (juce::juce_wchar iconCp, const juce::String& text, bool isPrimary = false)
        : juce::Button (text.isNotEmpty() ? text : "btn"), icon (iconCp), label (text), primary (isPrimary)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void paintButton (juce::Graphics& g, bool hover, bool down) override
    {
        const auto b = getLocalBounds().toFloat().reduced (0.5f);
        auto bg = primary ? greenBtn() : (toggled ? juce::Colour (0xffd5f2dc) : subtleBg());
        if (down) bg = bg.darker (0.12f);
        else if (hover) bg = primary ? bg.brighter (0.08f) : bg.darker (0.05f);
        if (! isEnabled()) bg = bg.withAlpha (0.45f);
        g.setColour (bg);
        g.fillRoundedRectangle (b, 4.0f);
        if (! primary)
        {
            g.setColour (toggled ? juce::Colour (0xff00c86a) : borderCol());
            g.drawRoundedRectangle (b, 4.0f, 1.0f);
        }
        const auto fg = inkDark().withAlpha (isEnabled() ? 1.0f : 0.45f);
        if (label.isEmpty() && icon != 0)
        {
            icons::drawGoogle (g, icon, b.reduced (5.0f), fg);
            return;
        }
        auto content = b.reduced (8.0f, 0.0f);
        const auto f = juce::Font (juce::FontOptions (12.0f, juce::Font::bold));
        const float textW = juce::GlyphArrangement::getStringWidth (f, label);
        const float iconW = icon != 0 ? 15.0f : 0.0f;
        const float gap = (icon != 0 && label.isNotEmpty()) ? 5.0f : 0.0f;
        const float totalW = juce::jmin (content.getWidth(), iconW + gap + textW);
        auto row = content.withSizeKeepingCentre (totalW, content.getHeight());
        if (icon != 0)
        {
            icons::drawGoogle (g, icon, row.removeFromLeft (iconW).withSizeKeepingCentre (15.0f, 15.0f), fg);
            row.removeFromLeft (gap);
        }
        g.setColour (fg);
        g.setFont (f);
        g.drawFittedText (label, row.toNearestInt(), juce::Justification::centredLeft, 1, 0.85f);
    }
};
} // namespace vibezsocial

// =================================================================================================
// Live vibez.audio Notifications Panel & Window
// =================================================================================================
class VibezNotificationsPanel : public juce::Component,
                                private juce::Timer,
                                private juce::ListBoxModel
{
public:
    std::function<void(int)> onUnreadChanged;
    std::function<void()> onClose;

    VibezNotificationsPanel()
    {
        addAndMakeVisible (newBtn);
        addAndMakeVisible (historyBtn);
        addAndMakeVisible (markReadBtn);
        addAndMakeVisible (refreshBtn);
        addAndMakeVisible (settingsBtn);
        addAndMakeVisible (closeBtn);
        addAndMakeVisible (list);
        addAndMakeVisible (statusLabel);

        newBtn.toggled = true;
        newBtn.onClick = [this] { showHistory = false; newBtn.toggled = true; historyBtn.toggled = false; rebuild(); };
        historyBtn.onClick = [this] { showHistory = true; newBtn.toggled = false; historyBtn.toggled = true; rebuild(); };
        refreshBtn.onClick = [this] { fetch (true); };
        markReadBtn.onClick = [this] { markAllRead(); };
        settingsBtn.onClick = [] { juce::URL (vibezapi::apiUrl ("/#settings")).launchInDefaultBrowser(); };
        closeBtn.onClick = [this] { if (onClose) onClose(); };

        list.setRowHeight (68);
        list.setColour (juce::ListBox::backgroundColourId, vibezsocial::cardBg());
        list.setColour (juce::ListBox::outlineColourId, vibezsocial::borderCol());
        list.setOutlineThickness (1);

        statusLabel.setFont (juce::Font (juce::FontOptions (11.5f)));
        statusLabel.setColour (juce::Label::textColourId, vibezsocial::inkMuted());

        session = vibezapi::loadSession();
        fetch (true);
        startTimer (30000);
    }

    void refreshNow() { session = vibezapi::loadSession(); fetch (true); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (vibezsocial::bgMint());
        icons::drawGoogle (g, 0xe7f5, { 16.0f, 14.0f, 24.0f, 24.0f }, vibezsocial::inkDark());
        g.setColour (vibezsocial::inkDark());
        g.setFont (juce::Font (juce::FontOptions (20.0f, juce::Font::bold)));
        g.drawText ("Notifications", 46, 12, 220, 28, juce::Justification::centredLeft);

        g.setColour (vibezsocial::inkMuted());
        g.setFont (juce::Font (juce::FontOptions (11.5f)));
        g.drawText (session.signedIn ? ("Signed in as @" + session.username) : "Not signed in to vibez.audio",
                    18, 40, getWidth() - 36, 16, juce::Justification::centredLeft);
    }

    void resized() override
    {
        const int w = getWidth(), h = getHeight();
        closeBtn.setBounds (w - 44, 14, 28, 28);
        refreshBtn.setBounds (w - 78, 14, 28, 28);
        settingsBtn.setBounds (w - 112, 14, 28, 28);
        newBtn.setBounds (16, 66, 76, 28);
        historyBtn.setBounds (98, 66, 92, 28);
        markReadBtn.setBounds (w - 134, 66, 118, 28);
        list.setBounds (16, 102, w - 32, juce::jmax (60, h - 138));
        statusLabel.setBounds (16, h - 28, w - 32, 20);
    }

private:
    vibezapi::Session session;
    juce::var data;
    std::vector<juce::var> rows;
    bool showHistory = false, loading = false;

    vibezsocial::GoogleBtn newBtn { 0xe7f5, "New" };
    vibezsocial::GoogleBtn historyBtn { 0xe8b3, "History" };
    vibezsocial::GoogleBtn markReadBtn { 0xe668, "Mark read" };
    vibezsocial::GoogleBtn refreshBtn { 0xe5d5, "" };
    vibezsocial::GoogleBtn settingsBtn { 0xe8b8, "" };
    vibezsocial::GoogleBtn closeBtn { 0xe5cd, "" };
    juce::ListBox list { "Notifications", this };
    juce::Label statusLabel;

    void timerCallback() override { fetch (false); }

    void fetch (bool showLoading)
    {
        if (loading || ! session.signedIn)
        {
            if (! session.signedIn)
                statusLabel.setText ("Sign in to vibez.audio to see notifications.", juce::dontSendNotification);
            return;
        }
        loading = true;
        if (showLoading)
            statusLabel.setText ("Loading notifications...", juce::dontSendNotification);
        auto sess = session;
        std::thread ([safe = juce::Component::SafePointer<VibezNotificationsPanel> (this), sess, showLoading]() mutable {
            juce::var res;
            const juce::Result r = vibezapi::postApi (vibezapi::apiUrl ("/api/mixx/notifications/list"), vibezapi::bearerToken (sess), {}, res);
            juce::MessageManager::callAsync ([safe, r, res, showLoading, sess] {
                if (safe == nullptr) return;
                safe->loading = false;
                safe->session = sess;
                if (r.failed())
                {
                    if (showLoading)
                        safe->statusLabel.setText (r.getErrorMessage(), juce::dontSendNotification);
                    return;
                }
                safe->data = res;
                safe->rebuild();
                if (safe->onUnreadChanged)
                    safe->onUnreadChanged ((int) res["unreadCount"]);
            });
        }).detach();
    }

    void markAllRead()
    {
        if (loading || ! session.signedIn) return;
        loading = true;
        statusLabel.setText ("Marking all read...", juce::dontSendNotification);
        auto sess = session;
        juce::StringArray ids;
        if (auto* arr = data["notifications"].getArray())
            for (const auto& it : *arr)
                if (it["id"].toString().isNotEmpty())
                    ids.add (it["id"].toString());
        std::thread ([safe = juce::Component::SafePointer<VibezNotificationsPanel> (this), sess, ids]() mutable {
            juce::ignoreUnused (ids);
            juce::var res;
            const juce::Result r = vibezapi::postApi (vibezapi::apiUrl ("/api/mixx/notifications/read"), vibezapi::bearerToken (sess), {}, res);
            juce::MessageManager::callAsync ([safe, r] {
                if (safe == nullptr) return;
                safe->loading = false;
                if (r.wasOk()) safe->fetch (true);
                else safe->statusLabel.setText (r.getErrorMessage(), juce::dontSendNotification);
            });
        }).detach();
    }

    void rebuild()
    {
        rows.clear();
        if (auto* arr = data[showHistory ? "history" : "notifications"].getArray())
            for (const auto& item : *arr)
                if (showHistory || item["read_at"].isVoid() || item["read_at"].toString().isEmpty())
                    rows.push_back (item);
        list.updateContent();
        list.repaint();
        markReadBtn.setEnabled ((int) data["unreadCount"] > 0 && ! loading);
        statusLabel.setText (rows.empty()
                                 ? (showHistory ? "No past notifications yet." : "You're all caught up.")
                                 : (juce::String ((int) rows.size()) + " notification" + (rows.size() == 1 ? "" : "s")),
                             juce::dontSendNotification);
        repaint();
    }

    int getNumRows() override { return (int) rows.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (row < 0 || row >= (int) rows.size()) return;
        const auto& item = rows[(size_t) row];
        g.fillAll (selected ? juce::Colour (0xffdff5e4) : vibezsocial::cardBg());
        g.setColour (vibezsocial::borderCol().withAlpha (0.6f));
        g.drawHorizontalLine (h - 1, 10.0f, (float) w - 10.0f);

        const bool unread = item["read_at"].isVoid() || item["read_at"].toString().isEmpty();
        if (unread)
        {
            g.setColour (vibezsocial::greenBtn().darker (0.15f));
            g.fillEllipse (10.0f, (float) h * 0.5f - 4.0f, 8.0f, 8.0f);
        }
        g.setColour (vibezsocial::inkDark());
        g.setFont (juce::Font (juce::FontOptions (12.5f, unread ? juce::Font::bold : juce::Font::plain)));
        g.drawFittedText (item["message"].toString(), 26, 8, w - 38, h - 28, juce::Justification::centredLeft, 2);

        g.setColour (vibezsocial::inkMuted());
        g.setFont (juce::Font (juce::FontOptions (10.5f)));
        g.drawText (vibezsocial::formatIsoShort (item["inserted_at"].toString()), 26, h - 22, w - 38, 16, juce::Justification::centredLeft);
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        if (row < 0 || row >= (int) rows.size()) return;
        const auto href = rows[(size_t) row]["href"].toString();
        if (href.startsWith ("/") && ! href.startsWith ("//"))
            juce::URL (vibezapi::apiUrl (href)).launchInDefaultBrowser();
    }
};

class VibezNotificationsWindow : public juce::DocumentWindow
{
public:
    explicit VibezNotificationsWindow (std::function<void(int)> onUnreadChanged)
        : juce::DocumentWindow ("vibez.audio / Notifications", vibezsocial::bgMint(),
                                juce::DocumentWindow::closeButton | juce::DocumentWindow::minimiseButton)
    {
        setUsingNativeTitleBar (true);
        panel = new VibezNotificationsPanel();
        panel->onUnreadChanged = std::move (onUnreadChanged);
        setContentOwned (panel, false);
        setResizable (true, false);
        centreWithSize (460, 560);
        setVisible (true);
        toFront (true);
    }

    void refreshNow() { if (panel) panel->refreshNow(); }
    void closeButtonPressed() override { setVisible (false); }

private:
    VibezNotificationsPanel* panel = nullptr;
};

// =================================================================================================
// Live vibez.audio Messages (DMs) Panel & Window — with 1-click "Share current project"
// =================================================================================================
class VibezMessagesPanel : public juce::Component,
                           private juce::Timer,
                           private juce::ListBoxModel
{
public:
    struct Callbacks
    {
        std::function<bool(const juce::File& targetFolder, const juce::String& title, juce::File& writtenZip)> onPackageCurrentProject;
        std::function<juce::String()> currentProjectName;
        std::function<double()> currentProjectBpm;
        std::function<void(const juce::File&)> onOpenProject;
    };

    std::function<void()> onClose;

    explicit VibezMessagesPanel (Callbacks cb) : callbacks (std::move (cb))
    {
        addAndMakeVisible (backBtn);
        addAndMakeVisible (newDmBtn);
        addAndMakeVisible (refreshBtn);
        addAndMakeVisible (closeBtn);
        addAndMakeVisible (searchBox);
        addAndMakeVisible (list);
        addAndMakeVisible (draftBox);
        addAndMakeVisible (shareProjectBtn);
        addAndMakeVisible (attachAudioBtn);
        addAndMakeVisible (sendBtn);
        addAndMakeVisible (statusLabel);

        auto styleEditor = [] (juce::TextEditor& e, const juce::String& hint) {
            e.setColour (juce::TextEditor::backgroundColourId, vibezsocial::cardBg());
            e.setColour (juce::TextEditor::textColourId, vibezsocial::inkDark());
            e.setColour (juce::TextEditor::outlineColourId, vibezsocial::borderCol());
            e.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (0xff00c86a));
            e.setFont (juce::Font (juce::FontOptions (12.5f)));
            e.setTextToShowWhenEmpty (hint, vibezsocial::inkMuted());
            e.setIndents (10, 8);
        };
        styleEditor (searchBox, "Search conversations...");
        styleEditor (draftBox, "Message or paste a track link...");
        draftBox.setMultiLine (true);
        draftBox.setReturnKeyStartsNewLine (false);
        draftBox.onReturnKey = [this] { sendMessage(); };

        backBtn.onClick = [this] { showHome(); };
        newDmBtn.onClick = [this] { view = View::compose; searchBox.setText ({}, false); searchBox.setTextToShowWhenEmpty ("Search people on vibez.audio...", vibezsocial::inkMuted()); suggestPeople(); updateView(); searchBox.grabKeyboardFocus(); };
        refreshBtn.onClick = [this] { refreshThreads (true); };
        closeBtn.onClick = [this] { if (onClose) onClose(); };
        sendBtn.onClick = [this] { sendMessage(); };
        attachAudioBtn.onClick = [this] { chooseAudioFile(); };
        shareProjectBtn.onClick = [this] { shareCurrentProject(); };

        searchBox.onTextChange = [this] {
            if (view == View::home) { filterThreads(); list.updateContent(); repaint(); }
            else if (view == View::compose) searchCountdown = 2;
        };

        list.setColour (juce::ListBox::backgroundColourId, vibezsocial::cardBg());
        list.setColour (juce::ListBox::outlineColourId, vibezsocial::borderCol());
        list.setOutlineThickness (1);

        statusLabel.setFont (juce::Font (juce::FontOptions (11.5f)));
        statusLabel.setColour (juce::Label::textColourId, vibezsocial::inkMuted());

        session = vibezapi::loadSession();
        // Extract user id from JWT payload if present
        ownUserId = loadOwnUserId();
        updateView();
        refreshThreads (true);
        startTimer (250);
    }

    void refreshNow() { session = vibezapi::loadSession(); ownUserId = loadOwnUserId(); refreshThreads (true); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (vibezsocial::bgMint());
        icons::drawGoogle (g, 0xe0cb, { 16.0f, 14.0f, 24.0f, 24.0f }, vibezsocial::inkDark());
        g.setColour (vibezsocial::inkDark());
        g.setFont (juce::Font (juce::FontOptions (20.0f, juce::Font::bold)));
        const juce::String heading = view == View::compose ? "New Message"
                                   : view == View::thread  ? vibezsocial::threadTitle (activeThread, ownUserId)
                                                           : "Messages";
        g.drawFittedText (heading, 46, 12, getWidth() - 220, 28, juce::Justification::centredLeft, 1);

        g.setColour (vibezsocial::inkMuted());
        g.setFont (juce::Font (juce::FontOptions (11.5f)));
        const juce::String sub = session.signedIn
            ? (view == View::thread ? "Direct message · Share tracks or your current mixx project"
                                    : ("Signed in as @" + session.username))
            : "Not signed in to vibez.audio";
        g.drawText (sub, 18, 42, getWidth() - 36, 16, juce::Justification::centredLeft);
    }

    void resized() override
    {
        const int w = getWidth(), h = getHeight();
        closeBtn.setBounds (w - 42, 14, 28, 28);
        refreshBtn.setBounds (w - 76, 14, 28, 28);
        if (view == View::home)
        {
            newDmBtn.setBounds (w - 190, 14, 108, 28);
            backBtn.setBounds (0, 0, 0, 0);
        }
        else
        {
            backBtn.setBounds (w - 156, 14, 74, 28);
            newDmBtn.setBounds (0, 0, 0, 0);
        }

        const bool showSearch = (view == View::home || view == View::compose);
        searchBox.setBounds (showSearch ? juce::Rectangle<int> (16, 66, w - 32, 32) : juce::Rectangle<int>());
        const int listTop = showSearch ? 106 : 66;
        const int bottomReserve = (view == View::thread) ? 132 : 36;
        list.setBounds (16, listTop, w - 32, juce::jmax (80, h - listTop - bottomReserve));

        if (view == View::thread)
        {
            draftBox.setBounds (16, h - 122, w - 32, 46);
            shareProjectBtn.setBounds (16, h - 68, 174, 30);
            attachAudioBtn.setBounds (198, h - 68, 116, 30);
            sendBtn.setBounds (w - 98, h - 68, 82, 30);
        }
        else
        {
            draftBox.setBounds (0, 0, 0, 0);
            shareProjectBtn.setBounds (0, 0, 0, 0);
            attachAudioBtn.setBounds (0, 0, 0, 0);
            sendBtn.setBounds (0, 0, 0, 0);
        }
        statusLabel.setBounds (16, h - 28, w - 32, 20);
    }

private:
    enum class View { home, thread, compose };
    struct EntryRow
    {
        juce::String entryId, text, title, url, senderId, time;
        int attachment = -1;
        bool downloadable = false, own = false;
    };

    Callbacks callbacks;
    vibezapi::Session session;
    juce::String ownUserId, threadId;
    juce::var activeThread;
    View view = View::home;
    bool busy = false, listLoading = false;
    int ticks = 0, searchCountdown = 0;

    std::vector<juce::var> threads, peopleResults;
    std::vector<int> visibleThreads;
    std::vector<EntryRow> entries;
    std::map<juce::String, juce::String> previews;
    std::map<juce::String, juce::File> downloadedFiles;
    std::unique_ptr<juce::FileChooser> fileChooser;

    vibezsocial::GoogleBtn backBtn { 0xe5c4, "Back" };
    vibezsocial::GoogleBtn newDmBtn { 0xe266, "New DM", true };
    vibezsocial::GoogleBtn refreshBtn { 0xe5d5, "" };
    vibezsocial::GoogleBtn closeBtn { 0xe5cd, "" };
    vibezsocial::GoogleBtn shareProjectBtn { 0xe2c3, "Share current project", true };
    vibezsocial::GoogleBtn attachAudioBtn { 0xeb82, "Audio file" };
    vibezsocial::GoogleBtn sendBtn { 0xe163, "Send", true };
    juce::TextEditor searchBox, draftBox;
    juce::ListBox list { "Messages", this };
    juce::Label statusLabel;

    static juce::String loadOwnUserId()
    {
        const auto s = vibezapi::loadSession();
        if (s.uid.isNotEmpty())
            return s.uid;
        const auto f = vibezapi::sessionFile();
        if (! f.existsAsFile()) return {};
        const auto json = juce::JSON::parse (f);
        const auto lease = json["lease"].toString();
        if (! lease.containsChar ('.')) return {};
        auto b64 = lease.upToFirstOccurrenceOf (".", false, false).replaceCharacter ('-', '+').replaceCharacter ('_', '/');
        while (b64.length() % 4 != 0) b64 += "=";
        juce::MemoryOutputStream out;
        if (juce::Base64::convertFromBase64 (out, b64))
        {
            const auto payload = juce::JSON::parse (juce::String::fromUTF8 ((const char*) out.getData(), (int) out.getDataSize()));
            if (payload.isObject())
                return payload["sub"].toString().isNotEmpty() ? payload["sub"].toString() : payload["user_id"].toString();
        }
        return {};
    }

    void showStatus (const juce::String& s) { statusLabel.setText (s, juce::dontSendNotification); }

    void showHome()
    {
        view = View::home;
        searchBox.setText ({}, false);
        searchBox.setTextToShowWhenEmpty ("Search conversations...", vibezsocial::inkMuted());
        filterThreads();
        updateView();
    }

    void updateView()
    {
        const bool inChat = (view == View::thread);
        backBtn.setVisible (view != View::home);
        newDmBtn.setVisible (view == View::home);
        searchBox.setVisible (view == View::home || view == View::compose);
        draftBox.setVisible (inChat);
        shareProjectBtn.setVisible (inChat);
        attachAudioBtn.setVisible (inChat);
        sendBtn.setVisible (inChat);
        const bool ready = inChat && session.signedIn && threadId.isNotEmpty() && ! busy;
        sendBtn.setEnabled (ready);
        shareProjectBtn.setEnabled (ready);
        attachAudioBtn.setEnabled (ready);
        list.setRowHeight (inChat ? 92 : (view == View::home ? 68 : 58));
        list.deselectAllRows();
        list.updateContent();
        list.repaint();
        resized();
        repaint();
    }

    void filterThreads()
    {
        visibleThreads.clear();
        const auto q = searchBox.getText().trim().toLowerCase();
        for (int i = 0; i < (int) threads.size(); ++i)
        {
            auto t = vibezsocial::threadTitle (threads[(size_t) i], ownUserId);
            if (auto* people = threads[(size_t) i]["participants"].getArray())
                for (const auto& p : *people)
                    t += " " + vibezsocial::displayName (p) + " " + p["handle"].toString();
            if (q.isEmpty() || t.toLowerCase().contains (q))
                visibleThreads.push_back (i);
        }
    }

    void suggestPeople()
    {
        peopleResults.clear();
        juce::StringArray ids;
        for (const auto& t : threads)
            if (auto* people = t["participants"].getArray())
                for (const auto& p : *people)
                {
                    const auto id = p["auth_user_id"].toString();
                    if (id.isNotEmpty() && id != ownUserId && ! ids.contains (id))
                    {
                        ids.add (id);
                        peopleResults.push_back (p);
                    }
                }
    }

    void runInbox (const juce::String& action, juce::var body, std::function<void(const juce::var&)> onOk, bool reportErr = true)
    {
        if (! session.signedIn) return;
        auto sess = session;
        std::thread ([safe = juce::Component::SafePointer<VibezMessagesPanel> (this), sess, action, body, onOk = std::move (onOk), reportErr]() mutable {
            juce::var res;
            const juce::Result r = vibezapi::postApi (vibezapi::apiUrl ("/api/mixx/inbox/" + action), vibezapi::bearerToken (sess), body, res);
            juce::MessageManager::callAsync ([safe, r, res, onOk, reportErr, sess] {
                if (safe == nullptr) return;
                safe->session = sess;
                if (r.failed())
                {
                    safe->listLoading = false;
                    safe->busy = false;
                    safe->updateView();
                    if (reportErr) safe->showStatus (r.getErrorMessage());
                    return;
                }
                onOk (res);
            });
        }).detach();
    }

    void refreshThreads (bool showLoading)
    {
        if (listLoading || ! session.signedIn)
        {
            if (! session.signedIn) showStatus ("Sign in to vibez.audio to open Messages.");
            return;
        }
        listLoading = true;
        if (showLoading) showStatus ("Loading conversations...");
        runInbox ("list", {}, [this, showLoading] (const juce::var& data) {
            listLoading = false;
            threads.clear();
            if (auto* arr = data["threads"].getArray())
            {
                for (const auto& row : *arr)
                {
                    threads.push_back (row);
                    const auto pv = row["preview"];
                    if (pv.isObject())
                    {
                        juce::String sender = pv["sender_user_id"].toString() == ownUserId ? "You" : "vibez member";
                        if (auto* ppl = row["participants"].getArray())
                            for (const auto& p : *ppl)
                                if (p["auth_user_id"].toString() == pv["sender_user_id"].toString() && sender != "You")
                                    sender = vibezsocial::displayName (p);
                        previews[row["id"].toString()] = sender + ": " + pv["text"].toString();
                    }
                    if (row["id"].toString() == threadId)
                        activeThread = row;
                }
            }
            filterThreads();
            showStatus (threads.empty() ? "No conversations yet. Click New DM to start one." : "");
            if (view == View::thread) loadMessages (showLoading);
            else updateView();
        }, showLoading);
    }

    void openThread (const juce::String& id)
    {
        view = View::thread;
        threadId = id;
        entries.clear();
        activeThread = juce::var();
        for (const auto& row : threads)
            if (row["id"].toString() == id) { activeThread = row; break; }
        updateView();
        loadMessages (true);
    }

    void loadMessages (bool scrollToEnd)
    {
        if (threadId.isEmpty()) return;
        const auto cur = threadId;
        if (scrollToEnd) showStatus ("Loading messages...");
        runInbox ("messages", vibezsocial::obj ({ { "threadId", cur } }), [this, cur, scrollToEnd] (const juce::var& data) {
            if (cur != threadId) return;
            if (data["thread"].isObject()) activeThread = data["thread"];
            std::vector<EntryRow> next;
            if (auto* arr = data["entries"].getArray())
            {
                for (const auto& e : *arr)
                {
                    EntryRow base;
                    base.entryId = e["id"].toString();
                    base.text = e["text"].toString();
                    base.senderId = e["sender_user_id"].toString();
                    base.own = (base.senderId == ownUserId);
                    base.time = vibezsocial::formatIsoShort (e["inserted_at"].toString());
                    bool added = false;
                    if (auto* atts = e["attachments"].getArray())
                    {
                        for (int idx = 0; idx < atts->size(); ++idx)
                        {
                            const auto& a = atts->getReference (idx);
                            const auto type = a["type"].toString();
                            if (type != "audio" && type != "track") continue;
                            auto row = base;
                            row.attachment = idx;
                            row.title = a[type == "audio" ? "filename" : "title"].toString();
                            row.url = a["url"].toString();
                            row.downloadable = (type == "audio") || (bool) a["downloadable"];
                            next.push_back (row);
                            added = true;
                        }
                    }
                    if (! added) next.push_back (base);
                }
            }
            const bool grew = next.size() > entries.size();
            entries = std::move (next);
            list.updateContent();
            list.repaint();
            showStatus ("");
            if ((scrollToEnd || grew) && ! entries.empty())
                list.scrollToEnsureRowIsOnscreen ((int) entries.size() - 1);
        }, scrollToEnd);
    }

    void sendMessage()
    {
        const auto text = draftBox.getText().trim();
        if (busy || text.isEmpty() || threadId.isEmpty()) return;
        busy = true;
        updateView();
        showStatus ("Sending...");
        const auto cur = threadId;
        runInbox ("send", vibezsocial::obj ({ { "threadId", cur }, { "text", text } }), [this, cur, text] (const juce::var&) {
            busy = false;
            if (threadId == cur && draftBox.getText().trim() == text)
                draftBox.clear();
            updateView();
            showStatus ("Sent");
            loadMessages (true);
        });
    }

    void shareCurrentProject()
    {
        if (busy || threadId.isEmpty() || ! callbacks.onPackageCurrentProject) return;
        const auto title = (callbacks.currentProjectName && callbacks.currentProjectName().isNotEmpty())
                               ? callbacks.currentProjectName()
                               : juce::String ("mixx-project");
        const double bpm = callbacks.currentProjectBpm ? callbacks.currentProjectBpm() : 120.0;
        const auto destDir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("vibez.audio");
        destDir.createDirectory();
        juce::File zipFile;
        if (! callbacks.onPackageCurrentProject (destDir, title, zipFile) || ! zipFile.existsAsFile())
        {
            showStatus ("Could not package current project.");
            return;
        }
        busy = true;
        updateView();
        const auto cur = threadId;
        const auto extraNote = draftBox.getText().trim();
        showStatus ("Uploading \"" + title + "\" to vibez.audio...");
        const auto secret = vibezapi::bearerToken (session);
        std::thread ([safe = juce::Component::SafePointer<VibezMessagesPanel> (this), secret, cur, zipFile, title, bpm, extraNote] {
            juce::var saved;
            auto r = vibezapi::uploadProjectToCloud (secret, zipFile, title, bpm, saved);
            zipFile.deleteFile();
            if (r.wasOk())
            {
                const auto projId = saved["project"]["id"].toString().isNotEmpty()
                                        ? saved["project"]["id"].toString()
                                        : saved["id"].toString();
                juce::String msg = "Shared mixx project: " + title + " (" + juce::String ((int) std::round (bpm)) + " BPM)";
                if (extraNote.isNotEmpty())
                    msg += "\n" + extraNote;
                if (projId.isNotEmpty())
                    msg += "\n" + vibezapi::apiUrl ("/#mixx-project=" + projId);
                juce::var sendRes;
                r = vibezapi::postApi (vibezapi::apiUrl ("/api/mixx/inbox/send"), secret,
                                       vibezsocial::obj ({ { "threadId", cur }, { "text", msg } }), sendRes);
            }
            juce::MessageManager::callAsync ([safe, cur, r, title] {
                if (safe == nullptr) return;
                safe->busy = false;
                if (r.wasOk())
                {
                    safe->draftBox.clear();
                    safe->showStatus ("Shared \"" + title + "\" in DM!");
                    safe->loadMessages (true);
                }
                else
                {
                    safe->showStatus ("Share failed: " + r.getErrorMessage());
                }
                safe->updateView();
            });
        }).detach();
    }

    void chooseAudioFile()
    {
        if (busy || threadId.isEmpty()) return;
        fileChooser = std::make_unique<juce::FileChooser> ("Share an audio file", juce::File(), "*.wav;*.mp3;*.m4a");
        fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe = juce::Component::SafePointer<VibezMessagesPanel> (this)] (const juce::FileChooser& fc) {
                                      if (safe == nullptr) return;
                                      const auto f = fc.getResult();
                                      if (f.existsAsFile()) safe->uploadAudioToDm (f);
                                  });
    }

    void uploadAudioToDm (const juce::File& file)
    {
        if (busy || threadId.isEmpty()) return;
        busy = true;
        updateView();
        showStatus ("Uploading " + file.getFileName() + "...");
        const auto secret = vibezapi::bearerToken (session);
        const auto cur = threadId;
        const auto text = draftBox.getText().trim();
        std::thread ([safe = juce::Component::SafePointer<VibezMessagesPanel> (this), secret, cur, text, file] {
            juce::var data;
            auto r = vibezapi::postApi (vibezapi::apiUrl ("/api/mixx/inbox/upload"), secret,
                                        vibezsocial::obj ({ { "threadId", cur }, { "filename", file.getFileName() }, { "size", file.getSize() } }), data);
            if (r.wasOk())
            {
                juce::MemoryBlock bytes;
                if (! file.loadFileAsData (bytes))
                    r = juce::Result::fail ("Could not read audio file.");
                else
                {
                    int code = 0;
                    auto putOpts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                                       .withHttpRequestCmd ("PUT")
                                       .withNumRedirectsToFollow (0)
                                       .withConnectionTimeoutMs (120000)
                                       .withStatusCode (&code)
                                       .withExtraHeaders ("Content-Type: " + data["contentType"].toString() + "\r\n");
                    auto putStream = juce::URL (data["uploadUrl"].toString()).withPOSTData (bytes).createInputStream (putOpts);
                    if (putStream == nullptr || code < 200 || code >= 300)
                        r = juce::Result::fail ("Audio upload failed (HTTP " + juce::String (code) + ").");
                    else
                    {
                        juce::var fin;
                        r = vibezapi::postApi (vibezapi::apiUrl ("/api/mixx/inbox/finalize"), secret,
                                               vibezsocial::obj ({ { "ticket", data["ticket"] }, { "text", text } }), fin);
                    }
                }
            }
            juce::MessageManager::callAsync ([safe, cur, r] {
                if (safe == nullptr) return;
                safe->busy = false;
                if (r.wasOk()) { safe->draftBox.clear(); safe->showStatus ("Audio shared!"); safe->loadMessages (true); }
                else safe->showStatus (r.getErrorMessage());
                safe->updateView();
            });
        }).detach();
    }

    void startForPerson (const juce::var& person)
    {
        const auto id = person["auth_user_id"].toString();
        if (id.isEmpty() || id == ownUserId) return;
        for (const auto& t : threads)
            if (! (bool) t["is_group"] && (t["user_one_id"].toString() == id || t["user_two_id"].toString() == id))
            {
                openThread (t["id"].toString());
                return;
            }
        showStatus ("Opening conversation...");
        runInbox ("start", vibezsocial::obj ({ { "targetId", id }, { "title", vibezsocial::displayName (person) } }), [this, person] (const juce::var& data) {
            juce::Array<juce::var> ppl;
            ppl.add (person);
            threads.push_back (vibezsocial::obj ({ { "id", data["threadId"] }, { "is_group", false }, { "participants", juce::var (ppl) } }));
            openThread (data["threadId"].toString());
            refreshThreads (false);
        });
    }

    juce::String senderName (const EntryRow& row) const
    {
        if (row.own) return "You";
        if (auto* ppl = activeThread["participants"].getArray())
            for (const auto& p : *ppl)
                if (p["auth_user_id"].toString() == row.senderId)
                    return vibezsocial::displayName (p);
        return "vibez member";
    }

    void timerCallback() override
    {
        if (! isVisible() || ! session.signedIn) return;
        if (searchCountdown > 0 && --searchCountdown == 0 && view == View::compose)
        {
            const auto q = searchBox.getText().trim();
            if (q.length() < 2) { suggestPeople(); updateView(); }
            else
            {
                showStatus ("Searching people...");
                runInbox ("people", vibezsocial::obj ({ { "query", q } }), [this] (const juce::var& data) {
                    peopleResults.clear();
                    if (auto* arr = data["people"].getArray())
                        for (const auto& p : *arr) peopleResults.push_back (p);
                    showStatus (peopleResults.empty() ? "No people found." : "");
                    updateView();
                });
            }
        }
        if (++ticks % 40 == 0)
        {
            if (view == View::thread) loadMessages (false);
            if (ticks % 120 == 0 || view == View::home) refreshThreads (false);
        }
    }

    int getNumRows() override
    {
        return view == View::home ? (int) visibleThreads.size()
             : view == View::compose ? (int) peopleResults.size()
                                     : (int) entries.size();
    }

    void paintListBoxItem (int index, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (index < 0 || index >= getNumRows()) return;
        if (view != View::thread)
        {
            g.fillAll (selected ? juce::Colour (0xffdff5e4) : vibezsocial::cardBg());
            g.setColour (vibezsocial::borderCol().withAlpha (0.6f));
            g.drawHorizontalLine (h - 1, 10.0f, (float) w - 10.0f);

            // Avatar circle with Google person icon
            const juce::Rectangle<float> av (12.0f, (float) (h - 38) * 0.5f, 38.0f, 38.0f);
            g.setColour (vibezsocial::subtleBg());
            g.fillEllipse (av);
            icons::drawGoogle (g, 0xf0d3, av.reduced (8.0f), vibezsocial::inkDark());

            juce::String title, detail, timeText;
            if (view == View::home)
            {
                const auto& t = threads[(size_t) visibleThreads[(size_t) index]];
                title = vibezsocial::threadTitle (t, ownUserId);
                const auto it = previews.find (t["id"].toString());
                detail = it != previews.end() ? it->second : "Open conversation";
                timeText = vibezsocial::formatIsoShort (t["updated_at"].toString());
            }
            else
            {
                const auto& p = peopleResults[(size_t) index];
                title = vibezsocial::displayName (p);
                const auto handle = p["handle"].toString();
                detail = handle.isNotEmpty() ? ("@" + handle.trimCharactersAtStart ("@")) : "vibez member";
            }

            g.setColour (vibezsocial::inkDark());
            g.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
            g.drawFittedText (title, 60, 10, w - 135, 20, juce::Justification::centredLeft, 1);

            g.setColour (vibezsocial::inkMuted());
            g.setFont (juce::Font (juce::FontOptions (11.5f)));
            g.drawFittedText (detail, 60, 32, w - 76, 20, juce::Justification::centredLeft, 1);

            if (timeText.isNotEmpty())
            {
                g.setFont (juce::Font (juce::FontOptions (10.0f)));
                g.drawText (timeText, w - 82, 10, 70, 18, juce::Justification::centredRight);
            }
            return;
        }

        // Thread message bubble
        const auto& row = entries[(size_t) index];
        g.fillAll (vibezsocial::cardBg());
        const int left = row.own ? juce::jmax (56, w / 5) : 12;
        const int right = row.own ? (w - 12) : (w - juce::jmax (36, w / 8));
        const juce::Rectangle<float> bubble ((float) left, 5.0f, (float) (right - left), (float) (h - 10));
        g.setColour (row.own ? juce::Colour (0xffd5f7e0) : vibezsocial::subtleBg());
        g.fillRoundedRectangle (bubble, 10.0f);
        g.setColour (row.own ? juce::Colour (0xff00c86a).withAlpha (0.45f) : vibezsocial::borderCol());
        g.drawRoundedRectangle (bubble, 10.0f, 1.0f);

        g.setColour (vibezsocial::inkDark());
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.drawFittedText (senderName (row), left + 10, 9, right - left - 76, 16, juce::Justification::centredLeft, 1);

        g.setColour (vibezsocial::inkMuted());
        g.setFont (juce::Font (juce::FontOptions (10.0f)));
        g.drawText (row.time, right - 68, 9, 58, 16, juce::Justification::centredRight);

        g.setColour (vibezsocial::inkDark());
        g.setFont (juce::Font (juce::FontOptions (12.0f)));
        g.drawFittedText (row.text, left + 10, 27, right - left - 20, row.attachment >= 0 ? 28 : (h - 38), juce::Justification::topLeft, 3);

        if (row.attachment >= 0)
        {
            const juce::Rectangle<float> att ((float) left + 10, (float) h - 34, (float) (right - left - 20), 22.0f);
            g.setColour (vibezsocial::cardBg());
            g.fillRoundedRectangle (att, 5.0f);
            icons::drawGoogle (g, 0xeb82, att.withWidth (20.0f).reduced (2.0f), vibezsocial::inkDark());
            g.setColour (vibezsocial::inkDark());
            g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
            g.drawFittedText (row.title.isNotEmpty() ? row.title : "Audio attachment", att.withTrimmedLeft (22.0f).toNearestInt(), juce::Justification::centredLeft, 1);
        }
    }

    void listBoxItemClicked (int index, const juce::MouseEvent&) override
    {
        if (index < 0 || index >= getNumRows()) return;
        if (view == View::home) { openThread (threads[(size_t) visibleThreads[(size_t) index]]["id"].toString()); return; }
        if (view == View::compose) { startForPerson (peopleResults[(size_t) index]); return; }
        const auto& row = entries[(size_t) index];
        if (row.attachment >= 0 && row.url.startsWith ("https://"))
            juce::URL (row.url).launchInDefaultBrowser();
    }
};

class VibezMessagesWindow : public juce::DocumentWindow
{
public:
    explicit VibezMessagesWindow (VibezMessagesPanel::Callbacks cb)
        : juce::DocumentWindow ("vibez.audio / Messages", vibezsocial::bgMint(),
                                juce::DocumentWindow::closeButton | juce::DocumentWindow::minimiseButton)
    {
        setUsingNativeTitleBar (true);
        panel = new VibezMessagesPanel (std::move (cb));
        setContentOwned (panel, false);
        setResizable (true, false);
        centreWithSize (560, 640);
        setVisible (true);
        toFront (true);
    }

    void refreshNow() { if (panel) panel->refreshNow(); }
    void closeButtonPressed() override { setVisible (false); }

private:
    VibezMessagesPanel* panel = nullptr;
};

// =================================================================================================
// Live vibez.audio Sign-In Window (Firebase Auth: Email/Password + vibez.audio/mixx/connect Google)
// =================================================================================================
class VibezSignInPanel : public juce::Component
{
public:
    std::function<void(const juce::String& username)> onSignedIn;

    void prepareForShow (bool forceSignOut)
    {
        pendingSignOut = forceSignOut;
        busy = false;
        signInBtn.setEnabled (true);
        statusLabel.setText ({}, juce::dontSendNotification);
    }

    VibezSignInPanel()
    {
        addAndMakeVisible (emailEd);
        addAndMakeVisible (passEd);
        addAndMakeVisible (signInBtn);
        addAndMakeVisible (browserBtn);
        addAndMakeVisible (statusLabel);

        auto styleEd = [] (juce::TextEditor& e, const juce::String& hint) {
            e.setColour (juce::TextEditor::backgroundColourId, vibezsocial::cardBg());
            e.setColour (juce::TextEditor::textColourId, vibezsocial::inkDark());
            e.setColour (juce::TextEditor::outlineColourId, vibezsocial::borderCol());
            e.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (0xff00c86a));
            e.setFont (juce::Font (juce::FontOptions (13.5f)));
            e.setTextToShowWhenEmpty (hint, vibezsocial::inkMuted());
            e.setIndents (10, 8);
        };
        styleEd (emailEd, "Email");
        styleEd (passEd, "Password");
        passEd.setPasswordCharacter (0x2022);
        emailEd.onReturnKey = [this] { passEd.grabKeyboardFocus(); };
        passEd.onReturnKey = [this] { submitPassword(); };

        signInBtn.onClick = [this] { submitPassword(); };
        browserBtn.onClick = [this] { startVibezBrowserSignIn(); };

        statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
        statusLabel.setColour (juce::Label::textColourId, vibezsocial::inkMuted());
        statusLabel.setJustificationType (juce::Justification::centred);
    }

    ~VibezSignInPanel() override
    {
        stopCallbackServer();
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (juce::Colour (0xfff7fdf8));
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 14.0f);

        const auto mixxLogo = juce::ImageCache::getFromMemory (vibezassets::mixx_png, vibezassets::mixx_pngSize);
        if (mixxLogo.isValid())
            g.drawImage (mixxLogo, { (float) getWidth() * 0.5f - 72.0f, 22.0f, 144.0f, 40.0f },
                         juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize);
        else
            icons::drawGoogle (g, 0xf0d3, { (float) getWidth() * 0.5f - 18.0f, 22.0f, 36.0f, 36.0f }, vibezsocial::inkDark());

        // "Sign in with your vibez account." with "vibez" highlighted in aqua
        juce::AttributedString heading;
        heading.setJustification (juce::Justification::centred);
        const auto hFont = juce::Font (juce::FontOptions (20.0f, juce::Font::bold));
        heading.append ("Sign in with your ", hFont, juce::Colour (0xff0f1712));
        heading.append ("vibez", hFont, juce::Colour (0xff00ff96));
        heading.append (" account.", hFont, juce::Colour (0xff0f1712));
        heading.draw (g, juce::Rectangle<float> (16.0f, 72.0f, (float) getWidth() - 32.0f, 26.0f));

        g.setColour (juce::Colour (0xff5c6f62));
        g.setFont (juce::Font (juce::FontOptions (12.5f)));
        g.drawText ("Optional online sync, sharing, and messaging", 20, 100, getWidth() - 40, 18, juce::Justification::centred);

        // Footer matching vibez.audio/mixx/connect
        juce::AttributedString foot;
        foot.setJustification (juce::Justification::centred);
        const auto fReg = juce::Font (juce::FontOptions (12.0f));
        const auto fBold = juce::Font (juce::FontOptions (12.0f, juce::Font::bold));
        foot.append ("Don't have an account? ", fReg, juce::Colour (0xff5c6f62));
        foot.append ("Create one on vibez.audio", fBold, juce::Colour (0xff008a47));
        foot.draw (g, footerBounds().toFloat());
    }

    void resized() override
    {
        const int w = getWidth();
        const int x = 28, fw = w - 56;
        emailEd.setBounds (x, 132, fw, 36);
        passEd.setBounds (x, 176, fw, 36);
        signInBtn.setBounds (x, 222, fw, 38);
        browserBtn.setBounds (x, 268, fw, 36);
        statusLabel.setBounds (x, 308, fw, 18);
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        setMouseCursor (footerBounds().contains (e.getPosition()) ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (footerBounds().contains (e.getPosition()))
            juce::URL (vibezapi::apiUrl ("/#login")).launchInDefaultBrowser();
    }

private:
    juce::Rectangle<int> footerBounds() const { return { 28, getHeight() - 34, getWidth() - 56, 20 }; }

    bool busy = false;
    bool pendingSignOut = false;
    std::shared_ptr<std::atomic<bool>> serverCancel;
    std::shared_ptr<juce::StreamingSocket> serverSocket;
    juce::TextEditor emailEd, passEd;
    vibezsocial::GoogleBtn signInBtn { 0xe668, "Sign in", true };
    vibezsocial::GoogleBtn browserBtn { 0xe89e, "Continue in Browser (Google / vibez)" };
    juce::Label statusLabel;

    void stopCallbackServer()
    {
        if (serverCancel != nullptr)
            serverCancel->store (true);
        if (serverSocket != nullptr)
            serverSocket->close();
        serverCancel.reset();
        serverSocket.reset();
    }

    static bool writeSession (const juce::String& uid, const juce::String& email, const juce::String& username,
                              const juce::String& idToken, const juce::String& refreshToken)
    {
        const auto f = vibezapi::sessionFile();
        f.getParentDirectory().createDirectory();
        auto* d = new juce::DynamicObject();
        d->setProperty ("provider", "vibez");
        d->setProperty ("uid", uid);
        d->setProperty ("email", email);
        d->setProperty ("username", username);
        d->setProperty ("idToken", idToken);
        d->setProperty ("refreshToken", refreshToken);
        d->setProperty ("seen", juce::Time::currentTimeMillis() * 0.001);
        return f.replaceWithText (juce::JSON::toString (juce::var (d), false));
    }

    void submitPassword()
    {
        if (busy) return;
        const auto email = emailEd.getText().trim();
        const auto pw = passEd.getText();
        if (email.isEmpty() || pw.isEmpty())
        {
            statusLabel.setText ("Enter your vibez email and password.", juce::dontSendNotification);
            return;
        }
        busy = true;
        signInBtn.setEnabled (false);
        statusLabel.setText ("Signing in to vibez.audio...", juce::dontSendNotification);
        const auto body = vibezsocial::obj ({
            { "email", email },
            { "password", pw },
            { "returnSecureToken", true }
        });
        passEd.clear();
        std::thread ([safe = juce::Component::SafePointer<VibezSignInPanel> (this), body, email] {
            juce::String uid, idToken, refreshToken, username, err;
            const auto apiKey = vibezapi::fetchFirebaseWebApiKey();
            if (apiKey.isEmpty())
            {
                err = "Could not reach vibez.audio. Try Continue in Browser.";
            }
            else
            {
                const auto authUrl = "https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword?key="
                                   + juce::URL::addEscapeChars (apiKey, true);
                juce::var res;
                const auto r = vibezapi::postApiAny (authUrl, {}, body, res);
                const auto tok = res["idToken"].toString();
                if (r.wasOk() && res.isObject() && tok.isNotEmpty())
                {
                    uid = res["localId"].toString();
                    idToken = tok;
                    refreshToken = res["refreshToken"].toString();
                    if (uid.isNotEmpty())
                    {
                        juce::var prof;
                        const auto profUrl = "https://firestore.googleapis.com/v1/projects/vibez-73/databases/(default)/documents/profiles/"
                                           + juce::URL::addEscapeChars (uid, true);
                        if (vibezapi::getApi (profUrl, idToken, prof).wasOk() && prof.isObject() && prof["fields"].isObject())
                        {
                            const auto& pf = prof["fields"];
                            auto readStr = [&] (const char* k) -> juce::String {
                                const auto v = pf[k];
                                return v.isObject() ? v["stringValue"].toString().trim() : v.toString().trim();
                            };
                            auto h = readStr ("handle");
                            if (h.startsWithChar ('@'))
                                h = h.substring (1).trim();
                            if (h.isEmpty())
                                h = readStr ("username");
                            if (h.isEmpty())
                                h = readStr ("name");
                            username = h;
                        }
                    }
                    if (username.isEmpty())
                        username = res["displayName"].toString().isNotEmpty()
                                       ? res["displayName"].toString()
                                       : email.upToFirstOccurrenceOf ("@", false, false);
                    writeSession (uid, email, username, idToken, refreshToken);
                }
                else
                {
                    const auto code = (res.isObject() && res["error"].isObject())
                                          ? res["error"]["message"].toString().trim()
                                          : r.getErrorMessage();
                    if (code.contains ("INVALID_LOGIN_CREDENTIALS") || code.contains ("INVALID_PASSWORD") || code.contains ("EMAIL_NOT_FOUND"))
                        err = "Invalid email or password.";
                    else if (code.contains ("INVALID_EMAIL"))
                        err = "Enter a valid email address.";
                    else if (code.contains ("USER_DISABLED"))
                        err = "This account is disabled.";
                    else if (code.contains ("TOO_MANY_ATTEMPTS_TRY_LATER"))
                        err = "Too many attempts. Try again shortly or use Browser.";
                    else
                        err = code.isNotEmpty() ? code : "Could not sign in. Try Continue in Browser.";
                }
            }
            juce::MessageManager::callAsync ([safe, username, err] {
                if (safe == nullptr) return;
                safe->busy = false;
                safe->signInBtn.setEnabled (true);
                if (err.isEmpty() && username.isNotEmpty())
                {
                    safe->statusLabel.setText ("Signed in as @" + username + "!", juce::dontSendNotification);
                    if (safe->onSignedIn) safe->onSignedIn (username);
                }
                else
                {
                    safe->statusLabel.setText (err, juce::dontSendNotification);
                }
            });
        }).detach();
    }

    void startVibezBrowserSignIn()
    {
        stopCallbackServer();
        auto sock = std::make_shared<juce::StreamingSocket>();
        int port = 0;
        juce::Random rng;
        for (int attempt = 0; attempt < 24; ++attempt)
        {
            const int candidate = 41200 + rng.nextInt (8000);
            if (sock->createListener (candidate, "127.0.0.1"))
            {
                port = candidate;
                break;
            }
        }
        if (port == 0)
        {
            statusLabel.setText ("Could not open local sign-in listener.", juce::dontSendNotification);
            return;
        }
        auto cancel = std::make_shared<std::atomic<bool>> (false);
        serverCancel = cancel;
        serverSocket = sock;
        const auto state = juce::Uuid().toString();
        auto connectUrl = vibezapi::apiUrl ("/mixx/connect?port=" + juce::String (port) + "&state=" + state);
        if (pendingSignOut)
        {
            connectUrl += "&signout=1";
            pendingSignOut = false;
        }
        statusLabel.setText ("Finish signing in on vibez.audio in your browser...", juce::dontSendNotification);
        juce::URL::createWithoutParsing (connectUrl).launchInDefaultBrowser();

        std::thread ([safe = juce::Component::SafePointer<VibezSignInPanel> (this), sock, cancel, state] {
            while (! cancel->load())
            {
                if (sock->waitUntilReady (true, 400) <= 0)
                    continue;
                std::unique_ptr<juce::StreamingSocket> client (sock->waitForNextConnection());
                if (client == nullptr)
                    continue;
                juce::MemoryBlock reqBytes;
                char buf[4096];
                int totalRead = 0;
                while (client->waitUntilReady (true, 300) > 0)
                {
                    const int n = client->read (buf, sizeof (buf), false);
                    if (n <= 0) break;
                    reqBytes.append (buf, (size_t) n);
                    totalRead += n;
                    const auto s = juce::String::fromUTF8 ((const char*) reqBytes.getData(), (int) reqBytes.getSize());
                    const int hdrEnd = s.indexOf ("\r\n\r\n");
                    if (hdrEnd >= 0)
                    {
                        if (s.startsWithIgnoreCase ("OPTIONS "))
                            break;
                        int contentLen = 0;
                        const auto hdrs = s.substring (0, hdrEnd);
                        const int clPos = hdrs.indexOfIgnoreCase ("Content-Length:");
                        if (clPos >= 0)
                            contentLen = hdrs.substring (clPos + 15).trimStart().getIntValue();
                        if ((int) reqBytes.getSize() >= hdrEnd + 4 + contentLen)
                            break;
                    }
                    if (totalRead > 256 * 1024) break;
                }
                const auto reqStr = juce::String::fromUTF8 ((const char*) reqBytes.getData(), (int) reqBytes.getSize());
                const juce::String corsHdr =
                    "Access-Control-Allow-Origin: https://vibez.audio\r\n"
                    "Access-Control-Allow-Methods: POST, OPTIONS\r\n"
                    "Access-Control-Allow-Headers: Content-Type\r\n"
                    "Access-Control-Allow-Private-Network: true\r\n";

                if (reqStr.startsWithIgnoreCase ("OPTIONS "))
                {
                    const juce::String resp = "HTTP/1.1 204 No Content\r\n" + corsHdr + "Content-Length: 0\r\nConnection: close\r\n\r\n";
                    client->write (resp.toRawUTF8(), (int) resp.getNumBytesAsUTF8());
                    client->close();
                    continue;
                }

                const int bodyStart = reqStr.indexOf ("\r\n\r\n");
                auto bodyStr = bodyStart >= 0 ? reqStr.substring (bodyStart + 4).trim() : juce::String();
                if (bodyStr.startsWith ("payload="))
                    bodyStr = juce::URL::removeEscapeChars (bodyStr.substring (8).replaceCharacter ('+', ' '));
                const auto json = juce::JSON::parse (bodyStr);
                const bool ok = json.isObject()
                                && json["state"].toString() == state
                                && json["uid"].toString().isNotEmpty()
                                && json["idToken"].toString().isNotEmpty();

                const auto uname = ok ? (json["username"].toString().isNotEmpty()
                                             ? json["username"].toString()
                                             : json["email"].toString().upToFirstOccurrenceOf ("@", false, false))
                                      : juce::String();
                const juce::String htmlBody = ok
                    ? ("<!doctype html><html><head><meta charset='utf-8'><title>Connected to mixx</title>"
                       "<style>body{font-family:-apple-system,sans-serif;background:#ebfaee;color:#0f1712;display:flex;align-items:center;justify-content:center;min-height:100vh;margin:0}"
                       ".box{background:#f7fdf8;border:1px solid #c4dec9;border-radius:14px;padding:32px;text-align:center;max-width:400px}"
                       "h1{font-size:20px;margin:0 0 8px}p{color:#5c6f62;font-size:14px;margin:0}</style></head>"
                       "<body><div class='box'><h1>Signed in as @" + uname + "</h1>"
                       "<p>You're connected to mixx. You can close this tab and return to the app.</p></div></body></html>")
                    : juce::String ("<!doctype html><html><body><h2>Sign-in could not be verified. Please try again from mixx.</h2></body></html>");
                const juce::String resp = (ok ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 400 Bad Request\r\n")
                                          + corsHdr
                                          + "Content-Type: text/html; charset=utf-8\r\nContent-Length: " + juce::String ((int) htmlBody.getNumBytesAsUTF8())
                                          + "\r\nConnection: close\r\n\r\n" + htmlBody;
                client->write (resp.toRawUTF8(), (int) resp.getNumBytesAsUTF8());
                client->close();

                if (ok)
                {
                    const auto uid = json["uid"].toString();
                    const auto email = json["email"].toString();
                    const auto username = json["username"].toString().isNotEmpty()
                                              ? json["username"].toString()
                                              : email.upToFirstOccurrenceOf ("@", false, false);
                    const auto idToken = json["idToken"].toString();
                    const auto refreshToken = json["refreshToken"].toString();
                    writeSession (uid, email, username, idToken, refreshToken);
                    cancel->store (true);
                    sock->close();
                    juce::MessageManager::callAsync ([safe, username] {
                        if (safe == nullptr) return;
                        safe->statusLabel.setText ("Signed in as @" + username + "!", juce::dontSendNotification);
                        if (safe->onSignedIn) safe->onSignedIn (username);
                    });
                    return;
                }
            }
        }).detach();
    }
};

class VibezSignInWindow : public juce::DocumentWindow
{
public:
    explicit VibezSignInWindow (std::function<void(const juce::String&)> onSignedIn)
        : juce::DocumentWindow ("Sign in — vibez.audio", vibezsocial::bgMint(),
                                juce::DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (true);
        auto* p = new VibezSignInPanel();
        p->onSignedIn = [this, cb = std::move (onSignedIn)] (const juce::String& user) {
            if (cb) cb (user);
            setVisible (false);
        };
        setContentOwned (p, false);
        setResizable (false, false);
        centreWithSize (420, 366);
        setVisible (true);
        toFront (true);
    }

    void closeButtonPressed() override { setVisible (false); }
};

class VibezLoginGate : public juce::Component
{
public:
    std::function<void(const juce::String& username)> onUnlocked;
    std::function<void()> onDismiss;

    VibezLoginGate()
    {
        setInterceptsMouseClicks (true, true);
        setWantsKeyboardFocus (true);
       #if MIXX_HAS_MODERN_WEBVIEW
        auto opts = juce::WebBrowserComponent::Options {}
                        .withNativeIntegrationEnabled()
                        .withEventListener ("mixxAuthSuccess", [this] (const juce::var& payload) {
                            handleAuthPayload (payload);
                        })
                        .withEventListener ("mixxOpenGoogleBrowser", [this] (const juce::var&) {
                            openInSystemBrowser();
                        });
        web = std::make_unique<LoginWebView> (*this, opts);
        addAndMakeVisible (*web);
        startAuthSession();
       #else
        addAndMakeVisible (card);
        card.onSignedIn = [this] (const juce::String& user) {
            setVisible (false);
            if (onUnlocked) onUnlocked (user);
        };
        startAuthSession();
       #endif
        addAndMakeVisible (dismissBtn);
        dismissBtn.onClick = [this] { dismissGate(); };
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            dismissGate();
            return true;
        }
        return false;
    }

    ~VibezLoginGate() override
    {
        stopCallbackServer();
    }

    void startAuthSession()
    {
        const bool forceSignOut = pendingWebSignOut().exchange (false);
       #if MIXX_HAS_MODERN_WEBVIEW
        stopCallbackServer();

        auto sock = std::make_shared<juce::StreamingSocket>();
        int port = 0;
        juce::Random rng;
        for (int attempt = 0; attempt < 24; ++attempt)
        {
            const int candidate = 41200 + rng.nextInt (8000);
            if (sock->createListener (candidate, "127.0.0.1"))
            {
                port = candidate;
                break;
            }
        }

        activePort = port;
        activeState = juce::Uuid().toString();
        if (port > 0)
        {
            auto cancel = std::make_shared<std::atomic<bool>> (false);
            serverCancel = cancel;
            serverSocket = sock;
            const auto state = activeState;
            std::thread ([safe = juce::Component::SafePointer<VibezLoginGate> (this), sock, cancel, state] {
                while (! cancel->load())
                {
                    if (sock->waitUntilReady (true, 400) <= 0)
                        continue;
                    std::unique_ptr<juce::StreamingSocket> client (sock->waitForNextConnection());
                    if (client == nullptr)
                        continue;
                    juce::MemoryBlock reqBytes;
                    char buf[4096];
                    int totalRead = 0;
                    while (client->waitUntilReady (true, 300) > 0)
                    {
                        const int n = client->read (buf, sizeof (buf), false);
                        if (n <= 0) break;
                        reqBytes.append (buf, (size_t) n);
                        totalRead += n;
                        const auto s = juce::String::fromUTF8 ((const char*) reqBytes.getData(), (int) reqBytes.getSize());
                        const int hdrEnd = s.indexOf ("\r\n\r\n");
                        if (hdrEnd >= 0)
                        {
                            if (s.startsWithIgnoreCase ("OPTIONS "))
                                break;
                            int contentLen = 0;
                            const auto hdrs = s.substring (0, hdrEnd);
                            const int clPos = hdrs.indexOfIgnoreCase ("Content-Length:");
                            if (clPos >= 0)
                                contentLen = hdrs.substring (clPos + 15).trimStart().getIntValue();
                            if ((int) reqBytes.getSize() >= hdrEnd + 4 + contentLen)
                                break;
                        }
                        if (totalRead > 256 * 1024) break;
                    }
                    const auto reqStr = juce::String::fromUTF8 ((const char*) reqBytes.getData(), (int) reqBytes.getSize());
                    const juce::String corsHdr =
                        "Access-Control-Allow-Origin: https://vibez.audio\r\n"
                        "Access-Control-Allow-Methods: POST, OPTIONS\r\n"
                        "Access-Control-Allow-Headers: Content-Type\r\n"
                        "Access-Control-Allow-Private-Network: true\r\n";

                    if (reqStr.startsWithIgnoreCase ("OPTIONS "))
                    {
                        const juce::String resp = "HTTP/1.1 204 No Content\r\n" + corsHdr + "Content-Length: 0\r\nConnection: close\r\n\r\n";
                        client->write (resp.toRawUTF8(), (int) resp.getNumBytesAsUTF8());
                        client->close();
                        continue;
                    }

                    const int bodyStart = reqStr.indexOf ("\r\n\r\n");
                    auto bodyStr = bodyStart >= 0 ? reqStr.substring (bodyStart + 4).trim() : juce::String();
                    if (bodyStr.startsWith ("payload="))
                        bodyStr = juce::URL::removeEscapeChars (bodyStr.substring (8).replaceCharacter ('+', ' '));
                    const auto json = juce::JSON::parse (bodyStr);
                    const bool ok = json.isObject()
                                    && json["state"].toString() == state
                                    && json["uid"].toString().isNotEmpty()
                                    && json["idToken"].toString().isNotEmpty();

                    const auto uname = ok ? (json["username"].toString().isNotEmpty()
                                                 ? json["username"].toString()
                                                 : json["email"].toString().upToFirstOccurrenceOf ("@", false, false))
                                          : juce::String();
                    const juce::String htmlBody = ok
                        ? ("<!doctype html><html><head><meta charset='utf-8'><title>Connected to mixx</title>"
                           "<style>body{font-family:-apple-system,sans-serif;background:#ebfaee;color:#0f1712;display:flex;align-items:center;justify-content:center;min-height:100vh;margin:0}"
                           ".box{background:#f7fdf8;border:1px solid #c4dec9;border-radius:14px;padding:32px;text-align:center;max-width:400px}"
                           "h1{font-size:20px;margin:0 0 8px}p{color:#5c6f62;font-size:14px;margin:0}</style></head>"
                           "<body><div class='box'><h1>Signed in as @" + uname + "</h1>"
                           "<p>You're connected to mixx. You can close this tab and return to the app.</p></div></body></html>")
                        : juce::String ("<!doctype html><html><body><h2>Sign-in could not be verified. Please try again from mixx.</h2></body></html>");
                    const juce::String resp = (ok ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 400 Bad Request\r\n")
                                              + corsHdr
                                              + "Content-Type: text/html; charset=utf-8\r\nContent-Length: " + juce::String ((int) htmlBody.getNumBytesAsUTF8())
                                              + "\r\nConnection: close\r\n\r\n" + htmlBody;
                    client->write (resp.toRawUTF8(), (int) resp.getNumBytesAsUTF8());
                    client->close();

                    if (ok)
                    {
                        cancel->store (true);
                        sock->close();
                        juce::MessageManager::callAsync ([safe, json] {
                            if (safe != nullptr)
                                safe->handleAuthPayload (json);
                        });
                        return;
                    }
                }
            }).detach();
        }

        if (web != nullptr)
        {
            juce::String url = vibezapi::apiUrl ("/mixx/connect?port=" + juce::String (activePort) + "&state=" + activeState);
            if (forceSignOut)
                url += "&signout=1";
            web->goToURL (url);
        }
       #else
        card.prepareForShow (forceSignOut);
       #endif
    }

    static void signOutAndClearSession()
    {
        pendingWebSignOut().store (true);
        const auto f = vibezapi::sessionFile();
        juce::String oldSecret;
        if (f.existsAsFile())
        {
            const auto j = juce::JSON::parse (f);
            if (j.isObject())
                oldSecret = j["secret"].toString();
            auto* d = new juce::DynamicObject();
            d->setProperty ("secret", oldSecret);
            d->setProperty ("lease", "");
            d->setProperty ("seen", 0.0);
            f.replaceWithText (juce::JSON::toString (juce::var (d), false));
        }
        if (oldSecret.length() == 64)
        {
            std::thread ([oldSecret] {
                juce::var res;
                vibezapi::postApi (vibezapi::apiUrl ("/api/mixx/device/signout"), oldSecret, {}, res);
            }).detach();
        }
    }

    void paint (juce::Graphics& g) override
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffdff8e6), 0.0f, 0.0f,
                                                 juce::Colour (0xffeefaf2), (float) getWidth(), (float) getHeight(), false));
        g.fillAll();

       #if ! MIXX_HAS_MODERN_WEBVIEW
        const auto box = cardBounds().toFloat();
        g.setColour (juce::Colour (0x160f1712));
        g.fillRoundedRectangle (box.translated (0.0f, 6.0f), 14.0f);
        g.setColour (juce::Colour (0xffc4dec9));
        g.drawRoundedRectangle (box.expanded (0.5f), 14.0f, 1.0f);
       #endif
    }

    void resized() override
    {
       #if MIXX_HAS_MODERN_WEBVIEW
        if (web != nullptr)
            web->setBounds (getLocalBounds());
       #else
        card.setBounds (cardBounds());
       #endif
        dismissBtn.setBounds (getWidth() - 156, 14, 142, 30);
    }

private:
    void dismissGate()
    {
        stopCallbackServer();
        setVisible (false);
        if (onDismiss)
            onDismiss();
    }

    static std::atomic<bool>& pendingWebSignOut()
    {
        static std::atomic<bool> flag { false };
        return flag;
    }

    static bool writeSession (const juce::String& uid, const juce::String& email, const juce::String& username,
                              const juce::String& idToken, const juce::String& refreshToken)
    {
        const auto f = vibezapi::sessionFile();
        f.getParentDirectory().createDirectory();
        auto* d = new juce::DynamicObject();
        d->setProperty ("provider", "vibez");
        d->setProperty ("uid", uid);
        d->setProperty ("email", email);
        d->setProperty ("username", username);
        d->setProperty ("idToken", idToken);
        d->setProperty ("refreshToken", refreshToken);
        d->setProperty ("seen", juce::Time::currentTimeMillis() * 0.001);
        return f.replaceWithText (juce::JSON::toString (juce::var (d), false));
    }

    void stopCallbackServer()
    {
        if (serverCancel != nullptr)
            serverCancel->store (true);
        if (serverSocket != nullptr)
            serverSocket->close();
        serverCancel.reset();
        serverSocket.reset();
    }

    void openInSystemBrowser()
    {
        if (activePort <= 0)
            return;
        const auto connectUrl = vibezapi::apiUrl ("/mixx/connect?port=" + juce::String (activePort) + "&state=" + activeState);
        juce::URL::createWithoutParsing (connectUrl).launchInDefaultBrowser();
    }

    void handleAuthPayload (const juce::var& json)
    {
        if (! json.isObject())
            return;
        const auto st = json["state"].toString();
        const auto uid = json["uid"].toString();
        const auto idToken = json["idToken"].toString();
        if ((activeState.isNotEmpty() && st != activeState) || uid.isEmpty() || idToken.isEmpty())
            return;
        const auto email = json["email"].toString();
        const auto username = json["username"].toString().isNotEmpty()
                                  ? json["username"].toString()
                                  : email.upToFirstOccurrenceOf ("@", false, false);
        const auto refreshToken = json["refreshToken"].toString();
        writeSession (uid, email, username, idToken, refreshToken);
        stopCallbackServer();
        setVisible (false);
        if (onUnlocked)
            onUnlocked (username);
    }

   #if MIXX_HAS_MODERN_WEBVIEW
    class LoginWebView final : public juce::WebBrowserComponent
    {
    public:
        LoginWebView (VibezLoginGate& o, const Options& opts)
            : juce::WebBrowserComponent (opts), owner (o) {}

        void newWindowAttemptingToLoad (const juce::String& url) override
        {
            if (url.contains ("accounts.google.com") || url.contains ("/__/auth"))
                owner.openInSystemBrowser();
            else if (url.startsWith ("http://") || url.startsWith ("https://"))
                juce::URL (url).launchInDefaultBrowser();
        }

    private:
        VibezLoginGate& owner;
    };

    std::unique_ptr<LoginWebView> web;
   #else
    VibezSignInPanel card;
   #endif

    vibezsocial::GoogleBtn dismissBtn { 0xe5cd, "Continue offline" };

    int activePort = 0;
    juce::String activeState;
    std::shared_ptr<std::atomic<bool>> serverCancel;
    std::shared_ptr<juce::StreamingSocket> serverSocket;

    juce::Rectangle<int> cardBounds() const
    {
        const int cw = juce::jmin (420, getWidth() - 32);
        const int ch = juce::jmin (362, getHeight() - 32);
        return { (getWidth() - cw) / 2, (getHeight() - ch) / 2, cw, ch };
    }
};

// =================================================================================================
// Embedded HTML side panel for live vibez.audio Notifications (/notifications) and Messages (/inbox)
// =================================================================================================
class VibezWebSidePanel final : public juce::Component
{
public:
    std::function<void()> onClose;

    VibezWebSidePanel (const juce::String& panelTitle, const juce::String& routePath, const juce::String& tabName)
        : title (panelTitle), route (routePath), dataTab (tabName)
    {
        refreshBtn.setTooltip ("Reload");
        browserBtn.setTooltip ("Open on vibez.audio");
        closeBtn.setTooltip ("Close");
        addAndMakeVisible (refreshBtn);
        addAndMakeVisible (browserBtn);
        addAndMakeVisible (closeBtn);

        refreshBtn.onClick = [this] { refreshNow(); };
        browserBtn.onClick = [this] {
            juce::URL (vibezapi::apiUrl (route)).launchInDefaultBrowser();
        };
        closeBtn.onClick = [this] {
            if (onClose)
                onClose();
        };

       #if MIXX_HAS_MODERN_WEBVIEW
        const auto targetUrlJson = juce::JSON::toString (juce::var (vibezapi::apiUrl (route)), false);
        const auto routeJson = juce::JSON::toString (juce::var (route), false);
        const auto tabJson = juce::JSON::toString (juce::var (dataTab), false);
        const auto userScript = vibezapi::buildWebAuthSyncScript (vibezapi::loadSession()) + R"JS(
(function() {
  const mixxTargetUrl = )JS" + targetUrlJson + R"JS(;
  const mixxRoute = )JS" + routeJson + R"JS(;
  const mixxTab = )JS" + tabJson + R"JS(;
  const css = `
    html body #app-header,
    html body[data-page="desktop-app"] #app-header,
    html body[data-phone-app] #app-header,
    html body #audio-progress-bar,
    html body #desktop-player,
    html body #mobile-mini-player,
    html body #mobile-tabbar,
    html body .mobile-tabbar {
      display: none !important;
    }
    html, body {
      margin: 0 !important;
      padding: 0 !important;
      overflow: hidden !important;
      height: 100% !important;
    }
    main.workbench, section.device {
      display: block !important;
      grid-template-columns: 1fr !important;
      grid-template-rows: 1fr !important;
      width: 100vw !important;
      max-width: 100vw !important;
      height: 100vh !important;
      min-height: 100vh !important;
      margin: 0 !important;
      padding: 0 !important;
      border: 0 !important;
      box-shadow: none !important;
    }
    #screen {
      grid-column: 1 / -1 !important;
      grid-row: 1 / -1 !important;
      width: 100% !important;
      max-width: 100% !important;
      height: 100vh !important;
      margin: 0 !important;
      padding: 12px 14px 24px 14px !important;
      box-sizing: border-box !important;
      overflow-y: auto !important;
    }
  `;
  function injectStyle() {
    const existing = document.getElementById('__mixx-side-css');
    if (existing) {
      if (document.head && existing.parentNode === document.head && document.head.lastElementChild !== existing)
        document.head.appendChild(existing);
      return;
    }
    const s = document.createElement('style');
    s.id = '__mixx-side-css';
    s.textContent = css;
    (document.head || document.documentElement).appendChild(s);
  }
  injectStyle();
  document.addEventListener('DOMContentLoaded', injectStyle);

  let clicks = 0;
  let lastTry = 0;
  function ensureTab() {
    try {
      injectStyle();
      const p = window.location.pathname || '/';
      if (p === mixxRoute || p.startsWith(mixxRoute + '/'))
        return true;
      const now = Date.now();
      if (now - lastTry < 500) return false;
      const btn = document.querySelector('button[data-tab="' + mixxTab + '"]');
      if (btn) {
        lastTry = now;
        btn.click();
        clicks++;
        return clicks >= 2;
      }
      if (p === '/' || p === '/home' || p === '/feed') {
        lastTry = now;
        window.location.replace(mixxTargetUrl);
      }
    } catch (_) {}
    return false;
  }

  window.addEventListener('load', function() {
    injectStyle();
    let tries = 0;
    const timer = setInterval(function() {
      tries++;
      if (ensureTab() || tries > 25)
        clearInterval(timer);
    }, 200);
  });
})();
)JS";
        auto opts = juce::WebBrowserComponent::Options {}
                        .withKeepPageLoadedWhenBrowserIsHidden()
                        .withUserScript (userScript);
        web = std::make_unique<SideWebView> (opts);
        addAndMakeVisible (*web);
        web->goToURL (vibezapi::apiUrl (route));
       #else
        addAndMakeVisible (fallbackLabel);
        fallbackLabel.setText ("Open " + title + " in your browser to view live vibez.audio updates.", juce::dontSendNotification);
        fallbackLabel.setJustificationType (juce::Justification::centred);
        fallbackLabel.setColour (juce::Label::textColourId, vibezsocial::inkDark());
        openBrowserCardBtn.onClick = [this] { juce::URL (vibezapi::apiUrl (route)).launchInDefaultBrowser(); };
        addAndMakeVisible (openBrowserCardBtn);
       #endif
    }

    void refreshNow()
    {
       #if MIXX_HAS_MODERN_WEBVIEW
        if (web != nullptr)
        {
            web->evaluateJavascript (
                "(function(){ var b=document.querySelector('button[data-tab=\"" + dataTab + "\"]'); "
                "if(b) b.click(); else window.location.href="
                + juce::JSON::toString (juce::var (vibezapi::apiUrl (route)), false) + "; })();");
        }
       #endif
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (vibezsocial::bgMint());
        g.setColour (vibezsocial::borderCol());
        g.fillRect (0, 34, getWidth(), 1);
        g.fillRect (0, 0, 1, getHeight());

        const auto iconRect = juce::Rectangle<float> (12.0f, 8.0f, 18.0f, 18.0f);
        icons::drawGoogle (g, dataTab == "Notifications" ? 0xe7f4 : 0xe0b7, iconRect, vibezsocial::inkDark());
        g.setColour (vibezsocial::inkDark());
        g.setFont (juce::Font (juce::FontOptions (15.0f, juce::Font::bold)));
        g.drawText (title, 36, 0, juce::jmax (60, getWidth() - 140), 34, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto b = getLocalBounds();
        auto hdr = b.removeFromTop (35);
        hdr.removeFromRight (8);
        closeBtn.setBounds (hdr.removeFromRight (28).reduced (2, 4));
        browserBtn.setBounds (hdr.removeFromRight (28).reduced (2, 4));
        refreshBtn.setBounds (hdr.removeFromRight (28).reduced (2, 4));
       #if MIXX_HAS_MODERN_WEBVIEW
        if (web != nullptr)
            web->setBounds (b.withTrimmedLeft (1));
       #else
        auto area = b.reduced (24);
        const int cy = area.getCentreY();
        fallbackLabel.setBounds (area.getX(), cy - 42, area.getWidth(), 36);
        openBrowserCardBtn.setBounds (area.getCentreX() - 105, cy + 4, 210, 38);
       #endif
    }

private:
   #if MIXX_HAS_MODERN_WEBVIEW
    class SideWebView final : public juce::WebBrowserComponent
    {
    public:
        using juce::WebBrowserComponent::WebBrowserComponent;
        void newWindowAttemptingToLoad (const juce::String& url) override
        {
            if (url.contains ("vibez.audio"))
                goToURL (url);
            else if (url.startsWith ("http://") || url.startsWith ("https://"))
                juce::URL (url).launchInDefaultBrowser();
        }
    };
    std::unique_ptr<SideWebView> web;
   #else
    juce::Label fallbackLabel;
    vibezsocial::GoogleBtn openBrowserCardBtn { 0xe89e, "Open on vibez.audio", true };
   #endif

    juce::String title, route, dataTab;
    vibezsocial::GoogleBtn refreshBtn { 0xe5d5, "" };
    vibezsocial::GoogleBtn browserBtn { 0xe89e, "" };
    vibezsocial::GoogleBtn closeBtn { 0xe5cd, "" };
};

} // namespace mixx
