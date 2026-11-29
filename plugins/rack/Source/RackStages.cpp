// Aemon Rack: the stages it can hold. AGPL-3.0-or-later.
#include "RackStages.h"
#include "PluginProcessor.h"
#include "TuneProcessor.h"
#include "RiderProcessor.h"
#include "EqProcessor.h"
#include "DeessProcessor.h"
#include "CompProcessor.h"
#include "MbProcessor.h"
#include "SatProcessor.h"
#include "TransProcessor.h"
#include "LowProcessor.h"
#include "ImagerProcessor.h"
#include "DelProcessor.h"
#include "RevProcessor.h"
#include "ClipProcessor.h"
#include "LimProcessor.h"

namespace
{
    template <typename P> rack::Module make()
    {
        rack::Module m; auto p = std::make_unique<P>();
        m.apvts = &p->apvts; m.presets = &p->pluginState; m.canListen = p->getBusCount (true) > 1; m.proc = std::move (p);
        return m;
    }
}

const std::vector<rack::Kind>& rack::kinds()
{
    static const std::vector<Kind> k {
        { "utility", "Utility", "gain, pan, phase" }, { "tune", "Tune", "pitch" }, { "rider", "Rider", "rides the voice, word by word" },
        { "eq", "EQ", "tone" }, { "deesser", "De-esser", "S sounds" }, { "comp", "Compressor", "level" }, { "multiband", "Multiband", "level, band by band" },
        { "saturation", "Saturation", "harmonics" }, { "transient", "Transient", "attack and body" }, { "lowend", "Low End", "the lows" },
        { "imager", "Imager", "width" }, { "delay", "Delay", "echoes" }, { "reverb", "Reverb", "space" }, { "clipper", "Clipper", "peaks off" },
        { "limiter", "Limiter", "the last peaks" } };
    return k;
}

const rack::Kind* rack::kindOf (const juce::String& id) { for (auto& k : kinds()) if (id == k.id) return &k; return nullptr; }

rack::Module rack::make (const juce::String& id)
{
    if (id == "utility") return ::make<UtilityProcessor>();
    if (id == "tune") return ::make<TuneProcessor>();
    if (id == "rider") return ::make<RiderProcessor>();
    if (id == "eq") return ::make<EqProcessor>();
    if (id == "deesser") return ::make<DeessProcessor>();
    if (id == "comp") return ::make<CompProcessor>();
    if (id == "multiband") return ::make<MbProcessor>();
    if (id == "saturation") return ::make<SatProcessor>();
    if (id == "transient") return ::make<TransProcessor>();
    if (id == "lowend") return ::make<LowProcessor>();
    if (id == "imager") return ::make<ImagerProcessor>();
    if (id == "delay") return ::make<DelProcessor>();
    if (id == "reverb") return ::make<RevProcessor>();
    if (id == "clipper") return ::make<ClipProcessor>();
    if (id == "limiter") return ::make<LimProcessor>();
    return {};
}
