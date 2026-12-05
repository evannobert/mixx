#include "ui/Workspace.h"
#include <VibezMixxAssets.h>
#include "ui/Motion.h"
#include "ui/ThemeSettings.h"

#include "engine/PluginHost.h"
#include "ui/EditorTools.h"
#include "ui/HintBar.h"
#include "ui/I18n.h"
#include "ui/NativeChild.h"
#include "ui/Theme.h"
#include "ui/ValueControl.h"
#include "ui/WindowOwner.h"

#include <vector>
#include "core/DockStack.h"

namespace mixx
{
namespace
{
// a child window's alpha switches its drawing surface (Direct2D: opaque swap chain <-> layered bitmap, each made new)
#if JUCE_WINDOWS
constexpr bool nativeAlphaFlashes = true;
#else
constexpr bool nativeAlphaFlashes = false;
#endif
} // namespace

using workspace::Panel;

namespace
{
constexpr int edge = 4; // frame border that resizes the panel

juce::Rectangle<int> toJuce (const workspace::Rect& r)
{
    return { r.x, r.y, r.w, r.h };
}

workspace::Rect toRect (juce::Rectangle<int> r)
{
    return { r.getX(), r.getY(), r.getWidth(), r.getHeight() };
}

juce::File stateFile()
{
    return PluginHost::settingsFolder().getChildFile ("workspace.txt");
}
} // namespace

// --- a panel: title strip + content ------------------------------------------------------------

class PanelFrame final : public juce::Component,
                         public ui::HintSource
{
public:
    PanelFrame (Workspace& w, Panel p) : owner (w), panel (p)
    {
        for (auto* b : { &menuButton, &dockButton, &maximiseButton, &closeButton })
        {
            b->setFlat (true);
            b->setIconSizing (0.62f, 14.0f); // fine glyphs, like the toolbar
            b->setWantsKeyboardFocus (false);
            b->setMouseClickGrabsKeyboardFocus (false);
            addAndMakeVisible (b);
        }

        addAndMakeVisible (titleLabel);
        if (panel == Panel::mixer)
        {
            menuButton.setIcon (Icon::mixer);
            menuButton.onClick = [this] {
                if (owner.isDockedDrawerMode())
                    owner.setDrawerOpen (! owner.isDrawerOpen());
                else
                    showMenu();
            };
            menuButton.setTooltip (tr ("Hide / show Mixer"));
        }
        else if (panel == Panel::playlist)
        {
            menuButton.setIcon (Icon::plus);
            menuButton.onClick = [this] { showMenu(); };
            menuButton.setTooltip (tr ("Add pattern / track and Playlist options"));
        }
        else
        {
            menuButton.onClick = [this] { showMenu(); };
            menuButton.setTooltip (tr ("Window options: detach, maximize, close and this panel's own settings"));
        }
        dockButton.onClick = [this] { owner.setDetached (panel, false); };
        dockButton.setTooltip (tr ("Dock the panel back into the main window"));
        maximiseButton.onClick = [this] { owner.toggleMaximised (panel); };
        closeButton.onClick = [this] { owner.hide (panel); };
        closeButton.setTooltip (tr ("Close the panel (its F-key shows it again)"));
        ui::setQuickTip (menuButton, tr ("Window options"));
        ui::setQuickTip (dockButton, tr ("Dock"));
        ui::setQuickTip (closeButton, tr ("Close"));
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
        // paints every pixel: the panels it covers (a maximised Mixer over the Playlist, a floating Piano roll)
        // are not painted under it (round 151: the hidden Playlist cost 13-19 ms a frame behind the Mixer)
        setOpaque (true);
        refreshButtons();
    }

    ~PanelFrame() override
    {
        if (content != nullptr)
            content->removeMouseListener (this);
    }

    void releaseContent()
    {
        if (content != nullptr)
            content->removeMouseListener (this);
        content = nullptr;
        sharer = nullptr;
    }

    void setContent (juce::Component& c, const juce::String& t, Icon i)
    {
        content = &c;
        sharer = dynamic_cast<SharesTitleBar*> (&c);
        title = t;
        icon = i;
        addAndMakeVisible (c);
        c.addMouseListener (this, true); // a click anywhere in the panel activates it
        raiseTitleBar();
        resized();
    }

    void setTitle (const juce::String& t)
    {
        if (title != t)
        {
            title = t;
            resized();
            titleLabel.repaint();
        }
    }

    void setTitleTooltip (const juce::String& t) { titleTooltip = t; }

    void setAccessory (juce::Component* c, int width)
    {
        if (accessory != nullptr)
            removeChildComponent (accessory);

        accessory = c;
        accessoryWidth = width;

        if (accessory != nullptr)
            addAndMakeVisible (accessory);

        raiseTitleBar();
        resized();
    }

    void setFocused (bool f)
    {
        if (focused != f)
        {
            focused = f;
            repaint();
            titleLabel.repaint();
        }
    }

    void refreshButtons()
    {
        if (owner.isDockedDrawerMode())
        {
            dockButton.setVisible (false);
            maximiseButton.setVisible (false);
            closeButton.setVisible (false);
            resized();
            return;
        }
        const auto detached = owner.isDetached (panel);
        dockButton.setVisible (detached);
        maximiseButton.setVisible (! detached);
        maximiseButton.setIcon (owner.isMaximised (panel) ? Icon::restore : Icon::maximise);
        maximiseButton.setTooltip (owner.isMaximised (panel) ? tr ("Restore the panel size (double-click the title)")
                                                              : tr ("Maximize the panel (double-click the title)"));
        ui::setQuickTip (maximiseButton, owner.isMaximised (panel) ? tr ("Restore") : tr ("Maximize"));
        resized();
    }

    void showMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader (title);

        if (owner.onPanelMenu)
        {
            juce::PopupMenu own;
            owner.onPanelMenu (panel, own);

            if (own.getNumItems() > 0)
            {
                for (juce::PopupMenu::MenuItemIterator it (own); it.next();)
                    menu.addItem (it.getItem());
                menu.addSeparator();
            }
        }

        menu.addItem (tr ("Close"), [this] { owner.hide (panel); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton));
    }

    void paint (juce::Graphics& g) override
    {
        using namespace theme;
        g.fillAll (colour::bg2);
        if ((panel == Panel::browser || panel == Panel::mixer) && owner.isDockedDrawerMode())
            return;
        auto strip = getLocalBounds().removeFromTop (Workspace::titleHeight);
        g.setColour (colour::bg3);
        g.fillRect (strip);
        g.setColour (colour::border);
        g.fillRect (strip.removeFromBottom (1));
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        using namespace theme;

        if (focused) // the focused panel gets the accent along its title
        {
            g.setColour (colour::accent);
            g.fillRect (0, 0, getWidth(), 2);
        }

        if (! owner.isDetached (panel))
        {
            g.setColour (focused ? colour::borderStrong.brighter (0.15f) : colour::borderStrong);
            g.drawRect (getLocalBounds(), 1);
        }
    }

    // the width the menu button and the title take at the left of the title bar
    int titleWidth() const
    {
        const auto text = juce::roundToInt (juce::GlyphArrangement::getStringWidth (juce::Font (theme::font (theme::type::body, true)), title));
        return 4 + menuSize + 6 + text + 12 + (accessory != nullptr ? accessoryWidth + 8 : 0);
    }

    void resized() override
    {
        if (panel == Panel::browser && owner.isDockedDrawerMode())
        {
            for (auto* b : { &menuButton, &dockButton, &maximiseButton, &closeButton })
                b->setVisible (false);
            titleLabel.setVisible (false);
            if (content != nullptr)
                content->setBounds (getLocalBounds());
            return;
        }
        if (panel == Panel::mixer && owner.isDockedDrawerMode())
        {
            for (auto* b : { &dockButton, &maximiseButton, &closeButton })
                b->setVisible (false);
            titleLabel.setVisible (false);
            if (content != nullptr)
                content->setBounds (getLocalBounds());
            menuButton.setVisible (true);
            menuButton.setBounds (getWidth() - menuSize - 4, 2, menuSize, 18);
            menuButton.toFront (false);
            return;
        }
        titleLabel.setVisible (true);
        auto strip = getLocalBounds().removeFromTop (Workspace::titleHeight).reduced (4, 3);
        const auto buttonsRight = strip.getRight();
        closeButton.setBounds (strip.removeFromRight (strip.getHeight()));
        strip.removeFromRight (2);

        if (maximiseButton.isVisible())
        {
            maximiseButton.setBounds (strip.removeFromRight (strip.getHeight()));
            strip.removeFromRight (2);
        }

        if (dockButton.isVisible())
            dockButton.setBounds (strip.removeFromRight (strip.getHeight()));

        const auto rightInset = owner.isDockedDrawerMode() ? 4 : (getWidth() - (strip.getRight() - 4));
        juce::ignoreUnused (buttonsRight);

        const auto labelWidth = titleWidth() - (accessory != nullptr ? accessoryWidth + 8 : 0);
        if (panel == Panel::mixer && owner.isDockedDrawerMode())
        {
            titleLabel.setVisible (false);
            menuButton.setVisible (true);
            menuButton.setBounds (getWidth() - menuSize - 4, 3, menuSize, Workspace::titleHeight - 6);
        }
        else
        {
            menuButton.setBounds (4, 3, menuSize, Workspace::titleHeight - 6);
            titleLabel.setBounds (0, 0, labelWidth, Workspace::titleHeight - 1);
        }

        if (accessory != nullptr)
            accessory->setBounds (labelWidth, 1, accessoryWidth, Workspace::titleHeight - 2);

        if (content != nullptr)
        {
            const auto inset = (owner.isDockedDrawerMode() || owner.isDetached (panel) || owner.isMaximised (panel)) ? 0 : edge;

            if (sharer != nullptr)
            {
                // the editor's toolbar runs along the title row, between the title and the buttons
                content->setBounds (getLocalBounds().withTrimmedTop (1).reduced (inset, 0).withTrimmedBottom (inset));
                sharer->setTitleBarInsets (juce::jmax (0, titleWidth() - inset), juce::jmax (0, rightInset - inset));
            }
            else
                content->setBounds (getLocalBounds().withTrimmedTop (Workspace::titleHeight).reduced (inset, 0).withTrimmedBottom (inset));
        }
    }

    // --- mouse: activation, title drag, edge resize -----------------------------------------------

    int edgesAt (juce::Point<int> p) const
    {
        if (owner.isDockedDrawerMode() || owner.isDetached (panel) || owner.isMaximised (panel))
            return 0;

        int edges = 0;
        if (p.x < edge)
            edges |= workspace::left;
        if (p.x >= getWidth() - edge)
            edges |= workspace::right;
        if (p.y >= getHeight() - edge)
            edges |= workspace::bottom;
        if (p.y < 3)
            edges |= workspace::top;
        return edges;
    }

    // True for a press on the title bar: the frame's own strip, or (for an editor sharing it) the bare
    // background of the editor's toolbar row.
    bool isOnTitleBar (const juce::MouseEvent& e)
    {
        if (e.eventComponent == this || e.eventComponent == &titleLabel)
            return e.getEventRelativeTo (this).y < Workspace::titleHeight;

        if (sharer == nullptr || content == nullptr || e.eventComponent == nullptr)
            return false;

        // the editor itself (not one of its controls)
        const auto bare = e.eventComponent == content || dynamic_cast<SharesTitleBar*> (e.eventComponent) != nullptr;
        return bare && e.getEventRelativeTo (this).y < Workspace::titleHeight;
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        if (e.eventComponent != this)
            return;

        const auto edges = edgesAt (e.getPosition());
        using C = juce::MouseCursor;
        const auto horizontal = (edges & (workspace::left | workspace::right)) != 0;
        const auto vertical = (edges & (workspace::top | workspace::bottom)) != 0;

        if (horizontal && vertical)
            setMouseCursor ((edges & workspace::left) != 0 ? ((edges & workspace::top) ? C::TopLeftCornerResizeCursor : C::BottomLeftCornerResizeCursor)
                                                           : ((edges & workspace::top) ? C::TopRightCornerResizeCursor : C::BottomRightCornerResizeCursor));
        else if (horizontal)
            setMouseCursor (C::LeftRightResizeCursor);
        else if (vertical)
            setMouseCursor (C::UpDownResizeCursor);
        else
            setMouseCursor (C::NormalCursor);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        owner.activate (panel);
        dragging = false;
        const auto onTitle = isOnTitleBar (e);

        if (e.eventComponent != this && ! onTitle)
            return;

        if (e.mods.isPopupMenu() && onTitle)
        {
            if (owner.onTitleRightClick)
                owner.onTitleRightClick (panel, e);
            return;
        }

        if (owner.isDockedDrawerMode())
            return;

        dragEdges = e.eventComponent == this ? edgesAt (e.getPosition()) : 0;
        dragging = dragEdges != 0 || (onTitle && ! owner.isDetached (panel) && ! owner.isMaximised (panel));
        startBounds = owner.frameBounds (*this); // (the desktop's coordinates: the frame may be a native child, issue #116)
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging || (getParentComponent() == nullptr && ! nativechild::isAttached (*this)))
            return;

        // in JUCE's screen coordinates, which are the desktop's too (a native child frame has no parent component)
        const auto delta = e.getScreenPosition() - e.getMouseDownScreenPosition();
        auto r = startBounds;

        if (dragEdges == 0)
            r = r.translated (delta.x, delta.y);
        else
        {
            if (dragEdges & workspace::left)
                r.setLeft (juce::jmin (r.getRight() - workspace::minWidth, r.getX() + delta.x));
            if (dragEdges & workspace::right)
                r.setRight (juce::jmax (r.getX() + workspace::minWidth, r.getRight() + delta.x));
            if (dragEdges & workspace::top)
                r.setTop (juce::jmin (r.getBottom() - workspace::minHeight, r.getY() + delta.y));
            if (dragEdges & workspace::bottom)
                r.setBottom (juce::jmax (r.getY() + workspace::minHeight, r.getBottom() + delta.y));
        }

        // keep the title strip reachable
        const auto parent = owner.getLocalBounds();
        r.setY (juce::jlimit (0, juce::jmax (0, parent.getHeight() - Workspace::titleHeight), r.getY()));

        if (! e.mods.isAltDown()) // Alt: no snapping
        {
            std::vector<workspace::Rect> others;
            for (const auto& o : owner.otherPanelBounds (panel))
                others.push_back (toRect (o));
            r = toJuce (workspace::snap (toRect (r), others, parent.getWidth(), parent.getHeight(), 8, dragEdges));
        }

        owner.placeFrame (*this, r);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging)
            owner.frameMoved (panel, owner.frameBounds (*this));

        dragging = false;
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (! owner.isDockedDrawerMode() && isOnTitleBar (e) && ! owner.isDetached (panel))
            owner.toggleMaximised (panel);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (isOnTitleBar (e) && owner.onTitleWheel)
            owner.onTitleWheel (panel, e, wheel);
    }

    ui::Hint hintAt (juce::Point<int> p) override
    {
        ui::Hint h;

        if (edgesAt (p) != 0)
            h.text = tr ("Drag the edge to resize the panel");
        else if (p.y < Workspace::titleHeight)
            h.text = title + ": " + (titleTooltip.isNotEmpty() ? titleTooltip + "   " : juce::String())
                     + (owner.isDetached (panel) ? tr ("Docks back with the button on the right")
                                                 : tr ("Drag to move (Alt: no snapping), double-click to maximize"));
        return h;
    }

    juce::String getTitle() const { return title; }
    juce::String getTitleTooltip() const { return titleTooltip; }
    bool isFocusedPanel() const { return focused; }

private:
    // the title text (a child, so it stays visible over an editor sharing the title row)
    struct TitleLabel final : juce::Component, ui::HintSource
    {
        explicit TitleLabel (PanelFrame& f) : frame (f) { setInterceptsMouseClicks (false, false); }

        void paint (juce::Graphics& g) override
        {
            using namespace theme;
            g.setColour (colour::bg3);
            g.fillRect (getLocalBounds().withTrimmedTop (2));
            g.setColour (frame.isFocusedPanel() ? colour::textPrimary : colour::textSecondary);
            g.setFont (font (type::body, true));
            g.drawFittedText (frame.getTitle(), getLocalBounds().withTrimmedLeft (4 + menuSize + 6).withTrimmedRight (8),
                              juce::Justification::centredLeft, 1, 0.9f);
        }

        ui::Hint hintAt (juce::Point<int> p) override { return frame.hintAt (p); }

        PanelFrame& frame;
    };

    void raiseTitleBar()
    {
        titleLabel.toFront (false);

        for (auto* c : { (juce::Component*) accessory, (juce::Component*) &menuButton, (juce::Component*) &dockButton,
                         (juce::Component*) &maximiseButton, (juce::Component*) &closeButton })
            if (c != nullptr)
                c->toFront (false);
    }

    static constexpr int menuSize = 22;

    Workspace& owner;
    Panel panel;
    juce::Component* content = nullptr;
    SharesTitleBar* sharer = nullptr;
    juce::Component* accessory = nullptr;
    int accessoryWidth = 0;
    juce::String title, titleTooltip;
    Icon icon = Icon::none;
    bool focused = false, dragging = false;
    int dragEdges = 0;
    juce::Rectangle<int> startBounds;
    TitleLabel titleLabel { *this };
    IconButton menuButton { "menu", Icon::panelMenu }, dockButton { "dock", Icon::dock }, maximiseButton { "maximise", Icon::maximise },
        closeButton { "close", Icon::close };
};

// --- a detached panel's native window -----------------------------------------------------------

// Detached windows snap to the screen edges, the main window and the other detached panels while they are
// moved or resized (Alt held: no snapping). The native title bar's moves come through the constrainer.
class SnapConstrainer final : public juce::ComponentBoundsConstrainer
{
public:
    std::function<std::vector<juce::Rectangle<int>>()> others;

    void checkBounds (juce::Rectangle<int>& bounds, const juce::Rectangle<int>& previous, const juce::Rectangle<int>& limits,
                      bool stretchingTop, bool stretchingLeft, bool stretchingBottom, bool stretchingRight) override
    {
        juce::ComponentBoundsConstrainer::checkBounds (bounds, previous, limits, stretchingTop, stretchingLeft, stretchingBottom, stretchingRight);

        if (juce::ModifierKeys::getCurrentModifiersRealtime().isAltDown() || previous.isEmpty())
            return;

        const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (bounds);

        if (display == nullptr)
            return;

        const auto area = display->userArea;
        auto local = [&area] (juce::Rectangle<int> r) { return workspace::Rect { r.getX() - area.getX(), r.getY() - area.getY(), r.getWidth(), r.getHeight() }; };
        std::vector<workspace::Rect> rects;

        if (others)
            for (const auto& o : others())
                rects.push_back (local (o));

        const auto edges = (stretchingLeft ? workspace::left : 0) | (stretchingTop ? workspace::top : 0) | (stretchingRight ? workspace::right : 0)
                           | (stretchingBottom ? workspace::bottom : 0);

        if (edges == 0 && bounds.getWidth() != previous.getWidth()) // a resize the window manager reports without edges
            return;

        const auto r = workspace::snap (local (bounds), rects, area.getWidth(), area.getHeight(), 10, edges);
        bounds = { r.x + area.getX(), r.y + area.getY(), r.w, r.h };
    }
};

class DetachedPanelWindow final : public juce::DocumentWindow, private juce::Timer
{
public:
    DetachedPanelWindow (Workspace& w, Panel p, PanelFrame& frame, juce::Rectangle<int> screenBounds)
        : juce::DocumentWindow ("mixx - " + frame.getTitle(), theme::colour::bg2, DocumentWindow::closeButton | DocumentWindow::maximiseButton),
          owner (w),
          panel (p)
    {
        setUsingNativeTitleBar (true);
        getProperties().set ("lynxPanel", true); // a panel, not a tool window: Ctrl+F12 / F12 leave it open
        setResizable (true, false);
        snapping.setSizeLimits (workspace::minWidth, workspace::minHeight + Workspace::titleHeight, 10000, 10000);
        snapping.others = [this] { return owner.otherWindowScreenBounds (panel); };
        setConstrainer (&snapping);
        setContentNonOwned (&frame, false);

        if (screenBounds.isEmpty() || juce::Desktop::getInstance().getDisplays().getDisplayForRect (screenBounds) == nullptr)
            centreWithSize (juce::jmax (500, frame.getWidth()), juce::jmax (300, frame.getHeight()));
        else
        {
            setBounds (screenBounds);
            wanted = screenBounds;
        }

        getProperties().set ("lynxOwnKeys", true); // (its keyPressed hands every key to the main window itself)
        setVisible (true);
        keepAboveMainWindow (*this);
        if (! wanted.isEmpty())
            startTimer (150); // (settle: below)
    }

    ~DetachedPanelWindow() override { stopTimer(); }

    // Issue #62: a window manager places a new window where it likes (WSLg put a Mixer saved at 300,200 at 6,27, and that
    // place was then saved): until the window has settled, its saved place is put back and the manager's is not saved
    void settle()
    {
        if (wanted.isEmpty())
            return;
        const auto delta = wanted.getPosition() - getBounds().getPosition();
        if (delta.isOrigin() && getBounds().getWidth() == wanted.getWidth() && getBounds().getHeight() == wanted.getHeight())
            return;
        // some managers report the place a frame away from the one asked (WSLg: 32 px up and left of it, so the saved
        // place crept 32 px at every start): the window is where it was asked, that difference is added to what is saved
        if (std::abs (delta.x) <= 64 && std::abs (delta.y) <= 64 && getBounds().getWidth() == wanted.getWidth()
            && getBounds().getHeight() == wanted.getHeight())
        {
            reportOffset = delta;
            return;
        }
        if (juce::Desktop::getInstance().getDisplays().getDisplayForRect (wanted) != nullptr)
            setBounds (wanted);
    }

    bool settling() const noexcept { return ! wanted.isEmpty(); }

    void closeButtonPressed() override { owner.hide (panel); }

    bool keyPressed (const juce::KeyPress& key) override
    {
        return owner.onKeyInDetachedWindow != nullptr && owner.onKeyInDetachedWindow (key);
    }

    void moved() override
    {
        juce::DocumentWindow::moved();
        if (! settling())
            owner.detachedWindowMoved (panel, savedBounds());
    }

    void resized() override
    {
        juce::DocumentWindow::resized();
        if (! settling())
            owner.detachedWindowMoved (panel, savedBounds());
    }

    // the user moves or resizes it: that is the place now
    void mouseDown (const juce::MouseEvent& e) override
    {
        wanted = {};
        juce::DocumentWindow::mouseDown (e);
    }

    void activeWindowStatusChanged() override
    {
        if (isActiveWindow())
            owner.activate (panel);
    }

private:
    void timerCallback() override
    {
        settle();
        if (++settleTicks >= 14) // ~2 s after it opened (or after the main window came up): settled
        {
            stopTimer();
            wanted = {};
            owner.detachedWindowMoved (panel, savedBounds());
        }
    }

public:
    void settleAgain() // (the main window came up: the manager may have moved it again)
    {
        if (wanted.isEmpty())
            return;
        settleTicks = 0;
        settle();
        startTimer (150);
    }

private:
    Workspace& owner;
    Panel panel;
    SnapConstrainer snapping;
    juce::Rectangle<int> savedBounds() const { return getBounds() + reportOffset; }

    juce::Rectangle<int> wanted; // the saved place, until the window has settled
    juce::Point<int> reportOffset;
    int settleTicks = 0;
};

// --- the desktop -------------------------------------------------------------------------------

// Issue #116: native child frames follow the main window's native window (made again) and the desktop's place in it
// and the main window's scale (moved to a display with another scale: they are placed again and the docked editors told)
struct Workspace::PeerWatch final : juce::ComponentMovementWatcher, juce::ComponentPeer::ScaleFactorListener
{
    explicit PeerWatch (Workspace& w) : juce::ComponentMovementWatcher (&w), owner (w) { watchScale(); }
    ~PeerWatch() override
    {
        if (peer != nullptr && juce::ComponentPeer::isValidPeer (peer))
            peer->removeScaleFactorListener (this);
    }
    void componentMovedOrResized (bool wasMoved, bool) override
    {
        if (wasMoved)
            owner.rehostNativeFrames();
    }
    void componentPeerChanged() override
    {
        watchScale();
        owner.rehostNativeFrames();
        owner.applyLayout(); // (a panel left plain while there was no native window yet)
    }
    void componentVisibilityChanged() override { owner.applyLayout(); }
    void nativeScaleFactorChanged (double) override
    {
        // (after JUCE has resized the main window for the new scale)
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<Workspace> (&owner)] {
            if (safe != nullptr)
                nativechild::followParentScale (*safe);
        });
    }
    void watchScale()
    {
        if (peer != nullptr && juce::ComponentPeer::isValidPeer (peer))
            peer->removeScaleFactorListener (this);
        peer = owner.getPeer();
        if (peer != nullptr)
            peer->addScaleFactorListener (this);
    }
    Workspace& owner;
    juce::ComponentPeer* peer = nullptr;
};

struct Workspace::DrawerBar final : public juce::Component
{
    explicit DrawerBar (Workspace& w) : owner (w)
    {
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
        setOpaque (false);
    }

    void paint (juce::Graphics& g) override
    {
        using namespace theme;
        const auto b = getLocalBounds();
        if (owner.isDrawerOpen())
        {
            // When open, DrawerBar acts as a thin 5px invisible resize edge (no visible divider rail)
            tabRects[0] = tabRects[1] = tabRects[2] = collapseRect = {};
            if (draggingWidth)
            {
                g.setColour (colour::accent.withAlpha (0.75f));
                g.fillRect (b.getWidth() / 2 - 1, 0, 2, b.getHeight());
            }
            return;
        }
        g.fillAll (colour::bg3);
        g.setColour (colour::borderStrong);
        g.fillRect (0, 0, 1, b.getHeight());
        g.setColour (colour::border);
        g.fillRect (b.getWidth() - 1, 0, 1, b.getHeight());

        // Subtle vertical grip dots in center to show draggable right-side resize handle
        const auto cy = b.getCentreY();
        g.setColour (colour::borderStrong);
        for (int dy = -12; dy <= 12; dy += 6)
            g.fillRect (2, cy + dy, 2, 3);

        // Single vertical Mixer toggle button at the top of the right rail
        tabRects[1] = {};
        tabRects[2] = {};
        collapseRect = {};
        const int pad = 3;
        const int btnW = juce::jmax (16, b.getWidth() - pad * 2);
        const int btnH = 68;
        tabRects[0] = { pad, 4, btnW, btnH };
        const bool active = owner.isDrawerOpen() && owner.getActiveDrawerTab() == Panel::mixer;
        const auto r = tabRects[0].toFloat().reduced (0.5f);
        const auto bg = active ? colour::accent : colour::bg4;
        const auto fg = active ? (colour::accent.getPerceivedBrightness() > 0.62f ? juce::Colour (0xff0d1117) : juce::Colours::white)
                               : colour::textPrimary;
        g.setColour (bg);
        g.fillRoundedRectangle (r, radius::md);
        g.setColour (active ? colour::accent.darker (0.20f).withAlpha (0.45f) : colour::border.withAlpha (0.75f));
        g.drawRoundedRectangle (r, radius::md, 1.0f);

        auto inner = r.reduced (0.0f, 5.0f);
        const auto iconSz = juce::jmin (13.0f, inner.getWidth() - 4.0f);
        icons::draw (g, Icon::mixer, inner.removeFromTop (iconSz + 2.0f).withSizeKeepingCentre (iconSz, iconSz), fg);

        auto chevBox = inner.removeFromBottom (10.0f);
        {
            juce::Graphics::ScopedSaveState state (g);
            g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi, inner.getCentreX(), inner.getCentreY()));
            const auto rotated = juce::Rectangle<float> (inner.getHeight(), inner.getWidth()).withCentre (inner.getCentre());
            g.setColour (fg);
            g.setFont (theme::font (10.5f, true));
            g.drawFittedText (tr ("Mixer"), rotated.toNearestInt(), juce::Justification::centred, 1, 0.85f);
        }

        juce::Path chev;
        const float chX = chevBox.getCentreX(), chY = chevBox.getCentreY();
        if (owner.isDrawerOpen())
        {
            // pointing left (collapse)
            chev.startNewSubPath (chX + 1.5f, chY - 3.5f);
            chev.lineTo (chX - 2.0f, chY);
            chev.lineTo (chX + 1.5f, chY + 3.5f);
        }
        else
        {
            // pointing right (expand)
            chev.startNewSubPath (chX - 1.5f, chY - 3.5f);
            chev.lineTo (chX + 2.0f, chY);
            chev.lineTo (chX - 1.5f, chY + 3.5f);
        }
        g.setColour (fg.withAlpha (0.85f));
        g.strokePath (chev, juce::PathStrokeType (1.6f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const bool onTab = tabRects[0].contains (e.getPosition())
                        || collapseRect.contains (e.getPosition());
        setMouseCursor (onTab ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::LeftRightResizeCursor);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto p = e.getPosition();
        if (tabRects[0].contains (p))
        {
            if (owner.isDrawerOpen() && owner.getActiveDrawerTab() == Panel::mixer)
                owner.setDrawerOpen (false);
            else
                owner.selectDrawerTab (Panel::mixer);
            return;
        }

        if (collapseRect.contains (p)) { owner.setDrawerOpen (! owner.isDrawerOpen()); return; }

        draggingWidth = true;
        startScreenX = e.getScreenX();
        startWidth = owner.getMixerWidth();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! draggingWidth)
            return;
        const auto dx = e.getScreenX() - startScreenX;
        if (! owner.isDrawerOpen() && dx > 8)
            owner.setDrawerOpen (true);
        owner.setMixerWidth (startWidth + dx);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        draggingWidth = false;
    }

private:
    Workspace& owner;
    juce::Rectangle<int> tabRects[3];
    juce::Rectangle<int> collapseRect;
    bool draggingWidth = false;
    int startScreenX = 0;
    int startWidth = 316;
};

struct Workspace::BrowserResizer final : public juce::Component
{
    explicit BrowserResizer (Workspace& w) : owner (w)
    {
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    }

    void paint (juce::Graphics& g) override
    {
        const auto cy = getHeight() / 2;
        if (dragging || hovered)
        {
            g.setColour (theme::colour::accent.withAlpha (dragging ? 0.85f : 0.55f));
            g.fillRect (0, cy - 1, getWidth(), 2);
        }
        else
        {
            g.setColour (theme::colour::borderStrong.withAlpha (0.6f));
            g.fillRect (0, cy, getWidth(), 1);
        }
    }

    void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isLeftButtonDown())
            return;
        dragging = true;
        startScreenY = e.getScreenY();
        startHeight = owner.browserHeightPx;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging)
            return;
        const int maxH = juce::jmax (122, owner.getHeight() / 2);
        owner.browserHeightPx = juce::jlimit (122, maxH, startHeight - (e.getScreenY() - startScreenY));
        owner.applyLayout();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        dragging = false;
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        owner.browserHeightPx = 178;
        owner.applyLayout();
    }

private:
    Workspace& owner;
    bool hovered = false;
    bool dragging = false;
    int startScreenY = 0;
    int startHeight = 226;
};

Workspace::Workspace()
{
    browserHeightPx = 178;
    for (int i = 0; i < workspace::panelCount; ++i)
    {
        frames[(std::size_t) i] = std::make_unique<PanelFrame> (*this, (Panel) i);
        addChildComponent (*frames[(std::size_t) i]);
    }

    drawerBar = std::make_unique<DrawerBar> (*this);
    addAndMakeVisible (*drawerBar);
    browserResizer = std::make_unique<BrowserResizer> (*this);
    addAndMakeVisible (*browserResizer);

    setWantsKeyboardFocus (false);
    setMouseClickGrabsKeyboardFocus (false);
    if (nativechild::dockingEnabled())
        peerWatch = std::make_unique<PeerWatch> (*this);
}

Workspace::~Workspace()
{
    saveState();
    nativeFader.reset();
    peerWatch.reset();
    // the native child frames go before the main window's native window does
    for (auto& f : frames)
        nativechild::detach (*f);
    for (auto& f : dockedFrames)
        if (f != nullptr)
            nativechild::detach (*f);

    for (auto& w : windows)
        if (w != nullptr)
            w->clearContentComponent();

    for (auto& w : windows)
        w.reset();
}

void Workspace::setContent (Panel panel, juce::Component& content, const juce::String& title, Icon icon)
{
    frames[(std::size_t) panel]->setContent (content, title, icon);
}

void Workspace::releaseContent (Panel panel)
{
    frames[(std::size_t) panel]->releaseContent();
}

void Workspace::setTitle (Panel panel, const juce::String& title)
{
    frames[(std::size_t) panel]->setTitle (title);

    if (auto& w = windows[(std::size_t) panel])
        w->setName ("mixx - " + title);
}

void Workspace::setTitleTooltip (Panel panel, const juce::String& tooltip)
{
    frames[(std::size_t) panel]->setTitleTooltip (tooltip);
}

void Workspace::setTitleAccessory (Panel panel, juce::Component* accessory, int width)
{
    frames[(std::size_t) panel]->setAccessory (accessory, width);
}

bool Workspace::isPanelVisible (Panel panel) const { return layout[panel].visible; }
bool Workspace::isMaximised (Panel panel) const { return layout[panel].maximised; }
bool Workspace::isDetached (Panel panel) const { return layout[panel].detached; }

static bool isDrawerPanel (Panel p) noexcept
{
    return p == Panel::mixer;
}

void Workspace::selectDrawerTab (Panel panel)
{
    if (! isDrawerPanel (panel))
        return;
    activeDrawerTab = panel;
    drawerOpen = true;
    layout.focused = panel;
    applyLayout (false);
    if (drawerBar != nullptr)
        drawerBar->repaint();
}

void Workspace::setDrawerOpen (bool open)
{
    drawerOpen = open;
    if (! drawerOpen && isDrawerPanel (layout.focused))
        layout.focused = Panel::playlist;
    applyLayout (false);
    if (drawerBar != nullptr)
        drawerBar->repaint();
}

void Workspace::setDrawerFraction (float fraction)
{
    drawerFraction = juce::jlimit (0.18f, 0.72f, fraction);
    applyLayout (false);
}

void Workspace::setMixerWidth (int px)
{
    mixerWidthPx = juce::jlimit (240, juce::jmax (240, getWidth() / 2), px);
    applyLayout (false);
}

bool Workspace::toggle (Panel panel)
{
    if (dockedDrawerMode)
    {
        if (panel == Panel::browser)
        {
            browserOpen = ! browserOpen;
            if (browserOpen)
                layout.focused = Panel::browser;
            applyLayout (false);
            return browserOpen;
        }
        if (panel == Panel::playlist)
        {
            layout.focused = Panel::playlist;
            applyLayout (false);
            return true;
        }
        if (isDrawerPanel (panel))
        {
            if (drawerOpen && activeDrawerTab == panel)
            {
                setDrawerOpen (false);
                return false;
            }
            selectDrawerTab (panel);
            return true;
        }
    }
    const auto visible = layout.toggle (panel);
    applyLayout (true);
    if (visible)
        nativeToFront (panel);
    return visible;
}

void Workspace::show (Panel panel)
{
    if (dockedDrawerMode)
    {
        if (panel == Panel::browser)
        {
            browserOpen = true;
            layout.focused = Panel::browser;
            applyLayout (false);
            return;
        }
        if (panel == Panel::playlist)
        {
            layout.focused = Panel::playlist;
            applyLayout (false);
            return;
        }
        if (isDrawerPanel (panel))
        {
            selectDrawerTab (panel);
            return;
        }
    }
    layout.show (panel);
    applyLayout (true);
    nativeToFront (panel);
}

void Workspace::nativeToFront (Panel panel)
{
    // issue #116: a panel called by its key (F5..F9) or maximised comes in front of the docked plugin windows too, as a
    // click on it does (applyLayout keeps them where they were among the panels)
    if (auto& frame = *frames[(std::size_t) panel]; isNativePanel (panel) && nativechild::isAttached (frame) && frame.isVisible())
        frame.toFront (false);
    nativechild::raiseOverlays();
}

void Workspace::hide (Panel panel)
{
    if (dockedDrawerMode)
    {
        if (panel == Panel::browser)
        {
            browserOpen = false;
            applyLayout (false);
            return;
        }
        if (isDrawerPanel (panel) && activeDrawerTab == panel)
        {
            setDrawerOpen (false);
            return;
        }
        return;
    }
    layout.hide (panel);
    applyLayout (true);
}

void Workspace::toggleMaximised (Panel panel)
{
    if (dockedDrawerMode)
        return;
    layout.toggleMaximised (panel);
    applyLayout();
    nativeToFront (panel);
}

void Workspace::setDetached (Panel panel, bool detached)
{
    if (dockedDrawerMode)
        return;
    pristine = false;
    restoredState.clear();
    layout[panel].detached = detached;

    if (detached)
    {
        layout[panel].maximised = false;

        if (layout[panel].windowBounds.w <= 0 && isShowing()) // first time: where the panel is, on screen
        {
            const auto screen = localAreaToGlobal (frameBounds (*frames[(std::size_t) panel]));
            layout[panel].windowBounds = toRect (screen);
        }
    }

    layout.show (panel);
    applyLayout();
    saveState(); // issue #62: remembered at once (a session that does not close cleanly keeps it too)
}

void Workspace::activate (Panel panel)
{
    // (a native panel comes in front of the docked plugin windows on every click, as FL's: they are not in `layout`)
    if (layout.focused == panel && (layout[panel].detached || layout.isFrontmost (panel)) && ! isNativePanel (panel))
        return;

    layout.bringToFront (panel);

    if (! layout[panel].detached && ! isBackgroundPanel (panel))
        frames[(std::size_t) panel]->toFront (false);
    nativechild::raiseOverlays();

    setFocusedPanel (panel);
}

juce::Rectangle<int> Workspace::getPanelBounds (Panel panel) const
{
    return toJuce (layout[panel].bounds);
}

void Workspace::fitPanelContent (Panel panel, int contentWidth, int contentHeight)
{
    if (dockedDrawerMode)
        return;
    auto& state = layout[panel];

    if (! layoutReady || state.maximised || state.detached)
        return;

    restoredState.clear(); // (sized to its content now: scaled from here on)
    auto r = state.bounds;
    if (contentWidth > 0)
        r.w = contentWidth + 2 * edge;
    if (contentHeight > 0)
        r.h = contentHeight + titleHeight + edge;

    // grows to the left (or up) rather than past the desktop's edge
    r.x = juce::jlimit (0, juce::jmax (0, getWidth() - r.w), r.x);
    r.y = juce::jlimit (0, juce::jmax (0, getHeight() - r.h), r.y);

    r.w = juce::jlimit (workspace::minWidth, juce::jmax (workspace::minWidth, getWidth() - r.x), r.w);
    r.h = juce::jlimit (workspace::minHeight, juce::jmax (workspace::minHeight, getHeight() - r.y), r.h);
    state.bounds = r;
    applyLayout();
}

void Workspace::setFocusedPanel (Panel panel)
{
    const auto changed = layout.focused != panel;
    layout.focused = panel;

    for (int i = 0; i < workspace::panelCount; ++i)
        frames[(std::size_t) i]->setFocused ((Panel) i == panel);

    if (changed && onFocusChanged)
        onFocusChanged (panel);
}

void Workspace::frameMoved (Panel panel, juce::Rectangle<int> bounds)
{
    if (! (layout[panel].bounds == toRect (bounds)))
    {
        pristine = false; // moved or resized by hand
        restoredState.clear();
    }

    layout[panel].bounds = toRect (bounds);
}

std::vector<juce::Rectangle<int>> Workspace::otherWindowScreenBounds (Panel panel) const
{
    std::vector<juce::Rectangle<int>> out;

    if (auto* top = getTopLevelComponent(); top != nullptr && top->isShowing())
        out.push_back (top->getScreenBounds());

    for (int i = 0; i < workspace::panelCount; ++i)
        if ((Panel) i != panel && windows[(std::size_t) i] != nullptr && windows[(std::size_t) i]->isVisible())
            out.push_back (windows[(std::size_t) i]->getBounds());

    return out;
}

void Workspace::detachedWindowMoved (Panel panel, juce::Rectangle<int> screenBounds)
{
    if (layout[panel].detached)
        layout[panel].windowBounds = toRect (screenBounds);
}

std::vector<juce::Rectangle<int>> Workspace::otherPanelBounds (Panel panel) const
{
    std::vector<juce::Rectangle<int>> out;

    for (int i = 0; i < workspace::panelCount; ++i)
        if ((Panel) i != panel && layout[(Panel) i].visible && ! layout[(Panel) i].detached && ! layout[(Panel) i].maximised)
            out.push_back (frameBounds (*frames[(std::size_t) i]));

    return out;
}

bool Workspace::isNativePanel (Panel panel) const
{
    // every floating panel (the Playlist, Channel rack, Piano roll and Mixer, slice 2); the Browser is a background
    // panel, always below them and the docked plugin windows, so it stays a plain component (REA_rodada181c)
    return nativechild::dockingEnabled() && ! isBackgroundPanel (panel) && ! layout[panel].detached;
}

juce::Component& Workspace::getFrame (Panel panel) const
{
    return *frames[(std::size_t) panel];
}

void Workspace::placeFrame (juce::Component& frame, juce::Rectangle<int> bounds)
{
    nativechild::place (frame, *this, bounds);
}

juce::Rectangle<int> Workspace::frameBounds (const juce::Component& frame) const
{
    return nativechild::boundsIn (frame, *this);
}

void Workspace::rehostNativeFrames()
{
    for (auto& f : frames)
        nativechild::refresh (*f, *this);
    for (auto& f : dockedFrames)
        if (f != nullptr)
            nativechild::refresh (*f, *this);
}

void Workspace::addDockedFrame (juce::Component& frame)
{
    removeDockedFrame (frame);
    dockedFrames.emplace_back (&frame);
    if (peerWatch == nullptr)
        peerWatch = std::make_unique<PeerWatch> (*this);
}

void Workspace::removeDockedFrame (juce::Component& frame)
{
    dockedFrames.erase (std::remove_if (dockedFrames.begin(), dockedFrames.end(),
                                        [&frame] (const auto& f) { return f == nullptr || f.getComponent() == &frame; }),
                        dockedFrames.end());
}

juce::Rectangle<int> Workspace::placeForDockedFrame (int width, int height) const
{
    // FL opens a plugin window near the top-left of the workspace, the next one a step down and right
    int open = 0;
    for (const auto& f : dockedFrames)
        if (f != nullptr && f->isVisible())
            ++open;
    const auto step = 24 * (open % 8);
    auto r = juce::Rectangle<int> (60 + step, 40 + step, width, height);
    r.setX (juce::jlimit (0, juce::jmax (0, getWidth() - width), r.getX()));
    r.setY (juce::jlimit (0, juce::jmax (0, getHeight() - height), r.getY()));
    return r;
}

void Workspace::restoreDetachedWindows()
{
    for (int i = 0; i < workspace::panelCount; ++i)
        if (auto& w = windows[(std::size_t) i]; w != nullptr && layout[(Panel) i].detached && layout[(Panel) i].visible)
        {
            w->settleAgain();
            keepAboveMainWindow (*w); // (Windows: owned by the main window, which did not exist when it was built)
            w->toFront (false);
        }
}

bool Workspace::isDetachedWindowActive() const
{
    for (const auto& w : windows)
        if (w != nullptr && w->isVisible() && w->isActiveWindow())
            return true;

    return false;
}

// Round 190i (issue #116): the open / close fade of round 179a for the panels that are native child windows. A child
// window can't fade as a component does (the animator's picture of a closing panel would be a window of its own), so
// the window's own alpha moves: the system blends it over whatever is behind it, a docked plugin editor included.
// An opening panel is shown at alpha 0 and rises; a closing one stays shown while it falls and is hidden at the end.
// The timer runs only during a fade.
struct Workspace::NativeFader final : private juce::Timer
{
    // where `frame` is heading: shown or not (a frame that is fading out counts as hidden)
    bool heading (const juce::Component& frame) const
    {
        for (const auto& f : fades)
            if (f.frame == &frame)
                return f.in;
        return frame.isVisible();
    }
    int direction (const juce::Component& frame) const
    {
        for (const auto& f : fades)
            if (f.frame == &frame)
                return f.in ? 1 : -1;
        return 0;
    }
    void start (juce::Component& frame, bool in)
    {
        const auto fading = direction (frame) != 0;
        drop (frame);
        if (in && ! fading)
            frame.setAlpha (0.0f); // (turning round in the middle of a fade: from the alpha it has)
        if (in)
            frame.setVisible (true);
        fades.push_back ({ &frame, in, juce::Time::getMillisecondCounterHiRes() });
        if (! isTimerRunning())
            startTimerHz (60);
    }
    // ends a fade at once: full alpha, shown or hidden as the caller sets it next
    void stop (juce::Component& frame)
    {
        if (direction (frame) == 0)
            return;
        drop (frame);
        frame.setAlpha (1.0f);
    }
    double scale = 1.0;

private:
    struct Fade
    {
        juce::Component::SafePointer<juce::Component> frame;
        bool in;
        double last; // ms, the clock at the previous step
    };
    std::vector<Fade> fades;

    void drop (const juce::Component& frame)
    {
        std::erase_if (fades, [&frame] (const Fade& f) { return f.frame == &frame; });
    }
    void timerCallback() override
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        for (auto& f : fades)
        {
            if (f.frame == nullptr)
                continue;
            const auto step = (float) ((now - f.last) / (ui::motion::panelFadeMs * juce::jmax (0.01, scale)));
            f.last = now;
            const auto alpha = juce::jlimit (0.0f, 1.0f, f.frame->getAlpha() + (f.in ? step : -step));
            const auto ended = f.in ? alpha >= 1.0f : alpha <= 0.0f;
            if (! ended && f.frame->isVisible())
            {
                f.frame->setAlpha (alpha);
                continue;
            }
            if (! f.in)
                f.frame->setVisible (false);
            f.frame->setAlpha (1.0f); // (opaque again: the window leaves the layered mode)
            f.frame = nullptr;
        }
        std::erase_if (fades, [] (const Fade& f) { return f.frame == nullptr; });
        if (fades.empty())
            stopTimer();
    }
};

int Workspace::nativeFadeDirection (Panel panel) const
{
    return nativeFader != nullptr ? nativeFader->direction (*frames[(std::size_t) panel]) : 0;
}

void Workspace::setNativeFadeScale (double scale)
{
    if (nativeFader == nullptr)
        nativeFader = std::make_unique<NativeFader>();
    nativeFader->scale = scale;
}

void Workspace::applyLayout (bool fadePanels)
{
    if (! layoutReady)
        return;

    if (dockedDrawerMode)
    {
        const auto w = juce::jmax (1, getWidth());
        const auto h = juce::jmax (1, getHeight());
        const int barW = drawerOpen ? 0 : drawerBarHeight;
        const int mixerW = drawerOpen ? juce::jlimit (240, juce::jmax (240, w / 2), mixerWidthPx) : 0;
        const int mainX = barW + mixerW;
        const int mainW = juce::jmax (160, w - mainX);
        const int bH = browserOpen ? juce::jlimit (122, juce::jmax (122, h / 2), browserHeightPx) : 0;
        const int topH = juce::jmax (120, h - bH);

        for (int i = 0; i < workspace::panelCount; ++i)
        {
            auto& st = layout.panels[(std::size_t) i];
            st.detached = false;
            st.maximised = false;
        }

        layout[Panel::playlist].visible = true;
        layout[Panel::playlist].bounds = { mainX, 0, mainW, topH };

        layout[Panel::browser].visible = browserOpen;
        layout[Panel::browser].bounds = { 0, topH, w, juce::jmax (0, h - topH) };

        for (auto p : { Panel::channelRack, Panel::mixer, Panel::pianoRoll })
        {
            layout[p].visible = drawerOpen && (activeDrawerTab == p);
            layout[p].bounds = { 0, 0, mixerW, topH };
        }

        if (drawerBar != nullptr)
        {
            if (drawerOpen)
                drawerBar->setBounds (mixerW - 2, 0, 5, topH);
            else
                drawerBar->setBounds (0, 0, barW, topH);
            drawerBar->setVisible (true);
            drawerBar->toFront (false);
            drawerBar->repaint();
        }
        if (browserResizer != nullptr)
            browserResizer->setVisible (false); // Browser height is locked to match the Effects rack on the right
        fadePanels = false;
    }
    else
    {
        if (drawerBar != nullptr)
            drawerBar->setVisible (false);
        if (browserResizer != nullptr)
            browserResizer->setVisible (false);
    }

    struct Fade
    {
        PanelFrame* frame;
        bool in;
    };
    std::vector<Fade> fades;
    std::array<bool, workspace::panelCount> nativeShown {}; // (native panels that were hidden and show now)

    for (int i = 0; i < workspace::panelCount; ++i)
    {
        const auto panel = (Panel) i;
        const auto& state = layout[panel];
        auto& frame = *frames[(std::size_t) i];
        auto& window = windows[(std::size_t) i];

        if (state.visible && onWillShow != nullptr) // (round 183a: a docked content comes back first)
            onWillShow (panel);

        if (state.detached)
        {
            if (window == nullptr)
            {
                if (nativeFader != nullptr)
                    nativeFader->stop (frame);
                nativechild::detach (frame);
                removeChildComponent (&frame);
                frame.setVisible (true);
                frame.setSize (state.bounds.w, state.bounds.h);
                window = std::make_unique<DetachedPanelWindow> (*this, panel, frame, toJuce (state.windowBounds));
            }

            if (window->isVisible() != state.visible)
                window->setVisible (state.visible);

            if (state.visible && layout.focused == panel)
                window->toFront (false);
        }
        else
        {
            if (window != nullptr)
            {
                window->clearContentComponent();
                window.reset();
                addChildComponent (frame);
            }

            // issue #116: a native child window of the main window (developer switch), or a plain child component
            if (isNativePanel (panel) && ! nativechild::isAttached (frame))
            {
                removeChildComponent (&frame);
                if (nativechild::attach (frame, *this))
                    nativechild::forwardUnusedKeys (frame);
                else
                    addChildComponent (frame); // (no native window yet: PeerWatch tries again when it comes)
            }
            else if (! isNativePanel (panel) && nativechild::isAttached (frame))
            {
                if (nativeFader != nullptr)
                    nativeFader->stop (frame);
                nativechild::detach (frame);
                addChildComponent (frame);
            }

            placeFrame (frame, state.maximised ? getLocalBounds() : toJuce (state.bounds));
            if (nativechild::isAttached (frame))
            {
                // a panel the user opens or closes fades as the plain ones below do, by its window's alpha (round 190i)
                if (nativeFader == nullptr)
                    nativeFader = std::make_unique<NativeFader>();
                const auto show = state.visible && isVisible();
                const auto shown = nativeFader->heading (frame);
                nativeShown[(std::size_t) i] = show && ! shown;
                // (round 190ev, issue #152 "flickering windows": not on Windows, where a fade by the window's alpha
                // flashed the panel at its start and its end; core/DockStack.h panelFades)
                if (show != shown && dockstack::panelFades (fadePanels && ui::motion::enabled(), true, nativeAlphaFlashes) && isShowing())
                    nativeFader->start (frame, show);
                else if (show != shown)
                {
                    nativeFader->stop (frame);
                    frame.setVisible (show);
                }
            }
            // a panel the user opens or closes fades in or out (Settings › General › Animations, round 179a), after
            // the stacking order below is set
            else if (fadePanels && ui::motion::enabled() && isShowing() && frame.isVisible() != state.visible)
                fades.push_back ({ &frame, state.visible });
            else
            {
                if (state.visible && frame.getAlpha() < 1.0f && ! juce::Desktop::getInstance().getAnimator().isAnimating (&frame))
                    frame.setAlpha (1.0f);
                frame.setVisible (state.visible);
            }
        }

        frame.refreshButtons();
    }

    // stacking order (back to front): the background panels first, then the floating ones. Issue #116: native panels
    // are only moved when they are out of order, and then just above the panel before them, so a docked plugin window
    // keeps its place among them (a layout change elsewhere doesn't hide it); a panel that shows now comes in front of
    // everything (F7, F9: as a click on it, FL brings it in front of the docked plugin windows).
    juce::Component* nativeBelow = nullptr;
    for (auto panel : layout.stacking())
    {
        auto& frame = *frames[(std::size_t) panel];
        if (! nativechild::isAttached (frame))
        {
            frame.toFront (false);
            continue;
        }
        if (nativeShown[(std::size_t) panel])
            frame.toFront (false);
        else
            nativechild::keepAbove (frame, nativeBelow);
        nativeBelow = &frame;
    }

    if (dockedDrawerMode)
    {
        if (drawerBar != nullptr && drawerBar->isVisible())
            drawerBar->toFront (false);
        if (browserResizer != nullptr && browserResizer->isVisible())
            browserResizer->toFront (false);
    }

    // The animator's timer runs only during a fade. Closing fades a picture of the panel placed right behind it (so
    // after the stacking above), and the panel itself is hidden at once. Opening: the frame is opaque (it hides what is
    // under it, round 151), which would show black under a half-transparent frame, so it is not opaque until the fade ends.
    auto& animator = juce::Desktop::getInstance().getAnimator();
    for (const auto& fade : fades)
    {
        if (! fade.in)
        {
            animator.fadeOut (fade.frame, ui::motion::panelFadeMs);
            continue;
        }
        fade.frame->setOpaque (false);
        animator.fadeIn (fade.frame, ui::motion::panelFadeMs);
        juce::Timer::callAfterDelay (ui::motion::panelFadeMs + 40, [frame = juce::Component::SafePointer<PanelFrame> (fade.frame)] {
            if (frame != nullptr && ! juce::Desktop::getInstance().getAnimator().isAnimating (frame))
                frame->setOpaque (true);
        });
    }

    nativechild::raiseOverlays();
    if (dockedDrawerMode && drawerBar != nullptr)
        drawerBar->toFront (false);
    setFocusedPanel (layout.focused);
    repaint();
}

void Workspace::resized()
{
    if (getWidth() <= 0 || getHeight() <= 0)
        return;

    if (! layoutReady)
    {
        layout = workspace::Layout::makeDefault (getWidth(), getHeight());

        bool restored = false;

        if (pendingState.isNotEmpty())
            if (auto saved = workspace::Layout::parse (pendingState.toStdString(), getWidth(), getHeight()))
            {
                layout = *saved;
                restored = true;
                restoredState = pendingState;
            }

        layoutReady = true;
        pristine = ! restored;
        applyLayout();

        if (! restored && onDefaultLayout)
            onDefaultLayout();
        return;
    }

    if (pristine)
    {
        layout.relayoutDefault (getWidth(), getHeight());
        applyLayout();

        if (onDefaultLayout)
            onDefaultLayout();
        return;
    }

    if (restoredState.isNotEmpty())
        if (const auto saved = workspace::Layout::parse (restoredState.toStdString(), getWidth(), getHeight()))
        {
            for (int i = 0; i < workspace::panelCount; ++i) // the rects only: what was shown/hidden since stays
                layout.panels[(std::size_t) i].bounds = saved->panels[(std::size_t) i].bounds;
            layout.width = saved->width;
            layout.height = saved->height;
            applyLayout();
            return;
        }

    layout.resize (getWidth(), getHeight());
    applyLayout();
}

void Workspace::paintOverChildren (juce::Graphics& g)
{
    if (dockedDrawerMode && browserOpen)
    {
        const auto b = layout[Panel::browser].bounds;
        if (b.h > 0 && b.y > 0)
        {
            g.setColour (theme::colour::accent);
            g.fillRect (b.x, b.y - 1, b.w, 2);
        }
    }
}

void Workspace::paint (juce::Graphics& g)
{
    using namespace theme;
    themeui::paintWorkspaceBackdrop (g, getLocalBounds()); // the theme's colour and image (Options › Theme, round 162d)

    // an empty desktop says how to bring the panels back
    bool any = false;
    for (int i = 0; i < workspace::panelCount; ++i)
        any = any || (layout[(Panel) i].visible && ! layout[(Panel) i].detached);

    if (! any)
    {
        g.setColour (colour::textDisabled);
        g.setFont (font (type::body));
        g.drawFittedText (tr ("F5 Playlist   F6 Channel Rack   F7 Piano Roll   F9 Mixer   Alt+F8 Browser"), getLocalBounds().reduced (20),
                          juce::Justification::centred, 2);
    }
}

void Workspace::resetLayout()
{
    layout = workspace::Layout::makeDefault (juce::jmax (1, getWidth()), juce::jmax (1, getHeight()));
    layoutReady = true;
    pristine = true;
    restoredState.clear();
    applyLayout();

    if (onDefaultLayout)
        onDefaultLayout();
}

int Workspace::bringBackOffscreen()
{
    const auto moved = layout.bringBackOffscreen();
    applyLayout();
    return moved;
}

juce::String Workspace::getLayoutText() const
{
    return juce::String (layout.serialise());
}

bool Workspace::applyLayoutText (const juce::String& text)
{
    if (! layoutReady)
    {
        if (! workspace::Layout::parse (text.toStdString(), 1000, 1000))
            return false;

        pendingState = text;
        return true;
    }

    const auto parsed = workspace::Layout::parse (text.toStdString(), getWidth(), getHeight());

    if (! parsed)
        return false;

    layout = *parsed;
    pristine = false;
    restoredState = text;
    applyLayout();
    return true;
}

juce::File Workspace::layoutsFolder()
{
    return PluginHost::settingsFolder().getChildFile ("layouts");
}

bool Workspace::saveLayoutAs (const juce::String& name)
{
    const auto folder = layoutsFolder();
    folder.createDirectory();
    return folder.getChildFile (juce::File::createLegalFileName (name) + ".txt").replaceWithText (getLayoutText());
}

bool Workspace::loadLayout (const juce::File& file)
{
    return applyLayoutText (file.loadFileAsString());
}

void Workspace::setPersistent (bool shouldPersist)
{
    persistent = shouldPersist;

    if (persistent && ! layoutReady)
        pendingState = stateFile().loadFileAsString();
}

void Workspace::saveState()
{
    if (persistent && layoutReady)
        stateFile().replaceWithText (getLayoutText());
}
} // namespace mixx
