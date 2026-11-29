// Aemon Rack: the stages it can hold, each one of our plugins running as code. AGPL-3.0-or-later.
#pragma once

#include <aemon_core/aemon_core.h>

namespace rack
{
    /** One of our plugins as a stage: the plugin itself, so it sounds and is set exactly as the plugin alone. */
    struct Module
    {
        std::unique_ptr<juce::AudioProcessor> proc;
        juce::AudioProcessorValueTreeState* apvts = nullptr;
        aemon::PluginState* presets = nullptr;
        bool canListen = false;      // it has a sidechain input
    };
    struct Kind { const char* id; const char* name; const char* does; };
    /** In the order they usually stand on a voice. */
    const std::vector<Kind>& kinds();
    const Kind* kindOf (const juce::String& id);
    Module make (const juce::String& id);

    /** A delay for a pair, of any length up to what it was prepared for. */
    class PairDelay
    {
    public:
        void prepare (int most) { int s = 16; while (s < most + 8) s <<= 1; for (auto& b : buf) b.assign ((size_t) s, 0.0f); mask = s - 1; w = 0; longest = most; }
        void clear() { for (auto& b : buf) std::fill (b.begin(), b.end(), 0.0f); }
        void put (const float* l, const float* r, int n) noexcept { for (int i = 0; i < n; ++i) { buf[0][(size_t) ((w + i) & mask)] = l[i]; buf[1][(size_t) ((w + i) & mask)] = r[i]; } w = (w + n) & mask; }
        /** The n samples put last, d samples earlier. */
        void get (float* l, float* r, int n, int d) const noexcept { const int s = w - n - juce::jlimit (0, longest, d); for (int i = 0; i < n; ++i) { l[i] = buf[0][(size_t) ((s + i) & mask)]; r[i] = buf[1][(size_t) ((s + i) & mask)]; } }
    private:
        std::array<std::vector<float>, 2> buf; int mask = 15, w = 0, longest = 0;
    };
}
