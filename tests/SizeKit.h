// The window keeps its size: shared by every plugin test. AGPL-3.0-or-later.
#pragma once
#include <memory>
#include <string>

namespace sizekit
{
/** Makes the window 150 %, closes it and opens it again in the same plugin (the mixer closed and opened), then saves the session and
    opens it in a new plugin (the project closed and opened). Each time the window must come back at 150 %. */
template <typename P> std::pair<bool, std::string> windowKeepsItsSize()
{
    P a; a.setRateAndBufferSizeDetails (48000, 512); a.prepareToPlay (48000, 512);
    int baseW = 0, baseH = 0, first = 0, made = 0, again = 0, loaded = 0, loadedH = 0, againH = 0;
    {
        std::unique_ptr<juce::AudioProcessorEditor> ed (a.createEditor());
        baseW = ed->getConstrainer()->getMaximumWidth() / 2; baseH = ed->getConstrainer()->getMaximumHeight() / 2; first = ed->getWidth();
        ed->setSize (baseW * 3 / 2, baseH * 3 / 2); made = ed->getWidth();
    }
    { std::unique_ptr<juce::AudioProcessorEditor> ed (a.createEditor()); again = ed->getWidth(); againH = ed->getHeight(); }
    juce::MemoryBlock mb; a.getStateInformation (mb);
    P b; b.setStateInformation (mb.getData(), (int) mb.getSize()); b.setRateAndBufferSizeDetails (48000, 512); b.prepareToPlay (48000, 512);
    { std::unique_ptr<juce::AudioProcessorEditor> ed (b.createEditor()); loaded = ed->getWidth(); loadedH = ed->getHeight(); }
    const int want = baseW * 3 / 2, wantH = baseH * 3 / 2;
    auto pc = [&] (int w) { return std::to_string ((int) std::lround (100.0 * w / std::max (1, baseW))) + " %"; };
    return { first == baseW && made == want && again == want && againH == wantH && loaded == want && loadedH == wantH,
             "first " + pc (first) + ", made " + pc (made) + ", opened again " + pc (again) + ", after the session is reloaded " + pc (loaded) };
}
} // namespace sizekit
