#pragma once

#include <initializer_list>

#include <juce_core/juce_core.h>

// Core translation entry points used across platform, engine, and UI layers.
// Language tables and locale management live in ui/I18n.h / ui/I18n.cpp;
// headless builds link engine/EngineI18nStub.cpp to satisfy these symbols.

// Marks a literal for translation without translating it (for tables translated later with tr()).
#define TR_NOOP(text) text

namespace mixx
{
// Translates an English UI string (UTF-8) into the current language.
juce::String tr (const char* englishUtf8);
juce::String tr (const juce::String& english);

// Same, then replaces {0}, {1}... with `args` (the translation may reorder them).
juce::String tr (const char* englishUtf8, std::initializer_list<juce::String> args);

// A short word that needs its own translation in one place: the key is "@context: text"
// (e.g. trc ("@plugin status: OK")); without a translation the text after ": " is shown.
juce::String trc (const char* contextAndEnglishUtf8);
} // namespace mixx
