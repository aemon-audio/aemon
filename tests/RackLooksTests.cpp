// Aemon Rack, step 6: Looks and fit to my voice. Written before the looks were built. AGPL-3.0-or-later.
// Every number here is measured, never listened to. `--quick` runs shorter takes and fewer voices; `--shots <folder>` writes pictures.
#include "RackKit.h"
#include "RackEditor.h"
#include "aemon_Loudness.h"
#include "PerceptKit.h"

namespace
{
String shotsDir; bool throwDebug = false;

struct View
{
    RackProcessor r; std::unique_ptr<AudioProcessorEditor> base; RackEditor* ed = nullptr;
    void open() { base.reset (r.createEditor()); ed = dynamic_cast<RackEditor*> (base.get()); }
};

float largestStep (const AudioBuffer<float>& b, int ch, int from = 1, int to = -1)
{
    float w = 0; if (to < 0 || to > b.getNumSamples()) to = b.getNumSamples();
    for (int c = 0; c < ch; ++c) for (int i = std::max (1, from); i < to; ++i) w = std::max (w, std::abs (b.getSample (c, i) - b.getSample (c, i - 1)));
    return w;
}

/** Plays in real time until `until` seconds of the take (a DAW playing), then as fast as it can: what the Rack measures in the background
    on the voice heard takes the time it would take while you listen. */
struct RealTime
{
    explicit RealTime (double untilSeconds) : until (untilSeconds) {}
    double until; const double t0 = Time::getMillisecondCounterHiRes();
    void at (int block, double fs) { const double audio = block * 512.0 / fs; if (audio > until) return; const double wait = audio * 1000.0 - (Time::getMillisecondCounterHiRes() - t0); if (wait > 1) Thread::sleep ((int) wait); }
};

/** Integrated loudness (BS.1770, gated) of a stretch of a buffer, as the Utility meter reads it. */
float lufs (const AudioBuffer<float>& b, int from, int to, double fs)
{
    aemon::LoudnessMeter m; m.prepare (fs, b.getNumChannels()); from = jlimit (0, b.getNumSamples(), from); to = jlimit (from, b.getNumSamples(), to);
    const float* ch[2] { b.getReadPointer (0) + from, b.getReadPointer (b.getNumChannels() > 1 ? 1 : 0) + from };
    for (int i = 0; i < to - from; i += 512) { const float* c2[2] { ch[0] + i, ch[1] + i }; m.process (c2, b.getNumChannels(), jmin (512, to - from - i)); }
    return m.getIntegrated();
}

/** Test voices: spoken, rapped high and fast, melodic and low; at quiet (-20 dB), normal and hot (+8 dB), as the ear's tests have them. */
struct Voice { String name; AudioBuffer<float> b; };
std::vector<Voice> voices (double fs, double seconds)
{
    std::vector<Voice> v;
    earvoice::Style a; a.seed = 3; earvoice::Style b; b.pitch = 210; b.formant = 1.15; b.sFreq = 8200; b.seed = 8; b.syllable = 0.13;
    earvoice::Style c; c.pitch = 95; c.formant = 0.9; c.sFreq = 6200; c.seed = 12; c.melodic = true; c.breathDb = -30;
    const std::vector<std::pair<const char*, earvoice::Style>> styles { { "spoken", a }, { "rapped, high and fast", b }, { "melodic rap, low", c } };
    for (size_t s = 0; s < (quick ? 1 : styles.size()); ++s)
    {
        const auto t = earvoice::rap (fs, seconds, styles[s].second); const auto wet = earvoice::room (t.x, fs, -16, 14, 77);
        for (double lv : { -20.0, 0.0, 8.0 })
        {
            Voice x; x.name = String (styles[s].first) + (lv < 0 ? ", quiet" : (lv > 0 ? ", hot" : ", normal")); x.b.setSize (2, (int) t.x.size());
            const float g = Decibels::decibelsToGain ((float) lv);
            for (int i = 0; i < x.b.getNumSamples(); ++i)
            {
                x.b.setSample (0, i, jlimit (-1.0f, 1.0f, g * (t.x[(size_t) i] + 0.25f * wet[(size_t) i])));
                x.b.setSample (1, i, jlimit (-1.0f, 1.0f, g * (0.95f * t.x[(size_t) i] + 0.3f * wet[(size_t) std::max (0, i - 13)])));
            }
            v.push_back (std::move (x));
        }
    }
    return v;
}

std::vector<float> values (RackProcessor& r)
{
    std::vector<float> v; for (auto* p : r.getParameters()) if (auto* q = dynamic_cast<RangedAudioParameter*> (p)) if (q->getParameterID() != "bypass") v.push_back (q->getValue());
    return v;
}
struct Seen
{
    String path; std::vector<float> v;
    static Seen of (RackProcessor& r) { return { r.pathText(), values (r) }; }
    bool operator== (const Seen& o) const { return path == o.path && v == o.v; }
};
float realOf (RackProcessor& r, const char* id) { auto* p = r.apvts.getParameter (id); return p->convertFrom0to1 (p->getValue()); }

// ---------------------------------------------------------------------------------------------------------------------------------------
/** Twelve looks, with the plan's names, each with a sentence; style names only. */
void lookList()
{
    const StringArray want { "Trap lead", "Trap ad-libs", "Melodic rap", "Drill", "Boom bap", "R&B runs", "Clean pop", "Cloud", "Afro", "Whisper", "Hook stack", "As recorded" };
    StringArray got; bool sentences = true;
    for (auto& l : rack::looks()) { got.add (l.name); sentences &= l.sentence.length() > 20; }
    check (got == want && rack::numLooks == 12, "Twelve looks, with the plan's names", got.joinIntoString (", "));
    check (sentences, "Each look says what it is in a sentence", rack::looks()[0].sentence);
}

/** A look sets the path, the sends and where the six words start; choosing one is one undo step, and undo gives back what was there. */
void lookSets()
{
    View v; prep (v.r, 48000, 2, 512); v.open();
    bool ok = true; String bad;
    for (int i = 0; i < rack::numLooks; ++i)
    {
        const auto& l = rack::looks()[(size_t) i];
        const auto before = Seen::of (v.r);
        v.ed->chooseLook (i);
        bool same = (int) l.path.size() == v.r.pathCount();
        for (size_t k = 0; k < l.path.size() && same; ++k) same = v.r.kindAt ((int) k) == l.path[k].kind && v.r.presetOf ((int) k).startsWith (l.path[k].preset);
        same &= v.r.kindAt (rack::send1) == l.echo.kind && v.r.kindAt (rack::send2) == l.space.kind;
        for (int w = 0; w < rack::numWords; ++w) same &= std::abs (v.r.wordAt (w) - l.words[w]) < 0.01f;
        same &= v.r.lookChosen() == i;
        v.ed->undo(); const bool back = Seen::of (v.r) == before;
        v.ed->redo();
        if (! same || ! back) { ok = false; bad << l.name << (same ? "" : " (not as the look says)") << (back ? "" : " (undo not exact)") << "; "; }
    }
    check (ok, "Each look sets the path, the sends and the words' start; one undo step, undone exactly", ok ? "12 of 12" : bad);
}

/** "As recorded" adds nothing: the voice comes out as it went in, to the last bit, fit on. */
void asRecorded (const AudioBuffer<float>& in)
{
    View v; prep (v.r, 48000, 2, 512); v.open();
    for (int i = 0; i < rack::numLooks; ++i) if (rack::looks()[(size_t) i].name == "As recorded") v.ed->chooseLook (i);
    AudioBuffer<float> b (in); run (v.r, b, 512);
    const float d = maxDiff (b, in, 2, 0, v.r.getLatencySamples());
    check (d == 0.0f && v.r.getLatencySamples() == 0 && realOf (v.r, "fitIn") == 0.0f && realOf (v.r, "fitOut") == 0.0f, "\"As recorded\": the voice as it went in, fit on", diffText (d));
}

/** Fit to my voice: after the first seconds of voice it says so; into the look the voice is brought to the look's level, after it back
    to its own loudness. Switched off, the look is exactly as it is made. */
void fit (const std::vector<Voice>& vs)
{
    const double fs = 48000; bool said = true, timely = true, near = true; String worst; float worstLu = 0, latest = 0;
    for (auto& x : vs)
    {
        View v; prep (v.r, fs, 2, 512); v.open(); v.ed->chooseLook (0);
        AudioBuffer<float> b (x.b); float fittedAt = -1;
        run (v.r, b, 512, [&] (int k) { if (fittedAt < 0 && v.r.fitNow().phase == 2) fittedAt = (float) (k * 512 / fs); });
        said &= v.ed->fitText().containsIgnoreCase ("fitted") && v.ed->fitText().contains ("dB");
        timely &= fittedAt > 0 && fittedAt <= 3.5f; latest = std::max (latest, fittedAt);
        const int late = v.r.getLatencySamples(), from = (int) (4 * fs);
        const float lu = lufs (b, from + late, b.getNumSamples(), fs) - lufs (x.b, from, b.getNumSamples() - late, fs);
        if (std::abs (lu) > std::abs (worstLu)) { worstLu = lu; worst = x.name; }
        near &= std::abs (lu) <= 1.0f;
    }
    check (said && timely, "Fit to my voice: done by itself on the first seconds heard, and it says so", "fitted after " + String (latest, 2) + " s at the latest (bar: the first 3 s of voice, +0.5 s for the path's delay)");
    check (near, "Fitted, the look comes out as loud as the voice went in (within 1 LU)", "worst " + String (worstLu, 2) + " LU, " + worst);

    // switched off: the look as it is made, to the last bit
    View a, b; prep (a.r, fs, 2, 512); prep (b.r, fs, 2, 512); a.open(); b.open();
    b.ed->setFit (false); a.ed->setFit (false); a.ed->chooseLook (0); b.ed->chooseLook (0);
    AudioBuffer<float> x (vs[0].b), y (vs[0].b); run (a.r, x, 512); run (b.r, y, 512);
    const bool unity = realOf (a.r, "fitIn") == 0.0f && realOf (a.r, "fitOut") == 0.0f;
    check (unity && maxDiff (x, y, 2) == 0.0f && a.ed->fitText().containsIgnoreCase ("off"), "Fit switched off: no gain added, it says so", unity ? "0 dB in, 0 dB out" : "a gain stayed");
}

/** The grid: after 3 s of your voice every look can be played on it, and they all come out at the same loudness. */
void grid (const std::vector<Voice>& vs)
{
    const double fs = 48000; float worstSpread = 0, worstReady = 0, worstStep = 0; String spreadAt; bool ready = true, smooth = true;
    for (auto& x : vs)
    {
        if (x.name.contains ("hot") && quick) continue;
        std::vector<float> lu;
        for (int i = 0; i < rack::numLooks; ++i)
        {
            View v; prep (v.r, fs, 2, 512); v.open();
            AudioBuffer<float> b (x.b); float readyAt = -1; const int chooseAt = (int) (3.0 * fs / 512); RealTime rt (6.0);
            run (v.r, b, 512, [&] (int k)
            {
                rt.at (k, fs);
                if (readyAt < 0 && v.ed->cardsReady() == rack::numLooks) readyAt = (float) (k * 512 / fs);
                if (k == chooseAt) v.ed->chooseLook (i);
            });
            ready &= readyAt >= 0 && readyAt <= 3.0f; worstReady = std::max (worstReady, readyAt < 0 ? 99.0f : readyAt);
            const int late = v.r.getLatencySamples(), from = (int) (4.0 * fs);
            lu.push_back (lufs (b, from + late, b.getNumSamples(), fs) - lufs (x.b, from, b.getNumSamples() - late, fs));
            // no glitch where the look changes: the largest step there is no larger than the voice's own through that look
            const int at = chooseAt * 512;
            const float sw = largestStep (b, 2, at, at + (int) (0.3 * fs)), steady = largestStep (b, 2, (int) (5 * fs), b.getNumSamples());
            const float rel = sw / std::max (1.0e-6f, steady); worstStep = std::max (worstStep, rel); smooth &= sw <= 1.25f * steady + 0.01f;
        }
        const float spread = *std::max_element (lu.begin(), lu.end()) - *std::min_element (lu.begin(), lu.end());
        if (spread > worstSpread) { worstSpread = spread; spreadAt = x.name + " ("; for (auto v : lu) spreadAt << String (v, 2) << " "; spreadAt = spreadAt.trim() + ")"; }
    }
    check (ready, "All twelve looks playable on your voice within 3 s of listening", "ready after " + String (worstReady, 2) + " s at the latest");
    check (worstSpread <= 0.5f, "The twelve looks come out at the same loudness, within 0.5 LU", "widest spread " + String (worstSpread, 2) + " LU, " + spreadAt);
    check (smooth, "Changing the look while it plays: no glitch", "largest step at the change " + String (worstStep, 2) + " x the steady one (at most 1.25)");
}

/** The pad (darker / brighter, closer / further) and the two faders (held, thrown) are the words, each one undo step. */
void padAndFaders()
{
    View v; prep (v.r, 48000, 2, 512); v.open(); v.ed->chooseLook (0);
    v.ed->setPad (40, -30); const bool pad = std::abs (v.r.wordAt (2) - 40) < 0.01f && std::abs (v.r.wordAt (4) + 30) < 0.01f;
    v.ed->setHeld (25); v.ed->setThrown (-50); const bool faders = std::abs (v.r.wordAt (1) - 25) < 0.01f && std::abs (v.r.wordAt (5) + 50) < 0.01f;
    v.ed->undo(); v.ed->undo(); const bool undone = std::abs (v.r.wordAt (1) - rack::looks()[0].words[1]) < 0.01f;
    check (pad && faders && undone, "The pad and the two faders move the words (bright, space, held, thrown), one undo step each",
           String (v.r.wordAt (2), 1) + ", " + String (v.r.wordAt (4), 1) + ", undone to " + String (v.r.wordAt (1), 1));
}

/** A/B against the voice as recorded, at the same loudness: exactly the voice, lined up; never saved. */
void ab (const AudioBuffer<float>& in)
{
    const double fs = 48000;
    View v; prep (v.r, fs, 2, 512); v.open();
    // the look heard over four seconds, then the voice as recorded: a second alone mostly measures the echoes in the pauses
    AudioBuffer<float> b (in); const int chooseAt = (int) (3.0 * fs / 512), abAt = (int) (8.0 * fs / 512); RealTime rt (6.0);
    run (v.r, b, 512, [&] (int k) { rt.at (k, fs); if (k == chooseAt) v.ed->chooseLook (0); if (k == abAt) v.ed->hearRecorded (true); });
    const int late = v.r.getLatencySamples(), from = abAt * 512 + (int) (0.2 * fs);      // after the switch's fade (8 ms time constant, settled to the last bit by about 0.1 s)
    float d = 0; for (int c = 0; c < 2; ++c) for (int i = from; i < b.getNumSamples(); ++i) d = std::max (d, std::abs (b.getSample (c, i) - in.getSample (c, i - late)));
    if (std::getenv ("AEMON_DEBUG")) for (int c = 0; c < 2; ++c) for (int i = from; i < b.getNumSamples(); ++i) if (std::abs (b.getSample (c, i) - in.getSample (c, i - late)) == d) std::printf ("   at %.4f s ch %d: out %.9f in %.9f (late %d, fit out %.3f)\n", i / fs, c, b.getSample (c, i), in.getSample (c, i - late), late, realOf (v.r, "fitOut"));
    // each against the voice over the same stretch (speech is not equally loud from one second to the next)
    const float look = lufs (b, (int) (4 * fs) + late, abAt * 512, fs) - lufs (in, (int) (4 * fs), abAt * 512 - late, fs), recorded = lufs (b, from, b.getNumSamples(), fs) - lufs (in, from - late, b.getNumSamples() - late, fs);
    MemoryBlock st; v.r.getStateInformation (st); RackProcessor q; q.setStateInformation (st.getData(), (int) st.getSize());
    check (d == 0.0f && std::abs (look - recorded) <= 0.5f && ! q.hearingRecorded(), "A/B: the voice as recorded, exactly, as loud as the look; never saved",
           diffText (d) + ", the look " + String (look, 2) + " LU from the voice, as recorded " + String (recorded, 2));
}

/** Mine: a look saved as mine is in the Mine row and opens again exactly. */
void mine (const AudioBuffer<float>& in)
{
    View v; prep (v.r, 48000, 2, 512); v.open(); v.ed->setFit (false); v.ed->chooseLook (3); v.ed->setHeld (40);
    const bool saved = v.ed->saveLook ("Test look 6");
    const auto names = v.ed->mineNames();
    View w; prep (w.r, 48000, 2, 512); w.open(); w.ed->setFit (false); const bool opened = w.ed->chooseMine ("Test look 6");
    AudioBuffer<float> a (in), b (in); run (v.r, a, 512); run (w.r, b, 512);
    const float d = maxDiff (a, b, 2);
    check (saved && names.contains ("Test look 6") && opened && d == 0.0f && w.r.pathText() == v.r.pathText(), "Mine: a look saved as mine is in the Mine row and opens again exactly", diffText (d));
}

/** Looks, Simple and Pro: the same sound; Looks opens first. Saved and reloaded with a look chosen and fitted: exact, and not fitted again. */
void viewsAndState (const AudioBuffer<float>& in)
{
    const double fs = 48000;
    View v; prep (v.r, fs, 2, 512); v.open();
    const bool first = v.ed->looksShown();
    AudioBuffer<float> b (in); run (v.r, b, 512, [&] (int k) { if (k == 10) v.ed->chooseLook (6); });      // fitted on the way
    AudioBuffer<float> x (in), y (in), z (in);
    MemoryBlock st; v.r.getStateInformation (st);
    auto again = [&] (AudioBuffer<float>& o, const char* mode)
    {
        View q; q.r.setStateInformation (st.getData(), (int) st.getSize()); prep (q.r, fs, 2, 512); q.r.pluginState.ui.setProperty ("mode", mode, nullptr);
        q.open(); run (q.r, o, 512);
        return q.r.fitNow().phase;
    };
    const int p1 = again (x, "looks"), p2 = again (y, "simple"), p3 = again (z, "pro");
    const float d = std::max (maxDiff (x, y, 2), maxDiff (x, z, 2));
    check (first, "Looks opens first", first ? "the grid" : "another view");
    check (d == 0.0f, "Looks, Simple and Pro: the same sound", diffText (d));
    check (p1 == 2 && p2 == 2 && p3 == 2, "Saved and reloaded fitted: still fitted, not fitted again", String (p1) + " " + String (p2) + " " + String (p3));
}

/** The Rack's new controls can be automated and come back from a saved session. */
void automatable()
{
    RackProcessor r; bool ok = true; StringArray ids { "fit", "fitIn", "fitOut" };
    for (auto& id : ids) { auto* p = r.apvts.getParameter (id); ok &= p != nullptr && p->isAutomatable(); }
    check (ok, "Fit, the gain into the look and the gain after it: automatable", ids.joinIntoString (", "));
}

void draws()
{
    View v; prep (v.r, 48000, 2, 512); v.open(); v.ed->chooseLook (0); bool drawn = true;
    for (int wd : { 1120, 1680 }) for (float scale : { 1.0f, 2.0f })
    {
        v.base->setSize (wd, wd * 700 / 1120); auto img = v.base->createComponentSnapshot (v.base->getLocalBounds(), true, scale); drawn &= img.isValid();
        if (shotsDir.isNotEmpty() && scale == 1.0f) { File d (shotsDir); d.createDirectory(); auto f = d.getChildFile ("rack-looks-" + String (wd) + ".png"); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os); }
    }
    check (drawn && v.ed->looksShown() && v.ed->lookSentence().isNotEmpty(), "The looks grid draws at 1x and 2x, small and large, with the chosen look's sentence", v.ed->lookSentence());
}
}

double heldSpread (const AudioBuffer<float>& in, const AudioBuffer<float>& out, double fs, int late);

// ---- step 7: the three agreements ----------------------------------------------------------------------------------------------------
void setOn (RackProcessor& r, const char* id, bool on) { auto* p = r.apvts.getParameter (id); p->setValueNotifyingHost (on ? 1.0f : 0.0f); }
/** Energy in a band, in dB, over the samples of the take where `which` holds (lined up by `late`). */
double bandIn (const AudioBuffer<float>& b, double fs, double lo, double hi, const std::vector<bool>& which, int late)
{
    double e = 1e-20;
    for (int c = 0; c < b.getNumChannels(); ++c)
    {
        IIRFilter h1, h2, l1, l2; if (lo > 0) { h1.setCoefficients (IIRCoefficients::makeHighPass (fs, lo)); h2.setCoefficients (IIRCoefficients::makeHighPass (fs, lo)); }
        if (hi > 0) { l1.setCoefficients (IIRCoefficients::makeLowPass (fs, hi)); l2.setCoefficients (IIRCoefficients::makeLowPass (fs, hi)); }
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            float x = b.getSample (c, i); if (lo > 0) x = h2.processSingleSampleRaw (h1.processSingleSampleRaw (x)); if (hi > 0) x = l2.processSingleSampleRaw (l1.processSingleSampleRaw (x));
            const int at = i - late; if (at >= 0 && at < (int) which.size() && which[(size_t) at]) e += (double) x * x;
        }
    }
    return 10 * std::log10 (e);
}
struct Marked { AudioBuffer<float> b; std::vector<bool> s, vowel; };
Marked markedVoice (double fs, double seconds)
{
    earvoice::Style st; st.seed = 7; const auto t = earvoice::rap (fs, seconds, st); Marked m; m.b.setSize (2, (int) t.x.size());
    for (int i = 0; i < m.b.getNumSamples(); ++i) { m.b.setSample (0, i, t.x[(size_t) i]); m.b.setSample (1, i, t.x[(size_t) i]); }
    m.s.assign (t.x.size(), false); m.vowel.assign (t.x.size(), false);
    for (auto& k : t.marks) for (int i = std::max (0, k.from); i < std::min ((int) t.x.size(), k.to); ++i) { if (k.kind == 's' || k.kind == 'S') m.s[(size_t) i] = true; if (k.kind == 'v') m.vowel[(size_t) i] = true; }
    return m;
}

/** Every agreement: a switch of its own, automatable, off when the Rack starts; each look says which it turns on. */
void agreementSwitches()
{
    RackProcessor r; bool ok = true;
    for (int i = 0; i < rack::numAgreements; ++i) { auto* p = r.apvts.getParameter ("agree" + String (i + 1)); ok &= p != nullptr && p->isAutomatable() && p->getValue() < 0.5f; }
    View v; prep (v.r, 48000, 2, 512); v.open(); v.ed->chooseLook (0); bool fromLook = true;
    for (int i = 0; i < rack::numAgreements; ++i) fromLook &= v.r.agreementOn (i) == rack::looks()[0].agree[i];
    v.ed->setAgreement (1, false); const bool one = ! v.r.agreementOn (1); v.ed->undo(); const bool back = v.r.agreementOn (1) == rack::looks()[0].agree[1];
    check (ok && fromLook && one && back, "Three agreements, each its own switch: automatable, off at the start, set by a look, one undo step", ok ? "agree1 .. agree3" : "a switch is missing");
}

/** (1) The De-esser knows the EQ added air: it judges S against the voice before the EQ's lift. Then the EQ and the De-esser in that order
    give the S and the air of the De-esser judging first: S within 1 dB, the air on vowels within 0.5 dB. */
void agreementAir()
{
    const double fs = 48000; const auto m = markedVoice (fs, quick ? 6 : 10);
    auto render = [&] (bool deesserFirst, bool agree)
    {
        RackProcessor r; Alone eq ("eq"), de ("deesser"); eq.load ("Vocal: more air"); de.load ("Vocal: smooth");
        const int e = deesserFirst ? 1 : 0, d = deesserFirst ? 0 : 1;
        r.setStage (e, "eq"); eq.copyTo (r, e); r.setStage (d, "deesser"); de.copyTo (r, d);
        setOn (r, "agree1", agree); prep (r, fs, 2, 512); AudioBuffer<float> b (m.b); run (r, b, 512);
        return std::pair { bandIn (b, fs, 5000, 10000, m.s, r.getLatencySamples()), bandIn (b, fs, 7000, 0, m.vowel, r.getLatencySamples()) };
    };
    const auto ref = render (true, false), off = render (false, false), on = render (false, true);
    check (std::abs (on.first - ref.first) <= 1.0 && std::abs (on.second - ref.second) <= 0.5, "Agreement 1: the De-esser knows the EQ added air",
           "S " + String (on.first - ref.first, 2) + " dB from the De-esser judging first (off: " + String (off.first - ref.first, 2) + "), air on vowels " + String (on.second - ref.second, 2) + " (off: " + String (off.second - ref.second, 2) + ")");
}

/** (2) The Compressor leaves what the Rider evened: less gain reduction for the same evenness, and the words score not lower. */
void agreementEven()
{
    const double fs = 48000; const auto in = voice (fs, quick ? 6 : 10);
    struct R { double taken = 0, spread = 0, words = 0; };
    auto render = [&] (bool agree)
    {
        RackProcessor r; InRow w; buildVocal (r, w, false); setOn (r, "agree2", agree); prep (r, fs, 2, 512);
        r.listening = true; r.watch = 4;      // the Compressor's place: what it takes, frame by frame
        AudioBuffer<float> b (in); std::vector<RackProcessor::TakeFrame> fr; run (r, b, 512, [&] (int) { auto f = r.popTakeFrames(); fr.insert (fr.end(), f.begin(), f.end()); });
        // how much it squeezes: each frame of the words under the frames it touches least (its 95th percentile), on average; its
        // automatic level moves the whole up again, so the average of what it does alone says nothing
        R x; std::vector<float> st; for (auto& f : fr) if (f.stage > -900 && f.in > -45) st.push_back (f.stage);
        if (! st.empty()) { auto s2 = st; std::sort (s2.begin(), s2.end()); const float top = s2[(size_t) (0.95 * (double) (s2.size() - 1))]; for (auto v : st) x.taken += top - v; x.taken /= (double) st.size(); }
        const int late = r.getLatencySamples(); x.spread = heldSpread (in, b, fs, late);
        std::vector<float> c (in.getReadPointer (0), in.getReadPointer (0) + in.getNumSamples() - late), h (b.getReadPointer (0) + late, b.getReadPointer (0) + b.getNumSamples());
        x.words = percept::words (c, h, fs);
        return x;
    };
    const auto off = render (false), on = render (true);
    check (on.taken < off.taken - 0.3 && on.spread <= off.spread + 0.02 && on.words >= off.words - 0.002, "Agreement 2: the Compressor leaves what the Rider evened",
           "the Compressor takes " + String (on.taken, 2) + " dB on average (off " + String (off.taken, 2) + "), spread " + String (on.spread, 3) + " (off " + String (off.spread, 3) + "), words " + String (on.words, 3) + " (off " + String (off.words, 3) + ")");
}

/** (3) The Reverb steps back when the Delay is thrown: the echoes of a throw at least 6 dB clearer of reverb, the reverb back within 300 ms
    of the echoes' end, without a click. */
void agreementThrow()
{
    const double fs = 48000; const auto in = voice (fs, 9.0); const int from = (int) (3.0 * fs), to = (int) (3.4 * fs);
    auto render = [&] (bool agree, int solo)
    {
        RackProcessor r; Alone eq ("eq"); eq.load ("Vocal: clearer"); r.setStage (0, "eq"); eq.copyTo (r, 0);
        r.setStage (rack::send1, "delay"); r.setStage (rack::send2, "reverb");
        Alone d ("delay"), v ("reverb");
        d.load ("Last word on a send"); v.load ("Trap lead on a send"); d.set ("send", 1); v.set ("send", 1); d.copyTo (r, rack::send1); v.copyTo (r, rack::send2);
        setOn (r, "agree3", agree); r.setSolo (solo); prep (r, fs, 2, 512);
        // on a send, a throw is the send ridden up on the last word (as the Delay's preset for a send says)
        auto* s1 = r.apvts.getParameter ("send1");
        AudioBuffer<float> b (in); run (r, b, 512, [&] (int k) { const int at = k * 512; s1->setValueNotifyingHost (s1->convertTo0to1 (at >= from && at < to ? 0.0f : -60.0f)); });
        return b;
    };
    auto energy = [&] (const AudioBuffer<float>& b, int a, int z) { double e = 1e-20; for (int c = 0; c < 2; ++c) for (int i = a; i < std::min (z, b.getNumSamples()); ++i) e += (double) b.getSample (c, i) * b.getSample (c, i); return 10 * std::log10 (e); };
    const auto echoOff = render (false, rack::send1), echoOn = render (true, rack::send1), spaceOff = render (false, rack::send2), spaceOn = render (true, rack::send2);
    // where the echoes of the throw end: 30 dB under their loudest 20 ms
    const int fr = (int) (0.02 * fs); double top = -200; int end = to;
    for (int i = to; i + fr < echoOff.getNumSamples(); i += fr) top = std::max (top, energy (echoOff, i, i + fr));
    for (int i = to; i + fr < echoOff.getNumSamples(); i += fr) if (energy (echoOff, i, i + fr) > top - 30) end = i + fr;
    const double clearOff = energy (echoOff, to, end) - energy (spaceOff, to, end), clearOn = energy (echoOn, to, end) - energy (spaceOn, to, end);
    if (throwDebug)
    {
        std::printf ("   the echoes end at %.2f s (top %.1f dB)\n", end / fs, top);
        for (int i = (int) (2.8 * fs); i + fr * 5 < echoOff.getNumSamples() && i < (int) (8.0 * fs); i += fr * 5)
            std::printf ("   %5.2f s: echo %6.1f (on %6.1f)  space off %6.1f  on %6.1f\n", i / fs, energy (echoOff, i, i + 5 * fr), energy (echoOn, i, i + 5 * fr), energy (spaceOff, i, i + 5 * fr), energy (spaceOn, i, i + 5 * fr));
    }
    // the reverb back: from 300 ms after the echoes end, within 1 dB of the reverb without the agreement, 20 ms by 20 ms
    float worstBack = 0; for (int i = end + (int) (0.3 * fs); i + fr < spaceOff.getNumSamples(); i += fr) worstBack = std::max (worstBack, (float) std::abs (energy (spaceOn, i, i + fr) - energy (spaceOff, i, i + fr)));
    const auto all = render (true, -1), allOff = render (false, -1);
    const float step = largestStep (all, 2, from - (int) (0.1 * fs), end + (int) (0.5 * fs)), steady = largestStep (allOff, 2, from - (int) (0.1 * fs), end + (int) (0.5 * fs));
    check (clearOn - clearOff >= 6.0 && worstBack <= 1.0f && step <= 1.25f * steady + 0.01f, "Agreement 3: the Reverb steps back when the Delay is thrown",
           "the echoes " + String (clearOn - clearOff, 1) + " dB clearer of reverb, the reverb back within " + String (worstBack, 2) + " dB from 300 ms after the echoes end, largest step " + String (step, 3) + " (without it " + String (steady, 3) + ")");
}

/** With every agreement off, the Rack is the stages one after the other, to the last bit. */
void agreementsOff()
{
    const double fs = 48000; RackProcessor r; InRow w; buildVocal (r, w); for (auto id : { "agree1", "agree2", "agree3" }) setOn (r, id, false);
    prep (r, fs, 2, 512); w.prepare (fs, 2, 512); const auto in = voice (fs, 4.0); AudioBuffer<float> a (in), b (in); run (r, a, 512); w.render (b, 2, 512);
    const int late = r.getLatencySamples() - w.latency(); float d = 0;
    for (int c = 0; c < 2; ++c) for (int i = r.getLatencySamples(); i < a.getNumSamples(); ++i) d = std::max (d, std::abs (a.getSample (c, i) - b.getSample (c, i - late)));
    check (d == 0.0f, "Every agreement off: the stages one after the other", diffText (d));
}

// ---- step 8: the twelve looks, measured --------------------------------------------------------------------------------------------
/** Every look on every test voice and level, fitted: loudness out within 1 LU of in, words score not below 0.80, S not more than 3 dB
    duller than the voice, true peak under 0 dBFS at normal level and the window saying when a hot voice needs a limiter; and the cost,
    a quarter of one core at most for the vocal chain. */
void looksMeasured (const std::vector<Voice>& vs)
{
    const double fs = 48000; bool allOk = true;
    struct Worst { float lu = 0, words = 1, s = 0, tp = -200, cpu = 0; String luAt, wordsAt, sAt, tpAt; bool hotSaid = true; };
    for (int i = 0; i < rack::numLooks; ++i)
    {
        Worst w;
        for (auto& x : vs)
        {
            // the window closed while it plays, as in a session: the cost is the chain's (the ear listens only while the window is open)
            View v; prep (v.r, fs, 2, 512); v.open(); v.ed->chooseLook (i); v.base.reset(); v.ed = nullptr;
            AudioBuffer<float> b (x.b); const auto t0 = Time::getHighResolutionTicks(); run (v.r, b, 512); v.open();
            const float cpu = (float) (100.0 * Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0) / (b.getNumSamples() / fs));
            const int late = v.r.getLatencySamples(), from = (int) (4 * fs);
            const float lu = lufs (b, from + late, b.getNumSamples(), fs) - lufs (x.b, from, b.getNumSamples() - late, fs);
            // the words on the middle of the two sides (one side of a wide look is not what is heard)
            std::vector<float> c, h; for (int k = from; k < x.b.getNumSamples() - late; ++k) { c.push_back (0.5f * (x.b.getSample (0, k) + x.b.getSample (1, k))); h.push_back (0.5f * (b.getSample (0, k + late) + b.getSample (1, k + late))); }
            const float words = (float) percept::words (c, h, fs);
            auto tilt = [&] (const AudioBuffer<float>& y, int a) { std::vector<bool> all ((size_t) y.getNumSamples(), false); for (int k = a; k < y.getNumSamples(); ++k) all[(size_t) k] = true; return bandIn (y, fs, 5000, 10000, all, 0) - bandIn (y, fs, 0, 0, all, 0); };
            const float sDull = (float) (tilt (b, from + late) - tilt (x.b, from));
            aemon::LoudnessMeter m; m.prepare (fs, 2); for (int k = from + late; k < b.getNumSamples(); k += 512) { const float* p[2] { b.getReadPointer (0) + k, b.getReadPointer (1) + k }; m.process (p, 2, jmin (512, b.getNumSamples() - k)); }
            const float tp = m.getTruePeakMaxDb();
            if (std::abs (lu) > std::abs (w.lu)) { w.lu = lu; w.luAt = x.name; }
            if (words < w.words) { w.words = words; w.wordsAt = x.name; }
            if (sDull < w.s) { w.s = sDull; w.sAt = x.name; }
            if (x.name.contains ("normal") && tp > w.tp) { w.tp = tp; w.tpAt = x.name; }
            if (x.name.contains ("hot") && tp >= 0.0f) w.hotSaid &= v.ed->fitText().contains ("hot");
            w.cpu = std::max (w.cpu, cpu);
        }
        const auto& name = rack::looks()[(size_t) i].name;
        const bool ok = std::abs (w.lu) <= 1.0f && w.words >= 0.80f && w.s >= -3.0f && w.tp < 0.0f && w.hotSaid && w.cpu <= 25.0f;
        allOk &= ok;
        check (ok, "Look \"" + name + "\", on every test voice and level",
               "loudness " + String (w.lu, 2) + " LU (" + w.luAt + "), words " + String (w.words, 3) + " (" + w.wordsAt + "), S " + String (w.s, 2) + " dB (" + w.sAt + "), true peak at normal level "
               + String (w.tp, 2) + " dBTP, hot voice " + (w.hotSaid ? "said when needed" : "NOT said") + ", CPU " + String (w.cpu, 1) + " % of a core at most");
    }
    check (allOk, "The twelve looks meet the plan's bars", allOk ? "all twelve" : "see above");
}
// ---- an experiment, not a check: what "held" could reach to even the words more (`held` as the last argument) ------------------------
/** The spread of the words' level over 100 ms, as step 5's test measures it (frames of 20 ms of the input, five that are all words). */
double heldSpread (const AudioBuffer<float>& in, const AudioBuffer<float>& out, double fs, int late)
{
    const int len = roundToInt (fs * 0.02), n = in.getNumSamples() / len; std::vector<double> lv ((size_t) n); double most = -200;
    for (int f = 0; f < n; ++f) { double s = 0; for (int i = 0; i < len; ++i) { const float x = in.getSample (0, f * len + i); s += (double) x * x; } lv[(size_t) f] = 10 * std::log10 (s / len + 1e-20); most = std::max (most, lv[(size_t) f]); }
    std::vector<double> v;
    for (int k = 0; k + 5 <= n; k += 5)
    {
        bool all = true; for (int j = k; j < k + 5; ++j) all &= lv[(size_t) j] > most - 20;
        if (! all) continue;
        double s = 0; for (int i = 0; i < 5 * len; ++i) { const int at = k * len + i + late; if (at < out.getNumSamples()) { const float x = out.getSample (0, at); s += (double) x * x; } }
        v.push_back (10 * std::log10 (s / (5 * len) + 1e-20));
    }
    double m = 0; for (auto x : v) m += x; m /= std::max<size_t> (1, v.size());
    double s = 0; for (auto x : v) s += (x - m) * (x - m); return std::sqrt (s / std::max<size_t> (1, v.size()));
}
void heldExperiment()
{
    const double fs = 48000; const auto in = voice (fs, 8.0);
    struct Try { const char* what; float held; std::vector<std::tuple<int, const char*, float>> set; };
    const int rider = 1, comp = 4, lim = 7;
    const std::vector<Try> tries {
        { "middle", 0, {} }, { "held right (as step 5)", 100, {} },
        { "+ Rider speed 60 dB/s", 100, { { rider, "speed", 60 } } },
        { "+ Rider up and down 10 dB", 100, { { rider, "up", 10 }, { rider, "down", 10 } } },
        { "+ Rider words 150 ms", 100, { { rider, "words", 150 } } },
        { "+ Rider speed 60, up/down 10", 100, { { rider, "speed", 60 }, { rider, "up", 10 }, { rider, "down", 10 } } },
        { "+ Rider speed 60, up/down 10, words 150", 100, { { rider, "speed", 60 }, { rider, "up", 10 }, { rider, "down", 10 }, { rider, "words", 150 } } },
        { "+ Limiter release 20 ms, auto off", 100, { { lim, "autoRel", 0 }, { lim, "rel", 20 } } },
        { "+ Compressor attack 1 ms", 100, { { comp, "attack", 1 } } },
        { "+ Rider speed 40", 100, { { rider, "speed", 40 } } },
        { "+ Limiter release 20 ms, auto on", 100, { { lim, "rel", 20 } } },
        { "+ Limiter release 30 ms, auto off", 100, { { lim, "autoRel", 0 }, { lim, "rel", 30 } } },
        { "+ Limiter release 40 ms, auto off", 100, { { lim, "autoRel", 0 }, { lim, "rel", 40 } } } };
    for (auto& t : tries)
    {
        RackProcessor r; InRow w; buildVocal (r, w); prep (r, fs, 2, 512);
        auto* p = r.apvts.getParameter (rack::wordId (1)); p->setValueNotifyingHost (p->convertTo0to1 (t.held));
        bool ok = true; for (auto& [place, id, v] : t.set) ok &= r.setControl (place, id, v);
        AudioBuffer<float> b (in); run (r, b, 512);
        std::printf ("  %-45s spread %.3f dB%s\n", t.what, heldSpread (in, b, fs, r.getLatencySamples()), ok ? "" : "  (a control was not found)");
    }
}

void fitDebug()
{
    const double fs = 48000; const auto vs = voices (fs, 12);
    // as the grid does it: the look chosen 3 s in, measured from 4 s to the end
    const String want = std::getenv ("AEMON_VOICE") != nullptr ? String (std::getenv ("AEMON_VOICE")) : String ("spoken, quiet");
    for (auto& x : vs) if (x.name == want)
        for (int i = 0; i < rack::numLooks; ++i)
        {
            View v; prep (v.r, fs, 2, 512); v.open(); AudioBuffer<float> b (x.b); const int chooseAt = (int) (3.0 * fs / 512); RealTime rt (6.0);
            run (v.r, b, 512, [&] (int k) { rt.at (k, fs); if (k == chooseAt) v.ed->chooseLook (i);
                if (k % 47 == 0) { auto f = v.r.fitNow(); std::printf ("   %5.2fs phase %d in %+6.2f out %+6.2f voice %6.2f checked %d rise %.2f\n", k * 512 / fs, f.phase, f.inDb, f.outDb, f.voice, (int) f.checked, v.r.riseOf (i)); } });
            const int late = v.r.getLatencySamples(), from = (int) (4.0 * fs);
            std::printf ("%s, %s  late %d  4 s to the end: %+.2f LU\n", x.name.toRawUTF8(), rack::looks()[(size_t) i].name.toRawUTF8(), late,
                         lufs (b, from + late, b.getNumSamples(), fs) - lufs (x.b, from, b.getNumSamples() - late, fs));
            const int from2 = (int) (4.5 * fs);
            std::printf ("   4.5 s to the end (what the fit checks): %+.2f LU\n", lufs (b, from2 + late, b.getNumSamples(), fs) - lufs (x.b, from2, b.getNumSamples() - late, fs));
            for (int s0 = 3; s0 + 1 <= 12; ++s0) std::printf ("   %2d-%2d s: out-in %+.2f LU\n", s0, s0 + 1, lufs (b, (int) (s0 * fs) + late, (int) ((s0 + 1) * fs) + late, fs) - lufs (x.b, (int) (s0 * fs), (int) ((s0 + 1) * fs), fs));
        }
}
/** Pictures of the three views on a test voice (an experiment, no check): a voice played as a DAW plays it, a look chosen 3 s in, then the
    looks grid, Simple and Pro with a stage open, each from the same moment of the take. `pictures [--shots <folder>]`, AEMON_VOICE picks the voice. */
void pictures()
{
    const double fs = 48000; const auto vs = voices (fs, 12);
    const String want = std::getenv ("AEMON_VOICE") != nullptr ? String (std::getenv ("AEMON_VOICE")) : String ("rapped, high and fast, normal");
    const File dir (shotsDir.isNotEmpty() ? shotsDir : File::getCurrentWorkingDirectory().getChildFile ("pictures").getFullPathName()); dir.createDirectory();
    for (auto& x : vs) if (x.name == want)
    {
        View v; prep (v.r, fs, 2, 512); v.r.pluginState.ui.setProperty ("mode", "looks", nullptr); v.open();
        const int chooseAt = (int) (3.0 * fs / 512); RealTime rt (12.0);
        bool shot = false; const int from = (int) (8.0 * fs / 512);
        auto shoot = [&] (const char* name)
        {
            v.base->setSize (1680, 1050); auto img = v.base->createComponentSnapshot (v.base->getLocalBounds(), true, 1.0f);
            auto f = dir.getChildFile (String ("rack-") + name + ".png"); f.deleteFile(); FileOutputStream os (f); PNGImageFormat().writeImageToStream (img, os);
            std::printf ("%s: %s | %s | %s\n", name, f.getFullPathName().toRawUTF8(), v.ed->earLine().toRawUTF8(), v.ed->delayText().toRawUTF8());
        };
        // drawn at the first moment after 8 s where the ear hears a voice (the take as it plays, not after it ended)
        auto when = [&] (int k, const char* name) { if (! shot && k >= from && v.ed->earLine().startsWith ("voice")) { shoot (name); shot = true; } };
        AudioBuffer<float> b (x.b); run (v.r, b, 512, [&] (int k) { rt.at (k, fs); if (k == chooseAt) v.ed->chooseLook (0); v.ed->tickForTest(); when (k, "looks"); });
        for (const char* mode : { "simple", "pro" })
        {
            v.r.pluginState.ui.setProperty ("mode", mode, nullptr); v.base.reset(); v.open();
            if (String (mode) == "pro") for (int i = 0; i < v.r.pathCount(); ++i) if (v.r.kindAt (i) == "comp") v.ed->open (i);
            shot = false; AudioBuffer<float> c (x.b); RealTime again (12.0); run (v.r, c, 512, [&] (int k) { again.at (k, fs); v.ed->tickForTest(); when (k, mode); });
        }
    }
}
/** What each stage of each look costs alone, in % of one core (an experiment). */
void costExperiment()
{
    const double fs = 48000; const auto in = voice (fs, 6.0);
    for (int i = 0; i < rack::numLooks - 1; ++i)
    {
        const auto& lk = rack::looks()[(size_t) i]; String line; double sum = 0;
        std::vector<rack::LookStage> all (lk.path.begin(), lk.path.end()); all.push_back (lk.echo); all.push_back (lk.space);
        for (auto& st : all)
        {
            Alone a (st.kind); a.load (st.preset); for (auto& [id, v] : st.set) a.set (id, v); if (st.kind == "delay" || st.kind == "reverb") a.set ("send", 1);
            prep (*a.m.proc, fs, 2, 512); AudioBuffer<float> b (in); const auto t0 = Time::getHighResolutionTicks(); run (*a.m.proc, b, 512);
            const double c = 100.0 * Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0) / (in.getNumSamples() / fs);
            line << st.kind << " " << String (c, 1) << "  "; sum += c;
        }
        // the same look in the Rack, fitted and not
        double inRack[2] {};
        for (int fit = 0; fit < 2; ++fit)
        {
            View v; setOn (v.r, "fit", fit == 1); prep (v.r, fs, 2, 512); v.open(); v.ed->chooseLook (i); v.base.reset(); v.ed = nullptr;
            AudioBuffer<float> b (in); const auto t0 = Time::getHighResolutionTicks(); run (v.r, b, 512);
            inRack[fit] = 100.0 * Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0) / (in.getNumSamples() / fs); v.open();
        }
        std::printf ("  %-13s %5.1f %% alone, in the Rack %5.1f %% (fit off) %5.1f %% (fit on): %s\n", lk.name.toRawUTF8(), sum, inRack[0], inRack[1], line.toRawUTF8());
    }
}
/** How much louder each look makes a voice that comes in at the level the looks are made for (fit off), in LU: the looks' `rise`. */
void riseExperiment()
{
    const double fs = 48000; const auto vs = voices (fs, 12);
    for (int i = 0; i < rack::numLooks; ++i)
    {
        String line; double sum = 0; int n = 0;
        for (auto& x : vs) if (x.name.contains ("normal"))
        {
            AudioBuffer<float> in (x.b); const float g = Decibels::decibelsToGain (rack::fitLevel - lufs (in, 0, in.getNumSamples(), fs)); in.applyGain (g);
            RackProcessor r; prep (r, fs, 2, 512); setOn (r, "fit", false); r.applyLook (i); r.service(); prep (r, fs, 2, 512);
            AudioBuffer<float> b (in); run (r, b, 512); const int late = r.getLatencySamples();
            const float rise = lufs (b, (int) fs + late, b.getNumSamples(), fs) - lufs (in, (int) fs, b.getNumSamples() - late, fs);
            line << String (rise, 2) << "  "; sum += rise; ++n;
        }
        std::printf ("  %-14s rise %6.2f LU   (%s)\n", rack::looks()[(size_t) i].name.toRawUTF8(), sum / std::max (1, n), line.toRawUTF8());
    }
}

int main (int argc, char** argv)
{    ScopedJuceInitialiser_GUI gui;
    for (int i = 1; i < argc; ++i) { quick |= String (argv[i]) == "--quick"; if (String (argv[i]) == "--shots" && i + 1 < argc) shotsDir = argv[i + 1]; }
    const String only = argc > 1 && ! String (argv[argc - 1]).startsWith ("--") && String (argv[argc - 2]) != "--shots" ? String (argv[argc - 1]) : String();
    aemon::PluginState::presetRoot() = File::getSpecialLocation (File::tempDirectory).getChildFile ("aemon-rack-looks-tests");
    aemon::PluginState::presetRoot().deleteRecursively();
    const double fs = 48000;
    if (only == "held") { heldExperiment(); return 0; }
    if (only == "rise") { riseExperiment(); return 0; }
    if (only == "fitdebug") { fitDebug(); return 0; }
    if (only == "pictures") { pictures(); return 0; }
    if (only == "throwdebug") { throwDebug = true; agreementThrow(); return 0; }
    if (only == "cost") { costExperiment(); return 0; }
    const auto vs = voices (fs, quick ? 9 : 12);
    const auto& one = vs[1].b;      // spoken, normal

    if (only.isEmpty() || only == "looks")
    {
        std::printf ("-- step 6: looks and fit to my voice\n");
        lookList(); lookSets(); asRecorded (one); fit (vs); grid (vs); padAndFaders(); ab (voices (fs, 12)[1].b); mine (one); viewsAndState (one); automatable(); draws();
    }
    if (only.isEmpty() || only == "agree")
    {
        std::printf ("-- step 7: the three agreements\n");
        agreementSwitches(); agreementAir(); agreementEven(); agreementThrow(); agreementsOff();
    }
    if (only.isEmpty() || only == "measured")
    {
        std::printf ("-- step 8: the twelve looks, measured\n");
        looksMeasured (vs);
    }
    std::printf ("\n%s: %d failed\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
