// Aemon Rack, step 4: the lane (Pro), which shows everything and so is also the test bench. Written before the lane was built. AGPL-3.0-or-later.
// Every number here is measured. `--quick` runs shorter takes; `--shots <folder>` also writes pictures of the lane.
#include "RackKit.h"
#include "RackEditor.h"
#include "CompProcessor.h"

namespace
{
String shotsDir;

/** Everything the DAW and undo see of a Rack: the path (kinds, listens, presets) and every value, to the last bit. */
struct Seen
{
    String path; std::vector<float> values;
    static Seen of (RackProcessor& r)
    {
        Seen s; s.path = r.pathText();
        for (auto* p : r.getParameters()) if (auto* q = dynamic_cast<RangedAudioParameter*> (p)) if (q->getParameterID() != "bypass") s.values.push_back (q->getValue());
        return s;
    }
    bool operator== (const Seen& o) const { return path == o.path && values == o.values; }
    bool operator!= (const Seen& o) const { return ! (*this == o); }
};

struct Lane
{
    RackProcessor r; std::unique_ptr<AudioProcessorEditor> base; RackEditor* ed = nullptr;
    void open() { base.reset (r.createEditor()); ed = dynamic_cast<RackEditor*> (base.get()); }
    void close() { base.reset(); ed = nullptr; }
};

/** The host as a DAW would be: playing, at a tempo. */
struct Host : AudioPlayHead
{
    double bpm = 140; bool known = true; int64_t at = 0; double fs = 48000;
    Optional<PositionInfo> getPosition() const override
    {
        if (! known) return {};
        PositionInfo p; p.setBpm (bpm); p.setIsPlaying (true); p.setTimeInSamples (at); p.setPpqPosition (at / fs * bpm / 60.0); p.setTimeSignature (TimeSignature { 4, 4 });
        return p;
    }
};

float largestStep (const AudioBuffer<float>& b, int ch)
{
    float w = 0; for (int c = 0; c < ch; ++c) for (int i = 1; i < b.getNumSamples(); ++i) w = std::max (w, std::abs (b.getSample (c, i) - b.getSample (c, i - 1)));
    return w;
}

// ---------------------------------------------------------------------------------------------------------------------------------------
/** The window only shows: open or closed, Simple or Pro, any stage open, the sound is the same to the last bit. */
void viewsSameSound()
{
    const double fs = 48000; const auto in = voice (fs, quick ? 3.0 : 6.0);
    InRow w1, w2; Lane a, b; buildVocal (a.r, w1); buildVocal (b.r, w2);
    prep (a.r, fs, 2, 512); prep (b.r, fs, 2, 512); b.open();
    auto x = in, y = in; run (a.r, x, 512);
    run (b.r, y, 512, [&] (int k)
    {
        if (k % 7 == 0) b.ed->open ((k / 7) % 10 < 8 ? (k / 7) % 10 : rack::send1 + (k / 7) % 2);
        if (k % 50 == 25) b.r.pluginState.ui.setProperty ("mode", (k / 50) % 2 ? "simple" : "pro", nullptr);
        b.ed->tickForTest();
    });
    const float d = maxDiff (x, y, 2);
    check (d == 0.0f, "Simple, Pro, closed, any stage open: the same sound", diffText (d));
    check (b.r.listening.load(), "The ear listens while the lane is open", b.r.listening.load() ? "yes" : "no");
    b.close();
    check (! b.r.listening.load(), "and stops when it closes", b.r.listening.load() ? "still listening" : "stopped");
}

/** Every hand on the lane is one undo step; 200 of them are kept; each undo gives back exactly what was there, path and values. */
void undo()
{
    Lane l; l.open(); auto& e = *l.ed; auto& r = l.r;
    prep (r, 48000, 2, 512);
    std::vector<Seen> states { Seen::of (r) };
    const StringArray kinds { "utility", "tune", "rider", "eq", "deesser", "comp", "multiband", "saturation", "transient", "lowend", "imager", "clipper", "limiter" };
    int presetTurn = 0;
    for (int i = 0; states.size() < 230; ++i)
    {
        const int n = r.pathCount();
        switch (i % 12)
        {
            case 0:  if (n < 8) e.addStage (kinds[(i / 12) % kinds.size()]); else e.removeStage (n - 1); break;
            case 1:  if (n > 0) e.setMix (i % n, (float) (10 + (i * 7) % 90)); break;
            case 2:  if (n > 1) e.move (0, n - 1); break;
            case 3:  if (n > 0) e.setSlot (n - 1, i % 3, (float) ((i * 37) % 100) / 100.0f); break;
            case 4:  if (n > 0) e.toggleDelta (i % n); break;
            case 5:  if (n > 0) e.toggleOn (i % n); break;
            case 6:  e.setSendDb (i % 3, (float) (-30 + (i * 5) % 30)); break;
            case 7:  if (n > 0) { auto* st = r.stagePresets (0); if (st != nullptr && ! st->factoryPresets.empty()) e.choosePreset (0, st->factoryPresets[(size_t) (++presetTurn % (int) st->factoryPresets.size())].name); } break;
            case 8:  for (int p = 1; p < n; ++p) if (r.canListen (p)) { const auto now = r.listenOf (p); e.listen (p, now.kind == rack::Listen::own ? rack::Listen { rack::Listen::outputOf, 0 } : rack::Listen {}); break; } break;
            case 9:  if (n > 1) e.replaceStage (1, kinds[(i / 12 + 5) % kinds.size()]); break;
            case 10: if (r.kindAt (rack::send1).isEmpty()) e.addSend (0, "delay"); else if (r.kindAt (rack::send2).isEmpty()) e.addSend (1, "reverb"); else e.removeStage (i % 2 ? rack::send1 : rack::send2); break;
            case 11: if (n > 0) { e.setSlot (0, 1, 0.25f); r.service(); if (auto s = Seen::of (r); s != states.back()) states.push_back (s); e.resetStage (0); } break;      // two hands, two steps
        }
        r.service();
        auto s = Seen::of (r); if (s != states.back()) states.push_back (s);
        if (i > 2000) break;
    }
    const int made = (int) states.size() - 1;
    int undone = 0; bool each = true; int firstWrong = -1;
    while (r.pluginState.history.canUndo())
    {
        e.undo(); ++undone; r.service();
        const bool ok = Seen::of (r) == states[(size_t) (made - undone)];
        if (! ok && firstWrong < 0)
        {
            firstWrong = undone; const auto now = Seen::of (r); const auto& want = states[(size_t) (made - undone)];
            if (now.path != want.path) std::printf ("      the path: %s\n      wanted:   %s\n", now.path.toRawUTF8(), want.path.toRawUTF8());
            std::vector<String> ids; for (auto* p : r.getParameters()) if (auto* q = dynamic_cast<RangedAudioParameter*> (p)) if (q->getParameterID() != "bypass") ids.push_back (q->getParameterID());
            for (size_t v = 0, shown = 0; v < now.values.size() && shown < 6; ++v) if (now.values[v] != want.values[v]) { ++shown; std::printf ("      %s: %.9f, wanted %.9f\n", ids[v].toRawUTF8(), now.values[v], want.values[v]); }
        }
        each &= ok;
        if (undone > 400) break;
    }
    check (made >= 205 && undone == 200, "Undo keeps 200 steps", String (made) + " changes made, " + String (undone) + " undone");
    check (each, "Each undo gives back exactly what was there: path, presets and every value", each ? "all 200" : "first wrong at undo " + String (firstWrong));
    // what an undo gives back sounds as the same path loaded fresh
    {
        MemoryBlock mb; r.getStateInformation (mb); RackProcessor f; f.setStateInformation (mb.getData(), (int) mb.getSize());
        const double fs = 48000; prep (r, fs, 2, 512); prep (f, fs, 2, 512);
        auto x = voice (fs, 3.0), y = x; run (r, x, 512); run (f, y, 512);
        const float d = maxDiff (x, y, 2);
        check (d == 0.0f && Seen::of (f) == Seen::of (r), "After 200 undos the Rack sounds as that path loaded fresh", diffText (d));
    }
    int redone = 0; bool back = true;
    while (r.pluginState.history.canRedo()) { e.redo(); ++redone; r.service(); back &= Seen::of (r) == states[(size_t) (made - 200 + redone)]; if (redone > 400) break; }
    check (redone == 200 && back, "Redo goes forward again, step by step", String (redone) + " redone" + (back ? ", each exact" : ", one differs"));
}

/** A and B each hold a whole path; switching is exact and is one undo step. */
void aAndB()
{
    Lane l; l.open(); auto& r = l.r; auto& e = *l.ed;
    InRow w; buildVocal (r, w); r.pluginState.copyAB();
    const auto a = Seen::of (r);
    e.switchAB (1); e.removeStage (3); e.addStage ("transient"); e.setMix (0, 40);
    const auto b = Seen::of (r);
    e.switchAB (0); const bool backA = Seen::of (r) == a;
    e.switchAB (1); const bool backB = Seen::of (r) == b;
    // saved with the session
    MemoryBlock mb; r.getStateInformation (mb); RackProcessor f; f.setStateInformation (mb.getData(), (int) mb.getSize());
    const bool savedB = Seen::of (f) == b; f.pluginState.switchAB (0);
    check (savedB && Seen::of (f) == a, "A and B are saved with the session", savedB ? "both back" : "B differs");
    e.undo(); const bool undoAB = Seen::of (r) == a;
    check (a != b && backA && backB && undoAB, "A and B hold whole paths, exact both ways, and the switch is undone in one step", String (backA ? "A exact" : "A differs") + ", " + (backB ? "B exact" : "B differs") + ", " + (undoAB ? "undo exact" : "undo differs"));
}

/** A path saved as one of my paths, opened again: exact. A stage saved as "my compressor" is a Compressor preset, the plugin alone has it too. */
void mine()
{
    const auto root = File::getSpecialLocation (File::tempDirectory).getChildFile ("aemon-rack-lane-test"); root.deleteRecursively(); root.createDirectory();
    aemon::PluginState::presetRoot() = root;
    const double fs = 48000; const auto in = voice (fs, 3.0);
    {
        Lane l; l.open(); auto& r = l.r; auto& e = *l.ed; InRow w; buildVocal (r, w);
        e.listen (5, { rack::Listen::outputOf, 1 });
        const auto saved = Seen::of (r);
        const bool ok = e.savePath ("Test path");
        e.removeStage (2); e.removeStage (2); e.addSend (0, "");
        const bool changed = Seen::of (r) != saved;
        const bool opened = e.openPath ("Test path");
        const auto back = Seen::of (r);
        RackProcessor f; InRow w2; buildVocal (f, w2); f.setListen (5, { rack::Listen::outputOf, 1 });
        prep (r, fs, 2, 512); prep (f, fs, 2, 512); auto x = in, y = in; run (r, x, 512); run (f, y, 512);
        const float d = maxDiff (x, y, 2);
        check (ok && changed && opened && back == saved && d == 0.0f, "A path saved as mine opens again exactly", String (ok ? "saved" : "not saved") + ", " + (opened ? "opened" : "not opened") + ", " + diffText (d));
        check (root.getChildFile ("Rack Presets").getNumberOfChildFiles (File::findFiles) == 1, "It is a Rack preset, in the Rack's own folder", root.getChildFile ("Rack Presets").getFullPathName());
    }
    {
        Lane l; l.open(); auto& r = l.r; auto& e = *l.ed; e.addStage ("comp");
        const int ratio = r.slotOf (0, "ratio"), thr = r.slotOf (0, "threshold");
        e.setSlot (0, thr, 0.3f); e.setSlot (0, ratio, 0.7f);
        const bool saved = e.saveStageAs (0, "My test compressor");
        CompProcessor alone; alone.pluginState.rescanUserPresets(); const aemon::Preset* p = nullptr;
        for (auto& q : alone.pluginState.userPresets) if (q.name == "My test compressor") p = &q;
        if (p != nullptr) alone.pluginState.loadPreset (*p);
        RackProcessor x; x.setStage (0, "comp"); for (int k = 0; k < (int) alone.getParameters().size(); ++k) if (auto* q = dynamic_cast<RangedAudioParameter*> (alone.getParameters()[k])) x.slot (0, k)->setValueNotifyingHost (q->getValue());
        prep (r, fs, 2, 512); prep (x, fs, 2, 512); auto a = in, b = in; run (r, a, 512); run (x, b, 512);
        const float d = maxDiff (a, b, 2);
        check (saved && p != nullptr && d == 0.0f, "\"Save as my compressor\" is a Compressor preset: the plugin alone finds it and sounds the same", String (p != nullptr ? "found" : "not found") + ", " + diffText (d));
    }
    // how far a stage is from its preset, and back
    {
        Lane l; l.open(); auto& r = l.r; auto& e = *l.ed; e.addStage ("deesser");
        auto* st = r.stagePresets (0); e.choosePreset (0, st->factoryPresets[1].name);
        const auto clean = Seen::of (r); const int none = r.changesFromPreset (0);
        std::vector<int> two0; for (int k = 0; k < rack::slots && two0.size() < 2; ++k) if (auto* t = r.slot (0, k)->target.load()) if (t->getParameterID() != "bypass" && dynamic_cast<AudioParameterFloat*> (t) != nullptr) two0.push_back (k);
        e.setSlot (0, two0[0], r.slot (0, two0[0])->getValue() > 0.5f ? 0.11f : 0.93f); e.setSlot (0, two0[1], r.slot (0, two0[1])->getValue() > 0.5f ? 0.11f : 0.93f);
        const int two = r.changesFromPreset (0);
        e.resetStage (0); const int after = r.changesFromPreset (0);
        check (none == 0 && two == 2 && after == 0 && Seen::of (r) == clean, "Changes from the preset are counted, and reset gives the preset back exactly", String (none) + ", then " + String (two) + ", after reset " + String (after));
        e.undo(); check (r.changesFromPreset (0) == 2, "Reset is one undo step", String (r.changesFromPreset (0)) + " changes after undo");
    }
    aemon::PluginState::presetRoot() = File(); root.deleteRecursively();
}

/** Solo: a stage alone (the others pass the sound, lined up), or a send alone (exactly what it adds). Not saved, not undone, never a click. */
void solo()
{
    const double fs = 48000; const auto in = voice (fs, quick ? 3.0 : 5.0);
    {
        Lane l; l.open(); InRow w; buildVocal (l.r, w); l.ed->solo (4);
        RackProcessor f; InRow w2; buildVocal (f, w2); for (int i = 0; i < 8; ++i) if (i != 4) f.apvts.getParameter ("mix" + String (i + 1))->setValueNotifyingHost (0.0f);
        f.setStage (rack::send1, ""); f.setStage (rack::send2, "");
        prep (l.r, fs, 2, 512); prep (f, fs, 2, 512); auto x = in, y = in; run (l.r, x, 512); run (f, y, 512);
        const int shift = l.r.getLatencySamples() - f.getLatencySamples();
        const float d = maxDiff (x, y, 2, 0, shift);
        check (shift >= 0 && d == 0.0f, "Solo a stage: only it acts, the others pass the sound, the sends are quiet", diffText (d) + ", lined up as late as the whole Rack");
    }
    {
        // the path alone, then each send alone: they add up to the whole, to the last bit
        auto render = [&] (int soloed)
        {
            RackProcessor r; InRow w; buildVocal (r, w); r.setSolo (soloed); prep (r, fs, 2, 512); auto b = in; run (r, b, 512); return b;
        };
        RackProcessor p; InRow w; buildVocal (p, w); p.setSolo (-2);      // -2: the path alone, without the sends
        prep (p, fs, 2, 512); auto pa = in; run (p, pa, 512);
        const auto whole = render (-1), e = render (rack::send1), s = render (rack::send2);
        float d = 0; for (int c = 0; c < 2; ++c) for (int i = 0; i < whole.getNumSamples(); ++i) d = std::max (d, std::abs (whole.getSample (c, i) - ((pa.getSample (c, i) + e.getSample (c, i)) + s.getSample (c, i))));
        check (d == 0.0f, "Solo a send: exactly what it adds (the path alone, and each send alone, add up to the whole)", diffText (d));
    }
    {
        Lane l; l.open(); InRow w; buildVocal (l.r, w); prep (l.r, fs, 2, 512);
        auto steady = in; { RackProcessor s; InRow w2; buildVocal (s, w2); prep (s, fs, 2, 512); run (s, steady, 512); }
        const auto before = Seen::of (l.r); const bool undoBefore = l.r.pluginState.history.canUndo();
        auto b = in; run (l.r, b, 512, [&] (int k) { if (k % 40 == 20) l.ed->solo (k / 40 % 2 ? -1 : (k / 80) % 8); if (k == 300) l.ed->solo (rack::send2); if (k == 340) l.ed->solo (-1); });
        check (largestStep (b, 2) <= 1.25f * largestStep (steady, 2), "No click when solo goes on or off", "largest step " + String (largestStep (b, 2), 4) + ", the steady path " + String (largestStep (steady, 2), 4));
        check (Seen::of (l.r) == before && l.r.pluginState.history.canUndo() == undoBefore, "Solo is for listening: not a setting, not an undo step", "nothing else changed");
        l.ed->solo (3); MemoryBlock mb; l.r.getStateInformation (mb); RackProcessor f; f.setStateInformation (mb.getData(), (int) mb.getSize());
        check (f.soloOf() == -1, "and not saved with the session", f.soloOf() == -1 ? "opens without solo" : "opens soloed");
    }
}

/** A stage switched off (its dot) passes the sound as late as it is, so nothing after it moves in time; on and off never click. */
void onOff()
{
    const double fs = 48000; const auto in = voice (fs, quick ? 3.0 : 5.0);
    Lane l; l.open(); InRow w; buildVocal (l.r, w, false); l.ed->toggleOn (2);
    RackProcessor f; InRow w2; buildVocal (f, w2, false); f.apvts.getParameter ("mix3")->setValueNotifyingHost (0.0f);
    prep (l.r, fs, 2, 512); prep (f, fs, 2, 512); auto x = in, y = in; run (l.r, x, 512); run (f, y, 512);
    const float d = maxDiff (x, y, 2, (int) fs);
    check (! l.r.stageOn (2) && l.r.getLatencySamples() == f.getLatencySamples() && d == 0.0f, "A stage off passes the sound lined up (as its mix at 0)", diffText (d) + " after the first second");
    // a stage switched on and off every 30 blocks, against the steady path in each of the two states it moves between
    for (int place : { 4, 2 })      // the Compressor (the level changes most), the EQ
    {
        auto steadyIn = [&] (bool on) { auto o = in; Lane s; InRow w3; buildVocal (s.r, w3, false); s.open(); if (! on) s.ed->toggleOn (place); prep (s.r, fs, 2, 512); run (s.r, o, 512); return largestStep (o, 2); };
        const float calm = std::max (steadyIn (true), steadyIn (false));
        Lane t; InRow w4; buildVocal (t.r, w4, false); t.open(); prep (t.r, fs, 2, 512);
        auto b = in; run (t.r, b, 512, [&] (int k) { if (k % 30 == 15) t.ed->toggleOn (place); });
        check (largestStep (b, 2) <= 1.25f * calm, "No click when a stage goes on or off (" + String (place == 4 ? "Compressor" : "EQ") + ")", "largest step " + String (largestStep (b, 2), 4) + ", the steady path on or off " + String (calm, 4));
    }
}

/** What the lane shows of the sound: each stage's peaks in and out, the take (the last 12 s) with what the open stage does to it, lined up. */
void meters()
{
    const double fs = 48000; const auto in = voice (fs, 4.0);
    {
        Lane l; InRow w; buildVocal (l.r, w, false); prep (l.r, fs, 2, 512); w.prepare (fs, 2, 512); l.open();
        auto x = in; run (l.r, x, 512);
        // the plugins in a row, with the peaks before and after each
        std::vector<float> pin (8, 0.0f), pout (8, 0.0f); auto y = in; MidiBuffer m;
        for (int pos = 0; pos < y.getNumSamples(); pos += 512)
        {
            AudioBuffer<float> v (y.getArrayOfWritePointers(), 2, pos, jmin (512, y.getNumSamples() - pos));
            for (size_t i = 0; i < w.path.size(); ++i) { pin[i] = std::max (pin[i], v.getMagnitude (0, v.getNumSamples())); w.path[i]->m.proc->processBlock (v, m); pout[i] = std::max (pout[i], v.getMagnitude (0, v.getNumSamples())); }
        }
        bool same = true; for (int i = 0; i < 8; ++i) same &= l.r.takePeak (i, false) == pin[(size_t) i] && l.r.takePeak (i, true) == pout[(size_t) i];
        check (same, "Each stage's meters: its peaks in and out, as the plugins in a row have them", same ? "all 8 exact" : "one differs");
    }
    {
        // a stage that takes 6 dB, then a limiter that does nothing, each 2 ms late or more: the take shows each where it acts
        Lane l; l.r.setStage (0, "utility"); l.r.setControl (0, "gain", -6.0f); l.r.setStage (1, "limiter"); prep (l.r, fs, 2, 512); l.open();
        l.ed->open (0); auto x = in; run (l.r, x, 512);
        auto frames = l.r.popTakeFrames(); float worst6 = 0, worstIO = 0; int used = 0;
        for (auto& f : frames) if (f.in > -50.0f && f.stage > -900.0f) { worst6 = std::max (worst6, std::abs (f.stage + 6.0f)); worstIO = std::max (worstIO, std::abs ((f.out - f.in) + 6.0f)); ++used; }
        check (used > 100 && worst6 <= 0.01f, "The take: what the open stage does, frame by frame (6 dB taken)", String (used) + " frames, worst " + String (worst6, 4) + " dB off");
        check (worstIO <= 0.1f, "In and out of the Rack lined up on the take (a limiter late by " + String (l.r.latencyOf (1)) + " samples)", "worst " + String (worstIO, 4) + " dB off");
        l.ed->open (1); run (l.r, x, 512); frames = l.r.popTakeFrames(); float worst0 = 0; used = 0;
        for (auto& f : frames) if (f.in > -50.0f && f.stage > -900.0f) { worst0 = std::max (worst0, std::abs (f.stage)); ++used; }
        check (used > 100 && worst0 <= 0.1f, "A stage that does nothing reads nothing, though it is late", String (used) + " frames, worst " + String (worst0, 4) + " dB");
        l.ed->tickForTest(); check (l.ed->takeCaption().startsWith ("Limiter on the take"), "The take says which stage it shows", l.ed->takeCaption());
    }
}

/** The one ear at the bottom of the lane: what it says is what the ear alone hears on the same input; tempo is the DAW's. */
void ear()
{
    const double fs = 48000; const auto in = voice (fs, quick ? 8.0 : 16.0);
    for (int ch : { 2, 1 })
    {
        Lane l; InRow w; buildVocal (l.r, w); Host host; l.r.setPlayHead (&host); prep (l.r, fs, ch, 512); l.open();
        AudioBuffer<float> x (ch, in.getNumSamples()); for (int c = 0; c < ch; ++c) x.copyFrom (c, 0, in, c, 0, in.getNumSamples());
        auto keep = x;
        run (l.r, x, 512, [&] (int k) { host.at = (int64_t) k * 512; });
        aemon::ear::Ear alone; alone.prepare (fs, ch); aemon::ear::Host h; h.known = true; h.bpm = 140;
        int breaths = 0, ss = 0; int64_t lastBreath = -1; bool wasS = false;
        alone.process (keep.getReadPointer (0), ch > 1 ? keep.getReadPointer (1) : nullptr, keep.getNumSamples(), h, [&] (aemon::ear::Part p, const aemon::ear::Heard& hd)
        {
            if (p == aemon::ear::Part::breath && hd.breath && hd.breathFrom != lastBreath) { ++breaths; lastBreath = hd.breathFrom; }
            if (p == aemon::ear::Part::s) { if (hd.isS && ! wasS) ++ss; wasS = hd.isS; }
        });
        const auto& a = alone.now(); const auto& e = l.r.ear;
        const bool same = e.root.load() == a.root && e.minor.load() == a.minor && e.claimed.load() == a.keyClaimed && e.voice.load() == a.voice
                       && e.breaths.load() == breaths && e.ss.load() == ss && e.shortTerm.load() == (float) a.shortTerm && e.integrated.load() == (float) a.integrated && e.truePeak.load() == (float) a.truePeak;
        check (same && breaths > 0 && ss > 0, "The lane's ear is the ear alone on the same input (" + String (ch == 1 ? "mono" : "stereo") + ")",
               "key " + String (a.root) + (a.minor ? " minor" : " major") + (a.keyClaimed ? " (sure)" : "") + ", " + String (breaths) + " breaths, " + String (ss) + " S, " + String (a.integrated, 2) + " LUFS");
        check (e.bpm.load() == 140.0 && e.hostKnown.load(), "Tempo exactly the DAW's", String (e.bpm.load(), 3) + " BPM");
        l.ed->tickForTest(); check (l.ed->earLine().contains ("140 BPM from the DAW"), "and the lane says so", l.ed->earLine());
    }
    {
        Lane l; InRow w; buildVocal (l.r, w); Host host; host.known = false; l.r.setPlayHead (&host); prep (l.r, fs, 2, 512); l.open();
        auto x = in; run (l.r, x, 512); l.ed->tickForTest();
        check (! l.r.ear.hostKnown.load() && ! l.ed->earLine().contains ("BPM"), "No tempo from the DAW: none is guessed", l.ed->earLine());
    }
    {
        // Tune's voice setting reaches the ear
        Lane l; l.r.setStage (0, "tune"); l.r.setControl (0, "voice", 2.0f); prep (l.r, fs, 2, 512);
        check (l.r.earLowest() == 130.0, "Tune's voice setting goes to the ear", String (l.r.earLowest(), 0) + " Hz");
    }
}

/** The delay of the whole Rack and its CPU, shown as measured. */
void delayAndCpu()
{
    const double fs = 48000; const auto in = voice (fs, 6.0);
    Lane l; InRow w; buildVocal (l.r, w); prep (l.r, fs, 2, 512); l.open();
    auto x = in; const auto t0 = Time::getHighResolutionTicks(); run (l.r, x, 512); const double took = Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0);
    l.ed->tickForTest();
    const String ms = String (1000.0 * l.r.getLatencySamples() / fs, 1) + " ms";
    check (l.ed->delayText().contains (ms), "The whole delay is shown as the DAW is told it", l.ed->delayText() + " (told: " + String (l.r.getLatencySamples()) + " samples)");
    const double outside = 100.0 * took / 6.0, inside = l.r.cpu.load();
    check (inside > 0.0 && std::abs (inside - outside) <= std::max (0.25 * outside, 0.5), "The CPU shown is the CPU measured", String (inside, 2) + " % shown, " + String (outside, 2) + " % timed from outside");
}

/** Every stage opens in the lane with all its controls, and the lane draws at every size without a window inside a window. */
void window()
{
    Lane l; l.open(); auto& e = *l.ed; bool all = true; String missing;
    for (auto& k : rack::kinds())
    {
        l.r.setStage (0, k.id); e.open (0); e.tickForTest();
        int own = 0; for (auto* p : l.r.stageAt (0)->getParameters()) if (auto* q = dynamic_cast<RangedAudioParameter*> (p)) if (q->getParameterID() != "bypass") ++own;
        if (e.controlsShown() != own) { all = false; missing << k.name << " " << e.controlsShown() << "/" << own << " "; }
    }
    check (all, "Every stage opens in the lane with all its controls (15 kinds)", all ? "every control of every stage" : missing);
    // a full lane, drawn
    {
        Lane f; InRow w; buildVocal (f.r, w); prep (f.r, 48000, 2, 512); f.open(); f.ed->open (4);
        auto x = voice (48000, 4.0); run (f.r, x, 512, [&] (int) { f.ed->tickForTest(); });
        bool drawn = true;
        for (float scale : { 1.0f, 2.0f })
        {
            for (auto [wd, ht] : { std::pair { 1120, 700 }, std::pair { 1680, 1050 } })
            {
                f.base->setSize (wd, ht); auto img = f.base->createComponentSnapshot (f.base->getLocalBounds(), true, scale);
                drawn &= img.isValid() && img.getWidth() == roundToInt (wd * scale);
                if (shotsDir.isNotEmpty() && scale == 1.0f) { File d (shotsDir); d.createDirectory(); auto file = d.getChildFile ("rack-lane-" + String (wd) + ".png"); file.deleteFile(); FileOutputStream os (file); PNGImageFormat().writeImageToStream (img, os); std::printf ("      wrote %s\n", file.getFullPathName().toRawUTF8()); }
            }
        }
        check (drawn, "The lane draws at 1x and 2x, small and large", drawn ? "4 pictures" : "a picture failed");
        check (f.ed->rowText (4).contains ("Compressor") && f.ed->rowText (rack::send1).contains ("Delay"), "Each line says its stage", f.ed->rowText (4) + " | " + f.ed->rowText (rack::send1));
    }
}

/** The lane open, the ear listening, the vocal path and sends: what it costs, against the plugins in a row. */
void cost()
{
    const double fs = 48000; const auto in = voice (fs, 10.0);
    InRow w; RackProcessor probe; buildVocal (probe, w); w.prepare (fs, 2, 512);
    Lane l; InRow w2; buildVocal (l.r, w2); prep (l.r, fs, 2, 512); l.open();
    aemon::ear::Ear alone; alone.prepare (fs, 2);
    auto time = [&] (const std::function<void (AudioBuffer<float>&)>& f) { double best = 1e9; for (int t = 0; t < 3; ++t) { auto b = in; const auto t0 = Time::getHighResolutionTicks(); f (b); best = std::min (best, Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0)); } return 100.0 * best / 10.0; };
    double row = 0, rk = 0, er = 0;
    for (int round = 0; round < 2; ++round)
    {
        const double a = time ([&] (AudioBuffer<float>& b) { w.render (b, 2, 512); }), c = time ([&] (AudioBuffer<float>& b) { run (l.r, b, 512); });
        const double d = time ([&] (AudioBuffer<float>& b) { alone.process (b.getReadPointer (0), b.getReadPointer (1), b.getNumSamples(), {}, [] (aemon::ear::Part, const aemon::ear::Heard&) {}); });
        row = round == 0 ? a : std::min (row, a); rk = round == 0 ? c : std::min (rk, c); er = round == 0 ? d : std::min (er, d);
    }
    check (rk <= (row + er) * 1.03, "With the lane open the Rack costs no more than the plugins in a row and the ear (+3 %)",
           "the Rack " + String (rk, 2) + " %, in a row " + String (row, 2) + " %, the ear " + String (er, 2) + " % of one core");
}
}

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI gui;
    aemon::Shell::delayCards = false;
    for (int i = 1; i < argc; ++i) { quick |= String (argv[i]) == "--quick"; if (String (argv[i]) == "--shots" && i + 1 < argc) shotsDir = argv[i + 1]; }
    bool onlyCost = false; for (int i = 1; i < argc; ++i) onlyCost |= String (argv[i]) == "cost";      // the cost alone, for runs measured one after another
    if (! onlyCost) { viewsSameSound(); undo(); aAndB(); mine(); solo(); onOff(); meters(); ear(); delayAndCpu(); window(); }
    cost();
    std::printf ("%s\n", failures == 0 ? "ALL PASSED" : (String (failures) + " FAILED").toRawUTF8());
    return failures == 0 ? 0 : 1;
}
