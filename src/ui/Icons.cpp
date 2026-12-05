#include "ui/Icons.h"
#include "ui/Motion.h"

#include <cmath>
#include <map>

#include "ui/Theme.h"

namespace mixx
{
namespace icons
{
namespace
{
constexpr float pi = juce::MathConstants<float>::pi;

void line (juce::Path& p, float x1, float y1, float x2, float y2)
{
    p.startNewSubPath (x1, y1);
    p.lineTo (x2, y2);
}

void roundRect (juce::Path& p, float x, float y, float w, float h, float r)
{
    p.addRoundedRectangle (x, y, w, h, r);
}

void polyline (juce::Path& p, std::initializer_list<juce::Point<float>> points, bool close = false)
{
    bool first = true;
    for (auto pt : points)
    {
        if (first)
            p.startNewSubPath (pt);
        else
            p.lineTo (pt);
        first = false;
    }
    if (close)
        p.closeSubPath();
}

Shape make (Icon icon)
{
    Shape s;
    auto& st = s.stroke;
    auto& fi = s.fill;

    // a page with a folded corner (file icons)
    auto page = [&st] {
        juce::Path p;
        polyline (p, { { 6.0f, 3.5f }, { 13.5f, 3.5f }, { 18.0f, 8.0f }, { 18.0f, 20.5f }, { 6.0f, 20.5f } }, true);
        st.addPath (p.createPathWithRoundedCorners (1.5f));
        polyline (st, { { 13.5f, 3.5f }, { 13.5f, 8.0f }, { 18.0f, 8.0f } });
    };

    // a speaker cone (mute and playback tools)
    auto speaker = [&st] {
        juce::Path p;
        polyline (p, { { 3.5f, 9.5f }, { 7.0f, 9.5f }, { 11.5f, 5.5f }, { 11.5f, 18.5f }, { 7.0f, 14.5f }, { 3.5f, 14.5f } }, true);
        st.addPath (p.createPathWithRoundedCorners (1.2f));
    };

    // a window outline with a title band (view icons)
    auto window = [&st] {
        roundRect (st, 3.5f, 4.5f, 17.0f, 15.0f, 2.0f);
    };

    // a horseshoe magnet with solid poles, opening downwards (the way FL users know the snap), scaled by `k` and moved
    // by (dx, dy) (snap icons)
    auto magnet = [&st, &fi] (float k, float dx, float dy) {
        const auto t = juce::AffineTransform::verticalFlip (24.0f).scaled (k).translated (dx, dy);
        juce::Path m;
        m.startNewSubPath (4.5f, 4.0f);
        m.lineTo (4.5f, 12.5f);
        m.addCentredArc (12.0f, 12.5f, 7.5f, 7.5f, 0.0f, pi * 1.5f, pi * 0.5f, false);
        m.lineTo (19.5f, 4.0f);
        m.lineTo (15.0f, 4.0f);
        m.lineTo (15.0f, 12.5f);
        m.addCentredArc (12.0f, 12.5f, 3.0f, 3.0f, 0.0f, pi * 0.5f, pi * 1.5f, false);
        m.lineTo (9.0f, 4.0f);
        m.closeSubPath();
        st.addPath (m, t);
        juce::Path poles;
        poles.addRectangle (4.5f, 4.0f, 4.5f, 3.5f);
        poles.addRectangle (15.0f, 4.0f, 4.5f, 3.5f);
        fi.addPath (poles, t);
    };

    switch (icon)
    {
        case Icon::none:
            break;

        // --- transport (solid) ---
        case Icon::play:
        {
            juce::Path tri;
            tri.addTriangle (7.0f, 4.5f, 7.0f, 19.5f, 19.5f, 12.0f);
            fi = tri.createPathWithRoundedCorners (2.0f);
            break;
        }
        case Icon::pause:
            fi.addRoundedRectangle (6.0f, 5.0f, 4.5f, 14.0f, 1.25f);
            fi.addRoundedRectangle (13.5f, 5.0f, 4.5f, 14.0f, 1.25f);
            break;
        case Icon::stop:
            fi.addRoundedRectangle (5.5f, 5.5f, 13.0f, 13.0f, 2.25f);
            break;
        case Icon::record:
            fi.addEllipse (5.0f, 5.0f, 14.0f, 14.0f);
            break;

        // --- small glyphs ---
        case Icon::chevronDown:
            polyline (st, { { 7.0f, 9.5f }, { 12.0f, 14.5f }, { 17.0f, 9.5f } });
            break;
        case Icon::more:
            for (float x : { 5.5f, 12.0f, 18.5f })
                fi.addEllipse (x - 1.75f, 10.25f, 3.5f, 3.5f);
            break;
        case Icon::plus:
            line (st, 12.0f, 5.0f, 12.0f, 19.0f);
            line (st, 5.0f, 12.0f, 19.0f, 12.0f);
            break;
        case Icon::check:
            polyline (st, { { 5.0f, 12.5f }, { 9.5f, 17.0f }, { 19.0f, 7.0f } });
            break;
        case Icon::close:
            line (st, 6.5f, 6.5f, 17.5f, 17.5f);
            line (st, 17.5f, 6.5f, 6.5f, 17.5f);
            break;
        case Icon::minimise:
            line (st, 6.0f, 12.0f, 18.0f, 12.0f);
            break;
        case Icon::maximise:
            roundRect (st, 5.5f, 5.5f, 13.0f, 13.0f, 2.0f);
            line (st, 5.5f, 9.0f, 18.5f, 9.0f);
            break;
        case Icon::restore: // two stacked windows
            roundRect (st, 4.5f, 8.5f, 11.0f, 11.0f, 1.75f);
            polyline (st, { { 8.5f, 4.5f }, { 17.5f, 4.5f }, { 19.5f, 6.5f }, { 19.5f, 15.5f } });
            break;
        case Icon::panelMenu: // three bars of decreasing length: "this window's options"
            line (st, 5.0f, 7.0f, 19.0f, 7.0f);
            line (st, 5.0f, 12.0f, 16.0f, 12.0f);
            line (st, 5.0f, 17.0f, 13.0f, 17.0f);
            break;

        // --- modes ---
        case Icon::pattern: // a 2x2 block of steps, one lit
            roundRect (st, 4.0f, 4.0f, 6.5f, 6.5f, 1.5f);
            roundRect (st, 4.0f, 13.5f, 6.5f, 6.5f, 1.5f);
            roundRect (st, 13.5f, 13.5f, 6.5f, 6.5f, 1.5f);
            fi.addRoundedRectangle (12.75f, 3.25f, 8.0f, 8.0f, 2.0f);
            break;
        case Icon::song: // clips staggered along three lanes
            fi.addRoundedRectangle (3.5f, 4.5f, 9.0f, 4.0f, 1.25f);
            fi.addRoundedRectangle (9.0f, 10.0f, 11.5f, 4.0f, 1.25f);
            fi.addRoundedRectangle (5.5f, 15.5f, 8.0f, 4.0f, 1.25f);
            break;
        case Icon::metronome:
        {
            juce::Path body;
            polyline (body, { { 9.0f, 3.5f }, { 15.0f, 3.5f }, { 19.0f, 20.5f }, { 5.0f, 20.5f } }, true);
            st.addPath (body.createPathWithRoundedCorners (2.0f));
            line (st, 12.0f, 16.5f, 17.5f, 6.0f);
            line (st, 7.0f, 16.5f, 17.0f, 16.5f);
            fi.addEllipse (14.0f, 8.0f, 3.5f, 3.5f);
            break;
        }

        // --- file ---
        case Icon::newFile:
            page();
            line (st, 12.0f, 11.0f, 12.0f, 17.0f);
            line (st, 9.0f, 14.0f, 15.0f, 14.0f);
            break;
        case Icon::file:
            page();
            break;
        case Icon::folder:
        {
            juce::Path f;
            polyline (f, { { 3.5f, 5.5f }, { 9.0f, 5.5f }, { 11.0f, 7.5f }, { 20.5f, 7.5f }, { 20.5f, 18.5f }, { 3.5f, 18.5f } }, true);
            st.addPath (f.createPathWithRoundedCorners (1.75f));
            break;
        }
        case Icon::open: // a folder with its front flap tipped open
        {
            juce::Path back;
            polyline (back, { { 4.0f, 18.5f }, { 3.5f, 5.5f }, { 9.0f, 5.5f }, { 11.0f, 7.5f }, { 18.0f, 7.5f }, { 18.0f, 10.5f } });
            st.addPath (back.createPathWithRoundedCorners (1.5f));
            juce::Path flap;
            polyline (flap, { { 4.0f, 18.5f }, { 7.0f, 10.5f }, { 21.0f, 10.5f }, { 18.0f, 18.5f } }, true);
            st.addPath (flap.createPathWithRoundedCorners (1.5f));
            break;
        }
        case Icon::save: // a disk
        {
            juce::Path body;
            polyline (body, { { 4.0f, 4.0f }, { 16.5f, 4.0f }, { 20.0f, 7.5f }, { 20.0f, 20.0f }, { 4.0f, 20.0f } }, true);
            st.addPath (body.createPathWithRoundedCorners (2.0f));
            polyline (st, { { 8.0f, 4.0f }, { 8.0f, 8.5f }, { 15.0f, 8.5f }, { 15.0f, 4.0f } });
            roundRect (st, 7.5f, 13.0f, 9.0f, 7.0f, 1.0f);
            break;
        }
        case Icon::exportAudio: // a waveform leaving a tray
            polyline (st, { { 3.5f, 14.0f }, { 3.5f, 19.5f }, { 20.5f, 19.5f }, { 20.5f, 14.0f } });
            line (st, 12.0f, 15.5f, 12.0f, 4.0f);
            polyline (st, { { 8.0f, 8.0f }, { 12.0f, 4.0f }, { 16.0f, 8.0f } });
            break;
        case Icon::settings: // three sliders
            line (st, 4.0f, 7.0f, 20.0f, 7.0f);
            line (st, 4.0f, 12.0f, 20.0f, 12.0f);
            line (st, 4.0f, 17.0f, 20.0f, 17.0f);
            fi.addEllipse (6.5f, 4.5f, 5.0f, 5.0f);
            fi.addEllipse (13.0f, 9.5f, 5.0f, 5.0f);
            fi.addEllipse (8.5f, 14.5f, 5.0f, 5.0f);
            break;
        case Icon::help:
            st.addEllipse (3.5f, 3.5f, 17.0f, 17.0f);
            st.startNewSubPath (9.5f, 10.0f);
            st.addCentredArc (12.0f, 10.0f, 2.5f, 2.5f, 0.0f, -pi * 0.5f, pi * 0.7f, false);
            st.lineTo (12.0f, 13.5f);
            fi.addEllipse (10.9f, 15.6f, 2.2f, 2.2f);
            break;
        case Icon::undo:
        case Icon::redo:
        {
            juce::Path p;
            p.startNewSubPath (19.0f, 18.5f);
            p.cubicTo (19.0f, 12.0f, 15.0f, 9.0f, 5.5f, 9.0f);
            polyline (p, { { 9.5f, 5.0f }, { 5.5f, 9.0f }, { 9.5f, 13.0f } });
            if (icon == Icon::redo)
                p.applyTransform (juce::AffineTransform::scale (-1.0f, 1.0f, 12.0f, 12.0f));
            st.addPath (p);
            break;
        }

        // --- views (the window buttons) ---
        case Icon::playlist: // clips on lanes inside a window
            window();
            fi.addRoundedRectangle (6.0f, 7.5f, 6.5f, 2.5f, 0.75f);
            fi.addRoundedRectangle (10.5f, 11.0f, 7.5f, 2.5f, 0.75f);
            fi.addRoundedRectangle (6.0f, 14.5f, 4.5f, 2.5f, 0.75f);
            fi.addRoundedRectangle (12.5f, 14.5f, 5.5f, 2.5f, 0.75f);
            break;
        case Icon::channelRack: // three channels: a name pad and a row of steps each
            for (int r = 0; r < 3; ++r)
            {
                const auto y = 4.5f + (float) r * 5.75f;
                roundRect (st, 3.5f, y, 6.5f, 3.5f, 1.0f);
                for (int c = 0; c < 3; ++c)
                {
                    const auto x = 12.5f + (float) c * 3.0f;
                    if ((r + c) % 2 == 0)
                        fi.addRoundedRectangle (x - 0.25f, y - 0.25f, 2.5f, 4.0f, 0.6f);
                    else
                        fi.addRoundedRectangle (x + 0.5f, y + 1.25f, 1.0f, 1.0f, 0.3f);
                }
            }
            break;
        case Icon::pianoRoll: // a keyboard edge and notes
            window();
            line (st, 8.0f, 4.5f, 8.0f, 19.5f);
            line (st, 3.5f, 9.5f, 6.0f, 9.5f);
            line (st, 3.5f, 14.5f, 6.0f, 14.5f);
            fi.addRoundedRectangle (10.0f, 7.0f, 4.5f, 2.5f, 0.75f);
            fi.addRoundedRectangle (13.0f, 10.75f, 5.5f, 2.5f, 0.75f);
            fi.addRoundedRectangle (10.5f, 14.5f, 4.0f, 2.5f, 0.75f);
            break;
        case Icon::mixer: // three faders
            for (int i = 0; i < 3; ++i)
                line (st, 6.0f + (float) i * 6.0f, 4.0f, 6.0f + (float) i * 6.0f, 20.0f);
            fi.addRoundedRectangle (3.5f, 12.0f, 5.0f, 3.5f, 1.0f);
            fi.addRoundedRectangle (9.5f, 6.5f, 5.0f, 3.5f, 1.0f);
            fi.addRoundedRectangle (15.5f, 14.5f, 5.0f, 3.5f, 1.0f);
            break;
        case Icon::browser: // a tree: a folder and two items under it
            roundRect (st, 3.5f, 4.0f, 6.0f, 5.0f, 1.25f);
            polyline (st, { { 6.5f, 9.0f }, { 6.5f, 17.5f }, { 10.0f, 17.5f } });
            line (st, 6.5f, 12.5f, 10.0f, 12.5f);
            line (st, 12.5f, 6.5f, 20.5f, 6.5f);
            line (st, 13.0f, 12.5f, 20.5f, 12.5f);
            line (st, 13.0f, 17.5f, 18.0f, 17.5f);
            break;
        case Icon::pluginPicker: // a plug
        {
            line (st, 9.0f, 3.5f, 9.0f, 7.5f);
            line (st, 15.0f, 3.5f, 15.0f, 7.5f);
            juce::Path body;
            polyline (body, { { 5.5f, 7.5f }, { 18.5f, 7.5f }, { 18.5f, 11.0f }, { 14.5f, 16.0f }, { 9.5f, 16.0f }, { 5.5f, 11.0f } }, true);
            st.addPath (body.createPathWithRoundedCorners (1.75f));
            line (st, 12.0f, 16.0f, 12.0f, 20.5f);
            break;
        }

        // --- content ---
        case Icon::audioFile: // a short waveform
        {
            const float heights[] = { 5.0f, 11.0f, 16.0f, 8.0f, 12.0f, 4.0f };
            for (int i = 0; i < 6; ++i)
            {
                const auto x = 4.5f + (float) i * 3.0f;
                line (st, x, 12.0f - heights[i] / 2.0f, x, 12.0f + heights[i] / 2.0f);
            }
            break;
        }
        case Icon::plugin: // a module with a jack
            roundRect (st, 4.0f, 6.5f, 16.0f, 12.0f, 2.0f);
            line (st, 8.5f, 3.5f, 8.5f, 6.5f);
            line (st, 15.5f, 3.5f, 15.5f, 6.5f);
            st.addEllipse (9.5f, 10.0f, 5.0f, 5.0f);
            break;
        case Icon::preset: // a knob
            st.addCentredArc (12.0f, 12.0f, 8.0f, 8.0f, 0.0f, -pi * 0.75f, pi * 0.75f, true);
            line (st, 12.0f, 12.0f, 15.5f, 8.5f);
            break;
        case Icon::project: // a diamond with a core
        {
            juce::Path d;
            polyline (d, { { 12.0f, 3.0f }, { 20.0f, 12.0f }, { 12.0f, 21.0f }, { 4.0f, 12.0f } }, true);
            st.addPath (d.createPathWithRoundedCorners (2.0f));
            fi.addEllipse (9.75f, 9.75f, 4.5f, 4.5f);
            break;
        }

        // --- edit tools ---
        case Icon::draw: // pencil
        {
            juce::Path p;
            polyline (p, { { 15.5f, 4.0f }, { 20.0f, 8.5f }, { 9.0f, 19.5f }, { 4.0f, 20.0f }, { 4.5f, 15.0f } }, true);
            st.addPath (p.createPathWithRoundedCorners (1.25f));
            line (st, 13.0f, 6.5f, 17.5f, 11.0f);
            break;
        }
        case Icon::brush: // a round brush: handle, ferrule and a filled tip
        {
            line (st, 20.0f, 4.0f, 13.5f, 10.5f);
            juce::Path ferrule;
            polyline (ferrule, { { 11.5f, 9.5f }, { 14.5f, 12.5f }, { 12.5f, 14.5f }, { 9.5f, 11.5f } }, true);
            st.addPath (ferrule.createPathWithRoundedCorners (0.75f));
            juce::Path tip;
            tip.startNewSubPath (9.0f, 12.5f);
            tip.quadraticTo (4.0f, 13.0f, 3.5f, 20.5f);
            tip.quadraticTo (11.0f, 20.0f, 11.5f, 15.0f);
            tip.closeSubPath();
            fi.addPath (tip);
            break;
        }
        case Icon::erase: // an eraser on a line
        {
            juce::Path p;
            polyline (p, { { 13.0f, 4.0f }, { 20.0f, 11.0f }, { 12.0f, 19.0f }, { 7.5f, 19.0f }, { 4.0f, 15.5f } }, true);
            st.addPath (p.createPathWithRoundedCorners (1.25f));
            line (st, 8.5f, 8.5f, 15.5f, 15.5f);
            line (st, 12.0f, 19.0f, 20.5f, 19.0f);
            break;
        }
        case Icon::mute: // a speaker with a cross
            speaker();
            line (st, 15.0f, 9.0f, 20.5f, 15.0f);
            line (st, 20.5f, 9.0f, 15.0f, 15.0f);
            break;
        case Icon::listen: // a speaker with two waves (playback tool)
            speaker();
            st.addCentredArc (12.0f, 12.0f, 3.5f, 3.5f, 0.0f, pi * 0.25f, pi * 0.75f, true);
            st.addCentredArc (12.0f, 12.0f, 7.5f, 7.5f, 0.0f, pi * 0.22f, pi * 0.78f, true);
            break;
        case Icon::knife: // a blade with a handle, cutting down to the left
        {
            juce::Path blade;
            polyline (blade, { { 4.0f, 20.0f }, { 13.5f, 8.0f }, { 17.0f, 11.5f } }, true);
            st.addPath (blade.createPathWithRoundedCorners (1.25f));
            line (st, 15.5f, 9.5f, 20.0f, 5.0f);
            break;
        }
        case Icon::select: // FL-style four corners of a selection box
        {
            const float a = 4.0f, b = 20.0f, l = 4.5f;
            polyline (st, { { a, a + l }, { a, a }, { a + l, a } });
            polyline (st, { { b - l, a }, { b, a }, { b, a + l } });
            polyline (st, { { b, b - l }, { b, b }, { b - l, b } });
            polyline (st, { { a + l, b }, { a, b }, { a, b - l } });
            fi.addRoundedRectangle (9.5f, 9.5f, 5.0f, 5.0f, 1.0f);
            break;
        }
        case Icon::rangeSelect: // Session-style time-range bracket + I-beam cursor [|]
        {
            polyline (st, { { 7.5f, 4.5f }, { 4.5f, 4.5f }, { 4.5f, 19.5f }, { 7.5f, 19.5f } });
            polyline (st, { { 16.5f, 4.5f }, { 19.5f, 4.5f }, { 19.5f, 19.5f }, { 16.5f, 19.5f } });
            line (st, 12.0f, 4.5f, 12.0f, 19.5f);
            line (st, 9.5f, 4.5f, 14.5f, 4.5f);
            line (st, 9.5f, 19.5f, 14.5f, 19.5f);
            break;
        }
        case Icon::slice:
        case Icon::scissors:
            st.addEllipse (3.5f, 14.0f, 6.0f, 6.0f);
            st.addEllipse (14.5f, 14.0f, 6.0f, 6.0f);
            line (st, 8.5f, 15.0f, 17.5f, 3.5f);
            line (st, 15.5f, 15.0f, 6.5f, 3.5f);
            break;
        case Icon::zoom: // a magnifier with a plus
            st.addEllipse (3.5f, 3.5f, 13.0f, 13.0f);
            line (st, 14.5f, 14.5f, 20.5f, 20.5f);
            line (st, 10.0f, 7.0f, 10.0f, 13.0f);
            line (st, 7.0f, 10.0f, 13.0f, 10.0f);
            break;
        case Icon::slip: // a fixed frame with its content sliding inside
            roundRect (st, 3.5f, 5.5f, 17.0f, 13.0f, 2.0f);
            polyline (st, { { 9.0f, 9.5f }, { 6.5f, 12.0f }, { 9.0f, 14.5f } });
            polyline (st, { { 15.0f, 9.5f }, { 17.5f, 12.0f }, { 15.0f, 14.5f } });
            line (st, 7.0f, 12.0f, 17.0f, 12.0f);
            break;
        case Icon::ghost: // two overlapping notes, the back one hollow
            roundRect (st, 3.5f, 5.5f, 12.0f, 5.5f, 1.5f);
            fi.addRoundedRectangle (8.5f, 13.0f, 12.0f, 5.5f, 1.5f);
            break;
        case Icon::link:
            roundRect (st, 3.0f, 8.5f, 11.0f, 7.0f, 3.5f);
            roundRect (st, 10.0f, 8.5f, 11.0f, 7.0f, 3.5f);
            break;
        case Icon::magnet: // snap: a horseshoe magnet, its two poles solid (round 170e: the open "U" read as a letter)
            magnet (1.0f, 0.0f, 0.0f);
            break;

        // --- workspace and control contract ---
        case Icon::detach: // a window with an arrow leaving its corner
            polyline (st, { { 10.5f, 4.5f }, { 6.0f, 4.5f }, { 4.5f, 6.0f }, { 4.5f, 18.0f }, { 6.0f, 19.5f }, { 18.0f, 19.5f }, { 19.5f, 18.0f }, { 19.5f, 13.5f } });
            line (st, 12.0f, 12.0f, 19.5f, 4.5f);
            polyline (st, { { 14.0f, 4.5f }, { 19.5f, 4.5f }, { 19.5f, 10.0f } });
            break;
        case Icon::dock: // an arrow going into a window's corner
            polyline (st, { { 10.5f, 4.5f }, { 6.0f, 4.5f }, { 4.5f, 6.0f }, { 4.5f, 18.0f }, { 6.0f, 19.5f }, { 18.0f, 19.5f }, { 19.5f, 18.0f }, { 19.5f, 13.5f } });
            line (st, 19.5f, 4.5f, 12.0f, 12.0f);
            polyline (st, { { 12.0f, 6.5f }, { 12.0f, 12.0f }, { 17.5f, 12.0f } });
            break;
        case Icon::keyboard: // a small piano: outline, white-key gaps, two black keys
            roundRect (st, 3.0f, 6.0f, 18.0f, 12.0f, 2.0f);
            line (st, 9.0f, 13.0f, 9.0f, 18.0f);
            line (st, 15.0f, 13.0f, 15.0f, 18.0f);
            fi.addRoundedRectangle (7.25f, 6.0f, 3.5f, 7.0f, 0.75f);
            fi.addRoundedRectangle (13.25f, 6.0f, 3.5f, 7.0f, 0.75f);
            break;
        case Icon::automate: // a curve through two points
        {
            juce::Path c;
            c.startNewSubPath (4.0f, 17.0f);
            c.cubicTo (9.0f, 17.0f, 10.0f, 7.0f, 15.0f, 7.0f);
            c.lineTo (20.5f, 7.0f);
            st.addPath (c);
            fi.addEllipse (2.0f, 15.0f, 4.0f, 4.0f);
            fi.addEllipse (13.0f, 5.0f, 4.0f, 4.0f);
            break;
        }
        case Icon::rightClick: // a mouse with the right button lit
        {
            roundRect (st, 6.5f, 3.5f, 11.0f, 17.0f, 5.5f);
            line (st, 6.5f, 10.5f, 17.5f, 10.5f);
            line (st, 12.0f, 3.5f, 12.0f, 10.5f);
            juce::Path b;
            b.startNewSubPath (12.0f, 3.5f);
            b.lineTo (12.0f, 10.5f);
            b.lineTo (17.5f, 10.5f);
            b.lineTo (17.5f, 9.0f);
            b.quadraticTo (17.5f, 3.5f, 12.0f, 3.5f);
            b.closeSubPath();
            fi.addPath (b);
            break;
        }
        case Icon::tap: // a dot with two rings
            fi.addEllipse (9.5f, 9.5f, 5.0f, 5.0f);
            st.addCentredArc (12.0f, 12.0f, 5.5f, 5.5f, 0.0f, -pi * 0.35f, pi * 0.35f, true);
            st.addCentredArc (12.0f, 12.0f, 8.5f, 8.5f, 0.0f, -pi * 0.3f, pi * 0.3f, true);
            break;
        case Icon::mic: // recording options: a microphone
            roundRect (st, 9.0f, 3.0f, 6.0f, 11.0f, 3.0f);
            st.startNewSubPath (18.5f, 11.0f);
            st.addCentredArc (12.0f, 11.0f, 6.5f, 6.0f, 0.0f, pi * 0.5f, pi * 1.5f, false);
            line (st, 12.0f, 17.0f, 12.0f, 20.5f);
            line (st, 8.5f, 20.5f, 15.5f, 20.5f);
            break;
        case Icon::countIn: // a stopwatch: dial, crown and a hand, with the first quarter filled
        {
            st.addEllipse (4.5f, 6.0f, 15.0f, 15.0f);
            line (st, 10.0f, 3.0f, 14.0f, 3.0f);
            line (st, 12.0f, 3.0f, 12.0f, 6.0f);
            line (st, 12.0f, 13.5f, 12.0f, 9.5f);
            juce::Path quarter;
            quarter.startNewSubPath (12.0f, 13.5f);
            quarter.addCentredArc (12.0f, 13.5f, 5.0f, 5.0f, 0.0f, 0.0f, pi * 0.5f, false);
            quarter.closeSubPath();
            fi.addPath (quarter);
            break;
        }
        case Icon::waitInput: // an hourglass: two triangles between two bars, sand in the bottom one
            line (st, 6.0f, 3.5f, 18.0f, 3.5f);
            line (st, 6.0f, 20.5f, 18.0f, 20.5f);
            polyline (st, { { 7.5f, 3.5f }, { 7.5f, 6.5f }, { 12.0f, 12.0f }, { 7.5f, 17.5f }, { 7.5f, 20.5f } });
            polyline (st, { { 16.5f, 3.5f }, { 16.5f, 6.5f }, { 12.0f, 12.0f }, { 16.5f, 17.5f }, { 16.5f, 20.5f } });
            polyline (fi, { { 12.0f, 16.0f }, { 15.0f, 19.5f }, { 9.0f, 19.5f } }, true);
            break;
        case Icon::mouseLeft: // a mouse with the left button lit (the mirror of rightClick)
        {
            roundRect (st, 6.5f, 3.5f, 11.0f, 17.0f, 5.5f);
            line (st, 6.5f, 10.5f, 17.5f, 10.5f);
            line (st, 12.0f, 3.5f, 12.0f, 10.5f);
            juce::Path b;
            b.startNewSubPath (12.0f, 3.5f);
            b.lineTo (12.0f, 10.5f);
            b.lineTo (6.5f, 10.5f);
            b.lineTo (6.5f, 9.0f);
            b.quadraticTo (6.5f, 3.5f, 12.0f, 3.5f);
            b.closeSubPath();
            fi.addPath (b);
            break;
        }
        case Icon::mouseMiddle: // a mouse with its wheel button lit
            roundRect (st, 6.5f, 3.5f, 11.0f, 17.0f, 5.5f);
            line (st, 6.5f, 11.0f, 17.5f, 11.0f);
            fi.addRoundedRectangle (10.25f, 4.5f, 3.5f, 6.0f, 1.75f);
            break;
        case Icon::mouseWheel: // a narrower mouse with its wheel, and up/down chevrons beside it
            roundRect (st, 3.5f, 4.5f, 10.0f, 15.0f, 5.0f);
            line (st, 3.5f, 11.0f, 13.5f, 11.0f);
            fi.addRoundedRectangle (7.25f, 5.5f, 3.5f, 5.0f, 1.75f);
            polyline (st, { { 16.5f, 8.0f }, { 18.5f, 5.5f }, { 20.5f, 8.0f } });
            polyline (st, { { 16.5f, 16.0f }, { 18.5f, 18.5f }, { 20.5f, 16.0f } });
            break;
        case Icon::drumBrush: // a brush laying a row of short hits on the grid
        {
            line (st, 20.5f, 3.5f, 15.0f, 9.0f);
            juce::Path tip;
            tip.startNewSubPath (14.0f, 8.0f);
            tip.lineTo (16.0f, 10.0f);
            tip.quadraticTo (14.5f, 14.0f, 10.0f, 13.5f);
            tip.quadraticTo (10.5f, 9.5f, 14.0f, 8.0f);
            tip.closeSubPath();
            fi.addPath (tip);
            fi.addRoundedRectangle (3.0f, 17.0f, 4.0f, 3.5f, 1.0f);
            fi.addRoundedRectangle (9.0f, 17.0f, 4.0f, 3.5f, 1.0f);
            fi.addRoundedRectangle (15.0f, 17.0f, 4.0f, 3.5f, 1.0f);
            break;
        }
        case Icon::graph: // bars of different heights standing on a base line (a step graph)
            line (st, 3.5f, 20.5f, 20.5f, 20.5f);
            fi.addRoundedRectangle (4.0f, 11.0f, 3.0f, 8.0f, 1.0f);
            fi.addRoundedRectangle (8.5f, 6.0f, 3.0f, 13.0f, 1.0f);
            fi.addRoundedRectangle (13.0f, 13.5f, 3.0f, 5.5f, 1.0f);
            fi.addRoundedRectangle (17.5f, 9.0f, 3.0f, 10.0f, 1.0f);
            break;
        case Icon::follow: // a playhead line with an arrow carrying it to the right
        {
            line (st, 7.5f, 4.5f, 7.5f, 19.5f);
            juce::Path head;
            head.addTriangle (4.5f, 3.5f, 10.5f, 3.5f, 7.5f, 7.0f);
            fi.addPath (head);
            line (st, 11.5f, 12.0f, 19.5f, 12.0f);
            line (st, 16.5f, 9.0f, 19.5f, 12.0f);
            line (st, 16.5f, 15.0f, 19.5f, 12.0f);
            break;
        }
        case Icon::loop: // two arcs chasing each other around (a loop), arrow heads at their ends
        {
            constexpr float r = 7.0f;
            auto arcWithHead = [&] (float from, float to) {
                juce::Path a;
                a.addCentredArc (12.0f, 12.0f, r, r, 0.0f, from, to, true);
                st.addPath (a);
                // the head at the arc's end, pointing along it (clockwise); angles from 12 o'clock as JUCE's arcs
                const juce::Point<float> end (12.0f + r * std::sin (to), 12.0f - r * std::cos (to));
                const juce::Point<float> along (std::cos (to), std::sin (to)), out (std::sin (to), -std::cos (to));
                juce::Path h;
                h.addTriangle (end + along * 3.6f, end + out * 3.2f - along * 0.6f, end - out * 3.2f - along * 0.6f);
                fi.addPath (h);
            };
            arcWithHead (0.45f, 2.55f);
            arcWithHead (3.6f, 5.7f);
            break;
        }
        case Icon::stretch: // a waveform between two outward arrows (stretching audio)
        {
            juce::Path w;
            w.startNewSubPath (8.0f, 12.0f);
            w.lineTo (9.5f, 8.0f);
            w.lineTo (11.0f, 16.0f);
            w.lineTo (12.5f, 6.5f);
            w.lineTo (14.0f, 17.5f);
            w.lineTo (16.0f, 12.0f);
            st.addPath (w);
            line (st, 2.5f, 12.0f, 6.0f, 12.0f);
            line (st, 2.5f, 12.0f, 4.5f, 10.0f);
            line (st, 2.5f, 12.0f, 4.5f, 14.0f);
            line (st, 18.0f, 12.0f, 21.5f, 12.0f);
            line (st, 21.5f, 12.0f, 19.5f, 10.0f);
            line (st, 21.5f, 12.0f, 19.5f, 14.0f);
            break;
        }
        case Icon::dice: // a die showing five
            st.addRoundedRectangle (4.5f, 4.5f, 15.0f, 15.0f, 3.0f);
            for (const auto& [x, y] : { std::pair { 8.5f, 8.5f }, { 15.5f, 8.5f }, { 12.0f, 12.0f }, { 8.5f, 15.5f }, { 15.5f, 15.5f } })
                fi.addEllipse (x - 1.4f, y - 1.4f, 2.8f, 2.8f);
            break;
        case Icon::tuningFork: // two prongs on a stem, with a weighted foot
        {
            juce::Path f;
            f.startNewSubPath (8.5f, 3.5f);
            f.lineTo (8.5f, 10.0f);
            f.quadraticTo (8.5f, 14.0f, 12.0f, 14.0f);
            f.quadraticTo (15.5f, 14.0f, 15.5f, 10.0f);
            f.lineTo (15.5f, 3.5f);
            st.addPath (f);
            line (st, 12.0f, 14.0f, 12.0f, 18.0f);
            fi.addEllipse (10.0f, 17.0f, 4.0f, 4.0f);
            break;
        }
        case Icon::scaleSnap: // a small magnet over a few piano keys (snap to the scale)
            magnet (0.62f, 1.0f, 1.0f);
            roundRect (st, 11.5f, 12.5f, 9.0f, 8.0f, 1.5f);
            line (st, 14.5f, 16.5f, 14.5f, 20.5f);
            line (st, 17.5f, 16.5f, 17.5f, 20.5f);
            fi.addRoundedRectangle (13.6f, 12.5f, 1.8f, 4.0f, 0.5f);
            fi.addRoundedRectangle (16.6f, 12.5f, 1.8f, 4.0f, 0.5f);
            break;
        case Icon::tweak: // a knob with its pointer, and an arrow turning around it (the last moved control)
        {
            st.addEllipse (6.0f, 8.5f, 11.0f, 11.0f);
            line (st, 11.5f, 14.0f, 14.5f, 11.0f);
            constexpr float cx = 11.5f, cy = 14.0f, r = 9.0f, from = pi * 1.72f, to = pi * 2.28f;
            st.addCentredArc (cx, cy, r, r, 0.0f, from, to, true);
            const juce::Point<float> tip (cx + r * std::sin (to), cy - r * std::cos (to));
            const juce::Point<float> along (std::cos (to), std::sin (to)); // the arc's direction at its end
            const juce::Point<float> side (-along.y, along.x);
            polyline (st, { tip - along * 2.6f + side * 2.2f, tip, tip - along * 2.6f - side * 2.2f });
            break;
        }
        case Icon::slide: // a note with an arrow gliding up from its end (mixx's slide notes)
        {
            fi.addRoundedRectangle (3.5f, 14.5f, 9.0f, 5.0f, 1.5f);
            line (st, 12.5f, 15.0f, 20.0f, 6.0f);
            polyline (st, { { 15.5f, 6.0f }, { 20.0f, 6.0f }, { 20.0f, 10.5f } });
            break;
        }
        case Icon::note: // an eighth note: a solid head, its stem and a flag
            fi.addEllipse (4.5f, 14.5f, 7.5f, 5.5f);
            line (st, 11.5f, 17.0f, 11.5f, 4.0f);
            polyline (st, { { 11.5f, 4.0f }, { 17.0f, 7.5f }, { 17.5f, 11.5f } });
            break;
        case Icon::chord: // three notes stacked on one start (a chord)
            fi.addRoundedRectangle (4.0f, 4.5f, 12.0f, 4.0f, 1.25f);
            fi.addRoundedRectangle (4.0f, 10.0f, 16.0f, 4.0f, 1.25f);
            fi.addRoundedRectangle (4.0f, 15.5f, 9.0f, 4.0f, 1.25f);
            break;
        case Icon::span: // a double arrow between two bar lines (a length)
            line (st, 3.5f, 6.0f, 3.5f, 18.0f);
            line (st, 20.5f, 6.0f, 20.5f, 18.0f);
            line (st, 6.5f, 12.0f, 17.5f, 12.0f);
            polyline (st, { { 9.0f, 9.5f }, { 6.5f, 12.0f }, { 9.0f, 14.5f } });
            polyline (st, { { 15.0f, 9.5f }, { 17.5f, 12.0f }, { 15.0f, 14.5f } });
            break;
        case Icon::blend: // two takes (notes) merging into one line (overdub)
        {
            fi.addRoundedRectangle (3.0f, 4.5f, 5.5f, 3.5f, 1.0f);
            fi.addRoundedRectangle (3.0f, 16.0f, 5.5f, 3.5f, 1.0f);
            juce::Path m;
            m.startNewSubPath (8.5f, 6.25f);
            m.quadraticTo (12.5f, 6.25f, 13.5f, 12.0f);
            m.startNewSubPath (8.5f, 17.75f);
            m.quadraticTo (12.5f, 17.75f, 13.5f, 12.0f);
            st.addPath (m);
            line (st, 13.5f, 12.0f, 20.5f, 12.0f);
            polyline (st, { { 17.5f, 9.0f }, { 20.5f, 12.0f }, { 17.5f, 15.0f } });
            break;
        }
        case Icon::filter: // a funnel
        {
            juce::Path f;
            polyline (f, { { 4.0f, 5.0f }, { 20.0f, 5.0f }, { 14.0f, 12.5f }, { 14.0f, 19.0f }, { 10.0f, 17.0f }, { 10.0f, 12.5f } }, true);
            st.addPath (f.createPathWithRoundedCorners (1.25f));
            break;
        }
        case Icon::tapTempo: // a fingertip tapping a pad, with the tap's two impact marks
            fi.addRoundedRectangle (4.0f, 16.0f, 16.0f, 4.0f, 1.5f);
            st.addRoundedRectangle (9.5f, 2.5f, 5.0f, 11.0f, 2.5f);
            line (st, 10.5f, 9.5f, 13.5f, 9.5f);
            line (st, 4.5f, 10.5f, 7.0f, 13.0f);
            line (st, 19.5f, 10.5f, 17.0f, 13.0f);
            break;
        case Icon::loopRecord: // a loop arrow around a record dot
        {
            constexpr float r = 8.0f;
            juce::Path a;
            a.addCentredArc (12.0f, 12.0f, r, r, 0.0f, pi * 0.25f, pi * 1.85f, true);
            st.addPath (a);
            const auto to = pi * 1.85f;
            const juce::Point<float> end (12.0f + r * std::sin (to), 12.0f - r * std::cos (to));
            const juce::Point<float> along (std::cos (to), std::sin (to)), out (std::sin (to), -std::cos (to));
            juce::Path h;
            h.addTriangle (end + along * 3.8f, end + out * 3.3f - along * 0.6f, end - out * 3.3f - along * 0.6f);
            fi.addPath (h);
            fi.addEllipse (8.5f, 8.5f, 7.0f, 7.0f);
            break;
        }
        case Icon::stepEdit: // three steps typed one after another (the last one hollow: the next), an arrow on to it
            fi.addRoundedRectangle (2.5f, 14.0f, 5.0f, 5.0f, 1.0f);
            fi.addRoundedRectangle (9.5f, 14.0f, 5.0f, 5.0f, 1.0f);
            st.addRoundedRectangle (16.5f, 14.0f, 5.0f, 5.0f, 1.0f);
            line (st, 5.0f, 9.0f, 17.5f, 9.0f);
            polyline (st, { { 15.0f, 6.0f }, { 18.5f, 9.0f }, { 15.0f, 12.0f } });
            break;
        case Icon::punch: // a record dot between two brackets (in and out)
            polyline (st, { { 7.0f, 4.5f }, { 4.0f, 4.5f }, { 4.0f, 19.5f }, { 7.0f, 19.5f } });
            polyline (st, { { 17.0f, 4.5f }, { 20.0f, 4.5f }, { 20.0f, 19.5f }, { 17.0f, 19.5f } });
            fi.addEllipse (8.0f, 8.0f, 8.0f, 8.0f);
            break;
    }

    return s;
}
} // namespace

const Shape& get (Icon icon)
{
    static std::map<Icon, Shape> cache;
    auto it = cache.find (icon);
    if (it == cache.end())
        it = cache.emplace (icon, make (icon)).first;
    return it->second;
}

float strokeWidth (float size)
{
    // a fine line that thickens only a little with the size: 1.25 px at 14 px, 1.4 px at 20 px, 1.6 px from
    // 30 px (logical pixels; HiDPI screens draw it with proportionally more device pixels)
    return juce::jlimit (1.2f, 1.6f, 1.0f + size * 0.019f);
}

juce::Typeface::Ptr googleTypeface()
{
    static juce::Typeface::Ptr cached = []() -> juce::Typeface::Ptr {
        const auto exeDir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
        const juce::File candidates[] = {
            exeDir.getChildFile ("../Resources/MaterialSymbolsOutlined.ttf"),
            exeDir.getChildFile ("MaterialSymbolsOutlined.ttf"),
            juce::File::getCurrentWorkingDirectory().getChildFile ("resources/vibez_mixx/MaterialSymbolsOutlined.ttf")
        };
        for (const auto& f : candidates)
        {
            if (f.existsAsFile())
            {
                juce::MemoryBlock data;
                if (f.loadFileAsData (data) && data.getSize() > 1024)
                    if (auto tf = juce::Typeface::createSystemTypefaceFor (data.getData(), data.getSize()))
                        return tf;
            }
        }
        return {};
    }();
    return cached;
}

namespace
{
juce::juce_wchar codepointFor (Icon icon)
{
    switch (icon)
    {
        case Icon::none:        return 0;
        case Icon::play:        return 0xe037; // play_arrow
        case Icon::pause:       return 0xe034; // pause
        case Icon::stop:        return 0xe047; // stop
        case Icon::record:      return 0xe061; // fiber_manual_record
        case Icon::chevronDown: return 0xe313; // keyboard_arrow_down
        case Icon::more:        return 0xe5d3; // more_horiz
        case Icon::plus:        return 0xe145; // add
        case Icon::check:       return 0xe668; // check
        case Icon::close:       return 0xe5cd; // close
        case Icon::minimise:    return 0xe15b; // remove
        case Icon::maximise:    return 0xe3c6; // crop_square
        case Icon::pattern:     return 0xe9b0; // grid_view
        case Icon::song:        return 0xe03d; // queue_music
        case Icon::metronome:   return 0xe425; // timer
        case Icon::newFile:     return 0xe89c; // note_add
        case Icon::open:        return 0xe2c8; // folder_open
        case Icon::save:        return 0xe161; // save
        case Icon::exportAudio: return 0xe6b8; // ios_share
        case Icon::settings:    return 0xe8b8; // settings
        case Icon::help:        return 0xe8fd; // help
        case Icon::undo:        return 0xe166; // undo
        case Icon::redo:        return 0xe15a; // redo
        case Icon::channelRack: return 0xe8e9; // view_agenda
        case Icon::pianoRoll:   return 0xe521; // piano
        case Icon::playlist:    return 0xeb85; // view_timeline
        case Icon::mixer:       return 0xe429; // tune
        case Icon::browser:     return 0xe2c7; // folder
        case Icon::folder:      return 0xe2c7; // folder
        case Icon::file:        return 0xe873; // description
        case Icon::audioFile:   return 0xeb82; // audio_file
        case Icon::plugin:      return 0xe87b; // extension
        case Icon::preset:      return 0xe98b; // bookmarks
        case Icon::project:     return 0xe030; // library_music
        case Icon::draw:        return 0xf097; // edit
        case Icon::erase:       return 0xe6d0; // ink_eraser
        case Icon::select:      return 0xf74d; // select
        case Icon::rangeSelect: return 0xe162; // select_all
        case Icon::slice:       return 0xe14e; // content_cut
        case Icon::mute:        return 0xe04f; // volume_off
        case Icon::link:        return 0xe250; // link
        case Icon::magnet:      return 0xe41c; // straighten
        case Icon::scissors:    return 0xe14e; // content_cut
        case Icon::detach:      return 0xe89e; // open_in_new
        case Icon::dock:        return 0xf7e6; // dock_to_bottom
        case Icon::restore:     return 0xe8b3; // restore
        case Icon::keyboard:    return 0xe312; // keyboard
        case Icon::automate:    return 0xe922; // timeline
        case Icon::rightClick:  return 0xe323; // mouse
        case Icon::tap:         return 0xe913; // touch_app
        case Icon::brush:       return 0xe3ae; // brush
        case Icon::knife:       return 0xe14e; // content_cut
        case Icon::zoom:        return 0xe8ff; // zoom_in
        case Icon::listen:      return 0xe023; // hearing
        case Icon::slip:        return 0xe8d4; // swap_horiz
        case Icon::ghost:       return 0xe8f4; // visibility
        case Icon::panelMenu:   return 0xe5d2; // menu
        case Icon::pluginPicker:return 0xe1bd; // widgets
        case Icon::mic:         return 0xe31d; // mic
        case Icon::countIn:     return 0xea5b; // hourglass_top
        case Icon::waitInput:   return 0xea0b; // bolt
        case Icon::mouseLeft:   return 0xe323; // mouse
        case Icon::mouseMiddle: return 0xe323; // mouse
        case Icon::mouseWheel:  return 0xe323; // mouse
        case Icon::tuningFork:  return 0xe405; // music_note
        case Icon::drumBrush:   return 0xe3ae; // brush
        case Icon::graph:       return 0xe26b; // bar_chart
        case Icon::follow:      return 0xe5dd; // double_arrow (continuous scrolling / follow playhead)
        case Icon::loop:        return 0xe040; // repeat
        case Icon::dice:        return 0xeb40; // casino
        case Icon::stretch:     return 0xf1ce; // open_in_full
        case Icon::scaleSnap:   return 0xe3ec; // grid_on
        case Icon::tweak:       return 0xe9e4; // speed
        case Icon::slide:       return 0xe8e5; // trending_up
        case Icon::chord:       return 0xe53b; // layers
        case Icon::span:        return 0xe915; // compare_arrows
        case Icon::blend:       return 0xeb98; // merge
        case Icon::filter:      return 0xef4f; // filter_alt
        case Icon::tapTempo:    return 0xebb9; // pan_tool_alt
        case Icon::loopRecord:  return 0xe863; // loop
        case Icon::stepEdit:    return 0xe242; // format_list_numbered
        case Icon::punch:       return 0xe3be; // crop
        case Icon::note:        return 0xe405; // music_note
        case Icon::autoBpm:     return 0xe65f; // auto_awesome (sparkles)
    }
    return 0;
}
} // namespace

void drawGoogle (juce::Graphics& g, juce::juce_wchar codepoint, juce::Rectangle<float> area, juce::Colour colour)
{
    if (codepoint == 0 || area.isEmpty())
        return;
    auto tf = googleTypeface();
    if (tf == nullptr)
        return;
    const auto size = juce::jmax (8.0f, juce::jmin (area.getWidth(), area.getHeight()) * 1.06f);
    juce::Font f (juce::FontOptions (tf).withHeight (size));
    g.setFont (f);
    g.setColour (colour);
    g.drawText (juce::String::charToString (codepoint), area, juce::Justification::centred, false);
}

void draw (juce::Graphics& g, Icon icon, juce::Rectangle<float> area, juce::Colour colour)
{
    if (icon == Icon::none || area.isEmpty())
        return;

    if (const auto cp = codepointFor (icon); cp != 0 && googleTypeface() != nullptr)
    {
        drawGoogle (g, cp, area, colour);
        return;
    }

    // Fallback vector paths when MaterialSymbolsOutlined.ttf is unavailable (e.g. headless unit tests)
    const auto size = std::floor (juce::jmin (area.getWidth(), area.getHeight()));
    const auto box = juce::Rectangle<float> (std::round (area.getCentreX() - size * 0.5f), std::round (area.getCentreY() - size * 0.5f), size, size);
    const auto scale = size / 24.0f;
    const auto transform = juce::AffineTransform::scale (scale).translated (box.getX(), box.getY());
    const auto& shape = get (icon);

    g.setColour (colour);

    if (! shape.fill.isEmpty())
        g.fillPath (shape.fill, transform);

    if (! shape.stroke.isEmpty())
        g.strokePath (shape.stroke, juce::PathStrokeType (strokeWidth (size), juce::PathStrokeType::curved, juce::PathStrokeType::rounded), transform);
}
} // namespace icons

IconButton::IconButton (const juce::String& name, Icon i, const juce::String& t)
    : juce::Button (name), icon (i), text (t), onColour (theme::colour::accent), iconOnColour (theme::colour::onAccent)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void IconButton::setIconSizing (float fraction, float maxPx)
{
    if (fraction != iconFraction || maxPx != iconMax)
    {
        iconFraction = fraction;
        iconMax = maxPx;
        repaint();
    }
}

void IconButton::setIcon (Icon newIcon)
{
    if (icon != newIcon)
    {
        icon = newIcon;
        repaint();
    }
}

void IconButton::setText (const juce::String& newText)
{
    if (text != newText)
    {
        text = newText;
        repaint();
    }
}

void IconButton::setPrimary (bool b) { primary = b; repaint(); }
void IconButton::setOnColour (juce::Colour c) { onColour = c; repaint(); }
void IconButton::setIconColourWhenOn (juce::Colour c) { iconOnColour = c; repaint(); }
void IconButton::setFlat (bool b) { flat = b; repaint(); }
void IconButton::setIconColour (juce::Colour c) { iconColour = c; repaint(); }

void IconButton::setCorners (bool left, bool right)
{
    roundLeft = left;
    roundRight = right;
    repaint();
}

void IconButton::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() && onRightClick != nullptr)
        return; // handled on mouse up, without pressing the button

    juce::Button::mouseDown (e);
}

void IconButton::mouseUp (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() && onRightClick != nullptr)
    {
        if (getLocalBounds().contains (e.getPosition()))
            onRightClick();
        return;
    }

    juce::Button::mouseUp (e);
}

void IconButton::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (onDoubleClick != nullptr && ! e.mods.isPopupMenu())
        onDoubleClick();
}

int IconButton::getIdealWidth (int height) const
{
    const auto iconSize = icon == Icon::none ? 0 : juce::roundToInt (height * 0.55f);
    const auto textWidth = text.isEmpty() ? 0
                                          : juce::roundToInt (juce::GlyphArrangement::getStringWidth (juce::Font (theme::font (theme::type::body)), text));
    const auto gap = iconSize > 0 && textWidth > 0 ? 6 : 0;
    return juce::jmax (height, iconSize + gap + textWidth + (textWidth > 0 ? 20 : 0));
}

void IconButton::buttonStateChanged()
{
    juce::Button::buttonStateChanged();

    const auto target = isOver() || isDown() ? 1.0f : 0.0f;

    if (! ui::motion::enabled()) // Settings › General › Animations off: no fade, no timer
    {
        stopTimer();
        hover = target;
        return;
    }

    if (target != hover && ! isTimerRunning())
        startTimerHz (60);
}

void IconButton::timerCallback()
{
    const auto target = isOver() || isDown() ? 1.0f : 0.0f;
    const auto step = target > hover ? 0.34f : 0.18f; // in quickly, out a little slower
    hover = target > hover ? juce::jmin (target, hover + step) : juce::jmax (target, hover - step);

    if (hover == target)
        stopTimer();

    repaint();
}

namespace
{
std::optional<juce::Colour> mixxPlateForIcon (Icon ic)
{
    using namespace theme::colour;
    switch (ic)
    {
        // vibez aqua plates
        case Icon::play:
        case Icon::pause:
        case Icon::plus:
        case Icon::draw:
        case Icon::brush:
        case Icon::drumBrush:
        case Icon::select:
        case Icon::scissors:
        case Icon::playlist:
        case Icon::mixer:
        case Icon::check:
        case Icon::follow:
        case Icon::autoBpm:
        case Icon::scaleSnap:
        case Icon::open:
        case Icon::newFile:
        case Icon::keyboard:
        case Icon::mic:
        case Icon::browser:
        case Icon::folder:
        case Icon::file:
        case Icon::audioFile:
        case Icon::project:
        case Icon::link:
        case Icon::magnet:
        case Icon::zoom:
        case Icon::stop:
        case Icon::metronome:
        case Icon::listen:
        case Icon::chord:
        case Icon::tuningFork:
            return vibezAqua;

        // mixx purple plates
        case Icon::record:
        case Icon::loopRecord:
        case Icon::punch:
        case Icon::erase:
        case Icon::mute:
        case Icon::knife:
        case Icon::slice:
        case Icon::save:
        case Icon::undo:
        case Icon::redo:
        case Icon::rangeSelect:
        case Icon::loop:
        case Icon::pattern:
        case Icon::song:
        case Icon::plugin:
        case Icon::pluginPicker:
        case Icon::channelRack:
        case Icon::pianoRoll:
        case Icon::automate:
        case Icon::dice:
        case Icon::blend:
        case Icon::stepEdit:
        case Icon::graph:
        case Icon::exportAudio:
        case Icon::tap:
        case Icon::tapTempo:
        case Icon::settings:
        case Icon::tweak:
        case Icon::stretch:
        case Icon::slide:
        case Icon::span:
        case Icon::filter:
        case Icon::countIn:
        case Icon::waitInput:
        case Icon::slip:
        case Icon::help:
            return mixxPurple;

        default:
            return std::nullopt;
    }
}

juce::Colour mixxIconColourFor (Icon ic, bool lightPlate)
{
    if (lightPlate)
    {
        // Deep saturated colored icons that pop crisply on vibez aqua plates
        switch (ic)
        {
            case Icon::play:
            case Icon::pause:
            case Icon::plus:
            case Icon::draw:
            case Icon::brush:
            case Icon::drumBrush:
            case Icon::check:
            case Icon::follow:
            case Icon::autoBpm:
            case Icon::scaleSnap:
                return juce::Colour (0xff005c38); // deep emerald

            case Icon::stop:
            case Icon::metronome:
            case Icon::listen:
            case Icon::chord:
            case Icon::tuningFork:
                return juce::Colour (0xff8a3b00); // deep amber

            case Icon::open:
            case Icon::newFile:
            case Icon::keyboard:
            case Icon::mic:
            case Icon::browser:
            case Icon::folder:
            case Icon::file:
            case Icon::audioFile:
            case Icon::project:
            case Icon::link:
            case Icon::magnet:
            case Icon::zoom:
                return juce::Colour (0xff0a3d91); // deep cobalt

            default:
                return juce::Colour (0xff4b00b8); // deep royal purple
        }
    }

    // Bright luminous colored icons that pop crisply on mixx purple plates
    switch (ic)
    {
        case Icon::record:
        case Icon::loopRecord:
        case Icon::punch:
        case Icon::erase:
        case Icon::mute:
        case Icon::knife:
        case Icon::slice:
            return juce::Colour (0xffff85a8); // bright coral pink

        case Icon::exportAudio:
        case Icon::tap:
        case Icon::tapTempo:
        case Icon::settings:
        case Icon::tweak:
        case Icon::stretch:
        case Icon::slide:
        case Icon::span:
        case Icon::filter:
        case Icon::countIn:
        case Icon::waitInput:
        case Icon::slip:
        case Icon::help:
            return juce::Colour (0xffffeb75); // bright warm gold

        default:
            return juce::Colour (0xff7afff4); // bright vibez aqua
    }
}
} // namespace

void IconButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    using namespace theme;
    const auto bounds = getLocalBounds().toFloat().reduced (1.0f);
    const auto on = getToggleState();
    const auto enabled = isEnabled();
    const auto h = isTimerRunning() ? hover : (highlighted ? 1.0f : 0.0f);

    const auto activeCol = (icon == Icon::record || icon == Icon::loopRecord || icon == Icon::punch)
                               ? juce::Colour (0xffe5383b)
                               : (onColour.isTransparent() ? colour::accent : onColour);
    juce::Colour bg;
    if (on || primary)
        bg = down ? activeCol.darker (0.14f) : activeCol.interpolatedWith (activeCol.brighter (0.10f), h);
    else if (down)
        bg = colour::bg6;
    else
        bg = flat ? colour::bg4.withAlpha (0.55f + 0.45f * h) : colour::bg4.interpolatedWith (colour::bg5, h);

    if (! enabled)
        bg = bg.withMultipliedAlpha (0.45f);

    juce::Path p;
    p.addRoundedRectangle (bounds.getX(), bounds.getY(), bounds.getWidth(), bounds.getHeight(), radius::md, radius::md,
                           roundLeft, roundRight, roundLeft, roundRight);
    if (! bg.isTransparent())
    {
        g.setColour (bg);
        g.fillPath (p);
    }
    g.setColour ((on || primary) ? activeCol.darker (0.20f).withAlpha (0.45f)
                                 : colour::border.withAlpha (highlighted ? 0.85f : 0.45f));
    g.strokePath (p, juce::PathStrokeType (1.0f));

    auto defaultOffFg = [&] () -> juce::Colour {
        if (! iconColour.isTransparent())
            return iconColour.interpolatedWith (iconColour.brighter (0.2f), h);
        if (icon == Icon::play || icon == Icon::pause || icon == Icon::autoBpm)
            return colour::accent.interpolatedWith (colour::accent.brighter (0.18f), h);
        if (icon == Icon::record || icon == Icon::loopRecord || icon == Icon::punch)
            return juce::Colour (0xffe5383b).interpolatedWith (juce::Colour (0xffff5c5f), h);
        return colour::textSecondary.interpolatedWith (colour::textPrimary, 0.45f + 0.55f * h);
    };

    auto fg = (on || primary) ? (activeCol.getPerceivedBrightness() > 0.62f ? juce::Colour (0xff0d1117) : juce::Colours::white)
                              : defaultOffFg();
    if (! enabled)
        fg = colour::textDisabled;

    auto area = getLocalBounds().toFloat();
    const bool isTransport = icon == Icon::play || icon == Icon::pause || icon == Icon::stop || icon == Icon::record;
    const auto frac = text.isEmpty() ? (isTransport ? 0.80f : juce::jmax (iconFraction, 0.72f)) : 0.66f;
    const auto maxSz = text.isEmpty() ? (isTransport ? 24.0f : juce::jmax (iconMax, 21.0f)) : 19.0f;
    const auto iconSize = juce::jmin (juce::jmin (area.getHeight(), area.getWidth()) * frac, maxSz);

    if (text.isEmpty())
    {
        icons::draw (g, icon, area.withSizeKeepingCentre (iconSize, iconSize), fg);
        return;
    }

    const auto font = juce::Font (theme::font (type::body, true));
    const auto textWidth = juce::GlyphArrangement::getStringWidth (font, text);
    const auto gap = icon == Icon::none ? 0.0f : 6.0f;
    const auto contentWidth = juce::jmin (area.getWidth() - 12.0f, (icon == Icon::none ? 0.0f : iconSize) + gap + textWidth);
    auto content = area.withSizeKeepingCentre (contentWidth, area.getHeight());

    if (icon != Icon::none)
        icons::draw (g, icon, content.removeFromLeft (iconSize).withSizeKeepingCentre (iconSize, iconSize), fg);

    content.removeFromLeft (gap);
    g.setColour (fg);
    g.setFont (font);
    g.drawFittedText (text, content.toNearestInt(), juce::Justification::centredLeft, 1, 0.85f);
}
} // namespace mixx
