#include "ui/DanceView.h"

#include <cmath>
#include <cstring>

#include "core/Instruments.h"
#include "ui/NativeChild.h"
#include "engine/AudioEngine.h"
#include "ui/ChannelSettings.h"
#include "ui/ColourPicker.h"
#include "ui/FileChoosers.h"
#include "ui/I18n.h"
#include "ui/Theme.h"

namespace mixx
{
// ---------------------------------------------------------------------------------------------------------------
// The character: mixx's own lynx (tufted ears, a bob tail, a shirt in the outfit colour), drawn from the pose with
// vector shapes. Body units: about 1.0 tall, y up, the origin between the feet.
// ---------------------------------------------------------------------------------------------------------------
namespace dancer
{
namespace
{
using P = juce::Point<float>;

const juce::Colour fur { 0xffe2b57f }, furDark { 0xffb9884f }, line { 0xff1d1612 }, cream { 0xfff6ead6 }, shorts { 0xff23262e },
    shoe { 0xfff1f1f1 }, nose { 0xffd9727a };

// a limb's direction for an angle (0 = straight down; positive turns towards the left of the picture)
P dir (float a) { return { -std::sin (a), -std::cos (a) }; }

struct Rig
{
    P feet;
    float h = 100.0f, sx = 1.0f, sy = 1.0f;
    P at (P b) const { return { feet.x + b.x * h * sx, feet.y - b.y * h * sy }; }
    float px (float units) const { return units * h; }
};

void limb (juce::Graphics& g, const Rig& r, P a, P b, P c, float width, juce::Colour fill)
{
    juce::Path p;
    p.startNewSubPath (r.at (a));
    p.lineTo (r.at (b));
    p.lineTo (r.at (c));
    const auto w = r.px (width);
    g.setColour (line);
    g.strokePath (p, juce::PathStrokeType (w + juce::jmax (2.0f, r.px (0.014f)), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (fill);
    g.strokePath (p, juce::PathStrokeType (w, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void blob (juce::Graphics& g, P centre, float rx, float ry, juce::Colour fill, float outline)
{
    const auto box = juce::Rectangle<float> (rx * 2.0f, ry * 2.0f).withCentre (centre);
    g.setColour (fill);
    g.fillEllipse (box);
    if (outline > 0.0f)
    {
        g.setColour (line);
        g.drawEllipse (box, outline);
    }
}
} // namespace

juce::Rectangle<float> reach (juce::Point<float> feet, float height)
{
    return { feet.x - height * 0.62f, feet.y - height * 1.42f, height * 1.24f, height * 1.52f };
}

void draw (juce::Graphics& g, juce::Point<float> feet, float height, const dance::Pose& pose, bool mirrored, juce::Colour outfit)
{
    // mixx-chan: cute chibi anime dancer (big squircle chibi head, bouncy ahoge, spiky layered green hair,
    // headset with boom mic, flared coat-dress with white piping, dark long gloves, and chibi knee boots)
    const auto facing = std::abs (pose.turn) < 0.32f ? (pose.turn < 0.0f ? -0.32f : 0.32f) : pose.turn;
    const auto back = pose.turn < 0.0f;
    Rig r { feet, height, facing * (mirrored ? -1.0f : 1.0f), pose.squash };
    const auto outline = juce::jmax (1.5f, height * 0.013f);

    const juce::Colour skin        (0xffffebd2);
    const juce::Colour blushCol    (0x66ff9e85);
    const juce::Colour hairGreen   (0xff67e86a); // bright vibrant chibi green hair
    const juce::Colour hairDark    (0xff42b84a);
    const juce::Colour coatMain    (outfit.getPerceivedBrightness() > 0.1f ? outfit : juce::Colour (0xffa855f7)); // outfit colour (purple/aqua/etc.)
    const juce::Colour coatInner   (coatMain.darker (0.28f));
    const juce::Colour panelGreen  (0xff52ef7c);
    const juce::Colour darkGrey    (0xff4a4f54);
    const juce::Colour midGrey     (0xff8a9096);
    const juce::Colour skirtDark   (0xff5a6066);
    const juce::Colour inkLine     (0xff1a1d20);

    // floor shadow
    {
        const auto lift = juce::jlimit (0.0f, 1.0f, pose.y * 5.0f);
        g.setColour (juce::Colours::black.withAlpha (0.26f * (1.0f - lift * 0.6f)));
        g.fillEllipse (juce::Rectangle<float> (height * 0.36f * (1.0f - lift * 0.4f), height * 0.06f).withCentre ({ feet.x + pose.x * height, feet.y }));
    }

    // Chibi proportions: compact lower body, big expressive head (~42% of height)
    const P hip { pose.x + pose.hipShift, pose.y + 0.32f };
    const P up { std::sin (pose.lean), std::cos (pose.lean) }, side { std::cos (pose.lean), -std::sin (pose.lean) };
    const auto neck = hip + up * 0.25f;
    const auto shoulderL = neck - up * 0.025f - side * 0.088f, shoulderR = neck - up * 0.025f + side * 0.088f;
    const auto headUp = P { std::sin (pose.lean + pose.head), std::cos (pose.lean + pose.head) };
    const auto headSide = P { headUp.y, -headUp.x };
    const auto headC = neck + headUp * 0.145f;

    auto legPoints = [&] (int i) {
        const auto top = hip + side * (i == 0 ? -0.055f : 0.055f);
        const auto knee = top + dir (pose.hip[(std::size_t) i]) * 0.14f;
        const auto foot = knee + dir (pose.hip[(std::size_t) i] + pose.knee[(std::size_t) i]) * 0.15f;
        return std::array<P, 3> { top, knee, foot };
    };
    auto armPoints = [&] (int i) {
        const auto top = i == 0 ? shoulderL : shoulderR;
        const auto elbow = top + dir (pose.shoulder[(std::size_t) i] + pose.lean) * 0.105f;
        const auto hand = elbow + dir (pose.shoulder[(std::size_t) i] + pose.elbow[(std::size_t) i] + pose.lean) * 0.105f;
        return std::array<P, 3> { top, elbow, hand };
    };

    // Flared coat inner lining behind legs
    {
        juce::Path backCoat;
        backCoat.startNewSubPath (r.at (hip - side * 0.11f + up * 0.08f));
        backCoat.quadraticTo (r.at (hip - side * 0.24f - up * 0.10f), r.at (hip - side * 0.21f - up * 0.16f));
        backCoat.quadraticTo (r.at (hip - up * 0.14f), r.at (hip + side * 0.21f - up * 0.16f));
        backCoat.quadraticTo (r.at (hip + side * 0.24f - up * 0.10f), r.at (hip + side * 0.11f + up * 0.08f));
        backCoat.closeSubPath();
        g.setColour (coatInner);
        g.fillPath (backCoat);
        g.setColour (inkLine);
        g.strokePath (backCoat, juce::PathStrokeType (outline, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Chibi legs + dark knee-high boots
    for (int i = 0; i < 2; ++i)
    {
        const auto l = legPoints (i);
        limb (g, r, l[0], l[1], l[2], 0.072f, skin);
        // Dark knee-high chibi boot
        limb (g, r, l[1], (l[1] + l[2]) * 0.5f, l[2], 0.070f, darkGrey);
        // Subtle white cuff line at top of boot
        const auto cuff = r.at (l[1]);
        g.setColour (juce::Colours::white.withAlpha (0.85f));
        g.fillRoundedRectangle (juce::Rectangle<float> (r.px (0.062f) * std::abs (r.sx), r.px (0.012f)).withCentre (cuff), 1.5f);
    }

    // Chibi arms (bare upper arm + dark long glove with white cuff)
    for (int i = 0; i < 2; ++i)
    {
        const auto a = armPoints (i);
        const auto sleeveStart = a[0] * 0.45f + a[1] * 0.55f;
        limb (g, r, a[0], a[1], a[2], 0.054f, skin);
        limb (g, r, sleeveStart, a[1], a[2], 0.056f, darkGrey);
        blob (g, r.at (sleeveStart), r.px (0.024f), r.px (0.010f), juce::Colours::white, 0.0f);
    }

    // Grey pleated inner skirt
    {
        juce::Path skirt;
        skirt.startNewSubPath (r.at (hip - side * 0.10f + up * 0.05f));
        skirt.lineTo (r.at (hip + side * 0.10f + up * 0.05f));
        skirt.lineTo (r.at (hip + side * 0.155f - up * 0.095f));
        skirt.quadraticTo (r.at (hip - up * 0.115f), r.at (hip - side * 0.155f - up * 0.095f));
        skirt.closeSubPath();
        g.setColour (midGrey);
        g.fillPath (skirt);
        g.setColour (skirtDark);
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (skirt);
            g.fillRect (juce::Rectangle<float> (r.at (hip - side * 0.20f - up * 0.06f), r.at (hip + side * 0.20f - up * 0.13f)));
        }
        g.setColour (inkLine);
        g.strokePath (skirt, juce::PathStrokeType (outline, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Flared coat-dress body + bright green center apron panel + chest badge + hip buttons
    {
        juce::Path dress;
        dress.startNewSubPath (r.at (shoulderL + side * 0.02f));
        dress.quadraticTo (r.at (neck + up * 0.01f), r.at (shoulderR - side * 0.02f));
        dress.lineTo (r.at (hip + side * 0.115f + up * 0.04f));
        dress.quadraticTo (r.at (hip + side * 0.235f - up * 0.08f), r.at (hip + side * 0.205f - up * 0.155f));
        dress.quadraticTo (r.at (hip + side * 0.11f - up * 0.07f), r.at (hip + side * 0.075f + up * 0.04f));
        dress.lineTo (r.at (hip - side * 0.075f + up * 0.04f));
        dress.quadraticTo (r.at (hip - side * 0.11f - up * 0.07f), r.at (hip - side * 0.205f - up * 0.155f));
        dress.quadraticTo (r.at (hip - side * 0.235f - up * 0.08f), r.at (hip - side * 0.115f + up * 0.04f));
        dress.closeSubPath();
        g.setColour (coatMain);
        g.fillPath (dress);
        g.setColour (juce::Colours::white.withAlpha (0.9f));
        g.strokePath (dress, juce::PathStrokeType (outline * 1.45f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (inkLine);
        g.strokePath (dress, juce::PathStrokeType (outline, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Center bright green rounded apron panel
        if (! back)
        {
            juce::Path apron;
            apron.startNewSubPath (r.at (hip - side * 0.062f + up * 0.065f));
            apron.lineTo (r.at (hip + side * 0.062f + up * 0.065f));
            apron.quadraticTo (r.at (hip + side * 0.072f - up * 0.09f), r.at (hip - up * 0.145f));
            apron.quadraticTo (r.at (hip - side * 0.072f - up * 0.09f), r.at (hip - side * 0.062f + up * 0.065f));
            apron.closeSubPath();
            g.setColour (panelGreen);
            g.fillPath (apron);
            g.setColour (juce::Colours::white);
            g.strokePath (apron, juce::PathStrokeType (outline * 1.15f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (inkLine);
            g.strokePath (apron, juce::PathStrokeType (outline * 0.75f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Two cute round buttons at waist
            for (int i = 0; i < 2; ++i)
            {
                const float s = (i == 0 ? -1.0f : 1.0f);
                const auto btn = r.at (hip + side * (s * 0.078f) + up * 0.048f);
                blob (g, btn, r.px (0.022f), r.px (0.022f), darkGrey, outline * 0.85f);
                g.setColour (juce::Colours::white);
                g.fillEllipse (juce::Rectangle<float> (r.px (0.008f), r.px (0.008f)).withCentre (btn + P { -r.px (0.005f), -r.px (0.005f) }));
            }

            // Chest badge (white rounded pill with downward triangle)
            const auto badgeC = r.at (neck - up * 0.075f);
            const auto badge = juce::Rectangle<float> (r.px (0.068f) * std::abs (r.sx), r.px (0.040f)).withCentre (badgeC);
            g.setColour (juce::Colours::white);
            g.fillRoundedRectangle (badge, 4.0f);
            g.setColour (inkLine);
            g.drawRoundedRectangle (badge, 4.0f, outline * 0.75f);
            juce::Path tri;
            tri.addTriangle (badgeC.x - badge.getWidth() * 0.28f, badgeC.y - badge.getHeight() * 0.18f,
                             badgeC.x + badge.getWidth() * 0.28f, badgeC.y - badge.getHeight() * 0.18f,
                             badgeC.x, badgeC.y + badge.getHeight() * 0.24f);
            g.fillPath (tri);
        }

        // Dark collar choker
        const auto choker = juce::Rectangle<float> (r.px (0.095f) * std::abs (r.sx), r.px (0.026f)).withCentre (r.at (neck));
        g.setColour (darkGrey);
        g.fillRoundedRectangle (choker, 3.0f);
        g.setColour (inkLine);
        g.drawRoundedRectangle (choker, 3.0f, outline * 0.75f);
    }

    // Chibi Head: big rounded squircle face, headset + boom mic, spiky layered bright-green hair + bouncy ahoge!
    {
        const auto c = r.at (headC);
        const float fw = r.px (0.235f) * std::abs (r.sx);
        const float fh = r.px (0.205f);

        // Back spiky hair silhouette
        {
            juce::Path backHair;
            backHair.startNewSubPath (r.at (headC - headSide * 0.14f + headUp * 0.08f));
            backHair.quadraticTo (r.at (headC + headUp * 0.21f), r.at (headC + headSide * 0.14f + headUp * 0.08f));
            backHair.lineTo (r.at (headC + headSide * 0.195f - headUp * 0.06f));
            backHair.lineTo (r.at (headC + headSide * 0.155f - headUp * 0.07f));
            backHair.lineTo (r.at (headC + headSide * 0.185f - headUp * 0.135f));
            backHair.lineTo (r.at (headC + headSide * 0.10f - headUp * 0.11f));
            backHair.lineTo (r.at (headC - headSide * 0.10f - headUp * 0.11f));
            backHair.lineTo (r.at (headC - headSide * 0.185f - headUp * 0.135f));
            backHair.lineTo (r.at (headC - headSide * 0.155f - headUp * 0.07f));
            backHair.lineTo (r.at (headC - headSide * 0.195f - headUp * 0.06f));
            backHair.closeSubPath();
            g.setColour (hairDark);
            g.fillPath (backHair);
            g.setColour (inkLine);
            g.strokePath (backHair, juce::PathStrokeType (outline, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Studio headset earpieces + boom mic
        if (! back)
        {
            for (int i = 0; i < 2; ++i)
            {
                const float s = (i == 0 ? -1.0f : 1.0f);
                const auto ear = r.at (headC + headSide * (s * 0.125f) - headUp * 0.045f);
                blob (g, ear, r.px (0.026f) * std::abs (r.sx) + 1.0f, r.px (0.036f), darkGrey, outline * 0.85f);
            }
        }

        // Big cute squircle chibi face
        if (! back)
        {
            const auto faceRect = juce::Rectangle<float> (fw, fh).withCentre (c - P { 0.0f, r.px (0.01f) });
            g.setColour (skin);
            g.fillRoundedRectangle (faceRect, fh * 0.34f);
            g.setColour (inkLine);
            g.drawRoundedRectangle (faceRect, fh * 0.34f, outline);

            // Soft peach cheek blush
            for (int i = 0; i < 2; ++i)
            {
                const float s = (i == 0 ? -1.0f : 1.0f);
                const auto bPt = r.at (headC - headUp * 0.055f + headSide * (s * 0.076f));
                blob (g, bPt, r.px (0.026f) * std::abs (r.sx), r.px (0.014f), blushCol, 0.0f);
            }

            // Big glossy tall pill chibi eyes
            for (int i = 0; i < 2; ++i)
            {
                const float s = (i == 0 ? -1.0f : 1.0f);
                const auto e = r.at (headC - headUp * 0.018f + headSide * (s * 0.058f));
                const float ew = r.px (0.030f) * std::abs (r.sx) + 1.5f;
                const float eh = r.px (0.064f);
                g.setColour (inkLine);
                g.fillRoundedRectangle (juce::Rectangle<float> (ew, eh).withCentre (e), ew * 0.48f);
                // Crisp white top catchlight
                g.setColour (juce::Colours::white);
                g.fillEllipse (juce::Rectangle<float> (ew * 0.42f, eh * 0.28f).withCentre (e + P { -ew * 0.14f, -eh * 0.24f }));
            }

            // Happy cute anime smile
            {
                const auto mc = r.at (headC - headUp * 0.066f);
                const float mw = r.px (0.028f) * std::abs (r.sx);
                const float mh = r.px (0.020f);
                juce::Path smile;
                smile.startNewSubPath (mc.x - mw, mc.y - mh * 0.25f);
                smile.quadraticTo (mc.x, mc.y + mh * 1.15f, mc.x + mw, mc.y - mh * 0.25f);
                smile.closeSubPath();
                g.setColour (juce::Colour (0xfff06a8a));
                g.fillPath (smile);
                g.setColour (inkLine);
                g.strokePath (smile, juce::PathStrokeType (juce::jmax (1.2f, outline * 0.85f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Headset boom mic curving across chin
            juce::Path mic;
            mic.startNewSubPath (r.at (headC + headSide * 0.125f - headUp * 0.055f));
            mic.quadraticTo (r.at (headC + headSide * 0.115f - headUp * 0.118f), r.at (headC + headSide * 0.045f - headUp * 0.115f));
            g.setColour (darkGrey);
            g.strokePath (mic, juce::PathStrokeType (juce::jmax (2.0f, outline * 1.4f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            blob (g, r.at (headC + headSide * 0.042f - headUp * 0.115f), r.px (0.016f), r.px (0.011f), darkGrey, outline * 0.7f);
        }

        // Front spiky layered bright-green chibi hair + bouncy ahoge stem on top
        {
            juce::Path hair;
            hair.startNewSubPath (r.at (headC - headSide * 0.165f - headUp * 0.04f));
            hair.quadraticTo (r.at (headC - headSide * 0.155f + headUp * 0.14f), r.at (headC + headUp * 0.165f));
            hair.quadraticTo (r.at (headC + headSide * 0.155f + headUp * 0.14f), r.at (headC + headSide * 0.165f - headUp * 0.04f));
            // Spiky bangs across forehead
            hair.lineTo (r.at (headC + headSide * 0.125f - headUp * 0.075f));
            hair.lineTo (r.at (headC + headSide * 0.100f + headUp * 0.025f));
            hair.lineTo (r.at (headC + headSide * 0.060f - headUp * 0.020f));
            hair.lineTo (r.at (headC + headSide * 0.032f + headUp * 0.032f));
            hair.lineTo (r.at (headC - headSide * 0.008f - headUp * 0.032f));
            hair.lineTo (r.at (headC - headSide * 0.048f + headUp * 0.030f));
            hair.lineTo (r.at (headC - headSide * 0.088f - headUp * 0.022f));
            hair.lineTo (r.at (headC - headSide * 0.115f + headUp * 0.025f));
            hair.lineTo (r.at (headC - headSide * 0.135f - headUp * 0.075f));
            hair.closeSubPath();
            g.setColour (hairGreen);
            g.fillPath (hair);
            g.setColour (inkLine);
            g.strokePath (hair, juce::PathStrokeType (outline, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Sprite sheets (issue #121): mixx's mixx Dance format, see core/FruityDance.h
// ---------------------------------------------------------------------------------------------------------------
namespace
{
struct CachedSheet
{
    std::shared_ptr<const Sheet> sheet;
    SheetError error = SheetError::none;
    juce::Time pictureTime, namesTime;
    double checkedMs = 0.0;
};

std::map<std::string, CachedSheet>& sheetCache()
{
    static std::map<std::string, CachedSheet> cache;
    return cache;
}

juce::File namesFileOf (const std::string& path)
{
    const auto names = dance::sheetNamesPath (path);
    const auto text = juce::String::fromUTF8 (names.c_str());
    return juce::File::isAbsolutePath (text) ? juce::File (text) : juce::File();
}

void readSheet (const std::string& path, CachedSheet& c)
{
    c.sheet.reset();
    const auto text = juce::String::fromUTF8 (path.c_str());
    const auto file = juce::File::isAbsolutePath (text) ? juce::File (text) : juce::File();
    if (! file.existsAsFile())
    {
        c.error = SheetError::missing;
        return;
    }
    c.pictureTime = file.getLastModificationTime();
    const auto namesFile = namesFileOf (path);
    c.namesTime = namesFile.existsAsFile() ? namesFile.getLastModificationTime() : juce::Time();
    auto image = juce::ImageFileFormat::loadFrom (file);
    if (! image.isValid())
    {
        c.error = SheetError::unreadable;
        return;
    }
    auto sheet = std::make_shared<Sheet>();
    if (namesFile.existsAsFile())
    {
        juce::MemoryBlock bytes;
        namesFile.loadFileAsData (bytes);
        sheet->names = dance::sheetNames (std::string ((const char*) bytes.getData(), bytes.getSize()));
    }
    else
        sheet->names = dance::defaultSheetNames(); // (FL reads its own names file then)
    sheet->layout = dance::sheetLayout (image.getWidth(), image.getHeight(), (int) sheet->names.size());
    if (! sheet->layout.valid)
    {
        c.error = SheetError::size;
        return;
    }
    sheet->names.resize ((std::size_t) sheet->layout.rows);
    sheet->image = image.convertedToFormat (juce::Image::ARGB);
    c.sheet = std::move (sheet);
    c.error = SheetError::none;
}

juce::Rectangle<int> cellOf (const Sheet& sheet, int row, int column)
{
    const auto& l = sheet.layout;
    return { juce::jlimit (0, dance::sheetColumns - 1, column) * l.frameWidth, juce::jlimit (0, l.rows - 1, row) * l.frameHeight, l.frameWidth, l.frameHeight };
}

// the frame's picture: the cell, or the cell fading to the next one (FL: a cross-fade of the two)
juce::Image frameImage (const Sheet& sheet, const dance::SheetFrame& frame)
{
    const auto a = cellOf (sheet, frame.row, frame.column);
    if (frame.mix <= 0.0f)
        return sheet.image.getClippedImage (a);
    const auto b = cellOf (sheet, frame.nextRow, frame.nextColumn);
    if (frame.mix >= 1.0f)
        return sheet.image.getClippedImage (b);
    juce::Image out (juce::Image::ARGB, a.getWidth(), a.getHeight(), false);
    const juce::Image::BitmapData from (sheet.image, a.getX(), a.getY(), a.getWidth(), a.getHeight());
    const juce::Image::BitmapData to (sheet.image, b.getX(), b.getY(), b.getWidth(), b.getHeight());
    juce::Image::BitmapData dest (out, juce::Image::BitmapData::writeOnly);
    const auto m = (int) std::lround (frame.mix * 256.0f);
    const auto bytes = a.getWidth() * 4;
    for (int y = 0; y < a.getHeight(); ++y)
    {
        const auto* p = from.getLinePointer (y);
        const auto* q = to.getLinePointer (y);
        auto* d = dest.getLinePointer (y);
        for (int i = 0; i < bytes; ++i) // (premultiplied pixels: each byte goes from one picture to the other)
            d[i] = (juce::uint8) (p[i] + (((int) q[i] - (int) p[i]) * m) / 256);
    }
    return out;
}

// the picture flipped left-right, as a picture of its own (a negative scale is not drawn flipped by every renderer:
// Windows' showed the frame unflipped)
juce::Image flipped (const juce::Image& source)
{
    const auto w = source.getWidth(), h = source.getHeight();
    juce::Image out (juce::Image::ARGB, w, h, false);
    const juce::Image::BitmapData from (source, 0, 0, w, h);
    juce::Image::BitmapData dest (out, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < h; ++y)
    {
        const auto* p = from.getLinePointer (y);
        auto* d = dest.getLinePointer (y);
        for (int x = 0; x < w; ++x)
            std::memcpy (d + (w - 1 - x) * dest.pixelStride, p + x * from.pixelStride, 4);
    }
    return out;
}
} // namespace

std::shared_ptr<const Sheet> sheetFor (const std::string& path, SheetError* error)
{
    if (path.empty())
    {
        if (error != nullptr)
            *error = SheetError::missing;
        return nullptr;
    }
    auto& cache = sheetCache();
    // (sheets nobody shows any more are dropped)
    const auto now = juce::Time::getMillisecondCounterHiRes();
    for (auto it = cache.begin(); it != cache.end();)
        it = it->first != path && now - it->second.checkedMs > 10000.0 && (it->second.sheet == nullptr || it->second.sheet.use_count() == 1)
                 ? cache.erase (it)
                 : std::next (it);
    auto& c = cache[path];
    if (c.checkedMs <= 0.0)
        readSheet (path, c);
    else if (now - c.checkedMs > 1000.0 || error != nullptr) // its files changed (a sheet being drawn, a names file added)
    {
        const auto text = juce::String::fromUTF8 (path.c_str());
        const auto file = juce::File::isAbsolutePath (text) ? juce::File (text) : juce::File();
        const auto namesFile = namesFileOf (path);
        const auto exists = file.existsAsFile();
        if (exists != (c.error != SheetError::missing)
            || (exists && (file.getLastModificationTime() != c.pictureTime
                           || (namesFile.existsAsFile() ? namesFile.getLastModificationTime() : juce::Time()) != c.namesTime)))
            readSheet (path, c);
    }
    c.checkedMs = now;
    if (error != nullptr)
        *error = c.error;
    return c.sheet;
}

void drawReflection (juce::Graphics& g, juce::Point<float> feet, float depth, float opacity, const std::function<void (juce::Graphics&)>& figure)
{
    if (opacity <= 0.0f || depth <= 1.0f)
        return;
    // mixx's "Reflect" (round 190bf): the figure mirrored at its feet, fading out downwards (bands of falling opacity)
    constexpr int bands = 5;
    for (int k = 0; k < bands; ++k)
    {
        juce::Graphics::ScopedSaveState save (g);
        const auto band = juce::Rectangle<float> (feet.x - depth * 8.0f, feet.y + depth * (float) k / (float) bands, depth * 16.0f, depth / (float) bands);
        g.reduceClipRegion (band.getSmallestIntegerContainer());
        if (g.isClipEmpty())
            continue;
        g.beginTransparencyLayer (juce::jlimit (0.0f, 1.0f, opacity * (1.0f - ((float) k + 0.5f) / (float) bands)));
        {
            juce::Graphics::ScopedSaveState flip (g);
            g.addTransform (juce::AffineTransform::scale (1.0f, -1.0f, feet.x, feet.y));
            figure (g);
        }
        g.endTransparencyLayer();
    }
}

juce::Rectangle<float> sheetBox (const Sheet& sheet, juce::Point<float> feet, float scale)
{
    const auto w = (float) sheet.layout.frameWidth * scale, h = (float) sheet.layout.frameHeight * scale;
    return { feet.x - w * 0.5f, feet.y - h, w, h };
}

void drawSheet (juce::Graphics& g, const Sheet& sheet, juce::Point<float> feet, float scale, const dance::SheetFrame& frame)
{
    const auto box = sheetBox (sheet, feet, scale);
    const auto picture = frame.mirrored ? flipped (frameImage (sheet, frame)) : frameImage (sheet, frame);
    juce::Graphics::ScopedSaveState save (g);
    g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
    g.setOpacity (1.0f);
    g.drawImageTransformed (picture, juce::AffineTransform::scale (scale, scale).translated (box.getX(), box.getY()));
}

bool sheetSolidAt (const Sheet& sheet, juce::Point<float> feet, float scale, const dance::SheetFrame& frame, juce::Point<float> point)
{
    const auto box = sheetBox (sheet, feet, scale);
    if (! box.contains (point) || scale <= 0.0f)
        return false;
    auto x = (int) ((point.x - box.getX()) / scale);
    const auto y = (int) ((point.y - box.getY()) / scale);
    if (frame.mirrored)
        x = sheet.layout.frameWidth - 1 - x;
    const auto cell = cellOf (sheet, frame.row, frame.column);
    if (x < 0 || y < 0 || x >= cell.getWidth() || y >= cell.getHeight())
        return false;
    return sheet.image.getPixelAt (cell.getX() + x, cell.getY() + y).getAlpha() >= 16;
}
} // namespace dancer

// ---------------------------------------------------------------------------------------------------------------
// The stage over the workspace
// ---------------------------------------------------------------------------------------------------------------
namespace
{
constexpr float baseHeight = 150.0f; // the dancer's height at size 1 (pixels)
constexpr double blendMs = 180.0;     // a move change blends over this long

float smoothStep (float t) { t = juce::jlimit (0.0f, 1.0f, t); return t * t * (3.0f - 2.0f * t); }

// the song's beats (playing), or a free clock at 120 BPM (stopped) — so the dancer keeps moving like FL's
struct DanceClock
{
    double lastMs = 0.0, freeBeats = 0.0;
    double beats (AudioEngine& engine)
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        const auto dt = lastMs > 0.0 ? juce::jlimit (0.0, 0.25, (now - lastMs) * 0.001) : 0.0;
        lastMs = now;
        auto& t = engine.getTransport();
        if (t.playing.load())
        {
            freeBeats = t.positionInBeats();
            return freeBeats;
        }
        freeBeats += dt * 2.0;
        return freeBeats;
    }
};

void saveSettings (AudioEngine& engine, int channel, const dance::Settings& s, bool undoable)
{
    const auto state = dance::toState (s);
    engine.editSong ([channel, state] (Song& song) {
        if (channel >= 0 && channel < (int) song.channels.size() && song.channels[(std::size_t) channel].instrument == InstrumentKind::fruitydance)
            song.channels[(std::size_t) channel].pluginState = state;
    }, undoable);
}
} // namespace

// A dancer's own window (issue #116 slice 4): a transparent native child of the main window over the dancer's reach.
// It draws its dancer in the stage's coordinates and hands the mouse to the stage; only the body takes it.
class DanceStage::Window final : public juce::Component
{
public:
    Window (DanceStage& s, int c) : stage (s), channel (c)
    {
        setOpaque (false); // (per-pixel transparency: a layered child window on Windows)
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
        setInterceptsMouseClicks (true, false);
    }

    ~Window() override { nativechild::removeFloater (*this); }

    // its top-left in the stage: where the stage put it (round 190bj: not read back from the native window, whose
    // position JUCE reports relative to the main window's frame, not its client area: the dancer was drawn shifted and
    // cut, and the clicks on it missed it)
    juce::Point<int> origin() const
    {
        const auto it = stage.dancers.find (channel);
        return it != stage.dancers.end() ? it->second.placedArea.getTopLeft() : juce::Point<int>();
    }

    void paint (juce::Graphics& g) override
    {
        const auto it = stage.dancers.find (channel);
        if (it == stage.dancers.end() || ! it->second.now.visible)
            return;
        ++stage.windowPaints;
        g.setOrigin (-origin());
        drawDancer (g, it->second);
    }

    bool hitTest (int x, int y) override
    {
        const auto it = stage.dancers.find (channel);
        return it != stage.dancers.end() && it->second.now.visible && hits (it->second, (origin() + juce::Point<int> (x, y)).toFloat());
    }

    void mouseDown (const juce::MouseEvent& e) override { stage.mouseDown (e.getEventRelativeTo (&stage)); }
    void mouseDrag (const juce::MouseEvent& e) override { stage.mouseDrag (e.getEventRelativeTo (&stage)); }
    void mouseUp (const juce::MouseEvent& e) override { stage.mouseUp (e.getEventRelativeTo (&stage)); }

private:
    DanceStage& stage;
    const int channel;
};

bool DanceStage::modalOpen()
{
    return juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0;
}

bool DanceStage::windowed() const
{
    return nativechild::dockingEnabled() && nativechild::supportsFloaters() && getPeer() != nullptr && isVisible();
}

void DanceStage::syncWindow (Dancer& d, bool windows)
{
    const auto area = d.now.visible ? boxOf (d).getSmallestIntegerContainer().expanded (3).getIntersection (getLocalBounds()) : juce::Rectangle<int>();
    if (! windows || area.isEmpty())
    {
        if (d.window != nullptr && ! windows)
            d.window.reset();
        else if (d.window != nullptr && d.window->isVisible())
            d.window->setVisible (false);
        return;
    }
    if (d.window == nullptr)
    {
        auto w = std::make_unique<Window> (*this, d.channel);
        w->setBounds (area);
        if (! nativechild::attach (*w, *this))
            return; // (the stage draws it meanwhile)
        d.placedArea = area;
        ++placements;
        if (d.now.keepInFront) // mixx's "Keep in front": kept in front of the panels and docked plugins
            nativechild::addFloater (*w);
        d.floating = d.now.keepInFront;
        nativechild::forwardUnusedKeys (*w);
        w->setVisible (true);
        d.window = std::move (w);
        nativechild::raiseOverlays();
        return;
    }
    auto& w = *d.window;
    if (d.floating != d.now.keepInFront)
    {
        // "Keep in front" off: an ordinary child window, which the panels and docked plugins may cover
        if (d.now.keepInFront)
            nativechild::addFloater (w);
        else
            nativechild::removeFloater (w);
        d.floating = d.now.keepInFront;
        nativechild::raiseOverlays();
    }
    // moved only when its place changes, and never while a menu or a dialog is open (round 190bj, issue B1: JUCE closes
    // an open pop-up menu when one of its windows is moved or resized natively, unless the mouse is over the menu; the
    // dancer used to be moved on every frame, so the menu bar's and the combo boxes' menus closed as they opened)
    if (d.placedArea != area && ! modalOpen())
    {
        nativechild::place (w, *this, area);
        d.placedArea = area;
        ++placements;
        w.repaint();
    }
    if (! w.isVisible())
    {
        w.setVisible (true);
        nativechild::raiseOverlays();
    }
}

void DanceStage::invalidate (Dancer& d, juce::Rectangle<float> r)
{
    if (d.window != nullptr && d.window->isVisible())
        d.window->repaint();
    else if (! r.isEmpty())
        repaint (r.getSmallestIntegerContainer().expanded (3));
}

juce::Component* DanceStage::windowOf (int channel) const
{
    const auto it = dancers.find (channel);
    return it == dancers.end() ? nullptr : it->second.window.get();
}

juce::Rectangle<int> DanceStage::bodyOf (int channel) const
{
    const auto it = dancers.find (channel);
    return it == dancers.end() ? juce::Rectangle<int>() : bodyBox (it->second).toNearestInt();
}

int DanceStage::windowCount() const
{
    int n = 0;
    for (const auto& [channel, d] : dancers)
        n += d.window != nullptr ? 1 : 0;
    return n;
}

DanceStage::DanceStage (AudioEngine& e) : engine (e)
{
    setInterceptsMouseClicks (true, false);
    setPaintingIsUnclipped (false);
    scan();
    startTimerHz (dancers.empty() ? 2 : 30);
}

DanceStage::~DanceStage() = default;

juce::Rectangle<float> DanceStage::boxOf (const Dancer& d) const
{
    const auto h = baseHeight * d.now.scale;
    const auto feet = juce::Point<float> ((float) d.now.x, (float) d.now.y);
    const auto box = d.sheet != nullptr ? dancer::sheetBox (*d.sheet, feet, d.now.scale) : dancer::reach (feet, h);
    if (d.now.reflect <= 0.0f)
        return box;
    // (mixx's "Reflect": the faded mirror image under the feet)
    return box.getUnion ({ box.getX(), feet.y, box.getWidth(), reflectionDepth (d) + 2.0f });
}

float DanceStage::reflectionDepth (const Dancer& d)
{
    return 0.45f * (d.sheet != nullptr ? (float) d.sheet->layout.frameHeight * d.now.scale : baseHeight * d.now.scale);
}

void DanceStage::scan()
{
    const auto& song = engine.getSong();
    std::map<int, bool> present;
    for (int c = 0; c < (int) song.channels.size(); ++c)
    {
        const auto& def = song.channels[(std::size_t) c];
        if (def.instrument != InstrumentKind::fruitydance)
            continue;
        present[c] = true;
        auto& d = dancers[c];
        d.channel = c;
        if (d.savedState != def.pluginState || d.lastMove < 0)
        {
            const auto fresh = d.lastMove < 0;
            const auto before = d.saved;
            const auto prev = d.now;
            d.savedState = def.pluginState;
            d.saved = dance::read (def.pluginState);
            d.now = d.saved;
            // a size / colour / place edit keeps the move (and the shown state) the notes picked
            if (! fresh && d.saved.move == before.move && d.saved.mirrored == before.mirrored)
            {
                d.now.move = prev.move;
                d.now.mirrored = prev.mirrored;
            }
            if (! fresh && d.saved.visible == before.visible)
                d.now.visible = prev.visible;
            if (fresh)
            {
                d.lastMove = d.now.move;
                d.animator = dance::SheetAnimator ((std::uint32_t) c * 7919u + 1u);
            }
        }
        // its sprite sheet (a missing or unusable file: mixx's own dancer)
        d.sheet = d.now.sheet.empty() ? nullptr : dancer::sheetFor (d.now.sheet);
        auto inst = engine.getChannelInstrument (c);
        if (inst != d.instrument)
        {
            d.instrument = inst;
            d.seen = 0;
            if (auto* sig = dance::signalsOf (inst.get()))
            {
                int dummy[16];
                sig->pull (d.seen, dummy, 0); // (start from now)
            }
        }
    }
    for (auto it = dancers.begin(); it != dancers.end();)
    {
        if (present.count (it->first) == 0)
        {
            repaint (it->second.bounds.getSmallestIntegerContainer().expanded (4));
            it = dancers.erase (it);
        }
        else
            ++it;
    }
}

void DanceStage::update()
{
    scanCountdown = 0;
    timerCallback();
}

void DanceStage::timerCallback()
{
    if (--scanCountdown <= 0)
    {
        scan();
        scanCountdown = dancers.empty() ? 1 : 15; // twice a second
        const auto want = dancers.empty() ? 2 : 30;
        if (getTimerInterval() != 1000 / want)
            startTimerHz (want);
        const auto windows = windowed();
        if (windows != hadWindows)
        {
            hadWindows = windows;
            for (auto& [channel, d] : dancers)
                syncWindow (d, windows);
            repaint(); // (the stage draws the dancers without windows)
        }
        if (windows)
        {
            for (auto& [channel, d] : dancers)
            {
                if (d.window == nullptr)
                    continue;
                // the main window's native window made again; or the window is not where it was put (a UI zoom or
                // display scale change, round 190cj): read from the system, so a window in its place is never moved
                // (issue B1), and never while a menu or a dialog is open
                if (nativechild::reattachIfNeeded (*d.window, *this)
                    || (! modalOpen() && ! nativechild::isPlacedAt (*d.window, *this, d.placedArea)))
                {
                    nativechild::place (*d.window, *this, d.placedArea);
                    ++placements;
                    d.window->repaint();
                }
            }
            nativechild::keepFloatersInFront();
        }
    }
    if (dancers.empty())
        return;

    const auto now = juce::Time::getMillisecondCounterHiRes();
    const auto dt = lastMs > 0.0 ? juce::jlimit (0.0, 0.25, (now - lastMs) * 0.001) : 0.0;
    lastMs = now;
    auto& t = engine.getTransport();
    const auto playing = t.playing.load();
    if (playing)
        freeBeats = t.positionInBeats();
    else
        freeBeats += dt * 2.0;
    wasPlaying = playing;

    for (auto& [channel, d] : dancers)
    {
        if (auto* sig = dance::signalsOf (d.instrument.get()))
        {
            int keys[16];
            const auto n = sig->pull (d.seen, keys, 16);
            for (int k = 0; k < n; ++k)
            {
                const auto a = dance::actionForKey (keys[k], d.sheet != nullptr ? d.sheet->moves() : dance::moveCount);
                if (a.kind == dance::KeyAction::Kind::move)
                {
                    d.now.move = a.move;
                    d.now.mirrored = a.mirrored;
                }
                else if (a.kind == dance::KeyAction::Kind::hide)
                    d.now.visible = false;
                else if (a.kind == dance::KeyAction::Kind::show)
                    d.now.visible = true;
            }
        }
        const auto cycles = freeBeats * 0.5 * d.now.speed;
        if (d.sheet != nullptr)
        {
            // mixx's rules: the row changes at a cycle's start, the first row while the song is stopped, the last one
            // while the dancer is held with the mouse
            const auto before = d.frame;
            d.frame = dance::danceFrame (d.animator, cycles, d.sheet->layout.rows, d.now, playing, dragging == channel);
            d.lastMove = d.now.move;
            d.blendStart = -1.0;
            const auto box = d.now.visible ? boxOf (d) : juce::Rectangle<float>();
            const auto moved = box != d.bounds;
            const auto dirty = box.isEmpty() ? d.bounds : d.bounds.isEmpty() ? box : d.bounds.getUnion (box);
            d.bounds = box;
            syncWindow (d, hadWindows);
            if (moved || ! (before == d.frame))
                invalidate (d, dirty);
            continue;
        }
        // mixx's "Sync changes" (on: a new move starts with the next cycle; off: at once)
        const auto cycleIndex = (std::int64_t) std::floor (cycles);
        const auto cycleStarts = cycleIndex != d.lastCycle;
        d.lastCycle = cycleIndex;
        if (d.now.move != d.lastMove && (! d.now.sync || cycleStarts))
        {
            d.from = d.shown;
            d.blendStart = now;
            d.lastMove = d.now.move;
        }
        const auto target = dance::pose (juce::jmin (d.lastMove, dance::moveCount - 1), cycles, (std::uint32_t) channel * 7919u + 1u);
        if (d.blendStart >= 0.0 && now - d.blendStart < blendMs)
            d.shown = dance::Pose::mix (d.from, target, smoothStep ((float) ((now - d.blendStart) / blendMs)));
        else
        {
            d.blendStart = -1.0;
            d.shown = target;
        }
        const auto box = d.now.visible ? boxOf (d) : juce::Rectangle<float>();
        const auto dirty = box.isEmpty() ? d.bounds : d.bounds.isEmpty() ? box : d.bounds.getUnion (box);
        d.bounds = box;
        syncWindow (d, hadWindows);
        invalidate (d, dirty);
    }
}

void DanceStage::paint (juce::Graphics& g)
{
    for (auto& [channel, d] : dancers)
    {
        if (! d.now.visible || d.window != nullptr)
            continue;
        if (! g.clipRegionIntersects (boxOf (d).getSmallestIntegerContainer()))
            continue;
        drawDancer (g, d);
    }
}

void DanceStage::drawDancer (juce::Graphics& g, const Dancer& d)
{
    const juce::Point<float> feet ((float) d.now.x, (float) d.now.y);
    auto figure = [&d, feet] (juce::Graphics& gr) {
        if (d.sheet != nullptr)
            dancer::drawSheet (gr, *d.sheet, feet, d.now.scale, d.frame);
        else
            dancer::draw (gr, feet, baseHeight * d.now.scale, d.shown, d.now.mirrored, juce::Colour (d.now.colour));
    };
    dancer::drawReflection (g, feet, reflectionDepth (d), d.now.reflect, figure);
    figure (g);
}

bool DanceStage::hits (const Dancer& d, juce::Point<float> p)
{
    if (! d.now.solid) // mixx's "Solid" off ("Set window clickable"): the clicks go through the dancer
        return false;
    if (d.sheet != nullptr)
        return dancer::sheetSolidAt (*d.sheet, { (float) d.now.x, (float) d.now.y }, d.now.scale, d.frame, p);
    return bodyBox (d).contains (p);
}

juce::Rectangle<float> DanceStage::bodyBox (const Dancer& d)
{
    if (d.sheet != nullptr)
        return dancer::sheetBox (*d.sheet, { (float) d.now.x, (float) d.now.y }, d.now.scale);
    // the body, not the whole reach
    const auto h = baseHeight * d.now.scale;
    return { (float) d.now.x - h * 0.22f, (float) d.now.y - h * 1.1f, h * 0.44f, h * 1.12f };
}

DanceStage::Dancer* DanceStage::dancerAt (juce::Point<float> p, bool withWindows)
{
    for (auto it = dancers.rbegin(); it != dancers.rend(); ++it)
    {
        auto& d = it->second;
        if (! d.now.visible || (d.window != nullptr && ! withWindows))
            continue;
        if (hits (d, p))
            return &d;
    }
    return nullptr;
}

bool DanceStage::hitTest (int x, int y)
{
    return dancerAt ({ (float) x, (float) y }) != nullptr; // (a dancer with a window of its own takes the mouse there)
}

void DanceStage::mouseDown (const juce::MouseEvent& e)
{
    auto* d = dancerAt (e.position, true);
    if (d == nullptr)
        return;
    if (e.mods.isPopupMenu())
    {
        showMenu (*d);
        return;
    }
    dragging = d->channel;
    dragOffset = { d->now.x - e.x, d->now.y - e.y };
}

void DanceStage::mouseDrag (const juce::MouseEvent& e)
{
    auto it = dancers.find (dragging);
    if (it == dancers.end())
        return;
    auto& d = it->second;
    const auto old = d.bounds;
    d.now.x = juce::jlimit (0, juce::jmax (0, getWidth()), e.x + dragOffset.x);
    d.now.y = juce::jlimit (20, juce::jmax (20, getHeight()), e.y + dragOffset.y);
    d.bounds = boxOf (d);
    syncWindow (d, hadWindows);
    invalidate (d, old.getUnion (d.bounds));
}

void DanceStage::mouseUp (const juce::MouseEvent&)
{
    auto it = dancers.find (dragging);
    dragging = -1;
    if (it == dancers.end())
        return;
    auto& d = it->second;
    if (d.now.x == d.saved.x && d.now.y == d.saved.y)
        return;
    auto s = d.saved;
    s.x = d.now.x;
    s.y = d.now.y;
    save (it->first, s);
}

void DanceStage::save (int channel, const dance::Settings& s)
{
    saveSettings (engine, channel, s, false); // (the dancer's place is like a window's: not an undo step)
    if (auto it = dancers.find (channel); it != dancers.end())
    {
        it->second.saved = s;
        it->second.savedState = dance::toState (s);
    }
}

void DanceStage::showMenu (Dancer& d)
{
    juce::PopupMenu menu;
    const auto channel = d.channel;
    const auto& song = engine.getSong();
    if (channel >= 0 && channel < (int) song.channels.size())
        menu.addSectionHeader (juce::String::fromUTF8 (song.channels[(std::size_t) channel].name.c_str()));
    // a sheet's moves are its own: Freestyle, then its names (mixx's list)
    juce::StringArray moves;
    if (d.sheet != nullptr)
    {
        for (const auto& name : dance::sheetMoveNames (d.sheet->names))
            moves.add (moves.isEmpty() ? tr ("Freestyle") : juce::String::fromUTF8 (name.c_str()));
    }
    else
        for (int m = 0; m < dance::moveCount; ++m)
            moves.add (tr (dance::moveName (m)));
    for (int m = 0; m < moves.size(); ++m)
        menu.addItem (moves[m].isNotEmpty() ? moves[m] : juce::String (m), true, juce::jmin (d.now.move, moves.size() - 1) == m, [this, channel, m] {
            if (auto it = dancers.find (channel); it != dancers.end())
            {
                auto s = it->second.saved;
                s.move = m;
                s.mirrored = it->second.now.mirrored;
                it->second.now.move = m;
                save (channel, s);
            }
        });
    menu.addSeparator();
    menu.addItem (tr ("Mirrored"), true, d.now.mirrored, [this, channel] {
        if (auto it = dancers.find (channel); it != dancers.end())
        {
            auto s = it->second.saved;
            s.mirrored = ! it->second.now.mirrored;
            s.move = it->second.now.move;
            it->second.now.mirrored = s.mirrored;
            save (channel, s);
        }
    });
    menu.addItem (tr ("Hide the dancer"), [this, channel] {
        if (auto it = dancers.find (channel); it != dancers.end())
        {
            auto s = it->second.saved;
            s.visible = false;
            it->second.now.visible = false;
            save (channel, s);
        }
    });
    menu.addItem (tr ("Settings..."), [this, channel] { openChannelSettings (engine, channel); });
    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

// ---------------------------------------------------------------------------------------------------------------
// The channel's editor
// ---------------------------------------------------------------------------------------------------------------
namespace
{
class DanceEditor final : public juce::Component,
                          private juce::Timer
{
public:
    DanceEditor (AudioEngine& e, int c) : engine (e), channel (c)
    {
        settings = current();
        sheet = settings.sheet.empty() ? nullptr : dancer::sheetFor (settings.sheet);
        shownPose = dance::pose (juce::jmin (settings.move, dance::moveCount - 1), 0.3, (std::uint32_t) channel * 7919u + 1u);
        fillMoves();
        moveBox.onChange = [this] { change ([this] (dance::Settings& s) { s.move = moveBox.getSelectedId() - 1; }); };
        // mixx's switches, with mixx's names and in mixx's order (round 190bf, fl190be q5-dance-editor-default.png): Visible,
        // Mirror horizontally, then Sync changes, Solid, Keep in front, On desktop; their hints are FL's
        mirrored.setButtonText (tr ("Mirror horizontally"));
        mirrored.setTooltip (tr ("Mirror character horizontally"));
        mirrored.onClick = [this] { change ([this] (dance::Settings& s) { s.mirrored = mirrored.getToggleState(); }); };
        shown.setButtonText (tr ("Visible"));
        shown.setTooltip (tr ("Show the dancer"));
        shown.onClick = [this] { change ([this] (dance::Settings& s) { s.visible = shown.getToggleState(); }); };
        sync.setButtonText (tr ("Sync changes"));
        sync.setTooltip (tr ("Synchronize changes with song"));
        sync.onClick = [this] { change ([this] (dance::Settings& s) { s.sync = sync.getToggleState(); }); };
        solid.setButtonText (tr ("Solid"));
        solid.setTooltip (tr ("Set window clickable"));
        solid.onClick = [this] { change ([this] (dance::Settings& s) { s.solid = solid.getToggleState(); }); };
        front.setButtonText (tr ("Keep in front"));
        front.setTooltip (tr ("Keep window on top"));
        front.onClick = [this] { change ([this] (dance::Settings& s) { s.keepInFront = front.getToggleState(); }); };
        desktop.setButtonText (tr ("On desktop"));
        desktop.setTooltip (tr ("Don't minimize window along with application") + "\n"
                            + tr ("mixx's dancers stay inside the main window: this setting is kept for external DAW projects."));
        desktop.onClick = [this] { change ([this] (dance::Settings& s) { s.onDesktop = desktop.getToggleState(); }); };
        // mixx's "Reflect" (0 … 256, default 64): the faded mirror image under the dancer
        reflect.setRange (0.0, 1.0, 1.0 / 256.0);
        reflect.setDoubleClickReturnValue (true, dance::Settings {}.reflect);
        reflect.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + " %"; };
        reflect.valueFromTextFunction = [] (const juce::String& t) { return t.getDoubleValue() / 100.0; };
        reflect.setTooltip (tr ("Bevel size / reflection opacity"));
        reflect.onValueChange = [this] { change ([this] (dance::Settings& s) { s.reflect = (float) reflect.getValue(); }); };
        size.setRange (0.25, 3.0, 0.01);
        size.setSkewFactorFromMidPoint (1.0);
        size.setDoubleClickReturnValue (true, 1.0);
        size.setTextValueSuffix (" x");
        size.onValueChange = [this] { change ([this] (dance::Settings& s) { s.scale = (float) size.getValue(); }); };
        speed.setRange (0.125, 4.0, 0.001);
        speed.setSkewFactorFromMidPoint (1.0);
        speed.setDoubleClickReturnValue (true, 1.0);
        speed.setTextValueSuffix (" x");
        speed.onValueChange = [this] { change ([this] (dance::Settings& s) { s.speed = (float) speed.getValue(); }); };
        // mixx's "Blend" (motion blending between a sheet's frames), 0 … 100 %
        blend.setRange (0.0, 1.0, 0.01);
        blend.setDoubleClickReturnValue (true, dance::Settings {}.blend);
        blend.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + " %"; };
        blend.valueFromTextFunction = [] (const juce::String& t) { return t.getDoubleValue() / 100.0; };
        blend.setTooltip (tr ("Motion blending"));
        blend.onValueChange = [this] { change ([this] (dance::Settings& s) { s.blend = (float) blend.getValue(); }); };
        for (auto* s : { &size, &speed, &blend, &reflect })
        {
            s->setSliderStyle (juce::Slider::LinearHorizontal);
            s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 20);
        }
        colour.setButtonText (tr ("Outfit colour..."));
        colour.onClick = [this] {
            const auto before = settings.colour;
            ui::showColourPickerPopup (colour.getScreenBounds(), tr ("Outfit colour"), juce::Colour (settings.colour),
                                       [this] (juce::Colour c) { settings.colour = c.getARGB() | 0xff000000u; repaint(); },
                                       [this] (juce::Colour c) { change ([c] (dance::Settings& s) { s.colour = c.getARGB() | 0xff000000u; }); },
                                       [this, before] { settings.colour = before; repaint(); });
        };
        place.setButtonText (tr ("Put the dancer back"));
        place.onClick = [this] {
            const dance::Settings defaults;
            change ([defaults] (dance::Settings& s) {
                s.x = defaults.x;
                s.y = defaults.y;
                s.visible = true;
            });
        };
        // mixx's "Load sprite sheet..." button: a picture of 8 frames across and a row per move, with the moves' names
        // in a text file of the same name
        loadSheet.setButtonText (tr ("Load sprite sheet..."));
        loadSheet.setTooltip (tr ("A picture (PNG) in mixx Dance's format: 8 frames across, one row per move, and a text file of the same name with one move name per line"));
        loadSheet.onClick = [this] {
            const auto now = juce::String::fromUTF8 (settings.sheet.c_str());
            chooser = mixx::ui::makeFileChooser (tr ("Load sprite sheet"), juce::File::isAbsolutePath (now) ? juce::File (now) : juce::File(), "*.png;*.jpg;*.jpeg");
            mixx::ui::launchChooser (chooser, juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                     [safe = juce::Component::SafePointer<DanceEditor> (this)] (const juce::FileChooser& fc) {
                                         if (safe != nullptr && fc.getResult() != juce::File())
                                             safe->useSheet (fc.getResult());
                                     });
        };
        ownDancer.setButtonText (tr ("mixx's dancer"));
        ownDancer.setTooltip (tr ("Back to mixx's own dancer"));
        ownDancer.onClick = [this] {
            change ([] (dance::Settings& s) {
                s.sheet.clear();
                s.move = juce::jmin (s.move, dance::moveCount - 1);
            });
        };
        for (auto* c : std::initializer_list<juce::Component*> { &moveBox, &mirrored, &shown, &sync, &solid, &front, &desktop, &size, &speed, &blend,
                                                                  &reflect, &colour, &place, &loadSheet, &ownDancer })
            addAndMakeVisible (c);
        load();
        setSize (660, 450);
        startTimerHz (30);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::colour::bg2);
        g.setColour (theme::colour::bg0);
        g.fillRoundedRectangle (stage.toFloat(), 6.0f);
        // a floor line
        g.setColour (theme::colour::border);
        g.drawHorizontalLine (stage.getBottom() - 70, (float) stage.getX() + 12.0f, (float) stage.getRight() - 12.0f);
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (stage);
            const juce::Point<float> feet ((float) stage.getCentreX(), (float) stage.getBottom() - 70.0f);
            // (with mixx's faint reflection under it, as mixx's own preview shows it)
            if (sheet != nullptr)
            {
                // the frame as large as the stage takes (never enlarged)
                const auto fit = juce::jmin (1.0f, ((float) stage.getWidth() - 16.0f) / (float) sheet->layout.frameWidth,
                                             ((float) stage.getHeight() - 84.0f) / (float) sheet->layout.frameHeight);
                auto figure = [&] (juce::Graphics& gr) { dancer::drawSheet (gr, *sheet, feet, fit, shownFrame); };
                dancer::drawReflection (g, feet, (float) sheet->layout.frameHeight * fit * 0.45f, settings.reflect, figure);
                figure (g);
            }
            else
            {
                const auto h = juce::jmin ((float) stage.getHeight() * 0.6f, 190.0f);
                auto figure = [&] (juce::Graphics& gr) { dancer::draw (gr, feet, h, shownPose, settings.mirrored, juce::Colour (settings.colour)); };
                dancer::drawReflection (g, feet, h * 0.45f, settings.reflect, figure);
                figure (g);
            }
        }
        g.setColour (theme::colour::textPrimary);
        g.setFont (theme::font (theme::type::title));
        g.drawText (tr ("mixx Dance"), header, juce::Justification::centredLeft);
        g.setFont (theme::font (theme::type::small));
        g.setColour (theme::colour::textSecondary);
        g.drawFittedText (tr ("mixx-chan anime dancer: it makes no sound. Its notes pick the move; drag the dancer to "
                              "place it, right-click it for its moves."),
                          header.translated (0, 22).withHeight (30), juce::Justification::topLeft, 2);
        for (const auto& [area, text] : { std::pair { moveLabel, tr ("Move") }, std::pair { sizeLabel, tr ("Size") }, std::pair { speedLabel, tr ("Speed") },
                                          std::pair { blendLabel, tr ("Blend") }, std::pair { reflectLabel, tr ("Reflect") } })
        {
            g.setColour (theme::colour::textSecondary);
            g.drawText (text, area, juce::Justification::centredLeft);
        }
        if (! settings.sheet.empty())
        {
            // the sheet's file (in the warning colour when it cannot be shown: mixx's dancer stands in)
            const auto name = juce::File::createLegalFileName (juce::String::fromUTF8 (settings.sheet.c_str()).replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false));
            g.setColour (sheet != nullptr ? theme::colour::textSecondary : theme::colour::warning);
            g.drawText (sheet != nullptr ? name : tr ("Could not read {0}", { name }), sheetName, juce::Justification::centredLeft);
        }
        g.setColour (theme::colour::textSecondary);
        g.drawFittedText (keyHelp(), keysArea, juce::Justification::topLeft, 6);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12);
        stage = area.removeFromLeft (230);
        area.removeFromLeft (14);
        header = area.removeFromTop (22);
        area.removeFromTop (34);
        auto row = [&area] (int h = 26) { auto r = area.removeFromTop (h); area.removeFromTop (6); return r; };
        {
            auto r = row();
            moveLabel = r.removeFromLeft (60);
            moveBox.setBounds (r.removeFromLeft (180));
        }
        {
            // mixx's layout: the switches in one column, the sliders beside them (Blend, Speed, Reflect; mixx's Size last)
            auto block = area.removeFromTop (4 * 30 + 26);
            area.removeFromTop (8);
            auto switches = block.removeFromLeft (150);
            block.removeFromLeft (8);
            auto toggle = [&switches] (juce::Component& c) { c.setBounds (switches.removeFromTop (22)); switches.removeFromTop (1); };
            toggle (shown);
            toggle (mirrored);
            switches.removeFromTop (8); // (mixx's gap)
            toggle (sync);
            toggle (solid);
            toggle (front);
            toggle (desktop);
            auto slider = [&block] (juce::Rectangle<int>& label, juce::Slider& s) {
                auto r = block.removeFromTop (26);
                block.removeFromTop (4);
                label = r.removeFromLeft (52);
                s.setBounds (r);
            };
            slider (blendLabel, blend);
            slider (speedLabel, speed);
            slider (reflectLabel, reflect);
            slider (sizeLabel, size);
        }
        {
            auto r = row();
            loadSheet.setBounds (r.removeFromLeft (150));
            r.removeFromLeft (8);
            ownDancer.setBounds (r.removeFromLeft (110));
            r.removeFromLeft (8);
            sheetName = r;
        }
        {
            auto r = row();
            colour.setBounds (r.removeFromLeft (150));
            r.removeFromLeft (8);
            place.setBounds (r.removeFromLeft (170));
        }
        keysArea = area;
    }

private:
    dance::Settings current() const
    {
        const auto& song = engine.getSong();
        if (channel < 0 || channel >= (int) song.channels.size())
            return {};
        return dance::read (song.channels[(std::size_t) channel].pluginState);
    }

    // the move list: mixx's own moves, or the sheet's (Freestyle, then its names: mixx's list)
    void fillMoves()
    {
        moveBox.clear (juce::dontSendNotification);
        if (sheet != nullptr)
        {
            int id = 0;
            for (const auto& name : dance::sheetMoveNames (sheet->names))
            {
                ++id;
                moveBox.addItem (id == 1 ? tr ("Freestyle") : name.empty() ? juce::String (id - 1) : juce::String::fromUTF8 (name.c_str()), id);
            }
        }
        else
            for (int m = 0; m < dance::moveCount; ++m)
                moveBox.addItem (tr (dance::moveName (m)), m + 1);
    }

    void useSheet (const juce::File& file)
    {
        const auto path = file.getFullPathName().toStdString();
        dancer::SheetError error = dancer::SheetError::none;
        const auto loaded = dancer::sheetFor (path, &error);
        if (loaded == nullptr)
        {
            // FL: "Bitmap size is incorrect." and its own dancer stays
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Load sprite sheet"),
                                                    error == dancer::SheetError::size
                                                        ? tr ("Bitmap size is incorrect.") + "\n\n"
                                                              + tr ("The picture's width must be 8 frames and its height one frame for each line of the names file ({0}).",
                                                                    { juce::String::fromUTF8 (dance::sheetNamesPath (file.getFileName().toStdString()).c_str()) })
                                                        : tr ("Could not read {0}", { file.getFileName() }));
            return;
        }
        change ([&path, &loaded] (dance::Settings& s) {
            s.sheet = path;
            s.move = juce::jmin (s.move, loaded->moves() - 1);
        });
    }

    void load()
    {
        const auto fresh = settings.sheet.empty() ? nullptr : dancer::sheetFor (settings.sheet);
        if (fresh != sheet || moveBox.getNumItems() == 0)
        {
            sheet = fresh;
            fillMoves();
        }
        moveBox.setSelectedId (juce::jmin (settings.move, juce::jmax (0, moveBox.getNumItems() - 1)) + 1, juce::dontSendNotification);
        blend.setValue (settings.blend, juce::dontSendNotification);
        blend.setEnabled (sheet != nullptr);
        colour.setEnabled (sheet == nullptr);
        ownDancer.setEnabled (! settings.sheet.empty());
        mirrored.setToggleState (settings.mirrored, juce::dontSendNotification);
        shown.setToggleState (settings.visible, juce::dontSendNotification);
        sync.setToggleState (settings.sync, juce::dontSendNotification);
        solid.setToggleState (settings.solid, juce::dontSendNotification);
        front.setToggleState (settings.keepInFront, juce::dontSendNotification);
        desktop.setToggleState (settings.onDesktop, juce::dontSendNotification);
        reflect.setValue (settings.reflect, juce::dontSendNotification);
        size.setValue (settings.scale, juce::dontSendNotification);
        speed.setValue (settings.speed, juce::dontSendNotification);
    }

    void change (const std::function<void (dance::Settings&)>& edit)
    {
        auto s = current();
        edit (s);
        settings = s;
        saveSettings (engine, channel, s, true);
        load();
        repaint();
    }

    static juce::String keyName (int key) { return juce::MidiMessage::getMidiNoteName (key, true, true, 5); }

    juce::String keyHelp() const
    {
        juce::String moves, held;
        if (sheet != nullptr)
        {
            // the sheet's moves (the first ones: a long sheet's keys go on in the same order); its last row is not a move
            // but the dancer held with the mouse (FL), said after the keys (round 190bj, issue B9)
            const auto keys = dance::sheetKeys (sheet->names);
            for (int m = 0; m < juce::jmin ((int) keys.size(), 12); ++m)
                moves << (m > 0 ? ", " : "") << keyName (keys[(std::size_t) m].key) << " " << moveBox.getItemText (m);
            if (keys.size() > 12)
                moves << ", ...";
            if (const auto last = dance::sheetHeldName (sheet->names); ! last.empty())
                held = " " + tr ("{0} (the sheet's last row) shows while the dancer is held with the mouse.", { juce::String::fromUTF8 (last.c_str()) });
        }
        else
            for (int m = 0; m < dance::moveCount; ++m)
                moves << (m > 0 ? ", " : "") << keyName (dance::firstMoveKey + m) << " " << tr (dance::moveName (m));
        return tr ("Keys (as in built-in mixx Dance): {0}. From {1} down: the same moves mirrored. {2} hides the dancer, {3} shows it.",
                   { moves, keyName (dance::firstMirrorKey), keyName (dance::hideKey), keyName (dance::showKey) })
               + held;
    }

    void timerCallback() override
    {
        if (! isShowing())
            return;
        // the editor follows the saved settings (an undo, the stage's menu)
        if (const auto s = current(); s != settings)
        {
            settings = s;
            load();
            repaint();
        }
        else if (++sheetCheck >= 30) // (the sheet's files changed: a sheet being drawn)
        {
            sheetCheck = 0;
            if ((settings.sheet.empty() ? nullptr : dancer::sheetFor (settings.sheet)) != sheet)
            {
                load();
                repaint();
            }
        }
        const auto beats = clock.beats (engine);
        const auto cycles = beats * 0.5 * settings.speed;
        if (sheet != nullptr) // (the stage's frame: mixx's first row while the song is stopped; round 190bj, issue B8)
            shownFrame = dance::danceFrame (animator, cycles, sheet->layout.rows, settings, engine.getTransport().playing.load());
        else
            shownPose = dance::pose (juce::jmin (settings.move, dance::moveCount - 1), cycles, (std::uint32_t) channel * 7919u + 1u);
        repaint (stage);
    }

    AudioEngine& engine;
    int channel;
    dance::Settings settings;
    dance::Pose shownPose;
    DanceClock clock;
    std::shared_ptr<const dancer::Sheet> sheet; // the channel's sprite sheet, when it has a usable one
    dance::SheetAnimator animator;
    dance::SheetFrame shownFrame;
    int sheetCheck = 0;
    juce::ComboBox moveBox;
    juce::ToggleButton mirrored, shown, sync, solid, front, desktop;
    juce::Slider size, speed, blend, reflect;
    juce::TextButton colour, place, loadSheet, ownDancer;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Rectangle<int> stage, header, moveLabel, sizeLabel, speedLabel, blendLabel, reflectLabel, sheetName, keysArea;
};
} // namespace

std::unique_ptr<juce::Component> makeDanceEditor (AudioEngine& engine, int channel)
{
    return std::make_unique<DanceEditor> (engine, channel);
}

juce::String danceWindowSelfTest (juce::String* detail)
{
   #if JUCE_WINDOWS
    if (! nativechild::dockingEnabled() || ! nativechild::supportsFloaters())
        return "OK";
    juce::String log, error;
    auto fail = [&error] (const juce::String& what) {
        if (error.isEmpty())
            error = what;
    };
    {
        AudioEngine engine (false);
        int channel = -1;
        engine.editSongStructural ([&channel] (Song& song) {
            ChannelDef c;
            c.name = "mixx Dance";
            c.instrument = InstrumentKind::fruitydance;
            c.pluginState = dance::toState (dance::Settings()); // (a new channel: mixx's default place, a moving dancer)
            channel = (int) song.channels.size();
            song.channels.push_back (c);
        });
        engine.dispatchPendingMessages();

        // the main window's stand-in: a native window with a title bar and a frame (so its client area is not at its
        // corner), away from the screen's corner, never shown
        juce::Component host;
        host.setOpaque (true);
        host.setBounds (108, 31, 900, 640);
        host.addToDesktop (juce::ComponentPeer::windowHasTitleBar | juce::ComponentPeer::windowIsResizable);
        DanceStage stage (engine);
        host.addAndMakeVisible (stage);
        stage.setBounds (host.getLocalBounds());
        stage.update();
        auto* w = stage.windowOf (channel);
        auto* hostPeer = host.getPeer();
        if (w == nullptr || w->getPeer() == nullptr || hostPeer == nullptr)
            return "ERROR no dancer window (host peer " + juce::String ((int) (hostPeer != nullptr)) + ")";

        const auto engines = w->getPeer()->getAvailableRenderingEngines();
        const auto engineAtStart = w->getPeer()->getCurrentRenderingEngine();
        // one frame: the stage's tick, then the window painted at once (a window being shown is painted by the
        // Direct2D renderer, pending repaints are done by the software one)
        auto frame = [&stage, w] {
            stage.update();
            w->repaint();
            w->setVisible (false);
            w->setVisible (true);
            if (auto* peer = w->getPeer())
                peer->performAnyPendingRepaintsNow();
        };
        // the dancer's window against its place, read from the system
        auto check = [&] (const juce::String& name, int frames) {
            stage.update();
            frame(); // (settled: placed and painted once)
            const auto scale = w->getPeer()->getPlatformScaleFactor() * (double) w->getDesktopScaleFactor();
            const auto wanted = (stage.bodyOf (channel).toDouble() * scale).toNearestInt(); // (the body: inside the window)
            const auto before = nativechild::nativeRectInParent (*w);
            const auto client = nativechild::nativeParentClientSize (*w);
            const auto placementsBefore = stage.placementsForTest();
            const auto paintsBefore = stage.windowPaintsForTest();
            auto moves = 0;
            auto last = before;
            for (int i = 0; i < frames; ++i)
            {
                frame();
                const auto now = nativechild::nativeRectInParent (*w);
                moves += now != last ? 1 : 0;
                last = now;
            }
            const auto paints = stage.windowPaintsForTest() - paintsBefore;
            const auto placed = stage.placementsForTest() - placementsBefore;
            const auto screen = nativechild::nativeScreenRect (w->getWindowHandle());
            const auto hostScreen = nativechild::nativeScreenRect (host.getWindowHandle());
            log << name << ": window " << last.toString() << " in client " << client.toString() << " (screen " << screen.toString()
                << ", main window " << hostScreen.toString() << "), body " << wanted.toString() << ", " << frames << " frames: " << paints
                << " paints, " << moves << " native moves, " << placed << " placements; ";
            if (before.isEmpty() || ! client.contains (before))
                fail (name + ": the dancer's window " + before.toString() + " is not inside the main window's client area " + client.toString());
            else if (! before.expanded (2).contains (wanted.getIntersection (client)))
                fail (name + ": the dancer's window " + before.toString() + " is not over the dancer " + wanted.toString());
            else if (paints < frames)
                fail (name + ": the window painted " + juce::String (paints) + " times in " + juce::String (frames) + " frames (nothing proven)");
            else if (moves != 0 || last != before)
                fail (name + ": the window moved natively while it was repainted: " + before.toString() + " -> " + last.toString() + " (" + juce::String (moves) + " moves)");
            else if (placed != 0)
                fail (name + ": the stage placed the window again " + juce::String (placed) + " times in " + juce::String (frames) + " frames");
        };

        // the main window about 900 x 640 physical pixels at every zoom (it fits a small screen: nothing is clamped),
        // the dancer at `at` (0..1 of the stage), 0.6 of its size
        auto arrange = [&] (float zoom, juce::Point<int> corner, juce::Point<float> at) {
            juce::Desktop::getInstance().setGlobalScaleFactor (zoom);
            host.setBounds (juce::roundToInt ((float) corner.x / zoom), juce::roundToInt ((float) corner.y / zoom),
                            juce::roundToInt (900.0f / zoom), juce::roundToInt (640.0f / zoom));
            stage.setBounds (host.getLocalBounds());
            auto s = dance::Settings();
            s.scale = 0.6f;
            s.x = juce::roundToInt ((float) stage.getWidth() * at.x);
            s.y = juce::roundToInt ((float) stage.getHeight() * at.y);
            saveSettings (engine, channel, s, false);
            engine.dispatchPendingMessages();
        };
        // the mouse (asked as the system asks the window): Solid on, the body takes it and the rest of the window lets
        // it through; Solid off, the whole dancer lets it through
        {
            arrange (1.0f, { 108, 31 }, { 0.5f, 0.7f });
            stage.update();
            frame();
            const auto origin = nativechild::nativeRectInParent (*w).getPosition(); // (zoom 100 %: the stage's units)
            const auto body = stage.bodyOf (channel).getCentre() - origin;
            const auto onBody = nativechild::hitCodeAt (*w, body);
            const auto beside = nativechild::hitCodeAt (*w, { 1, 1 });
            auto s = dance::Settings();
            s.scale = 0.6f;
            s.x = juce::roundToInt ((float) stage.getWidth() * 0.5f);
            s.y = juce::roundToInt ((float) stage.getHeight() * 0.7f);
            s.solid = false;
            saveSettings (engine, channel, s, false);
            engine.dispatchPendingMessages();
            stage.update();
            const auto notSolid = nativechild::hitCodeAt (*w, body);
            log << "hit test: body " << onBody << ", corner " << beside << ", body with Solid off " << notSolid << "; ";
            if (onBody != 1)
                fail ("the dancer's body does not take the mouse (hit code " + juce::String (onBody) + ")");
            else if (beside != -1 || notSolid != -1)
                fail ("clicks do not go through the dancer's window (corner " + juce::String (beside) + ", Solid off " + juce::String (notSolid) + ")");
        }
        const auto frames = 40;
        for (int e = engines.size(); --e >= 0;) // (JUCE 8: the last one is Direct2D, 0 the software renderer)
        {
            w->getPeer()->setCurrentRenderingEngine (e);
            const auto engineName = engines[e];
            for (const auto zoom : { 1.0f, 1.25f, 1.5f, 2.0f })
            {
                arrange (zoom, { 108, 31 }, { 0.5f, 0.7f });
                check (engineName + " " + juce::String (juce::roundToInt (zoom * 100.0f)) + "%", frames);
            }
            // the main window moved and resized (restored <-> maximised changes both), the dancer elsewhere
            arrange (1.0f, { 233, 97 }, { 0.3f, 0.6f });
            host.setSize (760, 600);
            stage.setBounds (host.getLocalBounds());
            check (engineName + " main window moved", frames);
            // the dancer dragged out of sight, then "Put the dancer back" (the saved place back at mixx's default)
            auto away = dance::Settings();
            away.x = 100000;
            away.y = 100000;
            saveSettings (engine, channel, away, false);
            engine.dispatchPendingMessages();
            stage.update();
            saveSettings (engine, channel, dance::Settings(), false);
            engine.dispatchPendingMessages();
            check (engineName + " put back", frames);
        }
        juce::Desktop::getInstance().setGlobalScaleFactor (1.0f);
        if (juce::isPositiveAndBelow (engineAtStart, engines.size()))
            w->getPeer()->setCurrentRenderingEngine (engineAtStart);
    }
    if (detail != nullptr)
        *detail = log;
    return error.isEmpty() ? juce::String ("OK") : "ERROR " + error;
   #else
    juce::ignoreUnused (detail);
    return "OK";
   #endif
}
} // namespace mixx
