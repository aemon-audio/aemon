// Aemon Rack tests: what the engine tests and the lane tests share. AGPL-3.0-or-later.
#pragma once
#include "RackProcessor.h"
#include "EarVoices.h"
#include <cstdio>
#include <functional>

using namespace juce;
namespace
{
int failures = 0;
bool quick = false;
void check (bool ok, const String& name, const String& detail)
{
    std::printf ("%s  %s  (%s)\n", ok ? "PASS" : "FAIL", name.toRawUTF8(), detail.toRawUTF8());
    std::fflush (stdout);
    if (! ok) ++failures;
}
String khz (double fs) { return String (fs / 1000, 1) + " kHz"; }

/** A voice with S, T, SH and breaths, a little wider on the right. */
AudioBuffer<float> voice (double fs, double seconds, int ch = 2, int sideCh = 0)
{
    earvoice::Style st; st.seed = 7; const auto t = earvoice::rap (fs, seconds, st);
    const auto wet = earvoice::room (t.x, fs, -14, 9, 31);
    AudioBuffer<float> b (ch + sideCh, (int) t.x.size()); b.clear();
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        b.setSample (0, i, t.x[(size_t) i] + 0.3f * wet[(size_t) i]);
        if (ch > 1) b.setSample (1, i, 0.92f * t.x[(size_t) i] + 0.35f * wet[(size_t) std::max (0, i - 11)]);
        for (int c = 0; c < sideCh; ++c) b.setSample (ch + c, i, 0.6f * std::sin (2 * earvoice::pi * (55.0 + 30 * c) * i / fs) * (i % (int) (fs / 2) < fs / 8 ? 1.0f : 0.1f));      // a beat on the DAW's sidechain
    }
    return b;
}

void prep (AudioProcessor& p, double fs, int ch, int block, int sideCh = 0)
{
    AudioProcessor::BusesLayout l;
    l.inputBuses.add (ch == 1 ? AudioChannelSet::mono() : AudioChannelSet::stereo());
    l.outputBuses.add (ch == 1 ? AudioChannelSet::mono() : AudioChannelSet::stereo());
    if (p.getBusCount (true) > 1) l.inputBuses.add (sideCh == 2 ? AudioChannelSet::stereo() : AudioChannelSet::disabled());
    p.setBusesLayout (l); p.setRateAndBufferSizeDetails (fs, block); p.prepareToPlay (fs, block);
}

void run (AudioProcessor& p, AudioBuffer<float>& b, int block, const std::function<void (int)>& each = {})
{
    MidiBuffer m;
    for (int pos = 0, k = 0; pos < b.getNumSamples(); pos += block, ++k)
    {
        if (each) each (k);
        AudioBuffer<float> v (b.getArrayOfWritePointers(), b.getNumChannels(), pos, jmin (block, b.getNumSamples() - pos));
        p.processBlock (v, m);
    }
}

float maxDiff (const AudioBuffer<float>& a, const AudioBuffer<float>& b, int ch, int from = 0, int shift = 0)
{
    float w = 0;
    for (int c = 0; c < ch; ++c) for (int i = from + shift; i < a.getNumSamples(); ++i) w = std::max (w, std::abs (a.getSample (c, i) - b.getSample (c, i - shift)));
    return w;
}
String diffText (float d) { return d == 0.0f ? String ("difference 0") : "max difference " + String (d, 9); }

/** A plugin alone, as the reference. */
struct Alone
{
    explicit Alone (const String& k) : kind (k), m (rack::make (k)) { for (auto* p : m.proc->getParameters()) if (auto* r = dynamic_cast<RangedAudioParameter*> (p)) prm.push_back (r); }
    void set (const String& id, float v) { auto* p = m.apvts->getParameter (id); p->setValueNotifyingHost (p->convertTo0to1 (v)); }
    /** A factory preset whose name starts with `start`, or the first of the vocals. */
    String load (const String& start = {})
    {
        const aemon::Preset* pick = nullptr;
        for (auto* p : m.presets->allPresets()) if (! p->user && start.isNotEmpty() && p->name.startsWith (start)) { pick = p; break; }
        if (pick == nullptr && start.isEmpty()) for (auto* p : m.presets->allPresets()) if (! p->user && (p->category.containsIgnoreCase ("vocal") || p->name.containsIgnoreCase ("vocal")) && ! p->name.startsWith ("Clean")) { pick = p; break; }
        if (pick != nullptr) m.presets->loadPreset (*pick);
        return pick != nullptr ? pick->name : String ("default");
    }
    void copyTo (RackProcessor& r, int place) const { for (size_t k = 0; k < prm.size(); ++k) r.slot (place, (int) k)->setValueNotifyingHost (prm[k]->getValue()); }
    String kind; rack::Module m; std::vector<RangedAudioParameter*> prm;
};

/** The plugins one after the other, then the two sends added back as the Rack adds them. */
struct InRow
{
    std::vector<std::unique_ptr<Alone>> path; std::unique_ptr<Alone> echo, space; float g1 = 1, g2 = 1, gf = 0;
    void prepare (double fs, int ch, int block) { for (auto& a : path) prep (*a->m.proc, fs, ch, block); for (auto* a : { echo.get(), space.get() }) if (a) prep (*a->m.proc, fs, ch, block); }
    int latency() const { int n = 0; for (auto& a : path) n += a->m.proc->getLatencySamples(); return n; }
    void render (AudioBuffer<float>& b, int ch, int block, const std::function<void (int)>& each = {})
    {
        MidiBuffer m; AudioBuffer<float> e (2, block), s (2, block);
        for (int pos = 0, k = 0; pos < b.getNumSamples(); pos += block, ++k)
        {
            if (each) each (k);
            const int n = jmin (block, b.getNumSamples() - pos);
            AudioBuffer<float> v (b.getArrayOfWritePointers(), ch, pos, n);
            for (auto& a : path) a->m.proc->processBlock (v, m);
            AudioBuffer<float> ev (e.getArrayOfWritePointers(), ch, 0, n), sv (s.getArrayOfWritePointers(), ch, 0, n);
            if (echo) { for (int c = 0; c < ch; ++c) for (int i = 0; i < n; ++i) ev.setSample (c, i, g1 == 1.0f ? v.getSample (c, i) : g1 * v.getSample (c, i)); echo->m.proc->processBlock (ev, m); }
            if (space)
            {
                for (int c = 0; c < ch; ++c) for (int i = 0; i < n; ++i)
                {
                    float x = g2 == 1.0f ? v.getSample (c, i) : g2 * v.getSample (c, i);
                    if (echo && gf != 0.0f) x += gf == 1.0f ? ev.getSample (c, i) : gf * ev.getSample (c, i);
                    sv.setSample (c, i, x);
                }
                space->m.proc->processBlock (sv, m);
            }
            for (int c = 0; c < ch; ++c) for (int i = 0; i < n; ++i)
            {
                float y = v.getSample (c, i);
                if (echo) y += ev.getSample (c, i);
                if (space) y += sv.getSample (c, i);
                v.setSample (c, i, y);
            }
        }
    }
};

const StringArray vocalPath { "tune", "rider", "eq", "deesser", "comp", "saturation", "imager", "limiter" };
float dbg (float db) { return Decibels::decibelsToGain (db, -60.0f); }

/** The vocal path with its vocal presets and both sends, set the same way in the Rack (through its slots) and on the plugins alone. */
void buildVocal (RackProcessor& r, InRow& w, bool sends = true)
{
    for (int i = 0; i < vocalPath.size(); ++i)
    {
        auto a = std::make_unique<Alone> (vocalPath[i]); a->load();
        r.setStage (i, vocalPath[i]); a->copyTo (r, i); w.path.push_back (std::move (a));
    }
    if (! sends) return;
    w.echo = std::make_unique<Alone> ("delay"); w.echo->load(); w.echo->set ("send", 1);
    w.space = std::make_unique<Alone> ("reverb"); w.space->load(); w.space->set ("send", 1);
    r.setStage (rack::send1, "delay"); w.echo->copyTo (r, rack::send1);
    r.setStage (rack::send2, "reverb"); w.space->copyTo (r, rack::send2);
    // the gains the Rack's controls really hold (-3 dB is -2.999998 dB in a control in steps of 0.1 dB)
    auto setDb = [&] (const char* id, float db) { auto* p = r.apvts.getParameter (id); p->setValueNotifyingHost (p->convertTo0to1 (db)); return dbg (p->convertFrom0to1 (p->getValue())); };
    w.g1 = setDb ("send1", -3); w.g2 = setDb ("send2", -6); w.gf = setDb ("feed", -12);
}
}
