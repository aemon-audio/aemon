// Aemon Rack, step 5: Simple, the voice is the window and six words shape it. Written before the view was built. AGPL-3.0-or-later.
// Every number here is measured. `--quick` runs shorter takes; `--shots <folder>` also writes pictures of the simple view.
#include "RackKit.h"
#include "RackEditor.h"

namespace
{
String shotsDir;

float largestStep (const AudioBuffer<float>& b, int ch)
{
    float w = 0; for (int c = 0; c < ch; ++c) for (int i = 1; i < b.getNumSamples(); ++i) w = std::max (w, std::abs (b.getSample (c, i) - b.getSample (c, i - 1)));
    return w;
}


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
};

struct View
{
    RackProcessor r; std::unique_ptr<AudioProcessorEditor> base; RackEditor* ed = nullptr;
    void open() { base.reset (r.createEditor()); ed = dynamic_cast<RackEditor*> (base.get()); }
};

/** A few blocks of the take, so that what the words set reaches the stages. */
int settles = 0;
void settle (RackProcessor& r) { AudioBuffer<float> b (2, 512); b.clear(); MidiBuffer m; for (int i = 0; i < 2; ++i) r.processBlock (b, m); ++settles; }

/** Every value the stages hold, through the slots. */
std::vector<float> slotValues (RackProcessor& r)
{
    std::vector<float> v; for (int p = 0; p < rack::places; ++p) for (int k = 0; k < rack::slots; ++k) v.push_back (r.slot (p, k)->getValue());
    return v;
}

// ---- measures ------------------------------------------------------------------------------------------------------------------------
double bandEnergy (const AudioBuffer<float>& b, double fs, double lo, double hi, int from = 0)
{
    double e = 0;
    for (int c = 0; c < b.getNumChannels(); ++c)
    {
        IIRFilter h1, h2, l1, l2;
        if (lo > 0) { h1.setCoefficients (IIRCoefficients::makeHighPass (fs, lo)); h2.setCoefficients (IIRCoefficients::makeHighPass (fs, lo)); }
        if (hi > 0) { l1.setCoefficients (IIRCoefficients::makeLowPass (fs, hi)); l2.setCoefficients (IIRCoefficients::makeLowPass (fs, hi)); }
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            float x = b.getSample (c, i);
            if (lo > 0) x = h2.processSingleSampleRaw (h1.processSingleSampleRaw (x));
            if (hi > 0) x = l2.processSingleSampleRaw (l1.processSingleSampleRaw (x));
            if (i >= from) e += (double) x * x;
        }
    }
    return e + 1.0e-20;
}
double db (double e) { return 10.0 * std::log10 (e); }

/** Frames of 20 ms of the input: which are words (loud) and which are pauses (far under the loudest). */
struct Frames
{
    std::vector<bool> word, pause; int len = 960;
    Frames (const AudioBuffer<float>& in, double fs)
    {
        len = roundToInt (fs * 0.02); const int n = in.getNumSamples() / len; std::vector<double> lv ((size_t) n); double most = -200;
        for (int f = 0; f < n; ++f) { double s = 0; for (int i = 0; i < len; ++i) { const float x = in.getSample (0, f * len + i); s += (double) x * x; } lv[(size_t) f] = db (s / len + 1e-20); most = std::max (most, lv[(size_t) f]); }
        for (int f = 0; f < n; ++f) { word.push_back (lv[(size_t) f] > most - 20); pause.push_back (lv[(size_t) f] < most - 45); }
    }
};
/** The energy of the output in the frames chosen, `late` samples after the input frames. */
double energyIn (const AudioBuffer<float>& out, const Frames& f, const std::vector<bool>& which, int late)
{
    double e = 0;
    for (size_t k = 0; k < which.size(); ++k) if (which[k])
        for (int c = 0; c < out.getNumChannels(); ++c) for (int i = 0; i < f.len; ++i) { const int at = (int) k * f.len + i + late; if (at < out.getNumSamples()) { const float x = out.getSample (c, at); e += (double) x * x; } }
    return e + 1e-20;
}
/** How much the level of the words moves: the spread of their levels over 100 ms (five frames that are all words), in dB. Shorter
    frames measure the inside of a word (an S against its vowel) more than the words against each other. */
double spread (const AudioBuffer<float>& out, const Frames& f, int late)
{
    std::vector<double> v;
    for (size_t k = 0; k + 5 <= f.word.size(); k += 5)
    {
        bool all = true; for (size_t j = k; j < k + 5; ++j) all &= f.word[j];
        if (! all) continue;
        double s = 0; for (int i = 0; i < 5 * f.len; ++i) { const int at = (int) k * f.len + i + late; if (at < out.getNumSamples()) { const float x = out.getSample (0, at); s += (double) x * x; } }
        v.push_back (db (s / (5 * f.len) + 1e-20));
    }
    double m = 0; for (auto x : v) m += x; m /= std::max<size_t> (1, v.size());
    double s = 0; for (auto x : v) s += (x - m) * (x - m); return std::sqrt (s / std::max<size_t> (1, v.size()));
}

/** What came out, and how late. */
struct Out { AudioBuffer<float> b; int late = 0; };
/** The vocal path and both sends, the window open on Simple, a word at `percent`. `echoes`: the echo on every word, not only on the throws
    (the Delay's vocal preset echoes only what is thrown). */
Out rendered (int word, float percent, const AudioBuffer<float>& in, double fs, bool echoes = false)
{
    View v; InRow w; buildVocal (v.r, w);
    if (echoes) v.r.setControl (rack::send1, "throwOnly", 0.0f);
    prep (v.r, fs, 2, 512); v.open();
    if (word >= 0) v.ed->setWord (word, percent);
    Out o { in, 0 }; run (v.r, o.b, 512); o.late = v.r.getLatencySamples();
    return o;
}

// ---------------------------------------------------------------------------------------------------------------------------------------
/** Six words, each with its two ends, each automatable from the DAW, each at the middle when the Rack starts. */
void words()
{
    RackProcessor r; bool ok = true; String names;
    for (int i = 0; i < rack::numWords; ++i)
    {
        auto* p = r.apvts.getParameter (rack::wordId (i));
        ok &= p != nullptr && p->isAutomatable() && p->convertFrom0to1 (p->getValue()) == 0.0f;
        names << rack::words()[(size_t) i].left << " / " << rack::words()[(size_t) i].right << (i < 5 ? ", " : "");
    }
    check (ok && rack::numWords == 6, "Six words, at the middle, each one automatable", names);
}

/** In the middle a word moves nothing: at the middle nothing is written, and a word moved and brought back gives back every value and the
    sound to the last bit. */
void middle()
{
    const double fs = 48000; const auto in = voice (fs, quick ? 3.0 : 6.0);
    View a, b; InRow w1, w2; buildVocal (a.r, w1); buildVocal (b.r, w2);
    prep (a.r, fs, 2, 512); prep (b.r, fs, 2, 512); a.open(); b.open(); settle (a.r); settles = 0; settle (b.r);
    const auto before = slotValues (b.r);
    for (int i = 0; i < rack::numWords; ++i) b.ed->setWord (i, 0.0f);
    settle (b.r);
    check (slotValues (b.r) == before, "A word set to the middle writes nothing", "every control of every stage as it was");
    bool moved = false;
    for (int i = 0; i < rack::numWords; ++i) { b.ed->setWord (i, i % 2 ? -80.0f : 80.0f); settle (b.r); moved |= slotValues (b.r) != before; }
    for (int i = 0; i < rack::numWords; ++i) { b.ed->setWord (i, 0.0f); settle (b.r); }
    const bool back = slotValues (b.r) == before;
    check (moved && back, "Six words moved and brought back to the middle: every control as it was, to the last bit", moved ? (back ? "the same" : "a control changed") : "the words moved nothing");
    // a word moved to its end and back, one after the other in a loop: the clamped end does not push the middle away
    for (int t = 0; t < 3; ++t) { b.ed->setWord (1, 100.0f); settle (b.r); b.ed->setWord (1, -100.0f); settle (b.r); }
    b.ed->setWord (1, 0.0f); settle (b.r);
    check (slotValues (b.r) == before, "Moved to both ends three times and back: as it was", slotValues (b.r) == before ? "the same" : "a control changed");
    const int fed = settles; for (int i = 0; i < fed; ++i) settle (a.r);      // the same blocks for both, then the same start
    prep (a.r, fs, 2, 512); prep (b.r, fs, 2, 512);
    auto x = in, y = in; run (a.r, x, 512); run (b.r, y, 512);
    const float d = maxDiff (x, y, 2);
    check (d == 0.0f, "and the sound is the same", diffText (d));
}

/** A word moved in Simple is the same as its controls set by hand in Pro: the same sound, to the last bit. */
void simpleIsPro()
{
    const double fs = 48000; const auto in = voice (fs, quick ? 2.0 : 4.0);
    for (int i = 0; i < rack::numWords; ++i)
    {
        View a, b; InRow w1, w2; buildVocal (a.r, w1); buildVocal (b.r, w2);
        prep (a.r, fs, 2, 512); prep (b.r, fs, 2, 512); a.open(); b.open(); settle (a.r); settle (b.r);
        a.ed->setWord (i, 50.0f); settle (a.r);
        // by hand: each control the word reaches, at what it was plus half of what the word adds
        int reached = 0;
        for (auto& t : b.r.wordTargets (i))
        {
            auto* p = t.param; const float was = p->convertFrom0to1 (p->getValue());
            p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (jlimit (p->getNormalisableRange().start, p->getNormalisableRange().end, was + 0.5f * t.amount))); p->endChangeGesture();
            ++reached;
        }
        prep (a.r, fs, 2, 512); prep (b.r, fs, 2, 512);
        auto x = in, y = in; run (a.r, x, 512); run (b.r, y, 512);
        const float d = maxDiff (x, y, 2);
        check (d == 0.0f && reached > 0, String ("\"") + rack::words()[(size_t) i].right + "\" at half in Simple is its " + String (reached) + " controls set by hand in Pro", diffText (d));
    }
}

/** Each word moves the voice its way, and the other way past the middle (measured on the vocal path with both sends, each take lined up by
    the delay the Rack reports for it). */
void eachWordActs()
{
    const double fs = 48000; const auto in = voice (fs, quick ? 4.0 : 8.0);
    const Frames f (in, fs);
    using M = std::function<double (const Out&)>;
    auto tilt = [&] (double lo, double hi) -> M { return [&, lo, hi] (const Out& o) { return db (bandEnergy (o.b, fs, lo, hi, o.late)) - db (bandEnergy (o.b, fs, 0, 0, o.late)); }; };
    const M pauses = [&] (const Out& o) { return db (energyIn (o.b, f, f.pause, o.late)); };
    // what each word should move: clean less S, held less spread, bright more air, warm more body, space and thrown more in the pauses
    struct Measure { const char* what; M m; double least; bool echoes; };
    const std::vector<Measure> ms {
        { "S band against the whole (dB)", tilt (5000, 10000), 0.5, false },
        { "spread of the words' level (dB)", [&] (const Out& o) { return spread (o.b, f, o.late); }, 0.3, false },
        { "air against the whole (dB)", tilt (7000, 0), 0.5, false },
        { "body against the whole (dB)", tilt (0, 300), 0.5, false },
        { "the pauses (dB)", pauses, 1.0, false },
        { "the pauses, the echo on every word (dB)", pauses, 1.0, true } };
    const int sign[] { -1, -1, 1, 1, 1, 1 };      // which way the right word moves its measure
    for (int i = 0; i < rack::numWords; ++i)
    {
        const auto& m = ms[(size_t) i];
        const double m0 = m.m (rendered (-1, 0, in, fs, m.echoes)), up = m.m (rendered (i, 100, in, fs, m.echoes)), down = m.m (rendered (i, -100, in, fs, m.echoes));
        const double toRight = sign[i] * (up - m0), toLeft = sign[i] * (m0 - down);
        check (toRight >= m.least && toLeft >= m.least,
               String ("\"") + rack::words()[(size_t) i].left + " / " + rack::words()[(size_t) i].right + "\" moves the voice its way, both ends",
               String (m.what) + ": left " + String (down, 2) + ", middle " + String (m0, 2) + ", right " + String (up, 2) + " (at least " + String (m.least, 1) + " each way)");
    }
}

/** Touch a word and the picture lights where it acts, before it moves; tap a part of the picture and it says what made it. */
void lights()
{
    View v; InRow w; buildVocal (v.r, w); prep (v.r, 48000, 2, 512); v.open(); auto& e = *v.ed;
    const StringArray want[] { { "S" }, { "level" }, { "air" }, { "body" }, { "space" }, { "echo" } };
    bool all = true; String said;
    for (int i = 0; i < rack::numWords; ++i)
    {
        const auto before = slotValues (v.r);
        e.touchWord (i, true);
        const auto lit = e.litParts(); const bool still = slotValues (v.r) == before;
        bool has = still; for (auto& p : want[i]) has &= lit.contains (p);
        all &= has; said << rack::words()[(size_t) i].right << ": " << lit.joinIntoString ("+") << "  ";
        e.touchWord (i, false);
        all &= e.litParts().isEmpty();
    }
    check (all, "Touch a word: the picture lights where it acts, before anything moves, and goes dark when let go", said.trim());
    const auto s = e.partText ("S"), sp = e.partText ("space"), air = e.partText ("air");
    check (s.contains ("De-esser") && sp.contains ("Reverb") && air.contains ("EQ"), "Tap a part of the picture: it says what made it", s + " | " + sp + " | " + air);
    // nothing to move: an empty Rack says so, and the word lights nothing
    View empty; empty.open(); empty.ed->touchWord (2, true);
    check (empty.ed->litParts().isEmpty() && empty.ed->wordText (2).contains ("nothing"), "With no stage a word moves, it says so", empty.ed->wordText (2));
}

/** Each word moved is one undo step; 200 are kept; each undo gives back exactly what was there. Save and reload: the same sound. */
void undoAndSave()
{
    View v; InRow w; buildVocal (v.r, w); prep (v.r, 48000, 2, 512); v.open(); auto& e = *v.ed; settle (v.r);
    std::vector<Seen> states { Seen::of (v.r) };
    Random rnd (5);
    for (int i = 0; i < 210; ++i) { e.setWord (i % 6, (float) rnd.nextInt ({ -100, 101 })); states.push_back (Seen::of (v.r)); }
    int ok = 0; String first;
    for (int i = 0; i < 200; ++i)
    {
        e.undo(); const auto now = Seen::of (v.r); const auto& want = states[states.size() - 2 - (size_t) i];
        if (now == want) { ++ok; continue; }
        if (first.isEmpty())
        {
            if (now.path != want.path) first = "the path";
            else { int k = 0; for (auto* q : v.r.getParameters()) if (auto* r = dynamic_cast<RangedAudioParameter*> (q)) if (r->getParameterID() != "bypass") { if (first.isEmpty() && now.values[(size_t) k] != want.values[(size_t) k]) first = r->getParameterID() + " " + String (now.values[(size_t) k], 6) + " for " + String (want.values[(size_t) k], 6); ++k; } }
            first = ", first at step " + String (i + 1) + ": " + first;
        }
    }
    check (ok == 200, "Each word moved is one undo step, 200 kept, each undo exact", String (ok) + " of 200" + first);
    for (int i = 0; i < 200; ++i) e.redo();
    check (Seen::of (v.r) == states.back(), "and redo gives back the last", Seen::of (v.r) == states.back() ? "the same" : "not the same");
    // save and reload with the words away from the middle
    const double fs = 48000; const auto in = voice (fs, 2.0);
    MemoryBlock mb; v.r.getStateInformation (mb);
    View u; u.r.setStateInformation (mb.getData(), (int) mb.getSize()); prep (u.r, fs, 2, 512); prep (v.r, fs, 2, 512);
    bool same = true; for (int i = 0; i < rack::numWords; ++i) same &= u.r.apvts.getParameter (rack::wordId (i))->getValue() == v.r.apvts.getParameter (rack::wordId (i))->getValue();
    auto x = in, y = in; run (v.r, x, 512); run (u.r, y, 512);
    const float d = maxDiff (x, y, 2);
    check (same && d == 0.0f, "Saved and reloaded with the words moved: the same words, the same sound", diffText (d));
    // and then the words still go back to what they were before they moved
    View z; InRow w3; buildVocal (z.r, w3); prep (z.r, fs, 2, 512); settle (z.r); const auto start = slotValues (z.r);
    for (int i = 0; i < 6; ++i) z.r.apvts.getParameter (rack::wordId (i))->setValueNotifyingHost (z.r.apvts.getParameter (rack::wordId (i))->convertTo0to1 (60.0f));
    settle (z.r); MemoryBlock m2; z.r.getStateInformation (m2);
    View q; q.r.setStateInformation (m2.getData(), (int) m2.getSize()); prep (q.r, fs, 2, 512); settle (q.r);
    for (int i = 0; i < 6; ++i) q.r.apvts.getParameter (rack::wordId (i))->setValueNotifyingHost (q.r.apvts.getParameter (rack::wordId (i))->convertTo0to1 (0.0f));
    settle (q.r);
    check (slotValues (q.r) == start, "Reloaded, the words brought to the middle give back the controls as they were before", slotValues (q.r) == start ? "the same" : "a control changed");
}

/** The DAW automating a word plays as a hand moving it, block for block. */
void automation()
{
    const double fs = 48000; const auto in = voice (fs, quick ? 2.0 : 4.0);
    View a, b; InRow w1, w2; buildVocal (a.r, w1); buildVocal (b.r, w2); prep (a.r, fs, 2, 512); prep (b.r, fs, 2, 512); b.open();
    auto x = in, y = in;
    auto value = [] (int k) { return (float) std::sin (k * 0.05) * 90.0f; };
    run (a.r, x, 512, [&] (int k) { auto* p = a.r.apvts.getParameter (rack::wordId (2)); p->setValueNotifyingHost (p->convertTo0to1 (value (k))); });
    run (b.r, y, 512, [&] (int k) { b.ed->setWord (2, value (k)); });
    const float d = maxDiff (x, y, 2);
    check (d == 0.0f, "The DAW automating \"bright\" sounds as a hand moving it", diffText (d));
    View c; InRow w3; buildVocal (c.r, w3); prep (c.r, fs, 2, 512); c.open(); c.ed->setWord (2, 90.0f); auto z = in; run (c.r, z, 512);
    const float moving = largestStep (y, 2), held = largestStep (z, 2);
    check (moving <= held * 1.1f + 0.01f, "and moving it while it plays makes no jump", "largest step " + String (moving, 3) + " moving, " + String (held, 3) + " held at the end");
}

/** The simple view draws at every size, the voice large, the six words under it. */
void window()
{
    View v; InRow w; buildVocal (v.r, w); prep (v.r, 48000, 2, 512); v.r.pluginState.ui.setProperty ("mode", "simple", nullptr); v.open();
    v.ed->setWord (2, 40); v.ed->setWord (5, -30);
    auto x = voice (48000, 4.0); run (v.r, x, 512, [&] (int) { v.ed->tickForTest(); });
    v.ed->touchWord (2, true);
    bool drawn = true;
    for (float scale : { 1.0f, 2.0f })
        for (auto [wd, ht] : { std::pair { 1120, 700 }, std::pair { 1680, 1050 } })
        {
            v.base->setSize (wd, ht); auto img = v.base->createComponentSnapshot (v.base->getLocalBounds(), true, scale);
            drawn &= img.isValid() && img.getWidth() == roundToInt (wd * scale);
            if (shotsDir.isNotEmpty() && scale == 1.0f) { File d (shotsDir); d.createDirectory(); auto file = d.getChildFile ("rack-simple-" + String (wd) + ".png"); file.deleteFile(); FileOutputStream os (file); PNGImageFormat().writeImageToStream (img, os); std::printf ("      wrote %s\n", file.getFullPathName().toRawUTF8()); }
        }
    check (drawn && v.ed->simpleShown(), "The simple view draws at 1x and 2x, small and large", drawn ? "4 pictures" : "a picture failed");
    check (v.ed->wordText (2).contains ("bright") && v.ed->wordText (5).contains ("kept"), "Each word says where it stands", v.ed->wordText (2) + " | " + v.ed->wordText (5));
}

}

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI gui;
    aemon::Shell::delayCards = false;
    for (int i = 1; i < argc; ++i) { quick |= String (argv[i]) == "--quick"; if (String (argv[i]) == "--shots" && i + 1 < argc) shotsDir = argv[i + 1]; }
    words(); middle(); simpleIsPro(); eachWordActs(); lights(); undoAndSave(); automation(); window();
    std::printf ("%s\n", failures == 0 ? "ALL PASSED" : (String (failures) + " FAILED").toRawUTF8());
    return failures == 0 ? 0 : 1;
}
