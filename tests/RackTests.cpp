// Aemon Rack, step 3: the engine against the same plugins one after the other. Written before the engine was run. AGPL-3.0-or-later.
// Every number here is measured. `--quick` runs two rates and shorter takes.
#include "RackKit.h"
#include "CompProcessor.h"

namespace
{

// ---------------------------------------------------------------------------------------------------------------------------------------
void fits()
{
    size_t most = 0; String which; bool named = true, texts = true;
    for (auto& k : rack::kinds())
    {
        Alone a (k.id); if (a.prm.size() > most) { most = a.prm.size(); which = k.name; }
        RackProcessor r; if (! r.setStage (0, k.id)) { check (false, String ("A ") + k.name + " fits in a place", "refused"); continue; }
        for (size_t i = 0; i < a.prm.size(); ++i)
        {
            auto* s = r.slot (0, (int) i);
            named &= s->getName (200).contains (k.name) && s->getName (200).contains (a.prm[i]->getName (100));
            texts &= s->getText (0.37f, 50) == a.prm[i]->getText (0.37f, 50);
        }
    }
    check (most <= (size_t) rack::slots, "Every control of every stage has a slot", String ((int) most) + " controls at most (" + which + "), " + String (rack::slots) + " slots a place");
    check (named && texts, "Each slot carries its stage's name and text", named && texts ? "all of them" : "a slot shows something else");
}

void neutral()
{
    // which stages are bit-exact alone at their clean start: those must stay bit-exact together in the Rack
    StringArray clean; String none;
    for (auto& k : rack::kinds())
    {
        Alone a (k.id); if (a.load ("Clean start").startsWith ("Clean")) clean.add (k.id); else none << k.name << " ";
    }
    for (double fs : quick ? std::initializer_list<double> { 48000.0, 96000.0 } : std::initializer_list<double> { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
        for (int ch : { 1, 2 })
        {
            const auto in = voice (fs, quick ? 1.5 : 3.0, ch);
            { RackProcessor r; prep (r, fs, ch, 512); auto b = in; run (r, b, 512); const float d = maxDiff (b, in, ch); check (d == 0.0f && r.getLatencySamples() == 0, "Empty Rack " + khz (fs) + (ch == 1 ? " mono" : " stereo"), diffText (d) + ", latency " + String (r.getLatencySamples())); }
            // all in the path: on a send the echo and the space give only what they add, so they are never neutral there
            RackProcessor r; int place = 0;
            for (auto& k : clean) { if (place >= rack::pathPlaces) break; Alone a (k); a.load ("Clean start"); r.setStage (place, k); a.copyTo (r, place); ++place; }
            prep (r, fs, ch, 512); auto b = in; run (r, b, 512); const int lat = r.getLatencySamples(); const float d = maxDiff (b, in, ch, 0, lat);
            check (d == 0.0f, "Every stage at its clean start, " + khz (fs) + (ch == 1 ? " mono" : " stereo"), diffText (d) + " after the latency of " + String (lat) + " (" + String (clean.size()) + " stages)");
        }
    check (true, "Stages without a clean start", none.isEmpty() ? String ("none") : none.trim());
    // bypassed, with a whole vocal path that changes the sound
    for (double fs : { 48000.0, 96000.0 })
    {
        RackProcessor r; InRow w; buildVocal (r, w); r.apvts.getParameter ("bypass")->setValueNotifyingHost (1.0f);
        const auto in = voice (fs, 2.0); prep (r, fs, 2, 512); auto b = in; run (r, b, 512); const int lat = r.getLatencySamples();
        const float d = maxDiff (b, in, 2, 0, lat);
        check (d == 0.0f && lat > 0, "Rack bypassed " + khz (fs), diffText (d) + ", the input as late as the reported " + String (lat) + " samples");
    }
}

void alone()
{
    // each stage alone in the Rack, at its first vocal preset, is the plugin alone
    for (auto& k : rack::kinds())
    {
        const double fs = 48000; const auto in = voice (fs, 1.5);
        const bool send = String (k.id) == "delay" || String (k.id) == "reverb"; const int at = send ? rack::send1 : 0;
        Alone a (k.id); const auto preset = a.load(); if (send) a.set ("send", 1);
        RackProcessor r; r.setStage (at, k.id); a.copyTo (r, at);
        prep (*a.m.proc, fs, 2, 512); auto ref = in; run (*a.m.proc, ref, 512);
        if (send) for (int c = 0; c < 2; ++c) for (int i = 0; i < ref.getNumSamples(); ++i) ref.setSample (c, i, in.getSample (c, i) + ref.getSample (c, i));
        prep (r, fs, 2, 512); auto b = in; run (r, b, 512);
        const float d = maxDiff (b, ref, 2);
        check (d == 0.0f, String (k.name) + " alone in the Rack = the plugin alone", diffText (d) + " (" + preset + ")");
    }
}

void prefixes()
{
    // the vocal path built up one stage at a time: where a difference first appears, if one does
    const double fs = 48000; const auto in = voice (fs, 1.5);
    for (int m = 1; m <= vocalPath.size(); ++m)
    {
        RackProcessor r; InRow w;
        for (int i = 0; i < m; ++i) { auto a = std::make_unique<Alone> (vocalPath[i]); a->load(); r.setStage (i, vocalPath[i]); a->copyTo (r, i); w.path.push_back (std::move (a)); }
        w.prepare (fs, 2, 512); auto ref = in; w.render (ref, 2, 512); prep (r, fs, 2, 512); auto b = in; run (r, b, 512);
        const float d = maxDiff (b, ref, 2);
        check (d == 0.0f, "The first " + String (m) + " stages of the vocal path (to " + vocalPath[m - 1] + ") = in a row", diffText (d));
    }
}

void sendsBuilt()
{
    // the sends built up the same way: the echo alone, the space alone, both, then the echo fed into the space
    const double fs = 48000; const auto in = voice (fs, 1.5);
    struct Way { const char* name; bool echo, space; float g1, g2, gf; };
    for (auto way : { Way { "the echo at -3 dB", true, false, -3, 0, -60 }, Way { "the space at -6 dB", false, true, 0, -6, -60 }, Way { "both", true, true, -3, -6, -60 }, Way { "both, the echo into the space at -12 dB", true, true, -3, -6, -12 } })
    {
        RackProcessor r; InRow w;
        auto setDb = [&] (const char* id, float db) { auto* p = r.apvts.getParameter (id); p->setValueNotifyingHost (p->convertTo0to1 (db)); return Decibels::decibelsToGain (p->convertFrom0to1 (p->getValue()), -60.0f); };
        if (way.echo) { w.echo = std::make_unique<Alone> ("delay"); w.echo->load(); w.echo->set ("send", 1); r.setStage (rack::send1, "delay"); w.echo->copyTo (r, rack::send1); }
        if (way.space) { w.space = std::make_unique<Alone> ("reverb"); w.space->load(); w.space->set ("send", 1); r.setStage (rack::send2, "reverb"); w.space->copyTo (r, rack::send2); }
        w.g1 = setDb ("send1", way.g1); w.g2 = setDb ("send2", way.g2); w.gf = setDb ("feed", way.gf);
        w.prepare (fs, 2, 512); auto ref = in; w.render (ref, 2, 512); prep (r, fs, 2, 512); auto b = in; run (r, b, 512);
        const float d = maxDiff (b, ref, 2);
        check (d == 0.0f, String ("Sends: ") + way.name + " = the plugins added back", diffText (d));
    }
}

void inRow()
{
    // the vocal path and both sends: the Rack equals the plugins one after the other, at every rate and block size
    for (double fs : quick ? std::initializer_list<double> { 48000.0, 96000.0 } : std::initializer_list<double> { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
    {
        const auto in = voice (fs, quick ? 2.0 : 4.0);
        InRow w; RackProcessor r; buildVocal (r, w);
        w.prepare (fs, 2, 512); auto ref = in; w.render (ref, 2, 512);
        prep (r, fs, 2, 512); auto b = in; run (r, b, 512);
        const float d = maxDiff (b, ref, 2);
        check (d == 0.0f, "Vocal path and sends = the plugins in a row, " + khz (fs), diffText (d));
        check (r.getLatencySamples() == w.latency() && r.totalLatency() == w.latency(), "The DAW is told the whole delay, " + khz (fs), String (r.getLatencySamples()) + " samples, the plugins in a row " + String (w.latency()));
    }
    {
        const double fs = 48000; const auto in = voice (fs, quick ? 1.0 : 2.0);
        InRow w; RackProcessor probe; buildVocal (probe, w); w.prepare (fs, 2, 512); auto ref = in; w.render (ref, 2, 512);
        float worst = 0; String at;
        for (int block : { 1, 37, 512, 4096 })
        {
            InRow w2; RackProcessor r; buildVocal (r, w2); prep (r, fs, 2, block); auto b = in; run (r, b, block);
            const float d = maxDiff (b, ref, 2); if (d > worst) { worst = d; at = String (block); }
        }
        check (worst == 0.0f, "Same at block sizes 1, 37, 512, 4096", worst == 0.0f ? String ("difference 0") : diffText (worst) + " at " + at);
    }
    {
        const double fs = 48000; const auto in = voice (fs, 2.0, 1);
        InRow w; RackProcessor r; buildVocal (r, w); w.prepare (fs, 1, 512); auto ref = in; w.render (ref, 1, 512);
        prep (r, fs, 1, 512); auto b = in; run (r, b, 512);
        const float d = maxDiff (b, ref, 1);
        check (d == 0.0f, "Mono: vocal path and sends = the plugins in a row", diffText (d));
    }
}

void sends()
{
    // a send without an effect (the stage on it bypassed) at 0 dB adds back exactly the path: +6.02 dB, no comb
    for (const char* k : { "delay", "reverb" })
        for (double fs : { 48000.0, 96000.0 })
        {
            const auto in = voice (fs, 2.0);
            RackProcessor a; a.setStage (0, "tune"); a.setStage (1, "limiter"); prep (a, fs, 2, 512); auto pathOnly = in; run (a, pathOnly, 512);
            RackProcessor r; r.setStage (0, "tune"); r.setStage (1, "limiter");
            const int at = String (k) == "delay" ? rack::send1 : rack::send2; r.setStage (at, k); r.setControl (at, "bypass", 1);
            r.apvts.getParameter (at == rack::send1 ? "send1" : "send2")->setValueNotifyingHost (r.apvts.getParameter ("send1")->convertTo0to1 (0.0f));
            prep (r, fs, 2, 512); auto b = in; run (r, b, 512);
            float d = 0; for (int c = 0; c < 2; ++c) for (int i = 0; i < b.getNumSamples(); ++i) d = std::max (d, std::abs (b.getSample (c, i) - 2.0f * pathOnly.getSample (c, i)));
            check (d == 0.0f && a.getLatencySamples() > 0, String ("A bare send (") + k + ") at 0 dB adds +6.02 dB, " + khz (fs), diffText (d) + " against twice the path, the path " + String (a.getLatencySamples()) + " samples late");
        }
}

void mixAndDelta()
{
    const double fs = 48000; const auto in = voice (fs, 2.0);
    Alone c ("comp"); c.load(); prep (*c.m.proc, fs, 2, 512); auto wet = in; run (*c.m.proc, wet, 512); const int lat = c.m.proc->getLatencySamples();
    auto render = [&] (float mix, bool delta)
    {
        RackProcessor r; Alone a ("comp"); a.load(); r.setStage (0, "comp"); a.copyTo (r, 0);
        auto* m = r.apvts.getParameter ("mix1"); m->setValueNotifyingHost (m->convertTo0to1 (mix)); r.apvts.getParameter ("delta1")->setValueNotifyingHost (delta ? 1.0f : 0.0f);
        prep (r, fs, 2, 512); auto b = in; run (r, b, 512); return b;
    };
    auto expect = [&] (float m, bool delta)
    {
        AudioBuffer<float> e (2, in.getNumSamples());
        for (int ch = 0; ch < 2; ++ch) for (int i = 0; i < e.getNumSamples(); ++i)
        {
            const float d = i >= lat ? in.getSample (ch, i - lat) : 0.0f, w2 = wet.getSample (ch, i);
            const float mixed = m == 0.0f ? d : (m == 1.0f ? w2 : d + m * (w2 - d));
            e.setSample (ch, i, delta ? d - mixed : mixed);
        }
        return e;
    };
    for (auto [mix, delta] : { std::pair { 0.0f, false }, { 50.0f, false }, { 100.0f, false }, { 100.0f, true }, { 50.0f, true } })
    {
        const float d = maxDiff (render (mix, delta), expect (mix / 100.0f, delta), 2);
        check (d == 0.0f, "Mix " + String ((int) mix) + " %" + (delta ? ", hearing what it takes" : ""), diffText (d) + " against the plugin and its input, lined up");
    }
}

void listening()
{
    const double fs = 48000; const auto in = voice (fs, 2.0, 2, 2);
    // a compressor after a limiter, listening to the limiter's input (late by the limiter), then to the DAW's sidechain
    for (int kind : { (int) rack::Listen::inputOf, (int) rack::Listen::daw })
    {
        Alone lim ("limiter"); lim.load(); Alone comp ("comp"); comp.load(); comp.set ("extSc", 1);
        prep (*lim.m.proc, fs, 2, 512); prep (*comp.m.proc, fs, 2, 512, 2);
        const int L = lim.m.proc->getLatencySamples();
        AudioBuffer<float> ref (4, in.getNumSamples());
        for (int c = 0; c < 2; ++c) ref.copyFrom (c, 0, in, c, 0, in.getNumSamples());
        for (int c = 0; c < 2; ++c) for (int i = 0; i < in.getNumSamples(); ++i) ref.setSample (2 + c, i, i >= L ? in.getSample (kind == rack::Listen::daw ? 2 + c : c, i - L) : 0.0f);
        { AudioBuffer<float> v (ref.getArrayOfWritePointers(), 2, ref.getNumSamples()); run (*lim.m.proc, v, 512); }
        run (*comp.m.proc, ref, 512);
        RackProcessor r; r.setStage (0, "limiter"); lim.copyTo (r, 0); r.setStage (1, "comp"); comp.copyTo (r, 1);
        r.setListen (1, { kind, 0 });
        prep (r, fs, 2, 512, kind == rack::Listen::daw ? 2 : 0);
        auto b = in; if (kind != rack::Listen::daw) b.setSize (2, b.getNumSamples(), true);
        run (r, b, 512);
        const float d = maxDiff (b, ref, 2);
        check (d == 0.0f && r.listenOf (1).kind == kind, kind == rack::Listen::daw ? "A stage listening to the DAW's sidechain, lined up" : "A stage listening to an earlier stage's input, lined up", diffText (d) + ", the limiter " + String (L) + " samples late");
    }
}

void parameters()
{
    // every slot of every stage moves the control it carries exactly as the DAW moves it on the plugin alone
    int moved = 0, wrong = 0;
    for (auto& k : rack::kinds())
    {
        RackProcessor r; r.setStage (0, k.id); Alone a (k.id); auto* st = r.stageAt (0);
        std::vector<RangedAudioParameter*> sp; for (auto* p : st->getParameters()) if (auto* q = dynamic_cast<RangedAudioParameter*> (p)) sp.push_back (q);
        for (size_t i = 0; i < a.prm.size(); ++i) for (float v : { 0.0f, 0.29f, 0.71f, 1.0f })
        {
            r.slot (0, (int) i)->setValueNotifyingHost (v); a.prm[i]->setValueNotifyingHost (v); ++moved;
            wrong += sp[i]->getValue() != a.prm[i]->getValue();
        }
    }
    check (wrong == 0, "Every control of every stage through its slot", String (moved) + " moves, " + String (wrong) + " not as on the plugin alone");
    // automation while it plays: the threshold of the compressor and the send of the echo, moved every 20 blocks
    {
        const double fs = 48000; const auto in = voice (fs, 3.0);
        InRow w; RackProcessor r; buildVocal (r, w); w.prepare (fs, 2, 512); prep (r, fs, 2, 512);
        auto move = [] (int k) { return (float) ((k / 20) % 5) / 4.0f; };
        int thr = -1; for (size_t i = 0; i < w.path[4]->prm.size(); ++i) if (w.path[4]->prm[i]->getParameterID() == "thr") thr = (int) i;
        auto ref = in; w.render (ref, 2, 512, [&] (int k) { if (k % 20 == 0 && thr >= 0) w.path[4]->prm[(size_t) thr]->setValueNotifyingHost (move (k)); });
        auto b = in; run (r, b, 512, [&] (int k) { if (k % 20 == 0 && thr >= 0) r.slot (4, thr)->setValueNotifyingHost (move (k)); });
        const float d = maxDiff (b, ref, 2);
        check (thr >= 0 && d == 0.0f, "Automation while it plays = the same moves on the plugins", diffText (d));
    }
    // a stage that moves its own control (its window, its own preset): the slot follows, so the DAW and a save see it
    {
        RackProcessor r; r.setStage (0, "comp"); auto* st = r.stageAt (0); RangedAudioParameter* thr = nullptr; int at = -1;
        for (int i = 0; i < st->getParameters().size(); ++i) if (auto* q = dynamic_cast<RangedAudioParameter*> (st->getParameters()[i]); q->getParameterID() == "thr") { thr = q; at = i; }
        thr->setValueNotifyingHost (thr->convertTo0to1 (-31.5f));
        auto& ps = dynamic_cast<CompProcessor*> (st)->pluginState;
        const aemon::Preset* other = nullptr; for (auto* p : ps.allPresets()) if (p->name.startsWith ("Trap lead")) other = p;
        ps.loadPreset (*other);
        bool follows = true; int n = 0; for (auto* p : st->getParameters()) { follows &= r.slot (0, n)->getValue() == p->getValue(); ++n; }
        MemoryBlock mb; r.getStateInformation (mb); RackProcessor b; b.setStateInformation (mb.getData(), (int) mb.getSize());
        bool back = true; n = 0; for (auto* p : b.stageAt (0)->getParameters()) { back &= p->getValue() == st->getParameters()[n]->getValue(); ++n; }
        check (at >= 0 && follows && back, "A stage moving its own controls: its slots follow, a save keeps them", follows && back ? "all " + String (n) + " controls" : "a slot or a reload kept the old value");
    }
    // save and reload: the path, every slot, mixes, sends, listening, and the same sound from the first sample
    {
        const double fs = 48000; const auto in = voice (fs, 2.0);
        RackProcessor a; InRow w; buildVocal (a, w); a.setListen (4, { rack::Listen::inputOf, 1 });
        auto* m = a.apvts.getParameter ("mix3"); m->setValueNotifyingHost (0.4f);
        MemoryBlock mb; a.getStateInformation (mb);
        RackProcessor b; b.setStateInformation (mb.getData(), (int) mb.getSize());
        bool same = true; for (auto* p : a.getParameters()) if (auto* q = dynamic_cast<RangedAudioParameter*> (p)) same &= q->getValue() == b.apvts.getParameter (q->getParameterID())->getValue();
        for (int p = 0; p < rack::places; ++p) same &= a.kindAt (p) == b.kindAt (p) && a.listenOf (p) == b.listenOf (p);
        prep (a, fs, 2, 512); prep (b, fs, 2, 512); auto x = in, y = in; run (a, x, 512); run (b, y, 512);
        const float d = maxDiff (x, y, 2);
        check (same && d == 0.0f, "Save and reload exact", String (same ? "every slot, stage and route back" : "something did not come back") + ", " + diffText (d));
    }
}

void reloadEach()
{
    // save and reload, stage by stage, at its vocal preset
    const double fs = 48000; const auto in = voice (fs, 1.5);
    for (auto& k : rack::kinds())
    {
        RackProcessor a; Alone x (k.id); x.load(); a.setStage (0, k.id); x.copyTo (a, 0);
        MemoryBlock mb; a.getStateInformation (mb); RackProcessor b; b.setStateInformation (mb.getData(), (int) mb.getSize());
        prep (a, fs, 2, 512); prep (b, fs, 2, 512); auto p = in, q = in; run (a, p, 512); run (b, q, 512);
        const float d = maxDiff (p, q, 2);
        check (d == 0.0f, String ("Save and reload, ") + k.name, diffText (d));
        if (d != 0.0f)
        {
            // the plugin alone, saved and reloaded the same way, outside the Rack
            Alone u (k.id); u.load(); MemoryBlock m2; u.m.proc->getStateInformation (m2); Alone v (k.id); v.m.proc->setStateInformation (m2.getData(), (int) m2.getSize());
            prep (*u.m.proc, fs, 2, 512); prep (*v.m.proc, fs, 2, 512); auto p2 = in, q2 = in; run (*u.m.proc, p2, 512); run (*v.m.proc, q2, 512);
            std::printf ("      %s alone, outside the Rack, saved and reloaded: %s\n", k.name, diffText (maxDiff (p2, q2, 2)).toRawUTF8());
        }
    }
}

void changes()
{
    const double fs = 48000; const auto in = voice (fs, 4.0);
    // moving a stage before anything plays: the same as building the path in that order; each stage keeps its controls
    {
        RackProcessor a; InRow w; buildVocal (a, w, false); a.moveStage (4, 0);
        RackProcessor b; StringArray order { "comp", "tune", "rider", "eq", "deesser", "saturation", "imager", "limiter" };
        for (int i = 0; i < order.size(); ++i) { b.setStage (i, order[i]); for (auto& x : w.path) if (x->kind == order[i]) x->copyTo (b, i); }
        bool same = true; for (int p = 0; p < rack::pathPlaces; ++p) for (int k = 0; k < rack::slots; ++k) same &= a.slot (p, k)->getValue() == b.slot (p, k)->getValue();
        prep (a, fs, 2, 512); prep (b, fs, 2, 512); auto x = in, y = in; run (a, x, 512); run (b, y, 512);
        const float d = maxDiff (x, y, 2);
        check (same && d == 0.0f && a.kindAt (0) == "comp", "Moving a stage keeps its controls and sounds as built in that order", diffText (d));
    }
    // while it plays: a stage added, one moved, one taken out, the limiter's look-ahead changed, the bypass on and off. No jump, the delay told again
    {
        InRow w; RackProcessor r; buildVocal (r, w); prep (r, fs, 2, 512);
        auto steady = in; { InRow w2; RackProcessor s; buildVocal (s, w2); prep (s, fs, 2, 512); run (s, steady, 512); }
        float calm = 0; for (int c = 0; c < 2; ++c) for (int i = 1; i < steady.getNumSamples(); ++i) calm = std::max (calm, std::abs (steady.getSample (c, i) - steady.getSample (c, i - 1)));
        int look = -1; for (size_t i = 0; i < w.path[7]->prm.size(); ++i) if (w.path[7]->prm[i]->getParameterID() == "look") look = (int) i;
        std::vector<int> reported;
        auto b = in; run (r, b, 512, [&] (int k)
        {
            if (k == 40) r.setStage (8, "transient");
            if (k == 80) r.moveStage (8, 2);
            if (k == 120) r.setStage (2, "");
            if (k == 160 && look >= 0) r.slot (8, look)->setValueNotifyingHost (0.9f);      // the limiter, at 8 since the move
            if (k == 220) r.apvts.getParameter ("bypass")->setValueNotifyingHost (1.0f);
            if (k == 260) r.apvts.getParameter ("bypass")->setValueNotifyingHost (0.0f);
            if (k == 300) r.apvts.getParameter ("delta6")->setValueNotifyingHost (1.0f);      // the compressor
            if (k % 10 == 0) { r.service(); reported.push_back (r.getLatencySamples()); }
        });
        float jump = 0; for (int c = 0; c < 2; ++c) for (int i = 1; i < b.getNumSamples(); ++i) jump = std::max (jump, std::abs (b.getSample (c, i) - b.getSample (c, i - 1)));
        check (jump <= 1.25f * calm, "No jump on any change while it plays", "largest step " + String (jump, 4) + ", the steady path " + String (calm, 4));
        check (look >= 0 && r.getLatencySamples() == r.totalLatency() && reported.front() != reported.back(), "The DAW is told the new delay", String (reported.front()) + " samples, then " + String (r.getLatencySamples()) + " (the stages now " + String (r.totalLatency()) + ")");
    }
}

void cost()
{
    const double fs = 48000; const auto in = voice (fs, 10.0);
    InRow w; RackProcessor probe; buildVocal (probe, w); w.prepare (fs, 2, 512);
    InRow w2; RackProcessor r; buildVocal (r, w2); prep (r, fs, 2, 512);
    auto time = [&] (const std::function<void (AudioBuffer<float>&)>& f) { double best = 1e9; for (int t = 0; t < 3; ++t) { auto b = in; const auto t0 = Time::getHighResolutionTicks(); f (b); best = std::min (best, Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0)); } return 100.0 * best / 10.0; };
    double row = 0, rk = 0;
    for (int round = 0; round < 2; ++round)      // in turn, so that neither has the warmer machine
    {
        const double a = time ([&] (AudioBuffer<float>& b) { w.render (b, 2, 512); }), c = time ([&] (AudioBuffer<float>& b) { run (r, b, 512); });
        row = round == 0 ? a : std::min (row, a); rk = round == 0 ? c : std::min (rk, c);
    }
    for (auto& k : vocalPath)
    {
        Alone a (k); a.load(); prep (*a.m.proc, fs, 2, 512);
        std::printf ("      cost of %-10s alone: %6.2f %% of one core\n", k.toRawUTF8(), time ([&] (AudioBuffer<float>& b) { run (*a.m.proc, b, 512); }));
    }
    for (const char* start : { "", "Clean start" })
        for (bool send : { false, true })
        {
            Alone a ("delay"); const auto name = a.load (start); a.set ("send", send ? 1.0f : 0.0f); prep (*a.m.proc, fs, 2, 512);
            std::printf ("      cost of delay (%s, %s): %6.2f %% of one core\n", name.toRawUTF8(), send ? "on a send" : "in the path", time ([&] (AudioBuffer<float>& b) { run (*a.m.proc, b, 512); }));
        }
    for (const char* k : { "delay", "reverb" })
    {
        Alone a (k); a.load(); a.set ("send", 1); prep (*a.m.proc, fs, 2, 512);
        std::printf ("      cost of %-10s alone: %6.2f %% of one core\n", k, time ([&] (AudioBuffer<float>& b) { run (*a.m.proc, b, 512); }));
    }
    check (rk <= row * 1.03, "The Rack costs no more than the plugins in a row (+3 %)", "vocal path and sends, 48 kHz stereo: the Rack " + String (rk, 2) + " % of one core, the plugins in a row " + String (row, 2) + " %");
}
}

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI gui;
    for (int i = 1; i < argc; ++i) quick |= String (argv[i]) == "--quick";
    bool onlyCost = false; for (int i = 1; i < argc; ++i) onlyCost |= String (argv[i]) == "cost";      // the cost alone
    if (! onlyCost) { fits(); alone(); prefixes(); sendsBuilt(); neutral(); inRow(); sends(); mixAndDelta(); listening(); parameters(); reloadEach(); changes(); }
    cost();
    std::printf ("%s\n", failures == 0 ? "ALL PASSED" : (String (failures) + " FAILED").toRawUTF8());
    return failures == 0 ? 0 : 1;
}
