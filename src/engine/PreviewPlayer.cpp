#include "engine/PreviewPlayer.h"

#include <algorithm>

#include "core/PreviewTempo.h"
#include "engine/Transport.h"

namespace mixx
{
PreviewPlayer::PreviewPlayer()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    kernel.setQuality (flrs::liveQuality);
}

void PreviewPlayer::play (std::shared_ptr<const SampleData> sample, bool loop, float newGain, bool forEditor)
{
    std::shared_ptr<const SampleData> old;
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        old = std::move (retired); // whatever the audio thread released is freed here, on the UI thread
        pending = std::move (sample);
        pendingLoop = loop;
        pendingGain = newGain;
        pendingBrowser = false;
        pendingOnBeat = false;
        pendingEditor = forEditor;
        hasPending = true;
    }
}

void PreviewPlayer::playBrowser (std::shared_ptr<const SampleData> sample, float newGain, bool onBeat)
{
    std::shared_ptr<const SampleData> old;
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        old = std::move (retired);
        pending = std::move (sample);
        pendingLoop = false;
        pendingGain = newGain;
        pendingBrowser = true;
        pendingOnBeat = onBeat;
        pendingEditor = false;
        hasPending = true;
    }
}

void PreviewPlayer::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    buffer.clear();
    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0 || buffer.getNumChannels() < 2)
        return;

    auto startDeclick = [this] (float l, float r) noexcept {
        if (std::abs (l) > 1.0e-5f || std::abs (r) > 1.0e-5f)
        {
            // Sum with any in-flight fade so rapid clicks never step-jump
            const float curEnv = fadeRemaining > 0 ? (float) fadeRemaining / (float) std::max (1, fadeTotal) : 0.0f;
            fadeL = l + fadeL * curEnv;
            fadeR = r + fadeR * curEnv;
            fadeTotal = std::max (1, (int) std::lround (deviceRate * 0.008)); // 8 ms smooth release
            fadeRemaining = fadeTotal;
        }
    };

    {
        const juce::SpinLock::ScopedTryLockType sl (lock);

        if (sl.isLocked() && hasPending)
        {
            startDeclick (lastOutL, lastOutR);
            std::swap (current, pending); // the previous one goes to `pending` and then to `retired`
            retired = std::move (pending);
            hasPending = false;
            looping = pendingLoop;
            gain = pendingGain;
            browser = pendingBrowser;
            editor = pendingEditor;
            waitingForBeat = pendingOnBeat;
            position = 0.0;
            attackFadePos = 0;
            attackFadeSamples = 0;
            if (current != nullptr && current->frames() >= 2)
            {
                // If the sample starts at a non-zero DC offset (common on trimmed/clipped 808s),
                // apply a tiny 0.5 ms de-click fade-in without softening punchy transients.
                const float s0 = std::max (std::abs (current->leftData()[0]), std::abs (current->rightData()[0]));
                if (s0 > 0.015f)
                    attackFadeSamples = std::max (1, (int) std::lround (deviceRate * 0.0005));
            }
        }
    }

    auto* outL = buffer.getWritePointer (0);
    auto* outR = buffer.getWritePointer (1);

    auto applyDeclickTail = [&] (int from, int count) noexcept {
        if (fadeRemaining <= 0)
            return;
        const float invTotal = 1.0f / (float) std::max (1, fadeTotal);
        for (int i = from; i < count && fadeRemaining > 0; ++i)
        {
            const float env = (float) fadeRemaining * invTotal;
            outL[i] += fadeL * env;
            outR[i] += fadeR * env;
            --fadeRemaining;
        }
    };

    // "Preview in time" (round 190aq): while the transport plays, the sample starts where the next beat is heard —
    // inside this block, or it keeps waiting; a stopped transport (or none) starts it at once
    int startAt = 0;
    if (waitingForBeat)
    {
        const auto* t = transport;
        if (t == nullptr || current == nullptr || ! t->playing.load (std::memory_order_relaxed))
            waitingForBeat = false;
        else
        {
            const auto wait = previewtempo::samplesToNextBeat (t->positionTicks.load (std::memory_order_relaxed), t->ticksPerSample(),
                                                               syncLatency.load (std::memory_order_relaxed));
            if (wait >= (double) numSamples)
            {
                applyDeclickTail (0, numSamples);
                lastOutL = outL[numSamples - 1];
                lastOutR = outR[numSamples - 1];
                playPosition.store (0.0, std::memory_order_relaxed); // (about to play: the Browser shows it as playing)
                return;
            }
            startAt = juce::jlimit (0, numSamples - 1, (int) std::lround (wait));
            waitingForBeat = false;
            beatStartCount.fetch_add (1, std::memory_order_relaxed);
        }
    }

    if (current == nullptr || current->frames() < 2)
    {
        applyDeclickTail (0, numSamples);
        lastOutL = outL[numSamples - 1];
        lastOutR = outR[numSamples - 1];
        playPosition.store (-1.0, std::memory_order_relaxed);
        return;
    }

    const auto* l = current->leftData();
    const auto* r = current->rightData();
    const auto last = (double) (current->frames() - 1);
    const auto rate = current->sampleRate / deviceRate;
    const auto level = gain * (browser ? volume.load (std::memory_order_relaxed) : editor ? editorVolume.load (std::memory_order_relaxed) : 1.0f);

    // mixx's sampler interpolation (24-point sinc, round 160) instead of the linear read it had: a 44.1 kHz file on a
    // 48 kHz device lost 1.5 dB at 10 kHz and had an image at −21 dBc (13.9 kHz) in the Browser and editor previews
    kernel.setSpeed (rate);
    const auto half = (std::int64_t) kernel.halfWidth;
    const auto lastFrame = (std::int64_t) last;
    int i = startAt;
    for (; i < numSamples && position < last; ++i)
    {
        const auto whole = flrs::wholeFrames (position);
        const auto frac = position - (double) whole;
        float yl = 0.0f, yr = 0.0f;
        if (rate == 1.0 && frac == 0.0)
        {
            yl = l[whole];
            yr = r[whole];
        }
        else if (whole - half + 1 >= 0 && whole + half <= lastFrame && ! looping)
            flrs::interpolate (kernel, l + (whole - half + 1), r + (whole - half + 1), frac, yl, yr);
        else
        {
            for (std::int64_t t = 0; t < 2 * half; ++t)
            {
                auto q = whole - half + 1 + t;
                if (looping && lastFrame > 0)
                {
                    q = ((q % lastFrame) + lastFrame) % lastFrame;
                    tapL[(std::size_t) t] = l[q];
                    tapR[(std::size_t) t] = r[q];
                }
                else if (q < 0 || q > lastFrame)
                {
                    tapL[(std::size_t) t] = 0.0f;
                    tapR[(std::size_t) t] = 0.0f;
                }
                else
                {
                    tapL[(std::size_t) t] = l[q];
                    tapR[(std::size_t) t] = r[q];
                }
            }
            flrs::interpolate (kernel, tapL.data(), tapR.data(), frac, yl, yr);
        }
        float att = 1.0f;
        if (attackFadePos < attackFadeSamples)
            att = (float) (++attackFadePos) / (float) attackFadeSamples;
        outL[i] = level * att * yl;
        outR[i] = level * att * yr;
        position += rate;

        if (looping && position >= last)
            position -= last;
    }

    // If a non-looping sample ended mid-block on a non-zero value, fade its final sample smoothly to zero
    if (! looping && position >= last && i > startAt && i < numSamples)
    {
        startDeclick (outL[i - 1], outR[i - 1]);
        applyDeclickTail (i, numSamples);
    }
    else
    {
        applyDeclickTail (0, numSamples);
    }

    lastOutL = outL[numSamples - 1];
    lastOutR = outR[numSamples - 1];
    playPosition.store (position < last ? position : -1.0, std::memory_order_relaxed);
}
} // namespace mixx
