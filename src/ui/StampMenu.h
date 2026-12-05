#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/NoteTools.h"
#include "core/Song.h"
#include "ui/I18n.h"

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace mixx::stamp
{
enum class Kind
{
    none,
    autoChordTopDown,
    autoChordBottomUp,
    intervals,
    fillSteps,
    flam,
    roll,
    slideUp
};

struct Spec
{
    Kind kind = Kind::none;
    juce::String name;
    std::vector<int> intervals; // semitone offsets for chords/scales
    int param = 0;              // fillSteps: N steps; flam: 0=fast,1=med,2=slow; roll: 0..5
    bool dynamic = false;       // roll crescendo
};

inline bool isActive (const Spec& s) noexcept
{
    return s.kind != Kind::none;
}

inline Spec makeNone()
{
    return { Kind::none, "(none)", {}, 0, false };
}

inline std::vector<Note> buildNotes (const Spec& spec, int channel, int rootKey, std::int64_t start,
                                     std::int64_t defaultLen, bool slideToggle, int scaleRoot, int scaleIndex)
{
    std::vector<Note> out;
    auto pushNote = [&] (int k, std::int64_t st, std::int64_t len, float vel, bool sl) {
        if (k < 0 || k > 127)
            return;
        Note n;
        n.channel = juce::jmax (0, channel);
        n.key = k;
        n.start = juce::jmax<std::int64_t> (0, st);
        n.length = juce::jmax<std::int64_t> (1, len);
        n.velocity = juce::jlimit (0.05f, 1.0f, vel);
        n.slide = sl;
        out.push_back (n);
    };

    if (spec.kind == Kind::none)
    {
        pushNote (rootKey, start, defaultLen, 0.85f, slideToggle);
        return out;
    }

    if (spec.kind == Kind::intervals)
    {
        for (int off : spec.intervals)
            pushNote (rootKey + off, start, defaultLen, 0.85f, slideToggle);
        if (out.empty())
            pushNote (rootKey, start, defaultLen, 0.85f, slideToggle);
        return out;
    }

    if (spec.kind == Kind::autoChordBottomUp || spec.kind == Kind::autoChordTopDown)
    {
        // Build a diatonic triad from the active scale (or Major if none selected)
        std::vector<int> scaleNotes;
        const auto& scList = notetools::scales();
        const int si = (scaleIndex > 0 && scaleIndex < (int) scList.size()) ? scaleIndex : 1;
        const auto& sc = scList[(std::size_t) si];
        for (int oct = -1; oct <= 10; ++oct)
            for (int off : sc.intervals)
            {
                const int k = oct * 12 + (scaleRoot % 12) + off;
                if (k >= 0 && k <= 127)
                    scaleNotes.push_back (k);
            }
        std::sort (scaleNotes.begin(), scaleNotes.end());
        scaleNotes.erase (std::unique (scaleNotes.begin(), scaleNotes.end()), scaleNotes.end());

        int bestIdx = 0;
        int bestDist = 999;
        for (int i = 0; i < (int) scaleNotes.size(); ++i)
            if (const int d = std::abs (scaleNotes[(std::size_t) i] - rootKey); d < bestDist)
            {
                bestDist = d;
                bestIdx = i;
            }

        const int dir = spec.kind == Kind::autoChordTopDown ? -1 : 1;
        for (int step : { 0, 2, 4 })
        {
            const int idx = bestIdx + dir * step;
            if (idx >= 0 && idx < (int) scaleNotes.size())
                pushNote (scaleNotes[(std::size_t) idx], start, defaultLen, 0.85f, slideToggle);
        }
        if (out.empty())
            pushNote (rootKey, start, defaultLen, 0.85f, slideToggle);
        return out;
    }

    if (spec.kind == Kind::fillSteps)
    {
        const int nSteps = juce::jmax (1, spec.param);
        const std::int64_t stepT = ppq / 4;
        const std::int64_t barLen = ppq * 4;
        for (int s = 0; s * stepT < barLen; s += nSteps)
            pushNote (rootKey, start + (std::int64_t) s * stepT, stepT, 0.85f, false);
        return out;
    }

    if (spec.kind == Kind::flam)
    {
        const std::int64_t gap = spec.param == 0 ? (ppq / 32) : spec.param == 1 ? (ppq / 16) : (ppq / 8);
        pushNote (rootKey, start, juce::jmax<std::int64_t> (1, gap), 0.55f, false);
        pushNote (rootKey, start + gap, juce::jmax<std::int64_t> (ppq / 8, defaultLen - gap), 0.90f, slideToggle);
        return out;
    }

    if (spec.kind == Kind::roll)
    {
        const int count = spec.param == 0 ? 8 : spec.param == 1 ? 4 : 2; // fast=32nd, med=16th, slow=8th
        const std::int64_t span = ppq;
        const std::int64_t sub = juce::jmax<std::int64_t> (1, span / count);
        for (int i = 0; i < count; ++i)
        {
            const float vel = spec.dynamic ? (0.42f + 0.53f * ((float) i / (float) juce::jmax (1, count - 1))) : 0.85f;
            pushNote (rootKey, start + (std::int64_t) i * sub, sub, vel, false);
        }
        return out;
    }

    if (spec.kind == Kind::slideUp)
    {
        pushNote (rootKey, start, defaultLen, 0.85f, false);
        pushNote (juce::jmin (127, rootKey + 12), start + defaultLen / 2, juce::jmax<std::int64_t> (1, defaultLen / 2), 0.85f, true);
        return out;
    }

    pushNote (rootKey, start, defaultLen, 0.85f, slideToggle);
    return out;
}

inline juce::PopupMenu buildPopupMenu (const Spec& current, bool onlyOne,
                                       std::function<void()> onToggleOnlyOne,
                                       std::function<void (Spec)> onPick)
{
    juce::PopupMenu menu;
    auto same = [&] (const Spec& s) {
        return current.kind == s.kind && current.name == s.name;
    };
    auto add = [&] (juce::PopupMenu& m, Spec s, const juce::String& shortcut = {}) {
        const auto label = shortcut.isNotEmpty() ? (s.name + "\t" + shortcut) : s.name;
        m.addItem (label, true, same (s), [onPick, s] { if (onPick) onPick (s); });
    };

    menu.addItem (tr ("Only one"), true, onlyOne, [onToggleOnlyOne] { if (onToggleOnlyOne) onToggleOnlyOne(); });
    menu.addSeparator();
    add (menu, makeNone(), "Shift+N");
    add (menu, { Kind::autoChordTopDown, tr ("Automatic chord (top down)"), {}, 0, false });
    add (menu, { Kind::autoChordBottomUp, tr ("Automatic chord (bottom up)"), {}, 0, false });

    menu.addSectionHeader (tr ("Melodic - chords"));
    {
        juce::PopupMenu adv;
        const std::pair<const char*, std::vector<int>> advChords[] = {
            { "6th",               { 0, 4, 7, 9 } },
            { "6/9",               { 0, 4, 7, 9, 14 } },
            { "7th",               { 0, 4, 7, 10 } },
            { "7b5",               { 0, 4, 6, 10 } },
            { "7#5",               { 0, 4, 8, 10 } },
            { "9th",               { 0, 4, 7, 10, 14 } },
            { "Major 9th",         { 0, 4, 7, 11, 14 } },
            { "11th",              { 0, 4, 7, 10, 14, 17 } },
            { "13th",              { 0, 4, 7, 10, 14, 17, 21 } },
            { "Add 9",             { 0, 4, 7, 14 } },
            { "Diminished 7th",    { 0, 3, 6, 9 } },
            { "Half-Diminished 7", { 0, 3, 6, 10 } },
            { "Minor Major 7th",   { 0, 3, 7, 11 } },
            { "Minor 11th",        { 0, 3, 7, 10, 14, 17 } },
            { "Augmented 7th",     { 0, 4, 8, 10 } },
            { "Suspended 4 7th",   { 0, 5, 7, 10 } },
        };
        for (const auto& [nm, iv] : advChords)
            add (adv, { Kind::intervals, nm, iv, 0, false });
        menu.addSubMenu (tr ("Advanced"), adv);
    }

    const std::pair<const char*, std::vector<int>> chords[] = {
        { "Augmented",   { 0, 4, 8 } },
        { "Diminished",  { 0, 3, 6 } },
        { "Fifth",       { 0, 7 } },
        { "Fifth 9th",   { 0, 7, 14 } },
        { "Fifth Octave",{ 0, 7, 12 } },
        { "Major",       { 0, 4, 7 } },
        { "Major 7th",   { 0, 4, 7, 11 } },
        { "Minor",       { 0, 3, 7 } },
        { "Minor 7th",   { 0, 3, 7, 10 } },
        { "Minor 9th",   { 0, 3, 7, 10, 14 } },
        { "Octave",      { 0, 12 } },
        { "Suspended 2", { 0, 2, 7 } },
        { "Suspended 4", { 0, 5, 7 } },
    };
    for (const auto& [nm, iv] : chords)
        add (menu, { Kind::intervals, nm, iv, 0, false });

    menu.addSectionHeader (tr ("Melodic - scales"));
    const std::pair<const char*, std::vector<int>> scalesCol1[] = {
        { "Major (Ionian)",          { 0, 2, 4, 5, 7, 9, 11 } },
        { "Major Bebop",             { 0, 2, 4, 5, 7, 8, 9, 11 } },
        { "Major Bulgarian",         { 0, 2, 4, 6, 7, 9, 10 } },
        { "Major Hexatonic",         { 0, 2, 4, 5, 7, 9 } },
        { "Major Pentatonic",        { 0, 2, 4, 7, 9 } },
        { "Major Persian",           { 0, 1, 4, 5, 6, 8, 11 } },
        { "Major Polymode",          { 0, 2, 4, 5, 7, 8, 9, 10, 11 } },
        { "Minor Harmonic",          { 0, 2, 3, 5, 7, 8, 11 } },
        { "Minor Hungarian",         { 0, 2, 3, 6, 7, 8, 11 } },
        { "Minor Melodic",           { 0, 2, 3, 5, 7, 9, 11 } },
        { "Minor Natural (Aeolian)", { 0, 2, 3, 5, 7, 8, 10 } },
        { "Minor Neapolitan",        { 0, 1, 3, 5, 7, 8, 11 } },
        { "Minor Pentatonic",        { 0, 3, 5, 7, 10 } },
        { "Minor Polymode",          { 0, 2, 3, 5, 6, 7, 8, 10 } },
        { "Minor Romanian",          { 0, 2, 3, 6, 7, 9, 10 } },
        { "Other Arabic",            { 0, 1, 4, 5, 7, 8, 11 } },
        { "Other Bebop Dominant",    { 0, 2, 4, 5, 7, 9, 10, 11 } },
        { "Other Blues",             { 0, 3, 5, 6, 7, 10 } },
        { "Other Blues Nonatonic",   { 0, 2, 3, 4, 5, 7, 9, 10, 11 } },
        { "Other Diminished",        { 0, 2, 3, 5, 6, 8, 9, 11 } },
        { "Other Dorian",            { 0, 2, 3, 5, 7, 9, 10 } },
        { "Other Eastern",           { 0, 1, 4, 5, 7, 8, 10 } },
        { "Other Egyptian",          { 0, 2, 5, 7, 10 } },
        { "Other Enigmatic",         { 0, 1, 4, 6, 8, 10, 11 } },
    };
    for (const auto& [nm, iv] : scalesCol1)
        add (menu, { Kind::intervals, nm, iv, 0, false });

    menu.addColumnBreak();

    const std::pair<const char*, std::vector<int>> scalesCol2[] = {
        { "Other Hirajoshi",         { 0, 2, 3, 7, 8 } },
        { "Other Iwato",             { 0, 1, 5, 6, 10 } },
        { "Other Japanese Insen",    { 0, 1, 5, 7, 10 } },
        { "Other Locrian",           { 0, 1, 3, 5, 6, 8, 10 } },
        { "Other Locrian Super",     { 0, 1, 3, 4, 6, 8, 10 } },
        { "Other Lydian",            { 0, 2, 4, 6, 7, 9, 11 } },
        { "Other Mixolydian",        { 0, 2, 4, 5, 7, 9, 10 } },
        { "Other Neapolitan",        { 0, 1, 3, 5, 7, 9, 11 } },
        { "Other Phrygian",          { 0, 1, 3, 5, 7, 8, 10 } },
        { "Other Phrygian Dominant", { 0, 1, 4, 5, 7, 8, 10 } },
        { "Other Piongio",           { 0, 2, 5, 7, 9 } },
        { "Other Prometheus",        { 0, 2, 4, 6, 9, 10 } },
        { "Other Whole Tone",        { 0, 2, 4, 6, 8, 10 } },
    };
    for (const auto& [nm, iv] : scalesCol2)
        add (menu, { Kind::intervals, nm, iv, 0, false });

    menu.addSectionHeader (tr ("Percussions"));
    for (int st : { 1, 2, 3, 4, 8 })
        add (menu, { Kind::fillSteps, "Fill each " + juce::String (st) + " steps", {}, st, false });
    add (menu, { Kind::flam, "Flam fast", {}, 0, false });
    add (menu, { Kind::flam, "Flam med",  {}, 1, false });
    add (menu, { Kind::flam, "Flam slow", {}, 2, false });
    add (menu, { Kind::roll, "Roll fast dynamic",  {}, 0, true });
    add (menu, { Kind::roll, "Roll fast relative", {}, 0, false });
    add (menu, { Kind::roll, "Roll med dynamic",   {}, 1, true });
    add (menu, { Kind::roll, "Roll med relative",  {}, 1, false });
    add (menu, { Kind::roll, "Roll slow dynamic",  {}, 2, true });
    add (menu, { Kind::roll, "Roll slow relative", {}, 2, false });

    menu.addSectionHeader (tr ("Special"));
    add (menu, { Kind::slideUp, "Slide up", {}, 0, false });

    return menu;
}
} // namespace mixx::stamp
