#include "ui/PluginSkin.h"
#include "ui/ImageCaches.h"

#include "core/Effects.h"
#include "ui/I18n.h"
#include "ui/WindowOwner.h"

#include <cstdint>
#include <cstring>
#include <unordered_map>

#if JUCE_WINDOWS
extern "C" __declspec (dllimport) int __stdcall SystemParametersInfoW (unsigned int, unsigned int, void*, unsigned int);
static int lynxSystemParametersInfoW (unsigned int a, unsigned int b, void* c, unsigned int d) { return SystemParametersInfoW (a, b, c, d); }
#endif

namespace mixx::skin
{
namespace
{
constexpr float pi = juce::MathConstants<float>::pi;
constexpr float arcStart = -pi * 0.75f;
constexpr float arcRange = pi * 1.5f;

juce::Path arcPath (juce::Point<float> c, float r, float from, float to)
{
    juce::Path p;
    p.addCentredArc (c.x, c.y, r, r, 0.0f, juce::jmin (from, to), juce::jmax (from, to), true);
    return p;
}

juce::PathStrokeType roundStroke (float w)
{
    return juce::PathStrokeType (w, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
}
} // namespace

juce::Colour accentFor (EffectKind kind)
{
    switch (kind)
    {
        case EffectKind::reverb: case EffectKind::reeverb2: case EffectKind::reeverb1: case EffectKind::luxeVerb: case EffectKind::convolver:
        case EffectKind::epochVerb: case EffectKind::atrium: case EffectKind::foilPlate: case EffectKind::nebula: case EffectKind::halo:
        case EffectKind::horizon:
        case EffectKind::pocketReverbClassic: case EffectKind::pocketReverb2: case EffectKind::pocketReverb: // round 190dw
            return colour::violet;
        case EffectKind::delay: case EffectKind::fruityDelay2: case EffectKind::fruityDelay3: case EffectKind::fruityDelayBank: case EffectKind::pocketTranceDelay: case EffectKind::pocketTapeDelay: case EffectKind::pocketTapeStop:
        case EffectKind::multibandDelay: case EffectKind::echoform: case EffectKind::spiralEcho: case EffectKind::geminiDoubler:
        case EffectKind::newtime:
            return colour::azure;
        case EffectKind::chorus: case EffectKind::fruityChorus: case EffectKind::hyperChorus: case EffectKind::vintageChorus:
        case EffectKind::fruityFlanger: case EffectKind::fruityFlangus: case EffectKind::fruityPhaser: case EffectKind::vintagePhaser:
        case EffectKind::orbit: case EffectKind::latticeMod: case EffectKind::autoPan: case EffectKind::fruityPanOMatic:
        case EffectKind::effector: case EffectKind::pocketMultiFx: case EffectKind::pocketWowFlutter: case EffectKind::pocketPhaser: case EffectKind::pocketFlanger: case EffectKind::pocketTremolo: case EffectKind::pocketChorus: case EffectKind::freqShift: case EffectKind::grossBeat: case EffectKind::volumeGate: case EffectKind::rhythmGain:
            return colour::teal;
        case EffectKind::compressor: case EffectKind::limiter: case EffectKind::fruityLimiter: case EffectKind::fruityCompressor:
        case EffectKind::fruityMultiband: case EffectKind::crestCompressor: case EffectKind::prismMultiband: case EffectKind::sentryGate:
        case EffectKind::apexLimiter: case EffectKind::glowLeveler: case EffectKind::hushDeEsser: case EffectKind::transientProcessor: case EffectKind::shellChannel: case EffectKind::strikeShaper: case EffectKind::anvilBus:
        case EffectKind::maximus: case EffectKind::peakController: case EffectKind::pocketLimiterClassic: case EffectKind::pocketLimiter: case EffectKind::pocketLeveller: case EffectKind::pocketGate:
        case EffectKind::pocketAutoduck:
        case EffectKind::pocketCompressor: case EffectKind::pocketMultiband:
            return colour::amber;
        case EffectKind::distortion: case EffectKind::fruityBloodOverdrive: case EffectKind::fruityFastDist: case EffectKind::ember: case EffectKind::kilnChannel: case EffectKind::fretChannel:
        case EffectKind::hardcore: case EffectKind::distructor: case EffectKind::fruityWaveShaper: case EffectKind::fruitySoftClipper:
        case EffectKind::lofi: case EffectKind::squeeze: case EffectKind::pocketDistortion: case EffectKind::pocketWaveshaper:
            return colour::ember;
        case EffectKind::lynxTune: case EffectKind::pitchCorrect: case EffectKind::pitchShift: case EffectKind::flPitchShifter:
        case EffectKind::vocoder: case EffectKind::vocodex: case EffectKind::quellDenoiser: case EffectKind::aether: case EffectKind::newtone: case EffectKind::edison:
        case EffectKind::voiceShift:
            return colour::rose;
        case EffectKind::utility: case EffectKind::stereoShaper: case EffectKind::stereoEnhancer: case EffectKind::spreader:
        case EffectKind::fruityBalance: case EffectKind::fruitySend: case EffectKind::pocketSpacer: case EffectKind::pocketStereoizer:
        case EffectKind::pocketSpreader:
            return colour::lime;
        default:
            return colour::crimson;
    }
}

juce::Colour accentForInstrument (const juce::String& name)
{
    if (name.containsIgnoreCase ("Keys") || name.containsIgnoreCase ("Piano")) return colour::azure;
    if (name.containsIgnoreCase ("Bass")) return colour::ember;
    if (name.containsIgnoreCase ("Harmor") || name.containsIgnoreCase ("Sytrus")) return colour::violet;
    return colour::crimson;
}


// --- effects level -------------------------------------------------------------------------------

namespace
{
bool reduced = false;
Style currentStyle = Style::glow;
Art currentArt = Art::none;
bool motion = true;

// a deterministic grain tile (white and black specks at a few % alpha) laid over the canvases
const juce::Image& grainTile()
{
    static juce::Image tile;
    static const bool registered = mixx::ui::registerImageCache ([] { tile = {}; }); (void) registered;
    if (tile.isNull())
        tile = [] {
        juce::Image img (juce::Image::ARGB, 128, 128, true);
        juce::Random rnd (126);
        juce::Image::BitmapData px (img, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < 128; ++y)
            for (int x = 0; x < 128; ++x)
            {
                const auto v = rnd.nextFloat();
                const auto light = rnd.nextBool();
                const auto a = (juce::uint8) (v * v * 11.0f);
                px.setPixelColour (x, y, (light ? juce::Colours::white : juce::Colours::black).withAlpha (a));
            }
        return img;
        }();
    return tile;
}

float pixelScale (juce::Graphics& g)
{
    return juce::jlimit (1.0f, 4.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
}

// a static layer rendered once per (size, accent, scale, style) into an image and blitted afterwards
void cachedLayer (juce::Graphics& g, juce::Rectangle<float> a, juce::Colour accent, int style,
                  const std::function<void (juce::Graphics&, juce::Rectangle<float>, juce::Colour)>& draw)
{
    if (a.isEmpty()) return;
    const auto scale = pixelScale (g);
    const auto w = (int) std::ceil (a.getWidth() * scale), h = (int) std::ceil (a.getHeight() * scale);
    if (w <= 0 || h <= 0 || (std::int64_t) w * h > 12'000'000) { draw (g, a, accent); return; }
    std::uint64_t key = (std::uint64_t) w;
    key = key * 16411u + (std::uint64_t) h;
    key = key * 31u + (std::uint64_t) style * 2u + (reduced ? 1u : 0u);
    key = key * 7u + (std::uint64_t) currentStyle;
    key = key * 11u + (std::uint64_t) currentArt;
    key ^= (std::uint64_t) accent.getARGB() * 0x9e3779b97f4a7c15ull;
    static std::map<std::uint64_t, juce::Image> cache;
    static const bool registered = mixx::ui::registerImageCache ([] { cache.clear(); }); (void) registered;
    auto it = cache.find (key);
    if (it == cache.end())
    {
        if (cache.size() > 10) cache.clear();
        juce::Image img (juce::Image::ARGB, w, h, true);
        {
            juce::Graphics ig (img);
            ig.addTransform (juce::AffineTransform::scale ((float) w / a.getWidth(), (float) h / a.getHeight()));
            draw (ig, { 0.0f, 0.0f, a.getWidth(), a.getHeight() }, accent);
        }
        // Both layers (canvas, backdrop) are an editor's opaque base: every canvas starts with an opaque fill. Quartz's
        // 8-bit source-over rounds the alpha of an opaque pixel under a faint translucent blit (a bloom sprite) down to
        // 254, so on macOS the base came out a hair see-through (CI selftest plugin_art). Snap such pixels back to opaque
        // (premultiplied data: the colour stays valid); real translucency is far below this threshold.
        {
            juce::Image::BitmapData px (img, juce::Image::BitmapData::readWrite);
            for (int y = 0; y < px.height; ++y)
            {
                auto* row = px.getLinePointer (y);
                for (int x = 0; x < px.width; ++x)
                {
                    auto* p = reinterpret_cast<juce::PixelARGB*> (row + x * px.pixelStride);
                    if (p->getAlpha() >= 0xfc && p->getAlpha() < 0xff) p->setAlpha (0xff);
                }
            }
        }
        it = cache.emplace (key, img).first;
    }
    g.setOpacity (1.0f);
    g.drawImage (it->second, a, juce::RectanglePlacement::stretchToFit);
}

struct OpenAnimation final : private juce::Timer
{
    OpenAnimation (juce::Component& c, Style st) : target (&c), t0 (juce::Time::getMillisecondCounterHiRes()), animStyle (st)
    {
        apply (0.0f);
        startTimerHz (60);
    }
    void apply (float u)
    {
        if (target == nullptr) return;
        const auto e = 1.0f - std::pow (1.0f - u, 3.0f); // ease out
        target->setAlpha (u >= 1.0f ? 1.0f : juce::jmax (0.02f, juce::jmin (1.0f, e * 1.4f)));
        const auto b = target->getLocalBounds().toFloat();
        // Vivid springs (a small overshoot), the others glide
        const auto spring = 1.0f - std::exp (-6.0f * u) * std::cos (u * 9.0f);
        const auto s = animStyle == Style::vivid ? 0.9f + 0.1f * spring : 0.955f + 0.045f * e;
        target->setTransform (u >= 1.0f ? juce::AffineTransform() : juce::AffineTransform::scale (s, s, b.getCentreX(), b.getCentreY()));
    }
    void timerCallback() override
    {
        const auto u = (float) juce::jmin (1.0, (juce::Time::getMillisecondCounterHiRes() - t0) / 220.0);
        apply (u);
        if (u >= 1.0f || target == nullptr)
        {
            stopTimer();
            delete this;
        }
    }
    juce::Component::SafePointer<juce::Component> target;
    double t0;
    Style animStyle;
};
} // namespace

bool reducedEffects() { return reduced; }
void setReducedEffects (bool on)
{
    reduced = on;
    kickArtLayers();
}

Style style() { return currentStyle; }
void setStyle (Style s) { currentStyle = s; }
Art art() { return currentArt; }
void setArt (Art a) { currentArt = a; }
bool artMotion() { return motion; }
void setArtMotion (bool on)
{
    motion = on;
    kickArtLayers();
}
const char* styleName (Style s)
{
    switch (s)
    {
        case Style::neon: return "Neon";
        case Style::hardware: return "Hardware";
        case Style::vivid: return "Vivid";
        case Style::themed: return "Themed";
        default: return "Glow";
    }
}
Style styleFromName (const juce::String& name)
{
    for (int i = 0; i < styleCount; ++i)
        if (name.trim().equalsIgnoreCase (styleName ((Style) i))) return (Style) i;
    return Style::glow;
}

void playOpenAnimation (juce::Component& content, Style st)
{
    if (reduced) return;
    new OpenAnimation (content, st); // deletes itself when done (or when the content goes away)
}

// --- per-plugin styles -----------------------------------------------------------------------------

namespace
{
int forced = -1;
std::map<int, int> overrides;
constexpr int soundgoodizerKey = 1000;
} // namespace

int forcedStyle() { return forced; }
void setForcedStyle (int s)
{
    forced = s >= 0 && s < styleCount ? s : -1;
    kickArtLayers();
}
int styleKey (EffectKind kind, bool soundgoodizer) { return soundgoodizer ? soundgoodizerKey : (int) kind; }

Style defaultStyleFor (int)
{
    return Style::glow; // mixx bright flat candy plugin skin for all first-party plugins
}

Style plainStyleFor (int)
{
    return Style::glow;
}

Style resolve (Style) { return forced >= 0 ? (Style) forced : Style::glow; }

Style resolve (Style, Art)
{
    return forced >= 0 ? (Style) forced : Style::glow;
}

Style styleFor (EffectKind kind, bool soundgoodizer)
{
    const auto key = styleKey (kind, soundgoodizer);
    if (forced >= 0) return (Style) forced;
    if (const auto o = overrideFor (key); o >= 0) return (Style) o;
    return Style::glow;
}

int overrideFor (int key)
{
    const auto it = overrides.find (key);
    return it != overrides.end() ? it->second : -1;
}

void setOverride (int key, int s)
{
    if (s >= 0 && s < styleCount) overrides[key] = s;
    else overrides.erase (key);
    kickArtLayers();
}

juce::String overridesToString()
{
    juce::StringArray parts;
    for (const auto& [k, s] : overrides) parts.add (juce::String (k) + ":" + styleName ((Style) s));
    return parts.joinIntoString (",");
}

void overridesFromString (const juce::String& text)
{
    overrides.clear();
    for (const auto& part : juce::StringArray::fromTokens (text, ",", ""))
        if (part.containsChar (':'))
            setOverride (part.upToFirstOccurrenceOf (":", false, false).getIntValue(), (int) styleFromName (part.fromFirstOccurrenceOf (":", false, false)));
}

void addStyleMenu (juce::PopupMenu& menu, int key, std::function<void()> changed)
{
    juce::PopupMenu sub;
    const auto now = overrideFor (key);
    auto apply = [key, changed] (int s) {
        setOverride (key, s);
        if (onStyleSettingsChanged) onStyleSettingsChanged();
        if (changed) changed();
    };
    sub.addItem (tr ("Automatic ({0})", { tr (styleName (defaultStyleFor (key))) }), true, now < 0, [apply] { apply (-1); });
    const auto hasArt = key >= 0 && key < soundgoodizerKey && artForEffect ((EffectKind) key) != Art::none;
    for (int i = 0; i < styleCount; ++i)
        if ((Style) i != Style::themed || hasArt)
            sub.addItem (tr (styleName ((Style) i)), true, now == i, [apply, i] { apply (i); });
    if (forced >= 0)
    {
        sub.addSeparator();
        sub.addItem (tr ("Settings force one style for every plugin"), false, false, [] {});
    }
    menu.addSubMenu (tr ("Plugin style"), sub);
}

// a bloom is a cached sprite per colour and strength (a radial gradient is costly per pixel; a blit is not)
void bloom (juce::Graphics& g, juce::Point<float> c, float radius, juce::Colour colour, float alpha)
{
    if (reduced || radius <= 0.5f || alpha <= 0.002f) return;
    const auto level = juce::jlimit (1, 64, (int) std::lround (alpha * 64.0f));
    const auto key = (std::uint64_t) colour.withAlpha ((juce::uint8) 255).getARGB() * 67u + (std::uint64_t) level;
    static std::unordered_map<std::uint64_t, juce::Image> sprites;
    static const bool registered = mixx::ui::registerImageCache ([] { sprites.clear(); }); (void) registered;
    auto it = sprites.find (key);
    if (it == sprites.end())
    {
        if (sprites.size() > 400) sprites.clear();
        constexpr int n = 96;
        juce::Image img (juce::Image::ARGB, n, n, true);
        {
            juce::Graphics ig (img);
            const auto a = (float) level / 64.0f;
            juce::ColourGradient grad (colour.withAlpha (a), n * 0.5f, n * 0.5f, colour.withAlpha (0.0f), (float) n, n * 0.5f, true);
            grad.addColour (0.45, colour.withAlpha (a * 0.42f));
            ig.setGradientFill (grad);
            ig.fillEllipse (0.0f, 0.0f, (float) n, (float) n);
        }
        it = sprites.emplace (key, img).first;
    }
    g.setOpacity (1.0f);
    g.drawImage (it->second, juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c), juce::RectanglePlacement::stretchToFit);
}

#include "ui/PluginStyles.inc"
#include "ui/PluginArt.inc"

// --- surfaces ------------------------------------------------------------------------------------

namespace
{
void drawCanvas (juce::Graphics& g, juce::Rectangle<float> a, juce::Colour accent, bool display)
{
    if (currentStyle == Style::themed) { artkit::canvas (g, a, accent, display); return; }
    if (currentStyle != Style::glow) { styles::canvas (g, a, accent, display, currentStyle); return; }
    // Sleek modern dark obsidian studio chassis with subtle atmospheric accent lighting
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff171a24), 0.0f, a.getY(),
                                             juce::Colour (0xff0e1017).interpolatedWith (accent, 0.04f), 0.0f, a.getBottom(), false));
    g.fillRect (a);
    if (! reduced)
    {
        const auto big = juce::jmax (a.getWidth(), a.getHeight());
        juce::ColourGradient topWash (accent.withAlpha (display ? 0.11f : 0.14f), a.getX() + a.getWidth() * 0.22f, a.getY(),
                                      accent.withAlpha (0.0f), a.getX() + a.getWidth() * 0.22f + big * 0.65f, a.getY(), true);
        g.setGradientFill (topWash);
        g.fillRect (a);
    }
}
} // namespace

void canvas (juce::Graphics& g, juce::Rectangle<float> a, juce::Colour accent)
{
    cachedLayer (g, a, accent, 0, [] (juce::Graphics& lg, juce::Rectangle<float> r, juce::Colour c) { drawCanvas (lg, r, c, false); });
}

void backdrop (juce::Graphics& g, juce::Rectangle<float> a, juce::Colour accent)
{
    cachedLayer (g, a, accent, 1, [] (juce::Graphics& lg, juce::Rectangle<float> r, juce::Colour c) { drawCanvas (lg, r, c, true); });
}

void headerBar (juce::Graphics& g, juce::Rectangle<float> a, juce::Colour accent)
{
    if (currentStyle == Style::themed && artkit::headerBar (g, a, accent)) return;
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::headerBar (g, a, accent, currentStyle); return; }
    // Sleek dark brushed studio header with a glowing top accent bar
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1e222f).interpolatedWith (accent, 0.08f), 0.0f, a.getY(),
                                             juce::Colour (0xff13161f), 0.0f, a.getBottom(), false));
    g.fillRect (a);
    g.setGradientFill (juce::ColourGradient (accent.brighter (0.18f), a.getX(), a.getY(),
                                             accent.withAlpha (0.45f), a.getRight(), a.getY(), false));
    g.fillRect (a.withHeight (2.0f));
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.drawHorizontalLine ((int) a.getBottom() - 1, a.getX(), a.getRight());
}

void brandMark (juce::Graphics&, juce::Rectangle<float>)
{
    // Intentionally omitted: keep plugin headers clean without a mixx logo
}

namespace
{
TitleFit lastFit;

// round 170k2: how each style sets a plugin's name (its size for a box this high, kerning, capitals, padding)
struct TitleLook
{
    float nominal, kerning, pad;
    bool upper;
};
TitleLook titleLook (Style s, float h)
{
    switch (s)
    {
        case Style::neon: return { juce::jlimit (14.0f, 21.0f, h * 0.74f), 0.06f, 4.0f, false };
        case Style::hardware: return { juce::jlimit (12.0f, 16.0f, h * 0.56f), 0.08f, 16.0f, true };
        case Style::vivid: return { juce::jlimit (14.0f, 20.0f, h * 0.72f), 0.03f, 3.5f, true };
        default: return { juce::jlimit (13.0f, 18.0f, h * 0.62f), 0.02f, 2.0f, false };
    }
}
float titleWidth (const TitleLook& look, const juce::String& name, float size)
{
    const auto f = juce::Font (theme::font (size, true)).withExtraKerningFactor (look.kerning);
    return juce::GlyphArrangement::getStringWidth (f, look.upper ? name.toUpperCase() : name) + look.pad;
}
// the largest size from the style's own down to minSize at which the name fits `w`; 0 when even minSize does not
float fittingSize (const TitleLook& look, const juce::String& name, float w, float minSize)
{
    for (auto size = look.nominal; size >= minSize - 0.01f; size -= 0.5f)
        if (titleWidth (look, name, size) <= w - 1.0f) // (a pixel of slack: drawText rounds its own way)
            return size;
    return 0.0f;
}
constexpr float titleMinSize = 10.0f; // smaller than this a header name stops reading as a title

float drawTitleLine (juce::Graphics& g, juce::Rectangle<float> a, const juce::String& name, juce::Colour accent, bool underline, float size);
} // namespace

TitleFit lastTitleFit() { return lastFit; }
void resetTitleFit() { lastFit = {}; }

// the prefix that may go to a small line above the name when the full name does not fit on one ("mixx Blood
// Overdrive": "Fruity" over "Blood Overdrive")
static int titlePrefixLength (const juce::String& name)
{
    for (const auto* p : { "mixx " })
        if (name.startsWithIgnoreCase (p) && name.length() > (int) std::strlen (p) + 2)
            return (int) std::strlen (p);
    return 0;
}

float titleMinWidth (const juce::String& name, float height)
{
    // the widest any style needs (a window's minimum size does not change with the style)
    auto most = 0.0f;
    for (const auto st : { Style::glow, Style::neon, Style::hardware, Style::vivid })
    {
        if (const auto n = titlePrefixLength (name); n > 0 && height >= 20.0f)
        {
            const auto low = titleLook (st, height * 0.7f);
            most = juce::jmax (most, titleWidth (low, name.substring (n), titleMinSize));
        }
        else
            most = juce::jmax (most, titleWidth (titleLook (st, height), name, titleMinSize));
    }
    return std::ceil (most) + 2.0f;
}

float titleText (juce::Graphics& g, juce::Rectangle<float> a, const juce::String& name, juce::Colour accent, bool underline)
{
    const BaseScope base;
    const auto look = titleLook (currentStyle, a.getHeight());
    lastFit = { titleWidth (look, name, look.nominal), a.getWidth(), look.nominal, 1, false };
    // 1. one line, the style's size or a little smaller
    if (const auto size = fittingSize (look, name, a.getWidth(), juce::jmax (titleMinSize, look.nominal * 0.75f)); size > 0.0f)
    {
        lastFit.size = size;
        return drawTitleLine (g, a, name, accent, underline, size);
    }
    // 2. a known prefix ("Fruity") on a small line above, the rest of the name below it
    if (const auto n = titlePrefixLength (name); n > 0 && a.getHeight() >= 20.0f)
    {
        const auto rest = name.substring (n);
        const auto top = a.withHeight (a.getHeight() * 0.36f).translated (0.0f, 1.0f);
        const auto low = a.withTrimmedTop (a.getHeight() * 0.36f);
        const auto lowLook = titleLook (currentStyle, low.getHeight());
        if (const auto size = fittingSize (lowLook, rest, low.getWidth(), titleMinSize); size > 0.0f)
        {
            const auto prefix = name.substring (0, n).trim();
            const auto prefixSize = juce::jmax (8.0f, top.getHeight() * 0.95f);
            g.setFont (juce::Font (theme::font (prefixSize, true)).withExtraKerningFactor (0.12f));
            const auto prefixWidth = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), prefix.toUpperCase()) + 4.0f;
            g.setColour (juce::Colours::white.withAlpha (0.62f));
            g.drawText (prefix.toUpperCase(), top.withTrimmedLeft (lowLook.pad > 8.0f ? 4.0f : 1.0f), juce::Justification::centredLeft, false);
            lastFit.size = size;
            lastFit.lines = 2;
            const auto w = drawTitleLine (g, low, rest, accent, false, size);
            return juce::jmax (w, prefixWidth);
        }
    }
    // 3. one line at the smallest title size (ellipsis only when even that does not fit)
    const auto size = juce::jmax (titleMinSize, fittingSize (look, name, a.getWidth(), titleMinSize));
    lastFit.size = size;
    lastFit.clipped = titleWidth (look, name, size) > a.getWidth() + 0.5f;
    return drawTitleLine (g, a, name, accent, underline, size);
}

namespace
{
float drawTitleLine (juce::Graphics& g, juce::Rectangle<float> a, const juce::String& rawName, juce::Colour accent, bool underline, float size)
{
    const auto name = theme::rebrandName (rawName);
    if (currentStyle != Style::glow) return styles::titleText (g, a, name, accent, underline, currentStyle, size);
    // Crisp luminous title on dark studio header
    g.setFont (juce::Font (theme::font (size, true)).withExtraKerningFactor (0.02f));
    const auto w = juce::jmin (a.getWidth(), juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), name) + 2.0f);
    const auto box = a.withWidth (w);
    g.setColour (juce::Colour (0xfff2f5fc));
    g.drawText (name, box, juce::Justification::centredLeft, true);
    if (underline)
    {
        const auto line = juce::Rectangle<float> (a.getX(), a.getBottom() - 3.0f, w, 2.0f);
        g.setColour (accent.withAlpha (0.75f));
        g.fillRoundedRectangle (line, 1.0f);
    }
    return w;
}
} // namespace

void drawFilledText (juce::Graphics& g, const juce::String& rawText, juce::Rectangle<float> area, juce::Justification justification)
{
    if (rawText.isEmpty() || area.isEmpty()) return;
    const auto text = theme::rebrandName (rawText);
    juce::GlyphArrangement glyphs;
    glyphs.addCurtailedLineOfText (g.getCurrentFont(), text, 0.0f, 0.0f, area.getWidth(), true);
    glyphs.justifyGlyphs (0, glyphs.getNumGlyphs(), area.getX(), area.getY(), area.getWidth(), area.getHeight(), justification);
    juce::Path outline;
    for (int i = 0; i < glyphs.getNumGlyphs(); ++i)
    {
        auto& glyph = glyphs.getGlyph (i);
        if (glyph.isWhitespace()) continue;
        juce::Path one;
        glyph.createPath (one);
        if (! one.isEmpty()) outline.addPath (one);
    }
    if (! outline.isEmpty()) g.fillPath (outline);
}

juce::String rendererProbeReport()
{
    // what a filled shape changed outside its own box, on this platform's native image type (CoreGraphics on macOS)
    const auto changedOutside = [] (const std::function<void (juce::Graphics&)>& draw, juce::Rectangle<int> inside) {
        juce::Image img (juce::Image::ARGB, 240, 80, true);
        {
            juce::Graphics g (img);
            g.fillAll (juce::Colours::black);
            draw (g);
        }
        int changed = 0;
        for (int y = 0; y < img.getHeight(); ++y)
            for (int x = 0; x < img.getWidth(); ++x)
                if (! inside.contains (x, y) && img.getPixelAt (x, y).getBrightness() > 0.05f) ++changed;
        return changed;
    };
    const auto gradient = [] (juce::Graphics& g) {
        g.setGradientFill (juce::ColourGradient (juce::Colours::white, 0.0f, 20.0f, juce::Colour (0xffd6c0c8), 0.0f, 40.0f, false));
        g.setFont (theme::font (16.0f, true));
    };
    const juce::Rectangle<int> box (20, 20, 120, 24);
    const auto rawText = changedOutside ([&] (juce::Graphics& g) { gradient (g); g.drawText ("Facet EQ", box.toFloat(), juce::Justification::centredLeft, true); }, box);
    const auto safeText = changedOutside ([&] (juce::Graphics& g) { gradient (g); drawFilledText (g, "Facet EQ", box.toFloat(), juce::Justification::centredLeft); }, box);
    const auto emptyPath = changedOutside ([&] (juce::Graphics& g) { gradient (g); g.fillPath (juce::Path()); }, {});
    juce::String r;
    r << "renderer probe (pixels changed outside the shape; 0 = right)\n";
    r << "gradient drawText \"Facet EQ\": " << rawText << "\n";
    r << "gradient drawFilledText \"Facet EQ\": " << safeText << "\n";
    r << "gradient fillPath (empty path): " << emptyPath << "\n";
    r << "result=" << (safeText == 0 ? "OK" : "FAIL") << "\n";
    return r;
}

void powerLed (juce::Graphics& g, juce::Point<float> c, float d, bool on)
{
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::powerLed (g, c, d, on, currentStyle); return; }
    const auto r = juce::Rectangle<float> (d, d).withCentre (c);
    if (on) bloom (g, c, d * 1.9f, theme::colour::ledOn, 0.55f);
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.fillEllipse (r.expanded (1.2f));
    g.setGradientFill (juce::ColourGradient (on ? theme::colour::ledOn.brighter (0.5f) : theme::colour::ledOff.brighter (0.1f), c.x, r.getY(),
                                             on ? theme::colour::ledOn.darker (0.2f) : theme::colour::ledOff.darker (0.3f), c.x, r.getBottom(), false));
    g.fillEllipse (r);
    g.setColour (juce::Colours::white.withAlpha (on ? 0.7f : 0.14f));
    g.fillEllipse (r.reduced (d * 0.3f).translated (-d * 0.1f, -d * 0.14f));
}

void section (juce::Graphics& g, juce::Rectangle<float> a, float corner, bool raised, juce::Colour tint)
{
    if (currentStyle == Style::themed && artkit::section (g, a, corner, raised, tint)) return;
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::section (g, a, corner, raised, tint, currentStyle); return; }
    // Dark elevated studio glass panel
    const auto topFill = raised ? juce::Colour (0xff1d212e) : juce::Colour (0xff151822);
    const auto botFill = raised ? juce::Colour (0xff161924) : juce::Colour (0xff11141c);
    g.setGradientFill (juce::ColourGradient (topFill, 0.0f, a.getY(), botFill, 0.0f, a.getBottom(), false));
    g.fillRoundedRectangle (a, corner);
    if (tint.getAlpha() > 0)
    {
        g.setGradientFill (juce::ColourGradient (tint.withAlpha (0.10f), 0.0f, a.getY(), tint.withAlpha (0.0f), 0.0f, a.getY() + juce::jmin (48.0f, a.getHeight() * 0.4f), false));
        g.fillRoundedRectangle (a, corner);
    }
    g.setColour (juce::Colours::white.withAlpha (raised ? 0.08f : 0.04f));
    g.drawHorizontalLine ((int) a.getY() + 1, a.getX() + corner, a.getRight() - corner);
    const auto rim = tint.getAlpha() > 0 ? tint.withAlpha (0.38f) : juce::Colour (0xff2b3040);
    g.setColour (rim);
    g.drawRoundedRectangle (a.reduced (0.5f), corner, 1.0f);
}

void sectionTitle (juce::Graphics& g, juce::Rectangle<float> strip, const juce::String& text, juce::Colour accent, float fontSize)
{
    if (currentStyle == Style::themed && artkit::sectionTitle (g, strip, text, accent, fontSize)) return;
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::sectionTitle (g, strip, text, accent, fontSize, currentStyle); return; }
    g.setFont (juce::Font (theme::font (fontSize, true)).withExtraKerningFactor (0.08f));
    const auto w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text);
    const auto dotD = juce::jmax (5.0f, fontSize * 0.55f);
    const auto x0 = strip.getCentreX() - (w + dotD + 7.0f) * 0.5f;
    const juce::Point<float> dc { x0 + dotD * 0.5f, strip.getCentreY() };
    g.setColour (accent);
    g.fillEllipse (juce::Rectangle<float> (dotD, dotD).withCentre (dc));
    g.setColour (juce::Colour (0xffe6eaf4));
    g.drawText (text, juce::Rectangle<float> (x0 + dotD + 7.0f, strip.getY(), w + 6.0f, strip.getHeight()), juce::Justification::centredLeft, false);
    const auto y = strip.getCentreY() - 0.5f;
    const auto l0 = strip.getX() + 8.0f, l1 = x0 - 7.0f, r0 = x0 + dotD + w + 15.0f, r1 = strip.getRight() - 8.0f;
    if (l1 > l0)
    {
        g.setColour (accent.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> (l0, y, l1 - l0, 1.0f));
    }
    if (r1 > r0)
    {
        g.setColour (accent.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> (r0, y, r1 - r0, 1.0f));
    }
}

void well (juce::Graphics& g, juce::Rectangle<float> a, float corner, juce::Colour glow)
{
    if (currentStyle == Style::themed && artkit::well (g, a, corner, glow)) return;
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::well (g, a, corner, glow, currentStyle); return; }
    // Deep studio display well (for EQ curves, live spectrums, transfer curves, meters)
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff0b0d14), 0.0f, a.getY(),
                                             juce::Colour (0xff0f121b), 0.0f, a.getBottom(), false));
    g.fillRoundedRectangle (a, corner);
    if (glow.getAlpha() > 0)
    {
        g.setColour (glow.withAlpha (0.07f));
        g.fillRoundedRectangle (a, corner);
    }
    g.setColour (glow.getAlpha() > 0 ? glow.withAlpha (0.45f) : juce::Colour (0xff2a3040));
    g.drawRoundedRectangle (a.reduced (0.5f), corner, 1.0f);
}

void floatingPanel (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour edge, float corner)
{
    if (currentStyle == Style::themed && artkit::floatingPanel (g, r, edge, corner)) return;
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::floatingPanel (g, r, edge, corner, currentStyle); return; }
    juce::DropShadow (juce::Colours::black.withAlpha (0.45f), 16, { 0, 6 }).drawForRectangle (g, r.toNearestInt());
    g.setColour (juce::Colour (0xff1a1e2a));
    g.fillRoundedRectangle (r, corner);
    g.setColour (edge.withAlpha (0.85f));
    g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.5f);
}

void bottomBar (juce::Graphics& g, juce::Rectangle<float> a)
{
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::bottomBar (g, a, currentStyle); return; }
    g.setColour (juce::Colour (0xff12151e));
    g.fillRect (a);
    g.setColour (juce::Colour (0xff262c3a));
    g.drawHorizontalLine ((int) a.getY(), a.getX(), a.getRight());
}

// --- controls ------------------------------------------------------------------------------------

namespace
{
void drawKnobDirect (juce::Graphics& g, juce::Rectangle<float> bounds, const KnobLook& k);
}

// Knobs are drawn once per look into a small cached image (value to 1/1000, hover in 8 steps, the screen's pixel
// scale) and blitted afterwards: a display editor repainting at 30 Hz re-uses its unchanged knobs for free. The
// bloom a big knob casts on the panel (brighter as it is turned up) is one gradient, drawn live.
juce::Colour capTintFor (const char* param)
{
    return currentStyle == Style::themed && param != nullptr ? artkit::capTintFor (param) : juce::Colour();
}

juce::Colour offLabelColour()
{
    if (currentStyle == Style::themed && artkit::onDarkFill) return juce::Colour (0xffd0d3d6); // round tp172d
    return currentStyle == Style::themed ? artkit::offLabelColour() : juce::Colour();
}

void knob (juce::Graphics& g, juce::Rectangle<float> boundsIn, const KnobLook& k)
{
    // Hardware and Vivid draw their knobs a little bigger than the cell's circle (the ring sits close to the caption)
    const auto grow = currentStyle == Style::vivid ? styles::knobScaleVivid : currentStyle == Style::hardware ? styles::knobScaleHardware
                    : currentStyle == Style::themed ? artkit::knobScale() : 1.0f;
    const auto bounds = boundsIn.withSizeKeepingCentre (boundsIn.getWidth() * grow, boundsIn.getHeight() * grow);
    const auto size = juce::jmin (bounds.getWidth(), bounds.getHeight()) - 2.0f;
    if (size <= 4.0f) return;
    if (size >= 52.0f && k.enabled && (currentStyle == Style::glow || currentStyle == Style::neon))
    {
        const auto v = juce::jlimit (0.0f, 1.0f, k.bipolar ? std::abs (k.value - 0.5f) * 2.0f : k.value);
        bloom (g, bounds.getCentre(), size * 0.8f, k.accent, 0.05f + 0.11f * v + 0.06f * juce::jmax (k.hover, k.active ? 1.0f : 0.0f));
    }
    const auto scale = pixelScale (g);
    const auto pad = size * 0.16f + 3.0f;
    const auto area = bounds.withSizeKeepingCentre (size, size).expanded (pad);
    const auto px = (int) std::ceil (area.getWidth() * scale);
    if (px > 420) { drawKnobDirect (g, bounds, k); return; }

    std::uint64_t key = (std::uint64_t) juce::jlimit (0, 1000, (int) std::lround (k.value * 1000.0f));
    key = key * 1009u + (std::uint64_t) std::lround (size * 4.0f);
    key = key * 9u + (std::uint64_t) std::lround (juce::jlimit (0.0f, 1.0f, k.hover) * 8.0f);
    key = key * 16u + (k.bipolar ? 1u : 0u) + (k.active ? 2u : 0u) + (k.enabled ? 4u : 0u) + (reduced ? 8u : 0u);
    key = key * 7u + (std::uint64_t) currentStyle;
    key = key * 11u + (std::uint64_t) currentArt;
    key = key * 401u + (std::uint64_t) std::lround (scale * 100.0f);
    key ^= (std::uint64_t) k.accent.getARGB() * 0x9e3779b97f4a7c15ull;
    key ^= (std::uint64_t) k.capTint.getARGB() * 0xc2b2ae3d27d4eb4full;

    static std::unordered_map<std::uint64_t, juce::Image> cache;
    static const bool registered = mixx::ui::registerImageCache ([] { cache.clear(); }); (void) registered;
    auto it = cache.find (key);
    if (it == cache.end())
    {
        if (cache.size() > 1500) cache.clear();
        juce::Image img (juce::Image::ARGB, px, px, true);
        {
            juce::Graphics ig (img);
            ig.addTransform (juce::AffineTransform::scale ((float) px / area.getWidth()));
            drawKnobDirect (ig, juce::Rectangle<float> (pad, pad, size, size).expanded (1.0f), k);
        }
        it = cache.emplace (key, img).first;
    }
    g.setOpacity (1.0f); // (drawImage uses the current colour's alpha)
    g.drawImage (it->second, area, juce::RectanglePlacement::stretchToFit);
}

namespace
{
void drawKnobDirect (juce::Graphics& g, juce::Rectangle<float> bounds, const KnobLook& k)
{
    const auto size = juce::jmin (bounds.getWidth(), bounds.getHeight()) - 2.0f;
    if (size <= 4.0f) return;
    const auto area = bounds.withSizeKeepingCentre (size, size);
    if (currentStyle == Style::themed) { artkit::knob (g, area, k); return; }
    if (currentStyle == Style::neon) { styles::knobNeon (g, area, k); return; }
    if (currentStyle == Style::hardware) { styles::knobHardware (g, area, k); return; }
    if (currentStyle == Style::vivid) { styles::knobVivid (g, area, k); return; }
    const auto c = area.getCentre();
    const auto small = size < 26.0f;
    const auto fx = ! small && ! reduced;
    const auto thickness = juce::jlimit (2.0f, 7.0f, size * 0.085f);
    const auto arcR = size * 0.5f - thickness * (small ? 0.6f : 0.85f);
    const auto value = juce::jlimit (0.0f, 1.0f, k.value);
    const auto accent = k.enabled ? (k.active ? k.accent.brighter (0.3f) : k.accent) : theme::colour::textDisabled;
    const auto hover = juce::jlimit (0.0f, 1.0f, k.active ? 1.0f : k.hover);

    // dragging: a halo of the accent around the whole knob
    if (k.active && fx)
    {
        juce::ColourGradient halo (accent.withAlpha (0.0f), c.x, c.y, accent.withAlpha (0.0f), c.x + size * 0.66f, c.y, true);
        halo.addColour (0.62, accent.withAlpha (0.0f));
        halo.addColour (0.76, accent.withAlpha (0.26f));
        g.setGradientFill (halo);
        g.fillEllipse (area.expanded (size * 0.16f));
    }

    // Sleek dark machined studio knob: recessed dark track, glowing accent arc, brushed metallic cap, bright needle
    const auto track = arcPath (c, arcR, arcStart, arcStart + arcRange);
    g.setColour (juce::Colour (0xff232836).interpolatedWith (juce::Colour (0xff343b4f), hover * 0.6f));
    g.strokePath (track, roundStroke (thickness));

    const auto from = k.bipolar ? arcStart + arcRange * 0.5f : arcStart;
    const auto to = arcStart + arcRange * value;
    if (std::abs (to - from) > 0.002f)
    {
        const auto arc = arcPath (c, arcR, from, to);
        if (fx)
        {
            g.setColour (accent.withAlpha (0.28f));
            g.strokePath (arc, roundStroke (thickness + 2.5f));
        }
        g.setColour (accent);
        g.strokePath (arc, roundStroke (thickness));
    }
    if (k.bipolar)
    {
        g.setColour (k.enabled ? juce::Colour (0xffd8deec) : theme::colour::textSecondary);
        const auto m = juce::jmax (2.0f, thickness * 0.5f);
        g.fillEllipse (juce::Rectangle<float> (m, m).withCentre ({ c.x, c.y - arcR - thickness * (small ? 0.9f : 1.25f) }));
    }

    const auto capR = juce::jmax (2.0f, arcR - thickness * (small ? 1.25f : 1.15f));
    const auto cap = juce::Rectangle<float> (capR * 2.0f, capR * 2.0f).withCentre (c);
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.fillEllipse (cap.translated (0.0f, 1.5f).expanded (0.5f));
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff353b4c).interpolatedWith (accent, hover * 0.12f), c.x, cap.getY(),
                                             juce::Colour (0xff1a1e28), c.x, cap.getBottom(), false));
    g.fillEllipse (cap);
    g.setColour (k.active ? accent : juce::Colours::white.withAlpha (hover > 0.1f ? 0.22f : 0.12f));
    g.drawEllipse (cap.reduced (0.5f), k.active ? 1.5f : 1.0f);

    const juce::Point<float> dir { std::sin (to), -std::cos (to) };
    const auto inner = capR * (capR > 8.0f ? 0.28f : 0.10f);
    const auto outer = capR * 0.80f;
    const auto pw = juce::jlimit (1.6f, 3.0f, size * 0.055f);
    juce::Path pointer;
    pointer.startNewSubPath (c + dir * inner);
    pointer.lineTo (c + dir * outer);
    g.setColour (k.enabled ? juce::Colour (0xfff4f7ff) : theme::colour::textSecondary);
    g.strokePath (pointer, roundStroke (pw));
}
} // namespace

void slider (juce::Graphics& g, juce::Rectangle<float> t, float value01, bool vertical, bool bipolar, juce::Colour accent, bool hot, bool enabled,
             float thumbLength, float thumbThickness)
{
    if (currentStyle == Style::themed && artkit::slider (g, t, value01, vertical, bipolar, accent, hot, enabled, thumbLength, thumbThickness)) return;
    const BaseScope base;
    if (currentStyle != Style::glow)
    {
        styles::slider (g, t, juce::jlimit (0.0f, 1.0f, value01), vertical, bipolar, accent, hot, enabled, thumbLength, thumbThickness, currentStyle);
        return;
    }
    const auto v = juce::jlimit (0.0f, 1.0f, value01);
    const auto thick = vertical ? t.getWidth() : t.getHeight();
    g.setColour (juce::Colour (0xff040506));
    g.fillRoundedRectangle (t.expanded (1.5f), thick * 0.5f + 1.5f);
    g.setColour (juce::Colour (0xff1c1e24));
    g.fillRoundedRectangle (t, thick * 0.5f);
    juce::Rectangle<float> fill;
    juce::Point<float> thumb;
    if (vertical)
    {
        const auto y = t.getBottom() - t.getHeight() * v;
        const auto from = bipolar ? t.getCentreY() : t.getBottom();
        fill = { t.getX(), juce::jmin (y, from), t.getWidth(), std::abs (from - y) };
        thumb = { t.getCentreX(), y };
    }
    else
    {
        const auto x = t.getX() + t.getWidth() * v;
        const auto from = bipolar ? t.getCentreX() : t.getX();
        fill = { juce::jmin (x, from), t.getY(), std::abs (from - x), t.getHeight() };
        thumb = { x, t.getCentreY() };
    }
    const auto c = enabled ? accent : theme::colour::textDisabled;
    if (enabled && ! fill.isEmpty() && ! reduced)
    {
        g.setColour (c.withAlpha (hot ? 0.16f : 0.10f));
        g.fillRoundedRectangle (fill.expanded (thick * 1.6f), thick * 1.6f);
        g.setColour (c.withAlpha (hot ? 0.34f : 0.22f));
        g.fillRoundedRectangle (fill.expanded (thick * 0.7f), thick);
    }
    g.setGradientFill (vertical ? juce::ColourGradient (c.brighter (0.35f), 0.0f, fill.getY(), c.darker (0.35f), 0.0f, fill.getBottom(), false)
                                : juce::ColourGradient (c.darker (0.35f), fill.getX(), 0.0f, c.brighter (0.35f), fill.getRight(), 0.0f, false));
    g.fillRoundedRectangle (fill, thick * 0.5f);
    if (enabled && ! fill.isEmpty())
    {
        g.setColour (juce::Colours::white.withAlpha (0.3f));
        if (vertical) g.fillRect (fill.withWidth (juce::jmax (1.0f, thick * 0.3f)).withX (fill.getCentreX() - thick * 0.15f));
        else g.fillRect (fill.withHeight (juce::jmax (1.0f, thick * 0.3f)).withY (fill.getCentreY() - thick * 0.15f));
    }

    // the thumb: a raised metal cap carrying an LED line in the accent
    const auto tr = vertical ? juce::Rectangle<float> (thumbLength, thumbThickness).withCentre (thumb)
                             : juce::Rectangle<float> (thumbThickness, thumbLength).withCentre (thumb);
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillRoundedRectangle (tr.translated (0.0f, 2.0f).expanded (0.5f), 3.5f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff666c79).brighter (hot ? 0.15f : 0.0f), 0.0f, tr.getY(), juce::Colour (0xff23262d), 0.0f,
                                             tr.getBottom(), false));
    g.fillRoundedRectangle (tr, 3.0f);
    g.setColour (juce::Colours::white.withAlpha (0.22f));
    g.drawHorizontalLine ((int) tr.getY() + 1, tr.getX() + 2.0f, tr.getRight() - 2.0f);
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.drawRoundedRectangle (tr.reduced (0.5f), 3.0f, 1.0f);
    const auto led = vertical ? juce::Rectangle<float> (tr.getX() + 3.0f, thumb.y - 1.0f, tr.getWidth() - 6.0f, 2.0f)
                              : juce::Rectangle<float> (thumb.x - 1.0f, tr.getY() + 3.0f, 2.0f, tr.getHeight() - 6.0f);
    if (enabled && ! reduced)
    {
        g.setColour (c.withAlpha (hot ? 0.6f : 0.4f));
        g.fillRoundedRectangle (led.expanded (1.5f), 2.0f);
    }
    g.setColour (enabled ? (hot ? c.brighter (0.6f) : c.brighter (0.3f)) : theme::colour::textSecondary);
    g.fillRoundedRectangle (led, 1.0f);
}

void button (juce::Graphics& g, juce::Rectangle<float> r, bool lit, bool hover, juce::Colour accent, float corner)
{
    if (currentStyle == Style::themed && artkit::button (g, r, lit, hover, accent, corner)) return;
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::button (g, r, lit, hover, accent, corner, currentStyle); return; }
    const bool light = theme::colour::bg0.getPerceivedBrightness() > 0.5f;
    if (light)
    {
        if (lit)
        {
            g.setGradientFill (juce::ColourGradient (accent.brighter (0.15f), 0.0f, r.getY(), accent, 0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, corner);
            g.setColour (accent.darker (0.35f));
            g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
            return;
        }
        g.setGradientFill (juce::ColourGradient (juce::Colour (hover ? 0xffffffff : 0xfff3faf5), 0.0f, r.getY(),
                                                 juce::Colour (hover ? 0xffe4f5e9 : 0xffdfece3), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, corner);
        g.setColour (hover ? accent.darker (0.2f) : juce::Colour (0xffa8c4b2));
        g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
        return;
    }
    if (lit)
    {
        // illuminated: the light spills out around the button
        if (! reduced)
        {
            g.setColour (accent.withAlpha (hover ? 0.14f : 0.09f));
            g.fillRoundedRectangle (r.expanded (4.0f), corner + 4.0f);
            g.setColour (accent.withAlpha (hover ? 0.24f : 0.16f));
            g.fillRoundedRectangle (r.expanded (2.0f), corner + 2.0f);
        }
        g.setColour (juce::Colour (0xff15161b));
        g.fillRoundedRectangle (r, corner);
        g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.78f), 0.0f, r.getY(), accent.darker (0.3f).withAlpha (0.55f), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, corner);
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.22f), 0.0f, r.getY(), juce::Colours::white.withAlpha (0.0f), 0.0f, r.getCentreY(), false));
        g.fillRoundedRectangle (r.withHeight (r.getHeight() * 0.5f), corner);
        g.setColour (accent.brighter (0.5f));
        g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
        return;
    }
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillRoundedRectangle (r.translated (0.0f, 1.5f), corner);
    g.setGradientFill (juce::ColourGradient (juce::Colour (hover ? 0xff454a56 : 0xff3a3e48), 0.0f, r.getY(), juce::Colour (hover ? 0xff2a2d35 : 0xff222429), 0.0f,
                                             r.getBottom(), false));
    g.fillRoundedRectangle (r, corner);
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
    g.setColour (juce::Colours::white.withAlpha (hover ? 0.18f : 0.11f));
    g.drawHorizontalLine ((int) r.getY() + 1, r.getX() + corner, r.getRight() - corner);
    if (hover)
    {
        g.setColour (accent.withAlpha (0.45f));
        g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
    }
}

void switchPill (juce::Graphics& g, juce::Rectangle<float> box, bool on, juce::Colour accent, bool enabled)
{
    if (currentStyle == Style::themed && artkit::switchPill (g, box, on, accent, enabled)) return;
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::switchPill (g, box, on, accent, enabled, currentStyle); return; }
    const auto c = enabled ? accent : theme::colour::textSecondary;
    const auto rr = box.getHeight() * 0.5f;
    if (on)
    {
        if (! reduced)
        {
            g.setColour (c.withAlpha (0.16f));
            g.fillRoundedRectangle (box.expanded (3.5f), rr + 3.5f);
            g.setColour (c.withAlpha (0.3f));
            g.fillRoundedRectangle (box.expanded (1.5f), rr + 1.5f);
        }
        g.setGradientFill (juce::ColourGradient (c.brighter (0.3f), 0.0f, box.getY(), c.darker (0.25f), 0.0f, box.getBottom(), false));
    }
    else
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff050607), 0.0f, box.getY(), juce::Colour (0xff15171c), 0.0f, box.getBottom(), false));
    g.fillRoundedRectangle (box, rr);
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.drawRoundedRectangle (box.reduced (0.5f), rr, 1.0f);
    const auto d = box.getHeight() - 2.0f;
    const auto knobR = juce::Rectangle<float> (d, d).withCentre ({ on ? box.getRight() - d * 0.5f - 1.0f : box.getX() + d * 0.5f + 1.0f, box.getCentreY() });
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillEllipse (knobR.translated (0.0f, 1.0f));
    g.setGradientFill (juce::ColourGradient (on ? juce::Colours::white : juce::Colour (0xff7a808c), 0.0f, knobR.getY(), on ? juce::Colour (0xffd3d6dd) : juce::Colour (0xff42464f),
                                             0.0f, knobR.getBottom(), false));
    g.fillEllipse (knobR);
}

void selector (juce::Graphics& g, juce::Rectangle<float> r, bool hover, float corner)
{
    if (currentStyle == Style::themed && artkit::selector (g, r, hover, corner)) return;
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::selector (g, r, hover, corner, currentStyle); return; }
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillRoundedRectangle (r.translated (0.0f, 1.5f), corner);
    g.setGradientFill (juce::ColourGradient (juce::Colour (hover ? 0xff464b57 : 0xff393d47), 0.0f, r.getY(), juce::Colour (hover ? 0xff2b2e36 : 0xff23252c), 0.0f,
                                             r.getBottom(), false));
    g.fillRoundedRectangle (r, corner);
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
    g.setColour (juce::Colours::white.withAlpha (hover ? 0.2f : 0.12f));
    g.drawHorizontalLine ((int) r.getY() + 1, r.getX() + corner, r.getRight() - corner);
}

namespace
{
// the ladder of LED segments over a meter (gaps every 3 px)
void segmentGaps (juce::Graphics& g, juce::Rectangle<float> r, juce::Rectangle<float> upTo, bool vertical)
{
    g.setColour (juce::Colour (0xff060708).withAlpha (0.75f));
    if (vertical)
        for (auto y = r.getBottom() - 3.0f; y > upTo.getY(); y -= 3.0f) g.drawHorizontalLine ((int) y, r.getX(), r.getRight());
    else
        for (auto x = r.getX() + 3.0f; x < upTo.getRight(); x += 3.0f) g.drawVerticalLine ((int) x, r.getY(), r.getBottom());
}
} // namespace

void meter (juce::Graphics& g, juce::Rectangle<float> r, float level01, float peak01, bool vertical)
{
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::meter (g, r, juce::jlimit (0.0f, 1.0f, level01), juce::jlimit (0.0f, 1.0f, peak01), vertical, currentStyle); return; }
    g.setColour (juce::Colour (0xff040506));
    g.fillRoundedRectangle (r.expanded (1.0f), 2.5f);
    const auto lv = juce::jlimit (0.0f, 1.0f, level01);
    auto gradient = [&] (float alpha) {
        auto gr = vertical ? juce::ColourGradient (theme::colour::meterLow.withAlpha (alpha), 0.0f, r.getBottom(), theme::colour::meterClip.withAlpha (alpha), 0.0f, r.getY(), false)
                           : juce::ColourGradient (theme::colour::meterLow.withAlpha (alpha), r.getX(), 0.0f, theme::colour::meterClip.withAlpha (alpha), r.getRight(), 0.0f, false);
        gr.addColour (0.72, theme::colour::meterMid.withAlpha (alpha));
        return gr;
    };
    // the unlit LEDs: the whole ladder, faint
    g.setGradientFill (gradient (0.10f));
    g.fillRoundedRectangle (r, 2.0f);
    if (lv > 0.0f)
    {
        const auto lit = vertical ? r.withTop (r.getBottom() - r.getHeight() * lv) : r.withWidth (r.getWidth() * lv);
        if (! reduced)
        {
            g.setGradientFill (gradient (0.22f));
            g.fillRoundedRectangle (vertical ? lit.expanded (2.0f, 0.0f) : lit.expanded (0.0f, 2.0f), 3.0f);
        }
        g.setGradientFill (gradient (1.0f));
        g.fillRoundedRectangle (lit, 2.0f);
        // the hot edge
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        if (vertical) g.fillRect (lit.withHeight (1.0f));
        else g.fillRect (lit.withLeft (lit.getRight() - 1.0f));
    }
    segmentGaps (g, r, r, vertical);
    // glass
    g.setColour (juce::Colours::white.withAlpha (0.05f));
    if (vertical) g.fillRect (r.withWidth (r.getWidth() * 0.4f));
    else g.fillRect (r.withHeight (r.getHeight() * 0.4f));
    const auto pk = juce::jlimit (0.0f, 1.0f, peak01);
    if (pk > 0.01f)
    {
        const auto c = pk > 0.97f ? theme::colour::meterClip : juce::Colours::white;
        const auto tick = vertical ? juce::Rectangle<float> (r.getX(), r.getBottom() - r.getHeight() * pk - 1.0f, r.getWidth(), 2.0f)
                                   : juce::Rectangle<float> (r.getX() + r.getWidth() * pk - 1.0f, r.getY(), 2.0f, r.getHeight());
        if (! reduced)
        {
            g.setColour (c.withAlpha (0.3f));
            g.fillRect (tick.expanded (1.5f));
        }
        g.setColour (c.withAlpha (0.95f));
        g.fillRect (tick);
    }
}

void meterSolid (juce::Graphics& g, juce::Rectangle<float> r, float level01, juce::Colour c, bool fromTop)
{
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::meterSolid (g, r, juce::jlimit (0.0f, 1.0f, level01), c, fromTop, currentStyle); return; }
    g.setColour (juce::Colour (0xff040506));
    g.fillRoundedRectangle (r.expanded (1.0f), 2.5f);
    g.setColour (c.withAlpha (0.08f));
    g.fillRoundedRectangle (r, 2.0f);
    const auto lv = juce::jlimit (0.0f, 1.0f, level01);
    if (lv > 0.0f)
    {
        const auto lit = fromTop ? r.withHeight (r.getHeight() * lv) : r.withTop (r.getBottom() - r.getHeight() * lv);
        if (! reduced)
        {
            g.setColour (c.withAlpha (0.25f));
            g.fillRoundedRectangle (lit.expanded (2.0f, 0.0f), 3.0f);
        }
        g.setGradientFill (juce::ColourGradient (c.brighter (0.35f), 0.0f, lit.getY(), c.darker (0.3f), 0.0f, lit.getBottom(), false));
        g.fillRoundedRectangle (lit, 2.0f);
        g.setColour (juce::Colours::white.withAlpha (0.5f));
        g.fillRect (fromTop ? lit.withTop (lit.getBottom() - 1.0f) : lit.withHeight (1.0f));
    }
    g.setColour (juce::Colours::white.withAlpha (0.05f));
    g.fillRect (r.withWidth (r.getWidth() * 0.4f));
}

void glowStroke (juce::Graphics& g, const juce::Path& p, juce::Colour c, float thickness, float glow)
{
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::glowStroke (g, p, c, thickness, glow, currentStyle); return; }
    if (glow > 0.0f && ! reduced)
    {
        g.setColour (c.withAlpha (0.07f * glow));
        g.strokePath (p, roundStroke (thickness * 6.0f));
        g.setColour (c.withAlpha (0.18f * glow));
        g.strokePath (p, roundStroke (thickness * 2.8f));
    }
    g.setColour (c);
    g.strokePath (p, roundStroke (thickness));
    if (glow > 0.0f && thickness >= 1.4f && ! reduced) // a white-hot core
    {
        g.setColour (c.brighter (0.9f).withAlpha (0.75f * glow));
        g.strokePath (p, roundStroke (thickness * 0.4f));
    }
}

void valuePlate (juce::Graphics& g, juce::Rectangle<float> r, float corner)
{
    if (currentStyle == Style::themed && artkit::valuePlate (g, r, corner)) return;
    const BaseScope base;
    if (currentStyle != Style::glow) { styles::valuePlate (g, r, corner, currentStyle); return; }
    if (theme::colour::bg0.getPerceivedBrightness() > 0.5f)
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xfff6fcf8), 0.0f, r.getY(),
                                                 juce::Colour (0xffe8f4ec), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, corner);
        g.setColour (juce::Colour (0xffb0ccb9));
        g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
        return;
    }
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff040507), 0.0f, r.getY(), juce::Colour (0xff101116), 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, corner);
    const auto sh = juce::jmin (5.0f, r.getHeight() * 0.35f);
    g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.5f), 0.0f, r.getY(), juce::Colours::transparentBlack, 0.0f, r.getY() + sh, false));
    g.fillRoundedRectangle (r.withHeight (sh), corner);
    g.setColour (juce::Colours::black.withAlpha (0.7f));
    g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
    g.setColour (juce::Colours::white.withAlpha (0.08f));
    g.drawHorizontalLine ((int) r.getBottom(), r.getX() + corner, r.getRight() - corner);
}
} // namespace mixx::skin
