// Aemon Rack: the engine. AGPL-3.0-or-later.
#include "RackProcessor.h"
#include "RackLooks.h"
#include "DelProcessor.h"
#include <mutex>
#include <thread>

using namespace rack;

// ---- the slots of the DAW's list ---------------------------------------------------------------------------------------------------
SlotParameter::SlotParameter (int p, int k)
    : juce::AudioParameterFloat (juce::ParameterID { slotId (p, k), 1 }, juce::String (p + 1) + "." + juce::String (k + 1), juce::NormalisableRange<float> (0.0f, 1.0f), 0.0f),
      place (p), index (k) {}

juce::String SlotParameter::getName (int most) const
{
    const auto* t = target.load(); const auto* s = stageName.load();
    const juce::String where (place + 1);
    return (t != nullptr && s != nullptr ? where + " " + s + ": " + t->getName (most) : where + " " + juce::String (index + 1) + " (empty)").substring (0, most);
}

juce::String SlotParameter::getText (float v, int most) const { if (const auto* t = target.load()) return t->getText (v, most); return juce::String (v, 3); }
float SlotParameter::getValueForText (const juce::String& s) const { if (const auto* t = target.load()) return t->getValueForText (s); return s.getFloatValue(); }
namespace { thread_local bool passing = false; }      // a value on its way from a slot to its stage, not one the stage chose

/** On whatever thread the DAW sets it: the stage gets the value at once, as the plugin alone would. */
void SlotParameter::valueChanged (float v)
{
    if (auto* t = target.load()) if (t->getValue() != v) { passing = true; t->setValueNotifyingHost (v); passing = false; }
}

/** The stage moved its own control (its window, a preset, the Rider writing its ride): the DAW sees it on the slot. */
void SlotParameter::parameterValueChanged (int, float v)
{
    if (passing || target.load() == nullptr) return;
    if (getValue() != v) setValueNotifyingHost (v);
}

void SlotParameter::aim (juce::RangedAudioParameter* t)
{
    if (auto* old = target.exchange (nullptr)) old->removeListener (this);
    if (t != nullptr) { t->addListener (this); target = t; }
}

// ---- the six words ------------------------------------------------------------------------------------------------------------------
const std::array<Word, numWords>& rack::words()
{
    static const std::array<Word, numWords> w { {
        { "raw", "clean", "S", "a De-esser" }, { "loose", "held", "level", "a Rider, a Compressor or a Limiter" }, { "dark", "bright", "air", "an EQ or a Saturation" },
        { "lean", "warm", "body", "a Saturation or an EQ" }, { "dry", "wide space", "space", "a space send" }, { "kept", "thrown", "echo", "an echo send" } } };
    return w;
}

const std::vector<Reach>& rack::reachesOf (int word)
{
    static const std::array<std::vector<Reach>, numWords> r { {
        { { "deesser", "amount", 60 }, { "deesser", "range", 9 }, { "deesser", "line", -6 } },
        { { "limiter", "push", 12 }, { "limiter", "rel", -60, 20 }, { "comp", "rel", -50, 30 }, { "comp", "mix", 60 }, { "rider", "even", 60 } },
        { { "eq", "b5gain", 5 }, { "eq", "b4gain", 2.5f }, { "saturation", "tone", 3 } },
        { { "eq", "b2gain", 4 }, { "eq", "b3gain", -2 }, { "saturation", "tone", -2 } },
        { { "rack", "send2", 9 } },
        { { "rack", "send1", 9 }, { "delay", "fb", 20, 0, 85 } } } };
    return r[(size_t) juce::jlimit (0, numWords - 1, word)];
}

// ---- a stage -------------------------------------------------------------------------------------------------------------------------
Stage::Stage (const juce::String& k) : kind (k), m (make (k))
{
    if (! m.proc) return;
    // its own window is never shown inside the Rack: its loudness meters are not needed, except where its sound reads them (the
    // loudness match of the Clipper, the Imager and the Transient)
    if (auto* fx = dynamic_cast<aemon::EffectProcessor*> (m.proc.get()); fx != nullptr && k != "clipper" && k != "imager" && k != "transient") fx->measureLoudness = false;
    for (auto* p : m.proc->getParameters()) if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p)) { params.push_back (r); if (r->getParameterID() == "bypass") bypass = r; }
}

void Stage::prepare (double fs, int block, int ch)
{
    listening = m.canListen && listen.kind != Listen::own; chans = ch;
    const auto main = ch == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
    juce::AudioProcessor::BusesLayout l; l.inputBuses.add (main); l.outputBuses.add (main);
    if (m.canListen) l.inputBuses.add (listening ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::disabled());
    m.proc->setBusesLayout (l); m.proc->setRateAndBufferSizeDetails (fs, block); m.proc->prepareToPlay (fs, block);
    io.setSize (ch + (listening ? 2 : 0), block); tapIn.setSize (2, block); tapOut.setSize (2, block);
    dry.prepare ((int) std::ceil (fs) + block); side.prepare (listening ? (int) std::ceil (2 * fs) + block : 1);
    mixNow = 1; deltaNow = 0; prepared = true;
}

// ---- the Rack ------------------------------------------------------------------------------------------------------------------------
juce::AudioProcessorValueTreeState::ParameterLayout RackProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    auto pc = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + " %"; });
    auto dB = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return v <= -60.0f ? String ("off") : dbText (v); });
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "bypass", 1 }, "Bypass", false));
    for (int i = 0; i < pathPlaces; ++i)
    {
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "mix" + String (i + 1), 1 }, String (i + 1) + " Mix", NormalisableRange<float> (0, 100, 0.1f), 100.0f, pc));
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "delta" + String (i + 1), 1 }, String (i + 1) + " Hear What It Takes", false));
    }
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "send1", 1 }, "Echo Send", NormalisableRange<float> (-60, 6, 0.1f), 0.0f, dB));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "send2", 1 }, "Space Send", NormalisableRange<float> (-60, 6, 0.1f), 0.0f, dB));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "feed", 1 }, "Echo Into Space", NormalisableRange<float> (-60, 6, 0.1f), -60.0f, dB));
    for (int p = 0; p < places; ++p) l.add (std::make_unique<AudioParameterBool> (ParameterID { "on" + String (p + 1), 1 }, String (p + 1) + " On", true));
    for (int p = 0; p < places; ++p) for (int k = 0; k < slots; ++k) l.add (std::make_unique<SlotParameter> (p, k));
    // the six words: from -100 (the left word) to 100 (the right); no steps, so the middle is exactly 0
    for (int i = 0; i < numWords; ++i)
    {
        const auto& w = words()[(size_t) i];
        auto text = AudioParameterFloatAttributes().withStringFromValueFunction ([w] (float v, int) { const int n = roundToInt (std::abs (v)); return n == 0 ? String ("middle") : String (n) + " % " + (v < 0 ? w.left : w.right); });
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { wordId (i), 1 }, String ("Word: ") + w.left + " / " + w.right, NormalisableRange<float> (-100.0f, 100.0f), 0.0f, text));
    }
    // fit to my voice: on, a look chosen is fitted to the voice heard; the gain into the look and the gain after it (0 dB until a look is fitted)
    auto fitDb = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return dbText (v); });
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "fit", 1 }, "Fit To My Voice", true));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fitIn", 1 }, "Fit: Into The Look", NormalisableRange<float> (-36.0f, 36.0f), 0.0f, fitDb));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fitOut", 1 }, "Fit: After The Look", NormalisableRange<float> (-36.0f, 36.0f), 0.0f, fitDb));
    for (auto [id, name] : { std::pair { "agree1", "Agreement: De-esser Knows The Air" }, { "agree2", "Agreement: Compressor Leaves The Evened" }, { "agree3", "Agreement: Reverb Steps Back On A Throw" } })
        l.add (std::make_unique<AudioParameterBool> (ParameterID { id, 1 }, name, false));
    return l;
}

std::vector<aemon::Preset> RackProcessor::factoryPresets()
{
    aemon::Preset p; p.name = "Empty: changes nothing"; p.description = "No stage. Bit-exact.";
    return { p };
}

RackProcessor::RackProcessor() : EffectProcessor ("Rack", "AemonRack", createLayout(), factoryPresets(), true)
{
    measureLoudness = false;      // the Rack's window shows the ear's loudness and its stages' peaks, never these meters
    line = new Line();
    for (int p = 0; p < places; ++p) for (int k = 0; k < slots; ++k) slotParams[(size_t) p][(size_t) k] = dynamic_cast<SlotParameter*> (apvts.getParameter (slotId (p, k)));
    for (int i = 0; i < pathPlaces; ++i) { mixParams[(size_t) i] = apvts.getParameter ("mix" + juce::String (i + 1)); deltaParams[(size_t) i] = apvts.getParameter ("delta" + juce::String (i + 1)); }
    for (int p = 0; p < places; ++p) onParams[(size_t) p] = apvts.getParameter ("on" + juce::String (p + 1));
    for (int i = 0; i < numWords; ++i) { wordParams[i] = apvts.getParameter (wordId (i)); apvts.addParameterListener (wordId (i), this); }
    sendParams[0] = apvts.getParameter ("send1"); sendParams[1] = apvts.getParameter ("send2"); feedParam = apvts.getParameter ("feed");
    fitParam = apvts.getParameter ("fit"); fitInParam = apvts.getParameter ("fitIn"); fitOutParam = apvts.getParameter ("fitOut");
    for (int i = 0; i < numAgreements; ++i) { agreeParams[i] = apvts.getParameter ("agree" + juce::String (i + 1)); apvts.addParameterListener ("agree" + juce::String (i + 1), this); }
    // undo, A/B and the Rack's presets keep the path with the values, and which look it came from (after the path, on its own line)
    pluginState.history.captureExtra = [this] { return pathText() + "\n" + juce::String (look); };
    pluginState.history.applyExtra = [this] (const juce::String& t)
    {
        const int cut = t.lastIndexOfChar ('\n');
        setPath (cut >= 0 ? t.substring (0, cut) : t); look = cut >= 0 ? juce::jlimit (-1, numLooks - 1, t.substring (cut + 1).getIntValue()) : -1;
    };
    // undo, A/B and presets give back the words and the controls they reach together: the words do not move anything meanwhile
    pluginState.history.applying = [this] (bool before) { if (before) loading = true; else { loading = false; wordsRestored(); } };
    pluginState.slots[0] = pluginState.slots[1] = pluginState.history.capture();
    pluginState.ui.setProperty ("mode", "looks", nullptr);      // the looks open first; "simple" is the voice and six words, "pro" the lane
    startTimerHz (20);
}

RackProcessor::~RackProcessor()
{
    stopTimer();
    for (int i = 0; i < numWords; ++i) apvts.removeParameterListener (wordId (i), this);
    for (auto& row : slotParams) for (auto* sp : row) sp->aim (nullptr);      // before the stages go
    delete pending.exchange (nullptr); delete garbage.exchange (nullptr); delete line;
}

// ---- the path, message thread --------------------------------------------------------------------------------------------------------
bool RackProcessor::setStage (int place, const juce::String& kind)
{
    if (place < 0 || place >= places) return false;
    StagePtr s;
    if (kind.isNotEmpty()) { if (kindOf (kind) == nullptr) return false; s = std::make_shared<Stage> (kind); if (! s->m.proc || (int) s->params.size() > slots) return false; }
    if (s != nullptr && place >= send1)
        if (auto* q = s->m.apvts->getParameter ("send")) q->setValueNotifyingHost (1.0f);      // only what it adds comes back
    shown[(size_t) place] = s; target (place);
    if (s != nullptr) onParams[(size_t) place]->setValueNotifyingHost (1.0f);      // a stage put in a place starts on
    // what listened to the stage that was here listens to its own input again
    for (int j = place + 1; j < pathPlaces; ++j) if (auto& q = shown[(size_t) j]; q != nullptr && q->listen.kind >= Listen::inputOf && q->listen.place == place) { setListenOf (j, {}); target (j); }
    publish();
    return true;
}

void RackProcessor::moveStage (int from, int to)
{
    if (from < 0 || to < 0 || from >= pathPlaces || to >= pathPlaces || from == to) return;
    std::vector<int> order; for (int i = 0; i < pathPlaces; ++i) if (i != from) order.push_back (i);
    order.insert (order.begin() + to, from);
    // the values the DAW set move with their stage, to the last bit
    std::array<StagePtr, pathPlaces> now; std::array<float, pathPlaces> mixes {}, deltas {}, ons {}; std::array<std::array<float, slots>, pathPlaces> values {};
    for (int i = 0; i < pathPlaces; ++i)
    {
        const int was = order[(size_t) i]; now[(size_t) i] = shown[(size_t) was]; mixes[(size_t) i] = mixParams[(size_t) was]->getValue(); deltas[(size_t) i] = deltaParams[(size_t) was]->getValue(); ons[(size_t) i] = onParams[(size_t) was]->getValue();
        for (int k = 0; k < slots; ++k) values[(size_t) i][(size_t) k] = slotParams[(size_t) was][(size_t) k]->getValue();
    }
    for (int i = 0; i < pathPlaces; ++i) for (auto* sp : slotParams[(size_t) i]) sp->aim (nullptr);      // nothing lands on the wrong stage while they move
    std::array<int, pathPlaces> where {}; for (int i = 0; i < pathPlaces; ++i) where[(size_t) order[(size_t) i]] = i;
    for (int i = 0; i < pathPlaces; ++i)
    {
        shown[(size_t) i] = now[(size_t) i];
        mixParams[(size_t) i]->setValueNotifyingHost (mixes[(size_t) i]); deltaParams[(size_t) i]->setValueNotifyingHost (deltas[(size_t) i]); onParams[(size_t) i]->setValueNotifyingHost (ons[(size_t) i]);
        for (int k = 0; k < slots; ++k) slotParams[(size_t) i][(size_t) k]->setValueNotifyingHost (values[(size_t) i][(size_t) k]);
        // what listened to a stage keeps listening to it where it went, if it is still before it
        if (auto& q = shown[(size_t) i]; q != nullptr && q->listen.kind >= Listen::inputOf)
        {
            const int at = where[(size_t) q->listen.place];
            if (at >= i) setListenOf (i, {}); else q->listen.place = at;
        }
    }
    for (int i = 0; i < pathPlaces; ++i) target (i, false);
    publish();
}

void RackProcessor::setListen (int place, Listen l)
{
    if (place < 0 || place >= places || shown[(size_t) place] == nullptr) return;
    if (l.kind >= Listen::inputOf && (l.place < 0 || l.place >= std::min (place, pathPlaces) || shown[(size_t) l.place] == nullptr)) l = {};
    if (shown[(size_t) place]->listen == l) return;
    setListenOf (place, l); target (place);
    publish();
}

/** The stage is made again, with the same state, so that it is prepared with or without its sidechain input. */
void RackProcessor::setListenOf (int place, Listen l)
{
    auto& s = shown[(size_t) place];
    auto n = std::make_shared<Stage> (s->kind);
    juce::MemoryBlock mb; s->m.proc->getStateInformation (mb); n->m.proc->setStateInformation (mb.getData(), (int) mb.getSize());
    n->listen = l; s = n;
}

juce::String RackProcessor::kindAt (int place) const { return place >= 0 && place < places && shown[(size_t) place] ? shown[(size_t) place]->kind : juce::String(); }
juce::AudioProcessor* RackProcessor::stageAt (int place) const { return place >= 0 && place < places && shown[(size_t) place] ? shown[(size_t) place]->m.proc.get() : nullptr; }
Listen RackProcessor::listenOf (int place) const { return place >= 0 && place < places && shown[(size_t) place] ? shown[(size_t) place]->listen : Listen(); }
int RackProcessor::latencyOf (int place) const { return place >= 0 && place < places && shown[(size_t) place] ? shown[(size_t) place]->latency() : 0; }
int RackProcessor::totalLatency() const { Line l; l.at = shown; return l.latency(); }

bool RackProcessor::setControl (int place, const juce::String& id, float value)
{
    if (place < 0 || place >= places || shown[(size_t) place] == nullptr) return false;
    const auto& s = *shown[(size_t) place];
    for (size_t k = 0; k < s.params.size(); ++k) if (s.params[k]->getParameterID() == id) { slotParams[(size_t) place][k]->setValueNotifyingHost (s.params[k]->convertTo0to1 (value)); return true; }
    return false;
}

/** The slots of a place show the stage now in it and carry its values. */
void RackProcessor::target (int place, bool fromStage)
{
    const auto& s = shown[(size_t) place];
    for (int k = 0; k < slots; ++k)
    {
        auto* sp = slotParams[(size_t) place][(size_t) k];
        auto* t = s != nullptr && k < (int) s->params.size() ? s->params[(size_t) k] : nullptr;
        sp->aim (nullptr); sp->stageName = s != nullptr ? kindOf (s->kind)->name : nullptr;
        if (t != nullptr && fromStage) sp->setValueNotifyingHost (t->getValue());
        sp->aim (t);
    }
}

void RackProcessor::publish()
{
    aimWords();
    auto* n = new Line(); n->at = shown;
    if (prepared) for (int i = 0; i < places; ++i) if (auto& s = n->at[(size_t) i]; s != nullptr && ! s->prepared) { s->prepare (fsNow, blockNow, chans); startMix (i, *s); }
    double t = 0; for (auto& s : n->at) if (s != nullptr) t = std::max (t, s->m.proc->getTailLengthSeconds()); tail = t;
    delete pending.exchange (n);
    updateHostDisplay (ChangeDetails().withParameterInfoChanged (true));
}

/** The controls the words reach now, each once. A control that was reached before keeps its base; after a reload, the saved one. */
void RackProcessor::aimWords()
{
    std::array<Aim, maxAims> n; int count = 0;
    auto add = [&] (juce::RangedAudioParameter* p, int word, const Reach& r, const juce::String& id)
    {
        if (p == nullptr) return;
        int at = -1; for (int a = 0; a < count; ++a) if (n[(size_t) a].param == p) at = a;
        if (at < 0)
        {
            if (count >= maxAims) return;
            at = count++; auto& a = n[(size_t) at]; a.param = p; a.id = id;
            const auto& rg = p->getNormalisableRange(); a.lowest = std::max (rg.start, r.lowest); a.highest = std::min (rg.end, r.highest);
        }
        n[(size_t) at].amount[word] += r.amount;
    };
    for (int w = 0; w < numWords; ++w)
        for (auto& r : reachesOf (w))
        {
            if (juce::String (r.kind) == "rack") { add (apvts.getParameter (r.control), w, r, juce::String ("rack:") + r.control); continue; }
            for (int p = 0; p < places; ++p) if (auto& st = shown[(size_t) p]; st != nullptr && st->kind == r.kind)
                for (size_t k = 0; k < st->params.size(); ++k) if (st->params[k]->getParameterID() == r.control) add (st->params[k], w, r, juce::String (p) + ":" + juce::String ((int) k));
        }
    const juce::SpinLock::ScopedLockType hold (aimLock);
    for (int a = 0; a < count; ++a)
    {
        auto& m = n[(size_t) a];
        if (auto it = loadedBases.find (m.id); it != loadedBases.end()) { m.base = it->second; m.last = m.param->getValue(); m.known = true; continue; }
        for (int o = 0; o < numAims; ++o) if (aims[(size_t) o].param == m.param && aims[(size_t) o].known) { m.base = aims[(size_t) o].base; m.last = aims[(size_t) o].last; m.known = true; }
    }
    for (int a = 0; a < maxAims; ++a) aims[(size_t) a] = n[(size_t) a];
    numAims = count;
}

namespace
{
    float offsetOf (const rack::Aim& a, const float* w) { float o = 0; for (int i = 0; i < rack::numWords; ++i) o += a.amount[i] * w[i]; return o; }
    /** Where a control goes: its base plus what the words add, kept inside its range. With nothing added, the base itself, to the last bit. */
    float placed (const rack::Aim& a, float baseN, float off)
    {
        if (off == 0.0f) return baseN;
        return a.param->convertTo0to1 (juce::jlimit (a.lowest, a.highest, a.param->convertFrom0to1 (baseN) + off));
    }
}

/** A control someone else moved (a hand in Pro, the DAW, undo, a preset) takes that as its new base, and is not written then. Every other
    control a word reaches goes to its base plus what the words add: in the middle, the base itself. */
void RackProcessor::applyWords()
{
    float w[numWords]; bool moved = false;
    for (int i = 0; i < numWords; ++i) { w[i] = wordParams[i]->convertFrom0to1 (wordParams[i]->getValue()) / 100.0f; moved |= w[i] != wordSeen[i]; }
    if (! moved) return;
    for (int a = 0; a < numAims; ++a)
    {
        auto& m = aims[(size_t) a]; const float now = m.param->getValue();
        if (! m.known || now != m.last)
        {
            const float off = offsetOf (m, wordSeen); const auto& rg = m.param->getNormalisableRange();
            m.base = off == 0.0f ? now : m.param->convertTo0to1 (juce::jlimit (rg.start, rg.end, m.param->convertFrom0to1 (now) - off));
            m.known = true;
        }
        const float to = placed (m, m.base, offsetOf (m, w));
        if (to != now) m.param->setValueNotifyingHost (to);
        m.last = m.param->getValue();
    }
    for (int i = 0; i < numWords; ++i) wordSeen[i] = w[i];
}

/** After a snapshot came back: the words as it has them; a control keeps its base when it stands where base and words put it. */
void RackProcessor::wordsRestored()
{
    const juce::SpinLock::ScopedLockType hold (aimLock);
    for (int i = 0; i < numWords; ++i) wordSeen[i] = wordParams[i]->convertFrom0to1 (wordParams[i]->getValue()) / 100.0f;
    for (int a = 0; a < numAims; ++a)
    {
        auto& m = aims[(size_t) a]; const float now = m.param->getValue();
        m.known = m.known && placed (m, m.base, offsetOf (m, wordSeen)) == now; m.last = now;
    }
}

void RackProcessor::parameterChanged (const juce::String& id, float)
{
    if (id.startsWith ("agree"))
    {
        // what the stages listen to is changed on the message thread (the stage is made again with its sidechain)
        if (juce::MessageManager::existsAndIsCurrentThread() && ! loading.load()) syncAgreements(); else agreementsLate = true;
        return;
    }
    if (loading.load()) return;
    const juce::SpinLock::ScopedTryLockType hold (aimLock);
    if (! hold.isLocked()) { wordsLate = true; return; }      // the controls are being found again: the next block applies it
    applyWords();
}

std::vector<WordTarget> RackProcessor::wordTargets (int word) const
{
    std::vector<WordTarget> v;
    for (auto& r : reachesOf (word))
    {
        juce::RangedAudioParameter* p = nullptr; int place = -1;
        if (juce::String (r.kind) == "rack") p = apvts.getParameter (r.control);
        else for (int i = 0; i < places && p == nullptr; ++i) if (auto& s = shown[(size_t) i]; s != nullptr && s->kind == r.kind) for (auto* q : s->params) if (q->getParameterID() == r.control) { p = q; place = i; }
        if (p == nullptr) continue;
        const auto& rg = p->getNormalisableRange();
        v.push_back ({ p, r.amount, std::max (rg.start, r.lowest), std::min (rg.end, r.highest), place });
    }
    return v;
}

float RackProcessor::wordAt (int word) const { auto* p = wordParams[juce::jlimit (0, numWords - 1, word)]; return p->convertFrom0to1 (p->getValue()); }

// ---- the looks and fit to my voice ---------------------------------------------------------------------------------------------------
void RackProcessor::applyLook (int index)
{
    if (index < 0 || index >= numLooks) return;
    const auto& lk = looks()[(size_t) index];
    auto setReal = [] (juce::RangedAudioParameter* p, float v) { p->setValueNotifyingHost (p->convertTo0to1 (v)); };
    // the words to the middle first, moving nothing: the look's presets are where they stand from
    loading = true;
    for (auto* w : wordParams) setReal (w, 0.0f);
    loading = false;
    { const juce::SpinLock::ScopedLockType hold (aimLock); numAims = 0; for (auto& w : wordSeen) w = 0; }
    setSolo (-1);
    // the path, place by place, each stage at its preset
    auto put = [&] (int place, const LookStage& s)
    {
        if (s.kind.isEmpty()) { if (kindAt (place).isNotEmpty()) setStage (place, ""); return; }
        setStage (place, s.kind);
        if (auto* ps = stagePresets (place))
            for (auto* q : ps->allPresets()) if (! q->user && q->name.startsWith (s.preset)) { loadStagePreset (place, q->name); break; }
        for (auto& [id, v] : s.set) setControl (place, id, v);
        if (place >= send1) setControl (place, "send", 1.0f);      // on a send only what it adds comes back
    };
    for (int p = 0; p < pathPlaces; ++p) put (p, p < (int) lk.path.size() ? lk.path[(size_t) p] : LookStage {});
    put (send1, lk.echo); put (send2, lk.space);
    for (int p = 0; p < pathPlaces; ++p)
    {
        mixParams[(size_t) p]->setValueNotifyingHost (mixParams[(size_t) p]->getDefaultValue()); deltaParams[(size_t) p]->setValueNotifyingHost (0.0f);
    }
    for (auto* o : onParams) o->setValueNotifyingHost (1.0f);
    setReal (sendParams[0], lk.send1); setReal (sendParams[1], lk.send2); setReal (feedParam, lk.feed);
    publish();
    // the words where the look starts them
    for (int w = 0; w < numWords; ++w) if (lk.words[w] != 0.0f) setReal (wordParams[w], lk.words[w]);
    for (int i = 0; i < numAgreements; ++i) agreeParams[i]->setValueNotifyingHost (lk.agree[i] ? 1.0f : 0.0f);
    syncAgreements();
    look = index; riseNow = lk.rise;
    fitLook();
}

/** Fit to my voice: at once when the voice is known, else as soon as it is; a look that adds nothing has nothing to fit. */
void RackProcessor::fitLook()
{
    fitChecked = false;
    if (look < 0) { fitPhase = 0; return; }
    const auto& lk = looks()[(size_t) look];
    const bool nothing = pathCount() == 0 && kindAt (send1).isEmpty() && kindAt (send2).isEmpty();
    if (! fitOn()) { fitPhase = 0; return; }
    if (nothing) { setFitGains (0, 0); fitPhase = 2; fitChecked = true; return; }
    if (voiceKnown())
    {
        const float v = voiceLufs.load();
        setFitGains (juce::jlimit (-36.0f, 36.0f, fitLevel - v), juce::jlimit (-36.0f, 36.0f, v - (fitLevel + riseFor (look))));
        fitPhase = 2; refineWanted = true;
    }
    else { setFitGains (0, 0); fitPhase = 1; }
}

void RackProcessor::setFitGains (float inDb, float outDb)
{
    fitInParam->setValueNotifyingHost (fitInParam->convertTo0to1 (inDb)); fitOutParam->setValueNotifyingHost (fitOutParam->convertTo0to1 (outDb));
}

RackProcessor::FitShown RackProcessor::fitNow() const
{
    FitShown f; f.phase = fitOn() ? fitPhase.load() : 0; f.checked = fitChecked.load(); f.heard = heardSec.load(); f.voice = voiceLufs.load();
    f.inDb = fitInParam->convertFrom0to1 (fitInParam->getValue()); f.outDb = fitOutParam->convertFrom0to1 (fitOutParam->getValue()); f.truePeak = outPeak.load();
    for (int p = pathPlaces - 1; p >= 0; --p) if (auto& s = shown[(size_t) p]) { f.limiterLast = s->kind == "limiter" || s->kind == "clipper"; break; }
    return f;
}

/** Agreement 2 is made by what a stage listens to (agreement 1 is in the order of the sound, see processEngine): a Compressor after a Rider hears its own input, a little quieter, so it acts only on what the Rider could not even.
    A stage that listens to something a hand chose is left as it is; switched off, a stage the agreement set listens to itself again. */
void RackProcessor::syncAgreements()
{
    bool changed = false;
    auto before = [&] (int place, const char* kind) { for (int j = place - 1; j >= 0; --j) if (kindAt (j) == kind) return j; return -1; };
    for (int p = 0; p < pathPlaces; ++p)
    {
        auto& s = shown[(size_t) p]; if (s == nullptr || ! s->m.canListen) continue;
        Listen want; bool by = false; float g = 1.0f;
        if (s->kind == "comp" && agreementOn (1) && before (p, "rider") >= 0)
            for (int j = p - 1; j >= 0; --j) if (shown[(size_t) j] != nullptr) { want = { Listen::outputOf, j }; by = true; g = juce::Decibels::decibelsToGain (-evenedDb); break; }
        if (! by && ! s->byAgreement) continue;      // a hand's choice, or nothing to do
        if (! (s->listen == want)) { setListenOf (p, want); target (p, false); changed = true; }
        shown[(size_t) p]->byAgreement = by; shown[(size_t) p]->sideGain = g;
        if (shown[(size_t) p]->kind == "comp") setControl (p, "extSc", by ? 1.0f : 0.0f);      // it judges by what it is given
    }
    if (changed) publish();
}

float RackProcessor::riseFor (int i) const
{
    if (i < 0 || i >= numLooks) return 0.0f;
    return looks()[(size_t) i].rise;
}

void RackProcessor::refit()
{
    voiceLufs = -INFINITY; heardSec = 0; rehear = true; fitChecked = false;
    if (fitOn() && look >= 0) fitPhase = 1;
}

/** A stage starts at the mix it is set to, not on its way there. */
float RackProcessor::mixTarget (int place, const Stage& s) const
{
    const int so = solo.load();
    if (s.off() || onParams[(size_t) place]->getValue() < 0.5f || (so >= 0 && so < pathPlaces && so != place)) return 0.0f;      // off, or another stage soloed: the sound passes, lined up
    return mixParams[(size_t) place]->getValue();
}

void RackProcessor::soloTargets (float* to) const
{
    const int so = solo.load();
    to[0] = so == send1 || so == send2 ? 0.0f : 1.0f;
    to[1] = (so == -1 || so == send1) && onParams[(size_t) send1]->getValue() > 0.5f ? 1.0f : 0.0f;
    to[2] = (so == -1 || so == send2) && onParams[(size_t) send2]->getValue() > 0.5f ? 1.0f : 0.0f;
}

void RackProcessor::startMix (int place, Stage& s) const
{
    if (place >= pathPlaces) return;
    s.mixNow = mixTarget (place, s); s.deltaNow = deltaParams[(size_t) place]->getValue() > 0.5f ? 1.0f : 0.0f;
}

void RackProcessor::service()
{
    delete garbage.exchange (nullptr);
    if (agreementsLate.exchange (false)) syncAgreements();
}

// ---- sound ---------------------------------------------------------------------------------------------------------------------------
void RackProcessor::prepareEngine (double fs)
{
    fsNow = fs; blockNow = juce::jmax (1024, juce::roundToInt (fs * 0.016) + 64); prepared = true; started = false;
    chans = juce::jlimit (1, 2, getMainBusNumInputChannels());
    if (auto* p = pending.exchange (nullptr)) { delete line; line = p; }
    delete garbage.exchange (nullptr);
    for (int i = 0; i < places; ++i) if (auto& s = line->at[(size_t) i]) { s->prepare (fs, blockNow, chans); startMix (i, *s); }
    for (auto& s : shown) if (s != nullptr && ! s->prepared) s->prepare (fs, blockNow, chans);
    reported = line->latency();
    work.setSize (2, blockNow); for (auto& b : sendIn) b.setSize (2, blockNow); for (auto& b : sendOut) b.setSize (2, blockNow);
    rackDry.prepare ((int) std::ceil (4 * fs) + blockNow); pathDry.prepare ((int) std::ceil (fs) + blockNow); feedLate.prepare ((int) std::ceil (fs) + blockNow);
    for (auto& d : sendLate) d.prepare ((int) std::ceil (fs) + blockNow);
    sendNow[0] = juce::Decibels::decibelsToGain (sendParams[0]->convertFrom0to1 (sendParams[0]->getValue()), -60.0f); sendNow[1] = juce::Decibels::decibelsToGain (sendParams[1]->convertFrom0to1 (sendParams[1]->getValue()), -60.0f);
    feedNow = juce::Decibels::decibelsToGain (feedParam->convertFrom0to1 (feedParam->getValue()), -60.0f); bypassNow = real ("bypass") > 0.5f ? 1.0f : 0.0f;
    soloTargets (soloG);
    airK = (float) std::exp (-2.0 * juce::MathConstants<double>::pi * 7000.0 / fs); bodyK = (float) std::exp (-2.0 * juce::MathConstants<double>::pi * 300.0 / fs);
    airZ[0] = airZ[1] = bodyZ[0] = bodyZ[1] = 0; sumAir = sumBody = 0; sInFrame = false;
    // the lane's feed: the take in frames of 16 ms, the ear as Tune in the path hears (its voice setting)
    scratch.setSize (4, blockNow); frameLen = juce::jmax (1, juce::roundToInt (fs * 0.016)); framePos = 0; sumIn = sumOut = sumSIn = sumSOut = 0; watched = -1;
    earSettings = {};
    for (int i = 0; i < pathPlaces; ++i) if (auto& s = line->at[(size_t) i]; s != nullptr && s->kind == "tune")
    {
        if (auto* v = s->m.apvts->getParameter ("voice")) { const int c = juce::roundToInt (v->convertFrom0to1 (v->getValue())); earSettings.lowest = c == 0 ? 65.0 : (c == 1 ? 100.0 : 130.0); }
        break;
    }
    listener.prepare (fs, chans, earSettings); earOn = false; busy = played = 0;
    // fit to my voice: the voice is heard again from its first sound
    hearIn.prepare (fs); refIn.prepare (fs); refOut.prepare (fs);
    playedN = 0; firstSound = -1; refineFrom = refineUntil = -1; voiceDone = false; voiceLufs = -INFINITY; heardSec = 0; outPeak = -INFINITY;
    ginNow = fitOn() ? juce::Decibels::decibelsToGain (fitInParam->convertFrom0to1 (fitInParam->getValue()), -200.0f) : 1.0f;
    goutNow = fitOn() ? juce::Decibels::decibelsToGain (fitOutParam->convertFrom0to1 (fitOutParam->getValue()), -200.0f) : 1.0f;
    recordedNow = recorded.load() ? 1.0f : 0.0f;
}

void RackProcessor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer& m)
{
    // nothing has played yet: a path that came in since is taken as it is, without a fade that would swallow the first word of an export
    if (! started.load() && garbage.load() == nullptr)
        if (auto* p = pending.exchange (nullptr)) { garbage = line; line = p; reported = line->latency(); latencyNow = reported; if (getLatencySamples() != reported) setLatencySamples (reported); }
    started = true;
    const auto t0 = juce::Time::getHighResolutionTicks();
    EffectProcessor::processBlock (b, m);
    busy += juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0); played += b.getNumSamples() / fsNow;
    if (played >= 1.0) { cpu = 100.0 * busy / played; busy = played = 0; }
}

void RackProcessor::applyParameters (bool withLatency)
{
    if (withLatency)
    {
        // the Rack is silent now (or nothing has played): the new path takes over
        if (garbage.load() == nullptr) if (auto* p = pending.exchange (nullptr)) { garbage = line; line = p; }
        reported = line->latency();
    }
}

namespace
{
    /** One step of a smoothing toward a target. It lands on the target when near it, or when the step no longer moves it (near 1.0 a
        float cannot take steps as small as k times what is left: without this it would stop short of the target for good). */
    inline float toward (float now, float to, float k) noexcept { const float nx = now + k * (to - now); return std::abs (nx - to) < 1.0e-5f || nx == now ? to : nx; }
}

void RackProcessor::processEngine (float* L, float* R, int n)
{
    auto& ln = *line;
    if (wordsLate.load()) { const juce::SpinLock::ScopedTryLockType hold (aimLock); if (hold.isLocked()) { wordsLate = false; applyWords(); } }
    const float k = 1.0f - (float) std::exp (-1.0 / (0.008 * fsNow));
    rackDry.put (L, R, n);
    auto* ph = getPlayHead(); const bool offline = isNonRealtime();
    const bool lane = listening.load();
    // the one ear, once, before the first stage; it only reads
    if (lane)
    {
        if (! earOn) { listener.restart(); earOn = true; lastBreath = -1; wasS = false; ear.breaths = 0; ear.ss = 0; }
        aemon::ear::Host h;
        if (ph != nullptr) if (const auto pos = ph->getPosition(); pos.hasValue() && pos->getBpm().hasValue())
        {
            h.known = true; h.bpm = *pos->getBpm(); h.beat = pos->getPpqPosition().orFallback (0.0); h.playing = pos->getIsPlaying();
            if (const auto sig = pos->getTimeSignature()) { h.num = sig->numerator; h.den = sig->denominator; }
        }
        listener.process (L, chans > 1 ? R : nullptr, n, h, [this] (aemon::ear::Part p, const aemon::ear::Heard& hd)
        {
            if (p == aemon::ear::Part::breath && hd.breath && hd.breathFrom != lastBreath) { ++ear.breaths; lastBreath = hd.breathFrom; }
            if (p == aemon::ear::Part::s) { if (hd.isS && ! wasS) ++ear.ss; wasS = hd.isS; sInFrame |= hd.isS; }
        });
        const auto& hd = listener.now();
        ear.voice = hd.voice; ear.root = hd.root; ear.minor = hd.minor; ear.claimed = hd.keyClaimed; ear.hostKnown = hd.host.known; ear.bpm = hd.host.known ? hd.host.bpm : 0.0;
        ear.momentary = (float) hd.momentary; ear.shortTerm = (float) hd.shortTerm; ear.integrated = (float) hd.integrated; ear.truePeak = (float) hd.truePeak;
    }
    else earOn = false;

    // fit to my voice: hear the voice, as it comes in, over its first seconds (gated loudness, so the pauses do not count)
    if (rehear.exchange (false)) { voiceDone = false; firstSound = -1; hearIn.reset(); }
    if (! voiceDone)
    {
        const float* ch[2] { L, R }; hearIn.process (ch, chans, n);
        float pk = 0; for (int j = 0; j < n; ++j) pk = std::max (pk, std::max (std::abs (L[j]), std::abs (R[j])));
        if (firstSound < 0 && pk > 0.001f) firstSound = playedN;
        if (firstSound >= 0)
        {
            const float sec = (float) ((double) (playedN + n - firstSound) / fsNow); heardSec = sec;
            if (sec >= hearFor && hearIn.integrated() > -70.0f) { voiceDone = true; voiceLufs = hearIn.integrated(); }
        }
    }
    const bool fitting = fitOn();
    if (fitting && voiceDone && fitPhase.load() == 1 && look >= 0)
    {
        // the look was chosen before the voice was known: fitted now
        const float v = voiceLufs.load();
        setFitGains (juce::jlimit (-36.0f, 36.0f, fitLevel - v), juce::jlimit (-36.0f, 36.0f, v - (fitLevel + riseFor (look))));
        fitPhase = 2; refineWanted = true;
    }
    if (pending.load() == nullptr && refineWanted.exchange (false)) { refineFrom = playedN + reported + juce::roundToInt (1.5 * fsNow); refineUntil = -1; refIn.reset(); refOut.reset(); }
    const float ginTo = fitting ? juce::Decibels::decibelsToGain (fitInParam->convertFrom0to1 (fitInParam->getValue()), -200.0f) : 1.0f;
    if (ginTo == ginNow && ginNow != 1.0f) { juce::FloatVectorOperations::multiply (L, ginNow, n); juce::FloatVectorOperations::multiply (R, ginNow, n); }      // settled: one gain
    else if (ginTo != 1.0f || ginNow != 1.0f)
        for (int j = 0; j < n; ++j) { ginNow = toward (ginNow, ginTo, k); L[j] *= ginNow; R[j] *= ginNow; }

    const int watching = lane ? watch.load() : -1;
    if (watching != watched) { watched = watching; sumSIn = sumSOut = 0; }
    float* sIn = scratch.getWritePointer (2); float* sOut = scratch.getWritePointer (3); bool stageSeen = false;
    auto peak = [] (std::atomic<float>& at, const float* a, const float* b, int len) { float m = 0; for (int j = 0; j < len; ++j) m = std::max (m, std::max (std::abs (a[j]), std::abs (b[j]))); if (m > at.load()) at = m; };
    auto run = [&] (Stage& s, float* a, float* b)
    {
        s.m.proc->setPlayHead (ph); s.m.proc->setNonRealtime (offline);
        juce::FloatVectorOperations::copy (s.io.getWritePointer (0), a, n); if (s.chans > 1) juce::FloatVectorOperations::copy (s.io.getWritePointer (1), b, n);
        juce::AudioBuffer<float> v (s.io.getArrayOfWritePointers(), s.io.getNumChannels(), n); midi.clear();
        s.m.proc->processBlock (v, midi);
    };
    // a stage's output, its right the left when the Rack is mono
    auto outL = [] (const Stage& s) { return s.io.getReadPointer (0); };
    auto outR = [] (const Stage& s) { return s.io.getReadPointer (s.chans > 1 ? 1 : 0); };

    // the path. Agreement 1: a De-esser right after an EQ works just before it in the sound, so it judges S on the voice before the
    // EQ's lift (the lift is a fixed filter, the De-esser's cut a slow gain: the S comes out as if judged first, the air on vowels kept)
    int order[pathPlaces]; for (int i = 0; i < pathPlaces; ++i) order[i] = i;
    if (agreementOn (0))
        for (int i = 0; i + 1 < pathPlaces; ++i)
            if (auto* a = ln.at[(size_t) i].get(); a != nullptr && a->kind == "eq")
                if (auto* b = ln.at[(size_t) i + 1].get(); b != nullptr && b->kind == "deesser") { std::swap (order[i], order[i + 1]); ++i; }
    // what a stage went in and came out with is kept only when a stage listens to another (its taps), and its peaks only for the lane
    bool taps = false; for (int i = 0; i < pathPlaces; ++i) if (auto* q = ln.at[(size_t) i].get()) taps |= q->listening && ! q->byAgreement && q->listen.kind != Listen::daw;
    int before = 0;
    for (int at = 0; at < pathPlaces; ++at) if (const int i = order[at]; auto* sp = ln.at[(size_t) i].get())
    {
        auto& s = *sp; const int lat = s.latency();
        if (taps) { s.tapIn.copyFrom (0, 0, L, n); s.tapIn.copyFrom (1, 0, R, n); }
        if (lane) peak (s.peakIn, L, R, n);
        s.dry.put (L, R, n);
        if (s.listening && s.byAgreement)
        {
            // agreement 2: the Compressor hears its own input, a little quieter
            float* sl = s.io.getWritePointer (s.chans); float* sr = s.io.getWritePointer (s.chans + 1);
            for (int j = 0; j < n; ++j) { sl[j] = s.sideGain * L[j]; sr[j] = s.sideGain * R[j]; }
        }
        else if (s.listening)
        {
            // what it listens to, as late as the sound it works on
            const float *a = nullptr, *b = nullptr; int late = 0;
            if (s.listen.kind == Listen::daw) { a = sideL; b = sideR; late = before; }
            else if (s.listen.place >= 0 && s.listen.place < i)
                if (auto* o = ln.at[(size_t) s.listen.place].get())
                {
                    int at = 0; for (int j = 0; j < s.listen.place; ++j) if (auto* q = ln.at[(size_t) j].get()) at += q->latency();
                    const bool out = s.listen.kind == Listen::outputOf;
                    a = (out ? o->tapOut : o->tapIn).getReadPointer (0); b = (out ? o->tapOut : o->tapIn).getReadPointer (1); late = before - at - (out ? o->latency() : 0);
                }
            if (a != nullptr)
            {
                s.side.put (a, b, n); s.side.get (s.io.getWritePointer (s.chans), s.io.getWritePointer (s.chans + 1), n, late);
                if (s.sideGain != 1.0f) { juce::FloatVectorOperations::multiply (s.io.getWritePointer (s.chans), s.sideGain, n); juce::FloatVectorOperations::multiply (s.io.getWritePointer (s.chans + 1), s.sideGain, n); }
            }
            else { s.io.clear (s.chans, 0, n); s.io.clear (s.chans + 1, 0, n); }
        }
        run (s, L, R);
        const float* wl = outL (s); const float* wr = outR (s);
        if (lane && i == watching)
        {
            // what the stage does: its output against its input as late as it
            float* a = work.getWritePointer (0); float* b = work.getWritePointer (1); s.dry.get (a, b, n, lat);
            for (int j = 0; j < n; ++j) { sIn[j] = 0.5f * (a[j] * a[j] + b[j] * b[j]); sOut[j] = 0.5f * (wl[j] * wl[j] + wr[j] * wr[j]); }
            stageSeen = true;
        }
        const float mixTo = mixTarget (i, s), deltaTo = deltaParams[(size_t) i]->getValue() > 0.5f ? 1.0f : 0.0f;
        if (mixTo == 1.0f && s.mixNow == 1.0f && deltaTo == 0.0f && s.deltaNow == 0.0f) { juce::FloatVectorOperations::copy (L, wl, n); juce::FloatVectorOperations::copy (R, wr, n); }
        else
        {
            float* dl = work.getWritePointer (0); float* dr = work.getWritePointer (1); s.dry.get (dl, dr, n, lat);
            for (int j = 0; j < n; ++j)
            {
                s.mixNow = toward (s.mixNow, mixTo, k); s.deltaNow = toward (s.deltaNow, deltaTo, k);
                const float m = s.mixNow, d = s.deltaNow;
                const float ml = m == 0.0f ? dl[j] : (m == 1.0f ? wl[j] : dl[j] + m * (wl[j] - dl[j]));
                const float mr = m == 0.0f ? dr[j] : (m == 1.0f ? wr[j] : dr[j] + m * (wr[j] - dr[j]));
                L[j] = d == 0.0f ? ml : (d == 1.0f ? dl[j] - ml : ml + d * (dl[j] - 2.0f * ml));
                R[j] = d == 0.0f ? mr : (d == 1.0f ? dr[j] - mr : mr + d * (dr[j] - 2.0f * mr));
            }
        }
        if (taps) { s.tapOut.copyFrom (0, 0, L, n); s.tapOut.copyFrom (1, 0, R, n); }
        before += lat;
        if (lane) peak (s.peakOut, L, R, n);
    }

    // the sends, fed from the end of the path, come back lined up with it
    auto* e = ln.at[(size_t) send1].get(); auto* sp = ln.at[(size_t) send2].get();
    if (e != nullptr || sp != nullptr)
    {
        int d1, d2, most; ln.sendLatency (d1, d2, most);
        const float to1 = juce::Decibels::decibelsToGain (sendParams[0]->convertFrom0to1 (sendParams[0]->getValue()), -60.0f);
        const float to2 = juce::Decibels::decibelsToGain (sendParams[1]->convertFrom0to1 (sendParams[1]->getValue()), -60.0f);
        const float toF = juce::Decibels::decibelsToGain (feedParam->convertFrom0to1 (feedParam->getValue()), -60.0f);
        float g1 = sendNow[0], g2 = sendNow[1], gf = feedNow;
        if (e != nullptr)
        {
            float* a = sendIn[0].getWritePointer (0); float* b = sendIn[0].getWritePointer (1); float g = g1;
            for (int j = 0; j < n; ++j) { g = toward (g, to1, k); a[j] = g == 1.0f ? L[j] : g * L[j]; b[j] = g == 1.0f ? R[j] : g * R[j]; }
            g1 = g; run (*e, a, b);
        }
        if (sp != nullptr)
        {
            float* a = sendIn[1].getWritePointer (0); float* b = sendIn[1].getWritePointer (1);
            feedLate.put (L, R, n); feedLate.get (a, b, n, d1);      // the path, as late as the echo that joins it
            const float* el = e != nullptr ? outL (*e) : nullptr; const float* er = e != nullptr ? outR (*e) : nullptr;
            float g = g2, f = gf;
            for (int j = 0; j < n; ++j)
            {
                g = toward (g, to2, k); f = toward (f, toF, k);
                float l = g == 1.0f ? a[j] : g * a[j], r = g == 1.0f ? b[j] : g * b[j];
                if (el != nullptr && f != 0.0f) { l += f == 1.0f ? el[j] : f * el[j]; r += f == 1.0f ? er[j] : f * er[j]; }
                a[j] = l; b[j] = r;
            }
            g2 = g; gf = f; run (*sp, a, b);
        }
        else { gf = toF; g2 = to2; }
        if (e == nullptr) g1 = to1;
        sendNow[0] = g1; sendNow[1] = g2; feedNow = gf;
        pathDry.put (L, R, n); pathDry.get (L, R, n, most);
        // solo: the path, the echo, the space, each faded in or out
        float to[3]; soloTargets (to);
        auto gainOf = [&] (int w, float* l, float* r, bool add, const float* a, const float* b)
        {
            float g = soloG[w];
            if (g == to[w] && g == 1.0f) { if (add) for (int j = 0; j < n; ++j) { l[j] += a[j]; r[j] += b[j]; } }
            else if (g == to[w] && g == 0.0f) { if (! add) { juce::FloatVectorOperations::clear (l, n); juce::FloatVectorOperations::clear (r, n); } }
            else for (int j = 0; j < n; ++j) { g = toward (g, to[w], k); if (add) { l[j] += g * a[j]; r[j] += g * b[j]; } else { l[j] *= g; r[j] *= g; } }
            soloG[w] = g;
        };
        gainOf (0, L, R, false, nullptr, nullptr);
        if (e != nullptr) { auto& d = sendLate[0]; d.put (outL (*e), outR (*e), n); float* a = sendOut[0].getWritePointer (0); float* b = sendOut[0].getWritePointer (1); d.get (a, b, n, most - d1); gainOf (1, L, R, true, a, b); } else soloG[1] = to[1];
        if (sp != nullptr)
        {
            auto& d = sendLate[1]; d.put (outL (*sp), outR (*sp), n); float* a = sendOut[1].getWritePointer (0); float* b = sendOut[1].getWritePointer (1); d.get (a, b, n, most - d2);
            // agreement 3: while a throw echoes, the space steps back; it comes back when the echoes of the throw have died away
            float duckTo = 1.0f;
            if (agreementOn (2) && e != nullptr && e->kind == "delay")
            {
                // thrown: the Delay's own throw, or the echo send ridden up at least 9 dB over where it rested (a throw on a send)
                const auto* th = e->m.apvts->getParameter ("throw");
                const float sdb = juce::Decibels::gainToDecibels (to1, -60.0f);
                sendRest = sdb < sendRest ? sdb : sendRest + (float) (1.0 - std::exp (-(double) n / fsNow)) * (sdb - sendRest);      // falls at once, rises over a second
                const bool thrown = (th != nullptr && th->getValue() > 0.5f) || sdb - sendRest >= 9.0f;
                // the echoes' level, both sides (a ping-pong puts every other repeat on one side)
                double en = 0; const float* el = outL (*e); const float* er = outR (*e);
                for (int j = 0; j < n; ++j) en += (double) el[j] * el[j] + (double) er[j] * er[j];
                const float lv0 = (float) std::sqrt (en / std::max (1, 2 * n));
                if (thrown && ! throwHeld) { echoTop = 0; echoFrom = -1; winPeak = lastPeak = 0; underFor = 0; }
                if (thrown || throwHeld)
                {
                    // the repeats: one window per Delay time, from the first echo of the throw, so each window holds one repeat
                    const auto* dp = dynamic_cast<DelProcessor*> (&*e->m.proc);
                    const double ms = dp != nullptr ? dp->readParams().ms : 375.0;
                    const auto gapN = (int64_t) std::max (0.05 * fsNow, ms * 0.001 * fsNow);
                    echoTop = std::max (echoTop, lv0);
                    if (echoFrom < 0 && lv0 > 1.0e-4f) { echoFrom = playedN; winPeak = lastPeak = 0; }
                    if (echoFrom >= 0 && playedN - echoFrom >= gapN) { echoFrom += gapN; lastPeak = winPeak; winPeak = 0; }
                    winPeak = std::max (winPeak, lv0);
                    const float line30 = echoTop * 0.0316f;      // 30 dB under the throw's loudest: the echoes have died away
                    underFor = lv0 < line30 ? underFor + n : 0;
                    if (thrown) { throwHeld = true; throwLeft = juce::roundToInt (10.0 * fsNow); }
                    else
                    {
                        throwLeft -= n;
                        // back as soon as this repeat has passed and the next would be under the line (each repeat falls by about as much as the last)
                        const float next = lastPeak > 0 && winPeak < lastPeak ? winPeak * (winPeak / lastPeak) : winPeak;
                        const bool passed = underFor >= (int64_t) (0.1 * fsNow);
                        if ((passed && next < line30 && lastPeak > 0) || (winPeak < line30 && lastPeak < line30 && lastPeak > 0) || throwLeft <= 0)
                            { throwHeld = false; echoTop = 0; }
                    }
                }
                if (throwHeld) duckTo = juce::Decibels::decibelsToGain (-throwDuckDb);
            }
            else { throwHeld = false; echoTop = 0; }
            if (duckTo != 1.0f || duckNow != 1.0f)
            {
                const float kd = 1.0f - (float) std::exp (-1.0 / ((duckTo < duckNow ? 0.015 : 0.06) * fsNow));
                for (int j = 0; j < n; ++j) { duckNow = toward (duckNow, duckTo, kd); a[j] *= duckNow; b[j] *= duckNow; }
            }
            gainOf (2, L, R, true, a, b);
        }
        else soloG[2] = to[2];
    }
    else soloTargets (soloG);

    // fit to my voice, checked on the look itself: what the look gives (before the gain after it) against the voice as it went in, lined
    // up, over everything since the look was chosen; every half second the gain after it is set by that, for 8 s, then it holds. Short
    // stretches say little (in the pauses the echoes and the space sound over a quiet voice), the whole since the choice says much.
    const float goutTo0 = fitting ? juce::Decibels::decibelsToGain (fitOutParam->convertFrom0to1 (fitOutParam->getValue()), -200.0f) : 1.0f;
    if (refineFrom >= 0 && playedN + n > refineFrom && fitting && fitPhase.load() == 2 && ! recorded.load() && real ("bypass") < 0.5f)
    {
        const int from = (int) std::max<int64_t> (0, refineFrom - playedN), len = n - from;
        float* dl = work.getWritePointer (0); float* dr = work.getWritePointer (1); rackDry.get (dl, dr, n, reported);
        const float* a[2] { dl + from, dr + from }; const float* b[2] { L + from, R + from };
        refIn.process (a, chans, len); refOut.process (b, chans, len);
        if (refineUntil < 0) refineUntil = refineFrom + juce::roundToInt (20.0 * fsNow);
        const int64_t step = juce::roundToInt (0.25 * fsNow), since = playedN + n - refineFrom;
        if (since >= 2 * step && (since / step) != ((since - n) / step))
        {
            // the estimate counts as one second of measuring: early on the measure has heard little (and the pauses fill with echoes)
            const float in = refIn.integrated(), out = refOut.integrated(), w = (float) since / (float) (since + 1.0 * fsNow);
            const float est = voiceLufs.load() - (fitLevel + riseFor (look));
            if (std::isfinite (in) && std::isfinite (out) && in > -70.0f && out > -70.0f && std::isfinite (est))
                fitOutParam->setValueNotifyingHost (fitOutParam->convertTo0to1 (juce::jlimit (-36.0f, 36.0f, est + w * ((in - out) - est))));
        }
        if (playedN + n >= refineUntil) { fitChecked = true; refineFrom = refineUntil = -1; }
    }
    // the gain after the look, on the whole of it (the path and what the sends add)
    const float goutTo = fitting ? juce::Decibels::decibelsToGain (fitOutParam->convertFrom0to1 (fitOutParam->getValue()), -200.0f) : goutTo0;
    if (goutTo == goutNow && goutNow != 1.0f) { juce::FloatVectorOperations::multiply (L, goutNow, n); juce::FloatVectorOperations::multiply (R, goutNow, n); }
    else if (goutTo != 1.0f || goutNow != 1.0f)
        for (int j = 0; j < n; ++j) { goutNow = toward (goutNow, goutTo, k); L[j] *= goutNow; R[j] *= goutNow; }
    { float pk = 0; for (int j = 0; j < n; ++j) pk = std::max (pk, std::max (std::abs (L[j]), std::abs (R[j])));
      const float d = juce::Decibels::gainToDecibels (pk, -200.0f); if (d > outPeak.load()) outPeak = d; }

    // bypassed, or the voice as recorded for A/B: the sound as it came in, as late as the Rack says it is
    const float byTo = real ("bypass") > 0.5f || recorded.load() ? 1.0f : 0.0f;
    if (byTo != 0.0f || bypassNow != 0.0f)
    {
        float* dl = work.getWritePointer (0); float* dr = work.getWritePointer (1); rackDry.get (dl, dr, n, reported);
        for (int j = 0; j < n; ++j)
        {
            bypassNow = toward (bypassNow, byTo, k); const float b = bypassNow;
            L[j] = b == 1.0f ? dl[j] : L[j] + b * (dl[j] - L[j]); R[j] = b == 1.0f ? dr[j] : R[j] + b * (dr[j] - R[j]);
        }
    }
    playedN += n;

    // the take: the input as late as the output, the output, the open stage
    if (lane)
    {
        float* a = scratch.getWritePointer (0); float* b = scratch.getWritePointer (1); rackDry.get (a, b, n, reported);
        auto db = [] (double p) { return (float) (10.0 * std::log10 (p + 1.0e-20)); };
        for (int j = 0; j < n; ++j)
        {
            sumIn += 0.5 * ((double) a[j] * a[j] + (double) b[j] * b[j]); sumOut += 0.5 * ((double) L[j] * L[j] + (double) R[j] * R[j]);
            // the output's air and body, two one-pole splits in a row, for the picture only
            const float m = 0.5f * (L[j] + R[j]);
            airZ[0] = m + airK * (airZ[0] - m); airZ[1] = airZ[0] + airK * (airZ[1] - airZ[0]); const float hi = m - airZ[1];
            bodyZ[0] = m + bodyK * (bodyZ[0] - m); bodyZ[1] = bodyZ[0] + bodyK * (bodyZ[1] - bodyZ[0]);
            sumAir += (double) hi * hi; sumBody += (double) bodyZ[1] * bodyZ[1];
            if (stageSeen) { sumSIn += sIn[j]; sumSOut += sOut[j]; }
            if (++framePos < frameLen) continue;
            TakeFrame f; f.in = std::max (-200.0f, db (sumIn / frameLen)); f.out = std::max (-200.0f, db (sumOut / frameLen));
            if (stageSeen && sumSIn / frameLen > 1.0e-10) f.stage = db (sumSOut / frameLen) - db (sumSIn / frameLen);
            f.air = std::max (-200.0f, db (sumAir / frameLen)); f.body = std::max (-200.0f, db (sumBody / frameLen)); f.s = sInFrame || wasS;
            int s1, z1, s2, z2; takeFifo.prepareToWrite (1, s1, z1, s2, z2); if (z1 > 0) takeBuf[(size_t) s1] = f; else if (z2 > 0) takeBuf[(size_t) s2] = f; takeFifo.finishedWrite (z1 + z2);
            framePos = 0; sumIn = sumOut = sumSIn = sumSOut = sumAir = sumBody = 0; sInFrame = false;
        }
    }
}

// ---- the lane --------------------------------------------------------------------------------------------------------------------------
juce::String RackProcessor::pathText() const
{
    juce::ValueTree t ("path");
    for (int p = 0; p < places; ++p) if (auto& s = shown[(size_t) p])
    {
        juce::ValueTree v ("stage"); v.setProperty ("place", p, nullptr); v.setProperty ("kind", s->kind, nullptr);
        v.setProperty ("listen", s->listen.kind, nullptr); v.setProperty ("listenTo", s->listen.kind >= Listen::inputOf ? s->listen.place : -1, nullptr);
        if (s->m.presets != nullptr) { v.setProperty ("preset", s->m.presets->current.name, nullptr); v.setProperty ("presetUser", s->m.presets->current.user, nullptr); }
        t.appendChild (v, nullptr);
    }
    return t.toXmlString (juce::XmlElement::TextFormat().singleLine().withoutHeader());
}

void RackProcessor::setPath (const juce::String& text)
{
    if (text == pathText()) return;
    struct Want { juce::String kind; Listen listen; juce::String preset; bool user = false; };
    std::array<Want, places> want;
    if (auto xml = juce::parseXML (text))
        for (auto* e : xml->getChildIterator())
        {
            const int p = e->getIntAttribute ("place", -1); if (p < 0 || p >= places || kindOf (e->getStringAttribute ("kind")) == nullptr) continue;
            want[(size_t) p] = { e->getStringAttribute ("kind"), { e->getIntAttribute ("listen", 0), e->getIntAttribute ("listenTo", -1) }, e->getStringAttribute ("preset"), e->getBoolAttribute ("presetUser") };
        }
    // keep what stands where it should; take a stage of the same kind from elsewhere before making one
    std::array<StagePtr, places> now; std::vector<StagePtr> spare;
    for (int p = 0; p < places; ++p)
    {
        auto& s = shown[(size_t) p];
        if (s != nullptr && s->kind == want[(size_t) p].kind) now[(size_t) p] = s; else if (s != nullptr) spare.push_back (s);
    }
    for (int p = 0; p < places; ++p)
    {
        const auto& w = want[(size_t) p]; if (w.kind.isEmpty() || now[(size_t) p] != nullptr) continue;
        auto it = std::find_if (spare.begin(), spare.end(), [&] (const StagePtr& s) { return s->kind == w.kind; });
        if (it != spare.end()) { now[(size_t) p] = *it; spare.erase (it); }
        else { auto s = std::make_shared<Stage> (w.kind); if (! s->m.proc || (int) s->params.size() > slots) continue; now[(size_t) p] = s; }
    }
    std::array<bool, places> moved {};
    for (int p = 0; p < places; ++p) { moved[(size_t) p] = now[(size_t) p] != shown[(size_t) p]; if (moved[(size_t) p]) for (auto* sp : slotParams[(size_t) p]) sp->aim (nullptr); }
    shown = now;
    for (int p = 0; p < places; ++p)
    {
        auto& s = shown[(size_t) p]; if (s == nullptr) { if (moved[(size_t) p]) target (p); continue; }
        auto l = want[(size_t) p].listen;
        if (l.kind < Listen::own || l.kind > Listen::outputOf || (l.kind >= Listen::inputOf && (l.place < 0 || l.place >= std::min (p, pathPlaces) || shown[(size_t) l.place] == nullptr))) l = {};
        if (! (s->listen == l)) { setListenOf (p, l); moved[(size_t) p] = true; }
        if (auto* ps = shown[(size_t) p]->m.presets; ps != nullptr && (ps->current.name != want[(size_t) p].preset || ps->current.user != want[(size_t) p].user))
            for (auto* q : ps->allPresets()) if (q->name == want[(size_t) p].preset && q->user == want[(size_t) p].user) { ps->current = *q; break; }
        if (moved[(size_t) p]) target (p);
    }
    publish();
}

int RackProcessor::pathCount() const { int n = 0; for (int i = 0; i < pathPlaces; ++i) n += shown[(size_t) i] != nullptr ? 1 : 0; return n; }
bool RackProcessor::canListen (int place) const { return place >= 0 && place < places && shown[(size_t) place] && shown[(size_t) place]->m.canListen; }
aemon::PluginState* RackProcessor::stagePresets (int place) const { return place >= 0 && place < places && shown[(size_t) place] ? shown[(size_t) place]->m.presets : nullptr; }
juce::String RackProcessor::presetOf (int place) const { auto* p = stagePresets (place); return p != nullptr ? p->current.name : juce::String(); }

int RackProcessor::slotOf (int place, const juce::String& id) const
{
    if (place < 0 || place >= places || shown[(size_t) place] == nullptr) return -1;
    const auto& ps = shown[(size_t) place]->params;
    for (size_t k = 0; k < ps.size(); ++k) if (ps[k]->getParameterID() == id) return (int) k;
    return -1;
}

int RackProcessor::changesFromPreset (int place) const
{
    auto* ps = stagePresets (place); if (ps == nullptr) return 0;
    const auto want = ps->snapshotOf (ps->current), now = aemon::ParamSnapshot::capture (ps->proc);
    int n = 0; for (size_t i = 0; i < want.values.size() && i < now.values.size(); ++i) n += std::abs (want.values[i].second - now.values[i].second) > 1.0e-6f ? 1 : 0;
    return n;
}

bool RackProcessor::loadStagePreset (int place, const juce::String& name)
{
    auto* ps = stagePresets (place); if (ps == nullptr) return false;
    for (auto* q : ps->allPresets()) if (q->name == name) { const auto p = *q; ps->loadPreset (p); return true; }
    return false;
}

void RackProcessor::resetStage (int place) { if (auto* ps = stagePresets (place)) { const auto p = ps->current; ps->loadPreset (p); } }
bool RackProcessor::stageOn (int place) const { return place >= 0 && place < places && shown[(size_t) place] && ! shown[(size_t) place]->off() && onParams[(size_t) place]->getValue() > 0.5f; }

float RackProcessor::takePeak (int place, bool out)
{
    if (place < 0 || place >= places || shown[(size_t) place] == nullptr) return 0.0f;
    auto& s = *shown[(size_t) place]; return (out ? s.peakOut : s.peakIn).exchange (0.0f);
}

std::vector<RackProcessor::TakeFrame> RackProcessor::popTakeFrames()
{
    std::vector<TakeFrame> v; const int n = takeFifo.getNumReady(); int s1, z1, s2, z2; takeFifo.prepareToRead (n, s1, z1, s2, z2);
    for (int i = 0; i < z1; ++i) v.push_back (takeBuf[(size_t) (s1 + i)]);
    for (int i = 0; i < z2; ++i) v.push_back (takeBuf[(size_t) (s2 + i)]);
    takeFifo.finishedRead (z1 + z2); return v;
}

// ---- state ---------------------------------------------------------------------------------------------------------------------------
void RackProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto st = apvts.copyState(); pluginState.writeTo (st);
    st.removeChild (st.getChildWithName ("path"), nullptr);
    juce::ValueTree path ("path");
    for (int p = 0; p < places; ++p) if (auto& s = shown[(size_t) p])
    {
        juce::ValueTree v ("stage"); v.setProperty ("place", p, nullptr); v.setProperty ("kind", s->kind, nullptr);
        v.setProperty ("listen", s->listen.kind, nullptr); v.setProperty ("listenTo", s->listen.place, nullptr);
        juce::MemoryBlock mb; s->m.proc->getStateInformation (mb); v.setProperty ("state", mb.toBase64Encoding(), nullptr);
        path.appendChild (v, nullptr);
    }
    st.appendChild (path, nullptr);
    // where the words found the controls they reach, so that they go back there after a reload
    st.removeChild (st.getChildWithName ("words"), nullptr);
    juce::ValueTree wd ("words");
    {
        const juce::SpinLock::ScopedLockType hold (aimLock);
        for (int a = 0; a < numAims; ++a)
            if (const auto& m = aims[(size_t) a]; m.known) { juce::ValueTree v ("aim"); v.setProperty ("id", m.id, nullptr); v.setProperty ("base", m.base, nullptr); wd.appendChild (v, nullptr); }
    }
    st.appendChild (wd, nullptr);
    // the look chosen and whether it was fitted: a session opened again is not fitted again
    st.setProperty ("look", look, nullptr); st.setProperty ("fitted", fitPhase.load() == 2, nullptr); st.setProperty ("fitChecked", fitChecked.load(), nullptr);
    if (auto xml = st.createXml()) copyXmlToBinary (*xml, dest);
}

void RackProcessor::setStateInformation (const void* data, int size)
{
    const auto xml = getXmlFromBinary (data, size); if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    auto t = juce::ValueTree::fromXml (*xml); const auto path = t.getChildWithName ("path").createCopy(); t.removeChild (t.getChildWithName ("path"), nullptr);
    const auto wd = t.getChildWithName ("words").createCopy(); t.removeChild (t.getChildWithName ("words"), nullptr);
    loadedBases.clear(); for (int i = 0; i < wd.getNumChildren(); ++i) loadedBases[wd.getChild (i).getProperty ("id").toString()] = (float) (double) wd.getChild (i).getProperty ("base", 0.0);
    for (auto& row : slotParams) for (auto* sp : row) sp->aim (nullptr);      // the old stages take nothing of the new state
    std::array<StagePtr, places> now;
    for (int i = 0; i < path.getNumChildren(); ++i)
    {
        const auto v = path.getChild (i); const int p = v.getProperty ("place", -1); const juce::String kind = v.getProperty ("kind").toString();
        if (p < 0 || p >= places || kindOf (kind) == nullptr || now[(size_t) p] != nullptr) continue;
        auto s = std::make_shared<Stage> (kind); if (! s->m.proc || (int) s->params.size() > slots) continue;
        juce::MemoryBlock mb; if (mb.fromBase64Encoding (v.getProperty ("state").toString())) s->m.proc->setStateInformation (mb.getData(), (int) mb.getSize());
        s->listen = { (int) v.getProperty ("listen", 0), (int) v.getProperty ("listenTo", -1) };
        if (s->listen.kind < Listen::own || s->listen.kind > Listen::outputOf || (s->listen.kind >= Listen::inputOf && (s->listen.place < 0 || s->listen.place >= std::min (p, pathPlaces)))) s->listen = {};
        now[(size_t) p] = s;
    }
    for (auto& s : now) if (s != nullptr && s->listen.kind >= Listen::inputOf && now[(size_t) s->listen.place] == nullptr) s->listen = {};
    look = juce::jlimit (-1, numLooks - 1, (int) t.getProperty ("look", -1)); fitPhase = (bool) t.getProperty ("fitted", false) ? 2 : 0; fitChecked = (bool) t.getProperty ("fitChecked", false);
    if (look >= 0) riseNow = looks()[(size_t) look].rise;
    for (auto id : { "look", "fitted", "fitChecked" }) t.removeProperty (id, nullptr);
    loading = true; apvts.replaceState (t); pluginState.readFrom (t); loading = false;
    for (int i = 0; i < numWords; ++i) wordSeen[i] = wordParams[i]->convertFrom0to1 (wordParams[i]->getValue()) / 100.0f;      // the stages were saved with them
    // the slots are the truth: the stages take their values
    shown = now;
    for (int p = 0; p < places; ++p)
    {
        const auto& s = shown[(size_t) p];
        for (int k = 0; k < slots; ++k)
        {
            auto* sp = slotParams[(size_t) p][(size_t) k];
            auto* tg = s != nullptr && k < (int) s->params.size() ? s->params[(size_t) k] : nullptr;
            sp->stageName = s != nullptr ? kindOf (s->kind)->name : nullptr;
            if (tg != nullptr && tg->getValue() != sp->getValue()) tg->setValueNotifyingHost (sp->getValue());      // only what the DAW moved since
            sp->aim (tg);
        }
    }
    { const juce::SpinLock::ScopedLockType hold (aimLock); numAims = 0; }      // the old stages are gone
    publish(); loadedBases.clear(); ++stateLoads;
    pluginState.slots[pluginState.abIndex] = pluginState.history.capture();      // A or B as it is now, the path with it
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new RackProcessor(); }
