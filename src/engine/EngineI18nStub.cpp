#include "platform/I18n.h"

namespace mixx
{
juce::String tr (const char* englishUtf8)
{
    return englishUtf8 != nullptr ? juce::String::fromUTF8 (englishUtf8) : juce::String();
}

juce::String tr (const juce::String& english)
{
    return english;
}

juce::String tr (const char* englishUtf8, std::initializer_list<juce::String> args)
{
    auto out = tr (englishUtf8);
    int i = 0;
    for (const auto& a : args)
    {
        out = out.replace ("{" + juce::String (i) + "}", a);
        ++i;
    }
    return out;
}

juce::String trc (const char* contextAndEnglishUtf8)
{
    const auto s = tr (contextAndEnglishUtf8);
    const auto sep = s.indexOf (": ");
    return sep >= 0 ? s.substring (sep + 2) : s;
}
} // namespace mixx
