#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/ThemePalette.h"

// mixx design tokens: the single source of colours, type sizes, spacing and radii for the whole UI,
// plus the LookAndFeel that draws every stock JUCE widget with them.
//
// Identity: dark, flat, high contrast, with one red accent used sparingly (selection, active
// states, playhead/record, primary actions). Surfaces get lighter as they rise ("elevation").
namespace mixx::theme
{
// --- colours -----------------------------------------------------------------------------------
// (aliases repeat the hex value: juce::Colour is not constexpr, and copying another inline
// variable during static initialisation is not reliably ordered across translation units)
namespace colour
{
// backgrounds by elevation (0 = deepest) — mixx Light palette (exact MixxTheme.h)
inline juce::Colour bg0 { 0xfff6f6f6 };   // editor canvases, insets, meter wells
inline juce::Colour bg1 { 0xffffffff };   // app background, menu bar, status bar
inline juce::Colour bg2 { 0xffffffff };   // panels (browser, rack, mixer strips)
inline juce::Colour bg3 { 0xfff7f7f7 };   // raised surfaces: toolbar, headers, popups
inline juce::Colour bg4 { 0xffededed };   // controls at rest
inline juce::Colour bg5 { 0xffe2e2e2 };   // controls hovered
inline juce::Colour bg6 { 0xffd5d5d5 };   // controls pressed / neutral "on"

inline juce::Colour border { 0xffcccccc };       // hairlines between areas
inline juce::Colour borderStrong { 0xffb0b0b0 }; // control outlines

inline juce::Colour textPrimary { 0xff191919 };
inline juce::Colour textSecondary { 0xff505050 };
inline juce::Colour textDisabled { 0xff767676 };

// the mixx Mint Green primary accent + dark ink onAccent
inline juce::Colour accent { 0xff00d97e };
inline juce::Colour accentHover { 0xff52ef7c };
inline juce::Colour accentPressed { 0xff00b868 };
inline juce::Colour accentMuted { 0xffe5f9ee };  // tinted backgrounds (armed, selected rows)
inline juce::Colour onAccent { 0xff111111 };     // high-contrast dark ink drawn on bright mixx plates

// mixx signature candy control plate palette
inline juce::Colour vibezAqua { 0xff00e5d4 };
inline juce::Colour mixxMint { 0xff00ff96 };
inline juce::Colour mixxGreen { 0xff52ef7c };
inline juce::Colour mixxPurple { 0xffad55ff };
inline juce::Colour mixxViolet { 0xffd200ff };
inline juce::Colour mixxYellow { 0xffffdc3d };
inline juce::Colour mixxOrange { 0xffff9b37 };
inline juce::Colour mixxBlue { 0xff3fa7ff };
inline juce::Colour mixxRed { 0xffff4f66 };
inline juce::Colour mixxInk { 0xff111111 };

// semantic
inline juce::Colour selection { 0xff00d97e }; // = accent: selected notes/clips outline
inline juce::Colour selectionFill { 0x33ad55ff };               // selection rectangles
inline juce::Colour playhead { 0xff00b868 }; // = accent
inline juce::Colour record { 0xffff4f66 };
inline juce::Colour automation { 0xffad55ff };                   // electric purple automation curves and clips
inline juce::Colour info { 0xff3fa7ff };                         // secondary values (pan, links)
inline juce::Colour ledOn { 0xff00d97e };                        // "active/unmuted" LEDs
inline juce::Colour ledOff { 0xffcccccc };
inline juce::Colour warning { 0xffffdc3d };                      // markers, missing items
inline juce::Colour meterLow { 0xff52ef7c };
inline juce::Colour meterMid { 0xffffdc3d };
inline juce::Colour meterClip { 0xffff4f66 };

// step sequencer / editors
inline juce::Colour knobArc { 0xff00b868 };     // rotary value arcs at rest
inline juce::Colour knobTrack { 0xffd5d5d5 };   // the unlit part of a knob's ring
inline juce::Colour stepOff { 0xffe8e8e8 };
inline juce::Colour stepOffAlt { 0xfff2e6ff };   // every other group of 4 steps (soft purple tint)
inline juce::Colour stepOn { 0xff00d97e }; // = accent
inline juce::Colour stepNote { 0xffad55ff };     // a step that only has a Piano Roll note (electric purple)
inline juce::Colour gridBar { 0xffc6c6c6 };      // bar lines
inline juce::Colour gridBeat { 0xffe0e0e0 };     // beat lines
inline juce::Colour gridStep { 0xfff0f0f0 };     // step lines
inline juce::Colour keyWhite { 0xffffffff };
inline juce::Colour keyBlack { 0xff191919 };
inline juce::Colour rowWhite { 0xffffffff };     // Piano Roll rows of white keys
inline juce::Colour rowBlack { 0xfff6f6f6 };     // rows of black keys
inline juce::Colour noteSoft { 0xffad55ff };     // note colour at velocity 0 (electric purple)
inline juce::Colour noteHard { 0xff52ef7c };     // note colour at velocity 1 (bright green)
inline juce::Colour noteMuted { 0xffcccccc };
inline juce::Colour audioClip { 0xffff9b37 };    // mixx bright orange audio clips
} // namespace colour

// User themes (round 162d): the tokens above hold mixx's built-in look until a theme replaces them (ui/ThemeSettings.h
// applies one live). Code reads the tokens when it paints, so never copy one into a member or a static.
void setPalette (const themes::Palette& palette); // the tokens only (ThemeSettings also refreshes the windows)
themes::Palette currentPalette();

// --- typography ----------------------------------------------------------------------------------
#ifdef small
 #undef small
#endif
namespace type
{
inline constexpr float caption = 11.0f;  // grid numbers, small captions
inline constexpr float small = 12.0f;    // secondary labels, status bar, tooltips
inline constexpr float body = 13.0f;     // default control text
inline constexpr float title = 15.0f;    // panel titles
inline constexpr float display = 20.0f;  // the transport position
} // namespace type

// The UI font at `size` (plain or bold). Round 190gr (U1): the fonts come from a small cache, so a paint no longer makes a
// new juce::Font whose typeface JUCE then looks up by name (its typeface cache compares the family and style strings),
// and the fonts a paint sets share one JUCE font object, so JUCE's glyph and context checks see the same font at once.
// The cache empties when the interface font changes (clearFontCache) and with the image caches (ui/ImageCaches.h).
// MIXX_PAINT_CACHE=0 (diagnostics) makes a new font on every call, as before.
juce::Font font (float size, bool bold = false);
void clearFontCache();

// The width a column of labels needs: `minWidth` when every text fits in it (the English layout), else the widest
// text (+ the label borders), up to `maxWidth` (round 165o: translated labels are often longer).
int labelColumnWidth (std::initializer_list<const juce::Label*> labels, int minWidth, int maxWidth);

// A menu item's text with mixx's accelerator letter `key` (core/MenuMnemonic.h, round 170a): the letter is underlined in
// the menu and typing it picks the item, e.g. theme::mnemonic (tr ("Delete..."), 'D').
juce::String mnemonic (const juce::String& text, char key);
// Japanese / Korean / Chinese: the installed UI font family mixx uses for that language (empty: none installed, or a
// language that needs no font of its own — see needsOwnFont).
juce::String uiFontForLanguage (const juce::String& languageId);
bool needsOwnFont (const juce::String& languageId);

// Settings › General › Interface font (round 179a). The platform's default family (empty on macOS: JUCE's own pick), the
// installed families for the list, and the choice saved in the profile (empty: the default).
juce::String defaultUiFont();
juce::StringArray installedUiFonts();
juce::String savedUiFont();
void saveUiFont (const juce::String& family);

// Same for a text button (its padding included).
int buttonWidth (const juce::TextButton& button, int minWidth, int maxWidth);

// --- menus -------------------------------------------------------------------------------------------
// Options › General › Menu density (round 163): compact rows close to native Windows / FL menus (the default),
// or the roomier rows of mixx 0.1.17 and older.
namespace menus
{
void setCompact (bool compact);
bool compact();
int itemHeight();    // a normal row
int headerHeight();  // a section header (the "DOCUMENTS" titles)
int separatorHeight();
} // namespace menus

juce::Font monoFont (float size); // (cached as font() is)

// --- spacing and radii ---------------------------------------------------------------------------
namespace space
{
inline constexpr int xs = 2, sm = 4, md = 8, lg = 12, xl = 16;
}

namespace radius
{
inline constexpr float sm = 0.0f, md = 0.0f, lg = 0.0f;
}

// --- helpers -------------------------------------------------------------------------------------
inline juce::Colour mixxTrackColour (int index)
{
    // Aqua, green, and purple signature track/pattern palette
    static constexpr std::uint32_t kPalette[] = {
        0xff00e5d4, // aqua
        0xff52ef7c, // green
        0xffad55ff  // purple
    };
    return juce::Colour (kPalette[(std::size_t) (index >= 0 ? index : -index) % 3]);
}

inline juce::Colour randomMixxTrackColour()
{
    return mixxTrackColour (juce::Random::getSystemRandom().nextInt (3));
}

inline juce::Colour stepOff (int step)
{
    return (step / 4) % 2 == 0 ? colour::stepOff : colour::stepOffAlt; // alternating groups of 4
}

inline juce::Colour muteLed (bool muted)
{
    return muted ? colour::ledOff : colour::ledOn;
}

// Piano Roll note colour by velocity (soft = electric purple, hard = mint green).
inline juce::Colour noteColour (float velocity)
{
    return colour::noteSoft.interpolatedWith (colour::noteHard, juce::jlimit (0.0f, 1.0f, velocity));
}

// Note colour groups (REA round 153): group 0 is mixx's note colour, groups 1..15 alternate mint/purple/vivid hues
inline juce::Colour noteGroupHue (int group)
{
    if (group <= 0)
        return colour::noteHard;
    return mixxTrackColour (group);
}

inline juce::Colour noteGroupColour (int group, float velocity)
{
    if (group <= 0)
        return noteColour (velocity);
    const auto hue = noteGroupHue (group);
    return hue.withMultipliedBrightness (0.68f + 0.32f * juce::jlimit (0.0f, 1.0f, velocity));
}

// A user/channel colour kept vivid in mixx style while fitting panel contrast.
inline juce::Colour tame (juce::Colour c)
{
    return c.withMultipliedSaturation (0.92f).withBrightness (juce::jmin (c.getBrightness(), 0.86f));
}

// Rebrand any FL / mixx / Pocket plugin or preset display name to clean naming (while keeping disk paths & preset keys intact).
inline juce::String rebrandName (juce::String s)
{
    if (s.isEmpty())
        return s;

    // Exact plugin name overrides (distinct names for collisions & user renames)
    static const std::pair<const char*, const char*> kExact[] = {
        { "mixx Tune", "xxKey" },
        { "mixx Pitch Shift", "Pitch Shifter" },
        { "Pitch shift", "Pitch Shift Mini" },
        { "Pitch shift (mixx)", "Pitch Shift Mini" },
        { "Frequency shifter", "Freq Shifter Mini" },
        { "Frequency shifter (mixx)", "Freq Shifter Mini" },
        { "mixx Chorus", "Classic Chorus" },
        { "mixx Delay", "Classic Delay" },
        { "mixx Vocoder", "Vocoder Pro" },
        { "Pocket Chorus", "Chorus Mini" },
        { "Pocket Compressor", "Compressor Mini" },
        { "Pocket Distortion", "Distortion Mini" },
        { "Pocket EQ", "4-Band EQ" },
        { "Pocket Filter", "Filter Mini" },
        { "Pocket Limiter", "Limiter Mini" },
        { "Pocket Reverb", "Reverb Mini" },
        { "Pocket Tape Delay", "Tape Delay Mini" },
    };
    for (const auto& [from, to] : kExact)
        if (s == from)
            return to;

    static const std::pair<const char*, const char*> kMap[] = {
        { "Fruity Love Philter", "Filter Bank" },
        { "mixx Love Philter", "Filter Bank" },
        { "Love Philter", "Filter Bank" },
        { "Fruity Convolver", "Convolver" },
        { "mixx Convolver", "Convolver" },
        { "Fruity Squeeze", "Bitcrush" },
        { "mixx Squeeze", "Bitcrush" },
        { "Fruity Granulizer", "Granular" },
        { "mixx Granulizer", "Granular" },
        { "Fruity Slicer 2", "Beat Slicer 2" },
        { "mixx Slicer 2", "Beat Slicer 2" },
        { "Fruity Slicer", "Beat Slicer" },
        { "mixx Slicer", "Beat Slicer" },
        { "Fruity DX10", "2-Op FM" },
        { "mixx DX10", "2-Op FM" },
        { "Fruity Reeverb 2", "Reverb 2" },
        { "mixx Reeverb 2", "Reverb 2" },
        { "Fruity Reeverb", "Reverb" },
        { "mixx Reeverb", "Reverb" },
        { "Reeverb 2", "Reverb 2" },
        { "Reeverb", "Reverb" },
        { "FL Keys", "Studio Keys" },
        { "FL Slayer", "Guitar Model" },
        { "Toxic Biohazard", "BioFM" },
        { "Transistor Bass", "Acid 303" },
        { "Wave Traveller", "Scratch Deck" },
        { "Kepler Exo", "Juno Exo" },
        { "Kepler", "Juno Analog" },
        { "Gross Beat", "Time Gate" },
        { "Soundgoodizer", "Enhancer" },
        { "Maximus", "Maximizer" },
        { "Vocodex", "Vocoder Pro" },
        { "Distructor", "Multi-FX" },
        { "EQUO", "Morph EQ" },
        { "LuxeVerb", "Luxe Reverb" },
        { "Pitcher", "Pitch Tune" },
        { "3x Osc", "3x Synth" },
        { "3xOsc", "3x Synth" },
        { "Sytrus", "Matrix FM" },
        { "Harmor", "Spectral Synth" },
        { "Harmless", "Additive" },
        { "Morphine", "Morph Synth" },
        { "PoiZone", "Subtractive" },
        { "Sakura", "String Model" },
        { "BooBass", "Electric Bass" },
        { "SimSynth", "Classic Synth" },
        { "MiniSynth", "Mini Synth" },
        { "Plucked!", "Pluck String" },
        { "Sawer", "Vintage Saw" },
        { "BeepMap", "Image Synth" },
        { "mixx Keys", "Studio Keys" },
        { "mixx Guitar", "Guitar Model" },
        { "Slicex", "Slice Deck" },
        { "Drumaxx", "Drum Matrix" },
        { "Drumpad", "Drum Pad" },
        { "Fruit Kick", "Kick Synth" },
        { "BassDrum", "Sub Kick" },
        { "Ogun", "Metallic" },
        { "GMS", "Groove Synth" },
        { "FPC", "16-Pad Kit" },
        { "Edison", "Audio Editor" },
        { "Newtone", "Pitch Editor" },
        { "NewTone", "Pitch Editor" },
        { "Newtime", "Time Editor" },
        { "NewTime", "Time Editor" },
        { "FL ", "" },
    };
    for (const auto& [from, to] : kMap)
        if (s.contains (from))
            s = s.replace (from, to);

    // Strip redundant leading "mixx " / "fruity " / "Pocket " brand prefixes and trailing " (mixx)"
    if (s.startsWithIgnoreCase ("mixx ") && s.length() > 5)
        s = s.substring (5);
    else if (s.startsWithIgnoreCase ("fruity ") && s.length() > 7)
        s = s.substring (7);
    else if (s.startsWith ("Pocket ") && s.length() > 7)
        s = s.substring (7);
    if (s.endsWith (" (mixx)"))
        s = s.dropLastCharacters (7);
    return s;
}

// Upper case for small caption headers, including accented Latin letters (ã -> Ã), which the C
// runtime's towupper leaves alone on Windows.
inline juce::String caps (const juce::String& text)
{
    juce::String out;
    for (auto c : text)
    {
        if ((c >= 0xe0 && c <= 0xfe && c != 0xf7))
            c -= 0x20;
        else
            c = juce::CharacterFunctions::toUpperCase (c);
        out += juce::String::charToString (c);
    }
    return out;
}

// g.setColour (colour) + g.fillRoundedRectangle, faster where the frame is drawn on the CPU (Linux): nothing outside the
// clip, a plain rectangle when the clip misses the corners, the shape (or a big one's corners) from a cached sprite.
void fillRoundRect (juce::Graphics& g, juce::Rectangle<float> r, float corner, juce::Colour colour);
// The launch triangle of a clip slot (a triangle pointing right, filling `a`, in `colour`; g's colour is `colour` after),
// from cached tiles (round 190gr, U2): Linux's software renderer within one level per channel of drawing it straight
// (--selftest paint_caches); Direct2D (where each triangle drawn straight is a new path geometry) see paintCacheSelfTest.
void fillLaunchTriangle (juce::Graphics& g, juce::Rectangle<float> a, juce::Colour colour);
// The frozen mark (round 190ay, Freeze): a small tag with a six-armed snowflake, in the shape of the stand-in tag. `tag`
// is the tag's fill (the info colour while the frozen audio is up to date, the warning colour when it needs attention).
void drawFrozenTag (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour tag, juce::Colour flake);

// mixx's number wheel ("digiwheel": channel RANGE / TRACK, the rack's insert box) in the mixx skin: a dark inset display,
// red only while hovered or dragged. Draws the box (with mixx's small up / down marks at its right when `marks`); returns
// the colour for its value text, which goes in box.withTrimmedRight (digitMarksWidth) when marked (round 168s).
constexpr float digitMarksWidth = 9.0f;
juce::Colour drawDigitDisplay (juce::Graphics& g, juce::Rectangle<float> box, bool hot, bool dimmed = false, bool marks = false);

// Draws a rotary value arc in the mixx style (used by custom-painted knobs too).
void drawKnob (juce::Graphics& g, juce::Rectangle<float> bounds, float value01, bool bipolar, juce::Colour arc, bool hover = false);

// --- legacy names (kept so code written against the old palette keeps compiling) ---------------
inline juce::Colour window { 0xff091009 }; // = colour::bg1
inline juce::Colour panel { 0xff0d140d }; // = colour::bg2
inline juce::Colour toolbar { 0xff142014 }; // = colour::bg3
inline juce::Colour channelButton { 0xff1b2b1b }; // = colour::bg4
inline juce::Colour channelButtonSelected { 0xff2f4a2f }; // = colour::bg6
inline juce::Colour knobBackground { 0xff050805 }; // = colour::bg0
inline juce::Colour stepOn { 0xff00ff96 }; // = colour::stepOn
inline juce::Colour stepOnOffGrid { 0xffad55ff }; // = colour::stepNote
inline juce::Colour accentOrange { 0xff00ff96 }; // = colour::accent
inline juce::Colour accentGreen { 0xff52ef7c }; // = colour::ledOn
inline juce::Colour accentBlue { 0xff3fa7ff }; // = colour::info
inline juce::Colour playhead { 0xff00ff96 }; // = colour::playhead
inline juce::Colour text { 0xfff3fbf2 }; // = colour::textPrimary

// --- fonts of the system (issue #142) ------------------------------------------------------------------
// The folders JUCE scans for fonts, from the ones fontconfig knows (Linux): only absolute, existing folders JUCE's
// list can carry, none of them inside another one of the list (JUCE reads each with everything below it).
juce::StringArray fontFoldersToScan (const juce::StringArray& fontconfigFolders, const std::function<bool (const juce::String&)>& exists);
// --selftest "fonts=": every font mixx draws with has a typeface and glyphs, and a font without one does not crash.
juce::String fontSelfTest();
// --selftest "paint_caches=" (round 190gr): the font cache and the shape tiles against shapes drawn straight.
juce::String paintCacheSelfTest();

// --- LookAndFeel ---------------------------------------------------------------------------------
class LookAndFeel final : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();

    // re-reads the colour tokens into the stock widgets' colours (after a theme change)
    void refreshColours();

    // Japanese, Korean and Chinese: the OS's UI font for that script becomes the default sans-serif (Segoe UI and the
    // other Latin UI fonts have no CJK glyphs; the font fallback would otherwise pick a CJK face per run, which may be
    // a Chinese face for Japanese text). Returns the chosen family, or empty when the default is kept.
    juce::String applyLanguageFont (const juce::String& languageId);

    // At start-up: the font saved in Settings (runOverride: --uifont, for this run only) when it is installed, else
    // the default for this language (applyLanguageFont). Returns the family chosen, empty when the default stays.
    juce::String applyInterfaceFont (const juce::String& languageId, const juce::String& runOverride = {});

    // Every font gets a typeface (issue #142): one whose family is not installed draws with mixx's own font.
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;

    // property set on a Button / TabBarButton to draw one of mixx::Icon next to (or instead of) its text
    static constexpr const char* iconProperty = "lynxIcon";
    // property set on a Button to give it a signature mixx candy-colored square plate (ARGB uint32)
    static constexpr const char* mixxPlateProperty = "mixxPlate";

    // buttons
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour, bool highlighted, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;
    void drawTickBox (juce::Graphics&, juce::Component&, float x, float y, float w, float h, bool ticked, bool enabled, bool highlighted, bool down) override;

    // combo boxes and menus
    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown, int buttonX, int buttonY, int buttonW, int buttonH, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted,
                            bool isTicked, bool hasSubMenu, const juce::String& text, const juce::String& shortcutKeyText,
                            const juce::Drawable* icon, const juce::Colour* textColour) override;
    void drawPopupMenuSectionHeader (juce::Graphics&, const juce::Rectangle<int>& area, const juce::String& sectionName) override;
    juce::Font getPopupMenuFont() override;
    void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardMenuItemHeight, int& idealWidth, int& idealHeight) override;
    int getPopupMenuBorderSize() override { return 4; }
    // keeps a submenu from opening over its own multi-column parent menu (round 162d: JUCE then misses the click on
    // the submenu's items — the mixer track menu's "Change color" did nothing, issue #9)
    void preparePopupMenuWindow (juce::Component& newWindow) override;
    void drawMenuBarBackground (juce::Graphics&, int width, int height, bool isMouseOverBar, juce::MenuBarComponent&) override;
    void drawMenuBarItem (juce::Graphics&, int width, int height, int itemIndex, const juce::String& itemText, bool isMouseOverItem,
                          bool isMenuOpen, bool isMouseOverBar, juce::MenuBarComponent&) override;
    juce::Font getMenuBarFont (juce::MenuBarComponent&, int itemIndex, const juce::String& itemText) override;
    int getMenuBarItemWidth (juce::MenuBarComponent&, int itemIndex, const juce::String& itemText) override;

    // sliders
    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPosProportional, float rotaryStartAngle,
                           float rotaryEndAngle, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos, float minSliderPos, float maxSliderPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;
    juce::Button* createSliderButton (juce::Slider&, bool isIncrement) override;
    juce::Slider::SliderLayout getSliderLayout (juce::Slider&) override;

    // scrollbars
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int width, int height, bool isScrollbarVertical, int thumbStartPosition,
                        int thumbSize, bool isMouseOver, bool isMouseDown) override;
    int getDefaultScrollbarWidth() override { return 10; }
    bool areScrollbarButtonsVisible() override { return false; }

    // tabs
    int getTabButtonBestWidth (juce::TabBarButton&, int tabDepth) override;
    void drawTabButton (juce::TabBarButton&, juce::Graphics&, bool isMouseOver, bool isMouseDown) override;
    void drawTabbedButtonBarBackground (juce::TabbedButtonBar&, juce::Graphics&) override;
    void drawTabAreaBehindFrontButton (juce::TabbedButtonBar&, juce::Graphics&, int w, int h) override;

    // text
    void fillTextEditorBackground (juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawLabel (juce::Graphics&, juce::Label&) override;

    // tooltips, alerts, windows
    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
    void drawAlertBox (juce::Graphics&, juce::AlertWindow&, const juce::Rectangle<int>& textArea, juce::TextLayout&) override;
    int getAlertWindowButtonHeight() override { return 30; }
    juce::Font getAlertWindowTitleFont() override;
    juce::Font getAlertWindowMessageFont() override;
    juce::Font getAlertWindowFont() override;
    void drawDocumentWindowTitleBar (juce::DocumentWindow&, juce::Graphics&, int w, int h, int titleSpaceX, int titleSpaceW,
                                     const juce::Image* icon, bool drawTitleTextOnLeft) override;
    juce::Button* createDocumentWindowButton (int buttonType) override;
    void drawCornerResizer (juce::Graphics&, int w, int h, bool isMouseOver, bool isMouseDragging) override;
    void drawProgressBar (juce::Graphics&, juce::ProgressBar&, int width, int height, double progress, const juce::String& textToShow) override;
    void drawGroupComponentOutline (juce::Graphics&, int w, int h, const juce::String& text, const juce::Justification&, juce::GroupComponent&) override;

    // file browser (the mixx browser panel is a FileTreeComponent)
    void drawFileBrowserRow (juce::Graphics&, int width, int height, const juce::File& file, const juce::String& filename, juce::Image* icon,
                             const juce::String& fileSizeDescription, const juce::String& fileTimeDescription, bool isDirectory,
                             bool isItemSelected, int itemIndex, juce::DirectoryContentsDisplayComponent&) override;
    void drawTreeviewPlusMinusBox (juce::Graphics&, const juce::Rectangle<float>& area, juce::Colour backgroundColour, bool isOpen, bool isMouseOver) override;
};
} // namespace mixx::theme
