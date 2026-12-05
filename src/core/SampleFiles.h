#pragma once

#include <array>
#include <cctype>
#include <string_view>

namespace mixx
{
// The audio files mixx loads as samples, by extension: wav, aif(f), flac, ogg, mp3, mixx's WavPack (.wv, mixx's own
// sample packs) and mixx's speech files (.speech: spoken by mixx's speech synthesizer, core/Speech.h, like mixx's sample
// loader speaks them; round 168b). Every drop target (Channel Rack, Playlist, Newtone...) and the Browser ask this through
// SampleLibrary::isSampleFile, so they all take what the Browser lists (round 165q: the Channel Rack ignored the .wv
// pack samples dropped from the Browser).
inline constexpr std::array<std::string_view, 13> sampleFileExtensions { "wav", "aif", "aiff", "aifc", "flac", "ogg", "mp3", "m4a", "aac", "caf", "opus", "wv", "speech" };

// `extension` with or without its leading dot, in any case ("WAV", ".wv").
inline bool isSampleExtension (std::string_view extension)
{
    if (! extension.empty() && extension.front() == '.')
        extension.remove_prefix (1);

    for (const auto known : sampleFileExtensions)
    {
        if (known.size() != extension.size())
            continue;
        bool same = true;
        for (std::size_t i = 0; i < known.size() && same; ++i)
            same = std::tolower ((unsigned char) extension[i]) == known[i];
        if (same)
            return true;
    }
    return false;
}
} // namespace mixx
