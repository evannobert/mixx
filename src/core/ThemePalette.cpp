#include "core/ThemePalette.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace mixx::themes
{
namespace
{
int red (std::uint32_t c) { return (int) ((c >> 16) & 0xff); }
int green (std::uint32_t c) { return (int) ((c >> 8) & 0xff); }
int blue (std::uint32_t c) { return (int) (c & 0xff); }

std::uint32_t rgb (int r, int g, int b)
{
    auto clamp = [] (int v) { return (std::uint32_t) std::clamp (v, 0, 255); };
    return 0xff000000u | (clamp (r) << 16) | (clamp (g) << 8) | clamp (b);
}

// The built-in mixx Light palette (exact MixxTheme.h crisp white surfaces + mint/purple accents).
constexpr Palette builtIn {
    0xfff6f6f6, 0xffffffff, 0xffffffff, 0xfff7f7f7, 0xffededed, 0xffe2e2e2, 0xffd5d5d5, // bg0..bg6
    0xffcccccc, 0xffb0b0b0,                                                             // border, borderStrong
    0xff191919, 0xff505050, 0xff767676,                                                 // text
    0xff00ff96, 0xff52ffad, 0xff00d97e, 0xffe5f9ee, 0xff111111, 0x33ad55ff,             // accent family (vibez mint + dark ink)
    0xff00ff96, 0xffd5d5d5, 0xffe8e8e8, 0xfff2e6ff, 0xffad55ff,                         // knobs, steps (alt: soft purple beat group)
    0xffc6c6c6, 0xffe0e0e0, 0xfff0f0f0, 0xff191919, 0xffffffff, 0xfff6f6f6,             // grids, keys, rows
    0xffad55ff, 0xff52ef7c, 0xffcccccc, 0xffcccccc                                      // notes (purple -> bright green), LED
};

// A surface token for another background: derived from a dark baseline when dark, or from builtIn when light.
std::uint32_t surface (std::uint32_t token, std::uint32_t background, bool light)
{
    if (light)
    {
        const auto base = builtIn.bg1;
        return rgb (red (background) + (red (token) - red (base)), green (background) + (green (token) - green (base)),
                    blue (background) + (blue (token) - blue (base)));
    }
    // Dark mode: invert the lightness delta relative to builtIn.bg1 (0xffffff) so darker light-mode surfaces become raised dark surfaces
    const auto base = builtIn.bg1;
    return rgb (red (background) + (red (base) - red (token)), green (background) + (green (base) - green (token)),
                blue (background) + (blue (base) - blue (token)));
}
} // namespace

std::uint32_t mix (std::uint32_t a, std::uint32_t b, double amount)
{
    const auto t = std::clamp (amount, 0.0, 1.0);
    auto channel = [t] (int x, int y) { return (int) std::lround (x + (y - x) * t); };
    return rgb (channel (red (a), red (b)), channel (green (a), green (b)), channel (blue (a), blue (b)));
}

double relativeLuminance (std::uint32_t argb)
{
    auto linear = [] (int v) {
        const auto c = v / 255.0;
        return c <= 0.03928 ? c / 12.92 : std::pow ((c + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear (red (argb)) + 0.7152 * linear (green (argb)) + 0.0722 * linear (blue (argb));
}

double contrastRatio (std::uint32_t a, std::uint32_t b)
{
    const auto la = relativeLuminance (a), lb = relativeLuminance (b);
    return (std::max (la, lb) + 0.05) / (std::min (la, lb) + 0.05);
}

std::uint32_t readableTextOn (std::uint32_t background)
{
    constexpr std::uint32_t white = 0xffffffff, dark = 0xff111214;
    // white wins ties: mixx's accent keeps its white text unless the colour is clearly light
    return contrastRatio (white, background) * 1.7 >= contrastRatio (dark, background) ? white : dark;
}

Palette derivePalette (std::uint32_t accentIn, std::uint32_t backgroundIn)
{
    const auto accent = accentIn | 0xff000000u;
    const auto background = backgroundIn | 0xff000000u;
    if (accent == builtIn.accent && background == builtIn.bg1)
        return builtIn;

    Palette p = builtIn;
    const auto light = relativeLuminance (background) > 0.4;

    // surfaces, hairlines, grids: the built-in steps from the background
    for (auto* token : { &p.bg0, &p.bg1, &p.bg2, &p.bg3, &p.bg4, &p.bg5, &p.bg6, &p.border, &p.borderStrong, &p.knobTrack, &p.stepOff,
                         &p.gridBar, &p.gridBeat, &p.gridStep, &p.keyBlack, &p.rowWhite, &p.rowBlack, &p.noteMuted, &p.ledOff })
        *token = surface (*token, background, light);

    if (light)
    {
        p.textPrimary = 0xff191919;
        p.textSecondary = 0xff505050;
        p.textDisabled = 0xff767676;
        p.knobArc = accent;
    }
    else
    {
        p.bg0 = mix (background, 0xff000000u, 0.25);
        p.bg1 = background;
        p.bg2 = mix (background, 0xffffffffu, 0.04);
        p.bg3 = mix (background, 0xffffffffu, 0.08);
        p.bg4 = mix (background, 0xffffffffu, 0.13);
        p.bg5 = mix (background, 0xffffffffu, 0.18);
        p.bg6 = mix (background, 0xffffffffu, 0.24);
        p.border = mix (background, 0xffffffffu, 0.14);
        p.borderStrong = mix (background, 0xffffffffu, 0.24);
        p.textPrimary = 0xfff5f5f5;
        p.textSecondary = 0xffc4c4c4;
        p.textDisabled = 0xff808080;
        p.knobArc = accent;
        p.knobTrack = mix (background, 0xffffffffu, 0.18);
        p.stepOff = mix (background, 0xffffffffu, 0.10);
        p.gridBar = mix (background, 0xffffffffu, 0.20);
        p.gridBeat = mix (background, 0xffffffffu, 0.12);
        p.gridStep = mix (background, 0xffffffffu, 0.06);
        p.keyBlack = 0xff121212;
        p.rowWhite = mix (background, 0xffffffffu, 0.04);
        p.rowBlack = background;
        p.noteMuted = mix (background, 0xffffffffu, 0.22);
        p.ledOff = mix (background, 0xffffffffu, 0.16);
    }
    // a mid-grey background where the dark theme's text would not read: the readable one
    if (contrastRatio (p.textPrimary, p.bg2) < 4.5)
        p.textPrimary = readableTextOn (p.bg2);

    // the accent family
    if (accent == builtIn.accent)
    {
        p.accentMuted = mix (background, accent, 0.34);
    }
    else
    {
        p.accent = accent;
        p.accentHover = mix (accent, 0xffffffff, 0.14);
        p.accentPressed = mix (accent, 0xff000000, 0.18);
        p.accentMuted = mix (background, accent, 0.34);
        p.onAccent = readableTextOn (accent);
        p.selectionFill = (accent & 0x00ffffffu) | 0x2e000000u;
        p.stepNote = mix (accent, light ? 0xff000000 : 0xffffffff, 0.55);
        p.noteHard = mix (accent, 0xffffffff, 0.26);
        p.noteSoft = mix (accent, 0xff808080, 0.42);
    }
    // the Channel Rack's every-other beat group: clearly apart at a glance (Busy Works Beats' video, round 170a: "too
    // close of a color") yet a dull reddish grey like FL's, far from a lit step (round 170a2)
    p.stepOffAlt = mix (mix (p.stepOff, p.textPrimary, stepGroupLift), p.accent, stepGroupTint);
    return p;
}

std::uint32_t litStepColour (std::uint32_t channelColour, const Palette& palette)
{
    if ((channelColour & 0x00ffffffu) == 0)
        return palette.accent;
    const auto colour = channelColour | 0xff000000u;
    const auto lightTheme = relativeLuminance (palette.stepOff) > 0.4;
    const auto towards = lightTheme ? 0xff000000u : 0xffffffffu;
    for (int i = 0; i <= 20; ++i)
    {
        const auto lit = mix (colour, towards, i * 0.05);
        if (contrastRatio (lit, palette.stepOff) >= minLitStepContrast && contrastRatio (lit, palette.stepOffAlt) >= minLitStepContrast)
            return lit;
    }
    return palette.accent;
}

const Palette& defaultPalette()
{
    return builtIn;
}

const char* imageFitId (ImageFit fit)
{
    switch (fit)
    {
        case ImageFit::fill: return "fill";
        case ImageFit::fit: return "fit";
        case ImageFit::stretch: return "stretch";
        case ImageFit::tile: return "tile";
        case ImageFit::centre: return "centre";
    }
    return "fill";
}

ImageFit imageFitFromId (const std::string& id)
{
    for (int i = 0; i < imageFitCount; ++i)
        if (id == imageFitId ((ImageFit) i))
            return (ImageFit) i;
    if (id == "center")
        return ImageFit::centre;
    return ImageFit::fill;
}

const std::vector<Spec>& builtInThemes()
{
    static const std::vector<Spec> all = [] {
        auto make = [] (const char* name, std::uint32_t accent, std::uint32_t background) {
            Spec s;
            s.name = name;
            s.accent = accent;
            s.background = background;
            return s;
        };
        return std::vector<Spec> {
            // mixx originals
            make ("mixx Light", defaultAccent, defaultBackground),
            make ("mixx Dark", 0xff00ff96, 0xff1c1c1c),
            make ("Purple", 0xffad55ff, 0xff0c0814),
            make ("Cyber Mint", 0xff52ef7c, 0xff091009),

            // Dark & studio
            make ("OLED Black", 0xff00e5ff, 0xff050507),
            make ("Midnight Slate", 0xff60a5fa, 0xff111827),
            make ("Carbon", 0xffe5e7eb, 0xff141416),
            make ("Obsidian Rose", 0xffff4d8d, 0xff120c12),
            make ("Crimson Studio", 0xffff3b5c, 0xff160d10),
            make ("Blood Orange", 0xffff6b2b, 0xff17100c),
            make ("Amber Gold", 0xfff5a623, 0xff17140e),
            make ("Emerald Forest", 0xff10b981, 0xff0b1512),
            make ("Ocean", 0xff3d8bfd, 0xff12161d),
            make ("Deep Teal", 0xff14b8a6, 0xff0c1719),
            make ("Nord", 0xff88c0d0, 0xff2e3440),
            make ("Dracula", 0xffbd93f9, 0xff282a36),
            make ("Tokyo Night", 0xff7aa2f7, 0xff1a1b26),
            make ("Catppuccin Mocha", 0xffcba6f7, 0xff1e1e2e),

            // Neon & synth
            make ("Synthwave 84", 0xffff2a85, 0xff1b1028),
            make ("Vaporwave", 0xff00f5d4, 0xff18102a),
            make ("Acid Lime", 0xffb8ff00, 0xff11140b),
            make ("Solar Flare", 0xffffd60a, 0xff18130b),

            // Hardware & analog
            make ("MPC Classic", 0xffe63946, 0xff2b2a29),
            make ("Tape Warmth", 0xffe09f3e, 0xff241e18),

            // Light themes
            make ("Snow Violet", 0xff7c3aed, 0xfffafaff),
            make ("Paper Cream", 0xffd97706, 0xfffbf8f1),
            make ("Arctic Blue", 0xff2563eb, 0xfff4f8ff),
            make ("Sakura Light", 0xffec4899, 0xfffff5f8),
            make ("Sage Studio", 0xff059669, 0xfff3f7f4),
            make ("High Contrast Light", 0xff111111, 0xffffffff),
        };
    }();
    return all;
}

std::uint32_t workspaceColour (const Spec& spec)
{
    return spec.workspace != 0 ? (spec.workspace | 0xff000000u) : derivePalette (spec.accent, spec.background).bg0;
}

std::string toHex (std::uint32_t argb)
{
    static const char* digits = "0123456789ABCDEF";
    std::string s = "#";
    for (int shift = 20; shift >= 0; shift -= 4)
        s += digits[(argb >> shift) & 0xf];
    return s;
}

bool parseHex (const std::string& textIn, std::uint32_t& argb)
{
    std::string text;
    for (auto c : textIn)
        if (! std::isspace ((unsigned char) c))
            text += c;
    if (text.rfind ("0x", 0) == 0 || text.rfind ("0X", 0) == 0)
        text = text.substr (2);
    else if (! text.empty() && text[0] == '#')
        text = text.substr (1);
    if (text.size() == 3)
        text = std::string { text[0], text[0], text[1], text[1], text[2], text[2] };
    if (text.size() == 8) // AARRGGBB: the alpha is dropped (themes are opaque)
        text = text.substr (2);
    if (text.size() != 6)
        return false;
    std::uint32_t value = 0;
    for (auto c : text)
    {
        value <<= 4;
        if (c >= '0' && c <= '9')
            value |= (std::uint32_t) (c - '0');
        else if (c >= 'a' && c <= 'f')
            value |= (std::uint32_t) (c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            value |= (std::uint32_t) (c - 'A' + 10);
        else
            return false;
    }
    argb = 0xff000000u | value;
    return true;
}
} // namespace mixx::themes
