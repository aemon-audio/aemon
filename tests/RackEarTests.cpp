// Aemon Rack: the one ear, tested against each module's own hearing. Plain C++, no JUCE (a few lines stand in for it below, so the
// Utility's own loudness meter can be compared as it is). AGPL-3.0-or-later.
//
// Bars from docs/rack-plan.md, written before the ear: key as right as Tune's finder (98.4 % on its 192 melodies) and never claimed when unsure;
// S on the same moments as the De-esser's own detector (99 % of frames); voice / no voice as Tune hears it; loudness within 0.1 LU of the
// Utility meter; tempo exactly the DAW's; listening once costs less CPU than the modules listening apart; nothing the ear does changes any
// module's sound. Proposed here, before the ear (the plan has no number for them): words, breath, level (see each check).
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
namespace juce
{
template <typename T> T jmin (T a, T b) { return std::min (a, b); }
template <typename T> T jmax (T a, T b) { return std::max (a, b); }
template <typename T> T jlimit (T lo, T hi, T v) { return std::clamp (v, lo, hi); }
template <typename T> struct MathConstants { static constexpr T pi = (T) 3.14159265358979323846; };
struct Decibels { static float gainToDecibels (float g, float minus) { return g > 0 ? std::max (minus, 20.0f * std::log10 (g)) : minus; } };
struct AbstractFifo
{
    explicit AbstractFifo (int s) : size (s) {}
    struct Scope { int start, n, size; template <typename F> void forEach (F f) { for (int i = 0; i < n; ++i) f ((start + i) % size); } };
    Scope write (int n) { n = std::min (n, size - 1 - getNumReady()); Scope s { w, n, size }; w = (w + n) % size; return s; }
    Scope read (int n) { n = std::min (n, getNumReady()); Scope s { r, n, size }; r = (r + n) % size; return s; }
    int getNumReady() const { return (w - r + size) % size; }
    int size, w = 0, r = 0;
};
}
#include "aemon_Loudness.h"
#include "aemon_Loudness.cpp"
#include "RackEar.h"
#include "../plugins/tune/Source/TuneEngine.h"
#include "TuneVoice.h"
#include "VoiceKit.h"
#include "EarVoices.h"
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <string>

using Vec = std::vector<float>;
namespace
{
int failures = 0; bool detail = false;
void check (bool ok, const std::string& name, const std::string& said) { std::printf ("%s  %s  (%s)\n", ok ? "PASS" : "FAIL", name.c_str(), said.c_str()); if (! ok) ++failures; }
std::string num (double v, int places = 1) { char b[40]; std::snprintf (b, sizeof b, "%.*f", places, v); return b; }
using aemon::ear::Ear; using aemon::ear::Part; using aemon::ear::Heard;

/** Everything the ear said, part by part, in order. */
struct Said
{
    struct V { int64_t at; bool voice; double midi, sure; }; std::vector<V> voice;
    std::vector<double> s;                                       // every hop of the S detector: how much it is an S
    struct W { bool words, has; double db; }; std::vector<W> words;
    std::vector<double> level;
    struct L { double m, st, in, tp; }; std::vector<L> loud;
    std::vector<std::pair<int64_t, int64_t>> breaths;
    aemon::tune::KeyFinder::Key key; aemon::ear::Host host;
};
Said listen (const Vec& l, const Vec* r, double fs, aemon::ear::Settings set = {}, int block = 512, aemon::ear::Host host = {})
{
    Ear e; e.prepare (fs, r ? 2 : 1, set); Said o; int64_t from = -1;
    for (size_t i = 0; i < l.size(); i += (size_t) block)
    {
        const int n = (int) std::min ((size_t) block, l.size() - i);
        e.process (l.data() + i, r ? r->data() + i : nullptr, n, host, [&] (Part p, const Heard& h)
        {
            switch (p)
            {
                case Part::voice: o.voice.push_back ({ h.voiceAt, h.voice, h.midi, h.sure }); break;
                case Part::s: o.s.push_back (h.s); break;
                case Part::words: o.words.push_back ({ h.words, h.wordsHas, h.wordsDb }); break;
                case Part::level: o.level.push_back (h.levelDb); break;
                case Part::loudness: o.loud.push_back ({ h.momentary, h.shortTerm, h.integrated, h.truePeak }); break;
                case Part::breath: if (h.breath) from = h.breathFrom; else if (from >= 0) { o.breaths.push_back ({ from, h.breathTo }); from = -1; } break;
            }
        });
    }
    if (from >= 0) o.breaths.push_back ({ from, (int64_t) l.size() });
    o.key = e.key(); o.host = e.now().host; return o;
}
Vec gain (Vec v, double db) { const float g = (float) std::pow (10.0, db / 20); for (auto& x : v) x *= g; return v; }

// ---- each module's own hearing, run as the module runs it
struct TuneSaid { std::vector<aemon::tune::Engine::Frame> f; aemon::tune::KeyFinder::Key key; };
TuneSaid tuneHears (const Vec& l, const Vec* r, double fs, double lowest)
{
    aemon::tune::Engine e; e.prepare (fs, r ? 2 : 1, true, lowest); aemon::tune::Params p; p.bypass = true; TuneSaid o; Vec a = l, b = r ? *r : l;
    for (size_t i = 0; i < a.size(); i += 512) e.process (a.data() + i, r ? b.data() + i : nullptr, (int) std::min<size_t> (512, a.size() - i), p, [&] (const aemon::tune::Engine::Frame& f) { o.f.push_back (f); });
    o.key = e.finder.find(); return o;
}
std::vector<double> deessHears (const Vec& l, const Vec& r, double fs)
{
    aemon::deess::Engine e; e.setParams ({}); e.prepare (fs); const int hop = std::max (1, (int) std::lround (16.0 * fs / 48000.0)); Vec a = l, b = r; std::vector<double> o;
    for (size_t i = 0; i + (size_t) hop <= a.size(); i += (size_t) hop) { e.process (a.data() + i, b.data() + i, hop); o.push_back (e.takeFrame().sib); }
    return o;
}
/** The Rider's own words: per hop of 10 ms, voice or not and the level of the words. Its hop k speaks about the hop before. */
struct RiderSaid { std::vector<bool> voiced; std::vector<double> level; std::vector<bool> has; };
RiderSaid riderHears (const Vec& l, const Vec& r, double fs)
{
    aemon::rider::Engine e; aemon::rider::Params p; p.target = -50; p.below = 20; p.even = 1; /* only so that the Rider writes the level of the words in its frame; its hearing is the same */ e.setParams (p); e.prepare (fs); const int hop = (int) std::lround (fs * 0.010); Vec a = l, b = r; RiderSaid o; float last = -200;
    for (size_t i = 0; i + (size_t) hop <= a.size(); i += (size_t) hop) { e.process (a.data() + i, b.data() + i, hop); const auto f = e.takeFrame(); o.voiced.push_back (f.voiced); o.has.push_back (f.level != last || (f.voiced && f.level > -200)); o.level.push_back (f.level); last = f.level; }
    return o;
}

// ---- test material
struct Material { std::string name; Vec l, r; std::vector<earvoice::Mark> marks; bool stereo = false; };
/** Sung melodies (Tune's singer), the De-esser's singer, spoken and rapped voices; quiet, normal, hot; dry, small room, large room. */
std::vector<Material> material (double fs, bool all = true)
{
    std::vector<Material> m; using namespace tunevoice;
    auto add = [&] (std::string name, const Vec& x, std::vector<earvoice::Mark> marks)
    {
        for (int room = 0; room < (all ? 3 : 1); ++room) for (double lv : { -20.0, 0.0, 8.0 })
        {
            Material q; q.name = name + (room == 0 ? ", dry" : (room == 1 ? ", small room" : ", large room")) + (lv < 0 ? ", quiet" : (lv > 0 ? ", hot" : ", normal")); q.marks = marks;
            q.l = room == 0 ? x : earvoice::room (x, fs, room == 1 ? -16 : -9, room == 1 ? 14 : 6, 77); q.r = room == 0 ? x : earvoice::room (x, fs, room == 1 ? -16 : -9, room == 1 ? 14 : 6, 91); q.stereo = room > 0;
            q.l = gain (q.l, lv); q.r = gain (q.r, lv); for (auto& v : q.l) v = std::clamp (v, -1.0f, 1.0f); for (auto& v : q.r) v = std::clamp (v, -1.0f, 1.0f); m.push_back (q);
            if (! all) break;
        }
    };
    { const std::vector<Note> tune { { 57, 0.1, 0.5, -30 }, { 60, 0.5, 0.85, 25 }, { 62, 0.95, 1.6, 10 }, { 60, 1.6, 1.8, -20 }, { 64, 1.95, 2.7, -35 }, { 65, 2.7, 2.95, 20 }, { 69, 3.1, 4.0, -15 }, { 57, 4.15, 4.6, 30 } };
      for (double move : { -12.0, 0.0, 7.0 }) { auto n = tune; for (auto& k : n) k.midi += move; Settings q; q.vibrato = 35; q.vowel = 1; q.formant = move < 0 ? 0.9 : 1.1; q.breath = move > 0 ? 14 : 100; add ("sung melody " + num (move, 0), sing (fs, 4.8, melody (n, 0.08), q).x, {}); } }
    { const voicekit::Kind kinds[] { {}, { 0.5, 0.75, 1.0, 0.92 }, { 1.8, 1.25, 1.0, 1.15 }, { 0.8, 0.9, 0.5 }, { 1.2, 1.1, 2.2, 1.0, 0.4, 21 } }; int k = 0;
      for (auto& kind : kinds) { auto v = voicekit::sing (fs, kind); std::vector<earvoice::Mark> mk; for (auto& s : v.sounds) mk.push_back ({ s.kind, s.from, s.to }); add ("singer with S " + std::to_string (++k), v.x, mk); if (! all) break; } }
    { earvoice::Style a; a.seed = 3; earvoice::Style b; b.pitch = 210; b.formant = 1.15; b.sFreq = 8200; b.seed = 8; b.syllable = 0.13; earvoice::Style c; c.pitch = 95; c.formant = 0.9; c.sFreq = 6200; c.seed = 12; c.melodic = true; c.breathDb = -30;
      for (auto [name, st] : { std::pair { "spoken, middle", a }, { "rapped, high and fast", b }, { "melodic rap, low", c } }) { const auto t = earvoice::rap (fs, 9, st); add (name, t.x, t.marks); if (! all) break; } }
    return m;
}
}

int main (int argc, char** argv)
{
    std::setvbuf (stdout, nullptr, _IONBF, 0); const double fs = 48000; const bool quick = argc > 1 && std::string (argv[1]) == "--quick"; detail = argc > 2 && std::string (argv[2]) == "--detail";
    const auto mats = material (fs, ! quick);

    // 1. Voice / no voice and the pitch, as Tune hears it: hop for hop the same, at Tune's three voice settings
    {
        int hops = 0, differ = 0, pitchDiffer = 0; int64_t n = 0; std::string worst;
        for (const auto& m : mats) for (double lowest : { 65.0, 100.0, 130.0 })
        {
            if (lowest != 65 && m.name.find ("dry, normal") == std::string::npos) continue;
            aemon::ear::Settings s; s.lowest = lowest; const auto e = listen (m.l, m.stereo ? &m.r : nullptr, fs, s); const auto t = tuneHears (m.l, m.stereo ? &m.r : nullptr, fs, lowest);
            const size_t k = std::min (e.voice.size(), t.f.size()); int d = (int) std::max (e.voice.size(), t.f.size()) - (int) k;
            for (size_t i = 0; i < k; ++i) { d += e.voice[i].voice != t.f[i].voiced; pitchDiffer += e.voice[i].voice && t.f[i].voiced && (float) e.voice[i].midi != t.f[i].sung; }
            hops += (int) k; differ += d; n += (int) k; if (d > 0 && worst.empty()) worst = m.name;
        }
        check (differ == 0, "Voice or not: every hop as Tune hears it (" + std::to_string (mats.size()) + " takes, three voice settings)", std::to_string (hops) + " hops, " + std::to_string (differ) + " differ" + (worst.empty() ? "" : ", first in " + worst));
        check (pitchDiffer == 0, "The pitch: as Tune hears it, to the last bit", std::to_string (pitchDiffer) + " hops differ");
    }
    // 2. The pitch is right where it is sung (Tune's own bar for a clean melody: 95 % within 5 cents)
    {
        using namespace tunevoice; const std::vector<Note> w { { 57, 0.1, 0.5, -30 }, { 60, 0.5, 0.85, 25 }, { 62, 0.95, 1.6, 10 }, { 64, 1.95, 2.7, -35 }, { 69, 3.1, 4.0, -15 } }; Settings q; q.vibrato = 35; q.vowel = 1;
        const auto t = sing (fs, 4.2, melody (w, 0.08), q); const auto e = listen (t.x, nullptr, fs); int good = 0, all = 0;
        for (auto& v : e.voice) { if (! v.voice || v.at < (int64_t) (0.04 * fs) || v.at >= (int64_t) t.hz.size()) continue; const double truth = t.hz[(size_t) v.at]; if (truth <= 0 || t.hz[(size_t) (v.at - (int64_t) (0.04 * fs))] <= 0) continue; ++all; good += std::abs (100 * (v.midi - (69 + 12 * std::log2 (truth / 440)))) <= 5; }
        check (all > 0 && good > 0.95 * all, "The pitch where it is sung: within 5 cents", num (100.0 * good / std::max (1, all)) + " % of " + std::to_string (all) + " hops");
    }
    // 3. The key: the same 192 melodies as Tune's finder (its test, note for note), now sung and heard through the ear
    {
        using namespace tunevoice; int right = 0, rel = 0, all = 0, claimed = 0, claimedWrong = 0, claimedRel = 0, sameAsTune = 0, comparedTune = 0, symRight = 0; Rnd r; r.s = 4711;
        const auto t0 = std::chrono::steady_clock::now();
        for (int root = 0; root < 12; ++root) for (int minor = 0; minor < 2; ++minor) for (int take = 0; take < (quick ? 1 : 8); ++take)
        {
            aemon::tune::KeyFinder sym; std::vector<Note> notes; int deg = 0; double tuning = 0.25 * r.next(), at = 0.1; static const int M[7] { 0, 2, 4, 5, 7, 9, 11 }, m[7] { 0, 2, 3, 5, 7, 8, 10 };
            for (int note = 0; note < 28; ++note)
            {
                const double u = 0.5 + 0.5 * r.next(); deg = note == 0 || note == 27 || u < 0.2 ? 0 : (u < 0.35 ? 4 : (u < 0.5 ? 2 : deg + (int) std::lround (2 * r.next()))); const int d = ((deg % 7) + 7) % 7; double midi = 60 + root + (minor ? m : M)[d] + tuning; const bool wrong = 0.5 + 0.5 * r.next() < 0.06; if (wrong) midi += 1; const double len = note == 27 ? 0.9 : 0.18 + 0.2 * (1 + r.next());
                for (double t = 0; t < len; t += 0.0025) sym.add (midi + 0.15 * r.next() * std::exp (-t * 12) + 0.12 * std::sin (t * 34) * (t > 0.2), 0.0025, t < 0.05 ? 0.3 : 1.0);      // as Tune's test draws it
                const double gap = note % 4 == 3 ? 0.06 : 0.0; notes.push_back ({ std::round (midi), at, at + len - gap, 100 * (midi - std::round (midi)) }); at += len;
            }
            const auto ks = sym.find(); symRight += ks.root == root && ks.minor == (minor == 1);
            Settings q; q.vibrato = 30; q.vowel = (root + take) % 5; q.formant = 1.1; q.seed = (unsigned) (11 + all); const auto t = sing (fs, at + 0.3, melody (notes, 0.05), q);
            const auto e = listen (t.x, nullptr, fs); const auto& k = e.key; ++all;
            const bool ok = k.root == root && k.minor == (minor == 1), rr = aemon::tune::KeyFinder::same (root, minor == 1, k.root, k.minor); right += ok; rel += rr;
            if (k.sure > 0.75) { ++claimed; claimedWrong += ! ok && ! rr; claimedRel += rr; }
            if (take == 0) { const auto tk = tuneHears (t.x, nullptr, fs, 65).key; ++comparedTune; sameAsTune += tk.root == k.root && tk.minor == k.minor && std::abs (tk.sure - k.sure) < 1e-9; }
        }
        const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("INFO  Tune's finder on the drawn melodies (its own test): right %.1f %%\n", 100.0 * symRight / all);
        check (right >= 0.984 * all, "The key of the 192 melodies, sung and heard by the ear: as right as Tune's finder (98.4 %)", "right " + num (100.0 * right / all) + " %, its relative " + num (100.0 * rel / all) + " %, other " + num (100.0 * (all - right - rel) / all) + " % (" + num (secs, 0) + " s)");
        check (claimedWrong == 0, "The key is never claimed when unsure: when it says it is sure, it is never another key", "sure in " + num (100.0 * claimed / all) + " %, then another key " + std::to_string (claimedWrong) + ", the relative " + std::to_string (claimedRel));
        check (sameAsTune == comparedTune, "The key: the same as Tune's own finder on the same voice", std::to_string (sameAsTune) + " of " + std::to_string (comparedTune));
        { const auto one = listen (tunevoice::sing (fs, 6, [] (double t) { return t > 0.1 ? 261.6 : 0.0; }).x, nullptr, fs); check (one.key.sure <= 0.75, "One note alone: no key claimed", num (one.key.sure, 2)); }
        { const auto none = listen (Vec ((size_t) (6 * fs), 0.0f), nullptr, fs); check (none.key.root < 0 || none.key.sure <= 0.75, "Silence: no key claimed", num (none.key.sure, 2)); }
    }
    // 4. S: on the same moments as the De-esser's own detector, frame for frame (99 %), counted on all frames and on the S frames alone
    for (double rate : { 48000.0, 44100.0, 96000.0, 192000.0 })
    {
        int all = 0, same = 0, deS = 0, both = 0, earS = 0; const auto use = rate == fs ? mats : material (rate, false);
        for (const auto& m : use)
        {
            const auto e = listen (m.l, &m.r, rate); const auto d = deessHears (m.l, m.r, rate); const size_t k = std::min (e.s.size(), d.size());
            for (size_t i = 0; i < k; ++i) { const bool a = e.s[i] > 0.5, b = d[i] > 0.5; ++all; same += a == b; deS += b; earS += a; both += a && b; }
        }
        check (same >= 0.99 * all && both >= 0.99 * deS && both >= 0.99 * earS, "S on the same moments as the De-esser at " + num (rate / 1000) + " kHz (" + std::to_string (use.size()) + " takes)",
               "frames alike " + num (100.0 * same / all, 2) + " %, of the De-esser's S frames " + num (100.0 * both / std::max (1, deS), 2) + " %, of the ear's " + num (100.0 * both / std::max (1, earS), 2) + " %");
    }
    {
        int all = 0, same = 0; for (const auto& m : mats) if (! m.stereo) { const auto e = listen (m.l, nullptr, fs); const auto d = deessHears (m.l, m.l, fs); for (size_t i = 0; i < std::min (e.s.size(), d.size()); ++i) { ++all; same += (e.s[i] > 0.5) == (d[i] > 0.5); } }
        check (same >= 0.99 * all, "S: a mono track heard once is the De-esser on both sides", num (100.0 * same / std::max (1, all), 2) + " % of frames alike");
    }
    // 5. Loudness: within 0.1 LU of the Utility's meter, every 100 ms (momentary, short-term, integrated), true peak within 0.1 dB
    for (double rate : { 48000.0, 44100.0, 96000.0, 192000.0 })
    {
        double worst = 0, worstTp = 0; int blocks = 0; const auto use = rate == fs ? mats : material (rate, false);
        for (const auto& m : use)
        {
            const auto e = listen (m.l, m.stereo ? &m.r : nullptr, rate); aemon::LoudnessMeter u; u.prepare (rate, 2); const int len = std::max (1, (int) std::round (rate * 0.1));
            for (size_t i = 0, b = 0; i + (size_t) len <= m.l.size() && b < e.loud.size(); i += (size_t) len, ++b)
            {
                const float* ch[2] { m.l.data() + i, (m.stereo ? m.r : m.l).data() + i }; u.process (ch, m.stereo ? 2 : 1, len); ++blocks;
                const auto d = [] (double a, double b) { return std::isinf (a) && std::isinf (b) ? 0.0 : std::abs (a - b); };
                if (u.getMomentary() > -70) worst = std::max ({ worst, d (e.loud[b].m, u.getMomentary()), d (e.loud[b].st, u.getShortTerm()) });
                if (u.getIntegrated() > -70) worst = std::max (worst, d (e.loud[b].in, u.getIntegrated()));
                worstTp = std::max (worstTp, d (e.loud[b].tp, u.getTruePeakMaxDb()));
            }
        }
        check (worst <= 0.1 && worstTp <= 0.1 && blocks > 0, "Loudness as the Utility meter reads it at " + num (rate / 1000) + " kHz", "worst " + num (worst, 4) + " LU, true peak " + num (worstTp, 4) + " dB, " + std::to_string (blocks) + " readings");
    }
    // 6. Words (proposed bar): where the Rider itself hears words, the ear does (95 %), with the level of the words within 0.5 dB (95 % of those hops)
    {
        int rv = 0, both = 0, lv = 0, close = 0, quiet = 0, quietWords = 0, vow = 0, vowEar = 0, vowRider = 0, pause = 0, pauseEar = 0, pauseRider = 0;
        for (const auto& m : mats)
        {
            const auto e = listen (m.l, &m.r, fs); const auto d = riderHears (m.l, m.r, fs);
            for (size_t k = 0; k + 1 < d.voiced.size() && k < e.words.size(); ++k)
            {
                if (d.voiced[k + 1]) { ++rv; both += e.words[k].words; if (e.words[k].words && e.words[k].has && d.level[k + 1] > -200) { ++lv; close += std::abs (e.words[k].db - d.level[k + 1]) <= 0.5; } }
            }
            if (detail) { int r1 = 0, b1 = 0; for (size_t k = 0; k + 1 < d.voiced.size() && k < e.words.size(); ++k) if (d.voiced[k + 1]) { ++r1; b1 += e.words[k].words; } std::printf ("INFO  words %s: %d of %d\n", m.name.c_str(), b1, r1); }
            // against the truth of the take: inside vowels, and in the pauses (no sound of the voice itself, only the room)
            { const int hop = (int) std::lround (fs * 0.010); std::vector<char> t (e.words.size() + 1, 0); for (auto& mk : m.marks) for (int k = mk.from / hop; k <= mk.to / hop && k < (int) t.size(); ++k) t[(size_t) k] = (mk.kind == 'v' && k > mk.from / hop && k < mk.to / hop && t[(size_t) k] != 'x') ? 'v' : 'x';
              for (size_t k = 0; k < e.words.size() && k + 1 < d.voiced.size(); ++k) { if (t[k] == 'v') { ++vow; vowEar += e.words[k].words; vowRider += d.voiced[k + 1]; } else if (t[k] == 0 && ! m.marks.empty()) { ++pause; pauseEar += e.words[k].words; pauseRider += d.voiced[k + 1]; } } }
            // S, T, SH and breaths are not words
            const int hop = (int) std::lround (fs * 0.010); for (auto& mk : m.marks) if (mk.kind != 'v') for (int k = mk.from / hop + 1; k < mk.to / hop && k < (int) e.words.size(); ++k) { ++quiet; quietWords += e.words[(size_t) k].words; if (detail && e.words[(size_t) k].words) std::printf ("INFO  words on '%c' in %s, the Rider %s\n", mk.kind, m.name.c_str(), (size_t) k + 1 < d.voiced.size() && d.voiced[(size_t) k + 1] ? "too" : "not"); }
        }
        std::printf ("INFO  words against the truth of the takes: inside vowels the ear %.1f %%, the Rider %.1f %%; in pauses the ear %.1f %%, the Rider %.1f %%\n", 100.0 * vowEar / std::max (1, vow), 100.0 * vowRider / std::max (1, vow), 100.0 * pauseEar / std::max (1, pause), 100.0 * pauseRider / std::max (1, pause));
        check (both >= 0.95 * rv, "Words (proposed): heard wherever the Rider hears them", num (100.0 * both / std::max (1, rv)) + " % of " + std::to_string (rv) + " hops");
        check (close >= 0.95 * lv, "Words (proposed): their level within 0.5 dB of the Rider's own", num (100.0 * close / std::max (1, lv)) + " % of " + std::to_string (lv) + " hops");
        check (quietWords <= 0.02 * quiet, "Words (proposed): S, T, SH and breaths are not words", num (100.0 * quietWords / std::max (1, quiet), 2) + " % of " + std::to_string (quiet) + " hops");
    }
    // 7. Breath (proposed bar): the middle of every breath found (90 % of its time), never on vowels or S (1 %), seldom anywhere else (2 %)
    {
        double inB = 0, inBFound = 0, onV = 0, onVFound = 0, onS = 0, onSFound = 0, rest = 0, restFound = 0; int found = 0, breaths = 0;
        for (const auto& m : mats)
        {
            bool any = false; for (auto& mk : m.marks) any |= mk.kind == 'b'; if (! any) continue;
            const auto e = listen (m.l, m.stereo ? &m.r : nullptr, fs); std::vector<char> said (m.l.size(), 0), truth (m.l.size(), 0);
            for (auto [a, b] : e.breaths) for (int64_t i = std::max<int64_t> (0, a); i < std::min<int64_t> (b, (int64_t) said.size()); ++i) said[(size_t) i] = 1;
            for (auto& mk : m.marks) { const char c = mk.kind == 'b' ? 'b' : (mk.kind == 'v' ? 'v' : 's'); for (int i = mk.from; i < mk.to; ++i) truth[(size_t) i] = c; }
            const double was[4] { inB, inBFound, rest, restFound };
            for (auto& mk : m.marks) if (mk.kind == 'b') { ++breaths; const int q = (mk.to - mk.from) / 4; int f = 0; for (int i = mk.from + q; i < mk.to - q; ++i) { inB += 1; inBFound += said[(size_t) i]; f += said[(size_t) i]; } found += f > (mk.to - mk.from) / 4; }
            const int near = (int) (0.12 * fs);
            for (size_t i = 0; i < said.size(); ++i)
            {
                if (truth[i] == 'v') { onV += 1; onVFound += said[i]; } else if (truth[i] == 's') { onS += 1; onSFound += said[i]; }
                else if (truth[i] == 0) { bool close = false; for (int k : { -near, near }) { const int64_t j = (int64_t) i + k; close |= j >= 0 && j < (int64_t) truth.size() && truth[(size_t) j] == 'b'; } if (! close) { rest += 1; restFound += said[i]; } }
            }
            if (detail) std::printf ("INFO  breath in %s: middles %.1f %%, elsewhere %.2f %%\n", m.name.c_str(), 100 * (inBFound - was[1]) / std::max (1.0, inB - was[0]), 100 * (restFound - was[3]) / std::max (1.0, rest - was[2]));
        }
        check (inBFound >= 0.9 * inB, "Breath (proposed): the middle of every breath is found", num (100 * inBFound / std::max (1.0, inB)) + " % of its time, " + std::to_string (found) + " of " + std::to_string (breaths) + " breaths");
        check (onVFound <= 0.01 * onV && onSFound <= 0.01 * onS, "Breath (proposed): never on vowels or S", "vowels " + num (100 * onVFound / std::max (1.0, onV), 2) + " %, S " + num (100 * onSFound / std::max (1.0, onS), 2) + " %");
        check (restFound <= 0.02 * rest, "Breath (proposed): seldom anywhere else (pauses, rooms)", num (100 * restFound / std::max (1.0, rest), 2) + " % of the time");
        { tunevoice::Rnd r; Vec sil ((size_t) (3 * fs), 0.0f), hiss ((size_t) (3 * fs)); for (auto& v : hiss) v = (float) (1e-4 * r.next()); const auto a = listen (sil, nullptr, fs), b = listen (hiss, nullptr, fs); check (a.breaths.empty() && b.breaths.empty(), "Breath (proposed): silence and a faint hiss are no breath", std::to_string (a.breaths.size() + b.breaths.size()) + " found"); }
    }
    // 8. Level (proposed): the level of the last 10 ms, as measured directly (0.01 dB)
    {
        const auto& m = mats[0]; const auto e = listen (m.l, nullptr, fs); const int hop = (int) std::lround (fs * 0.010); double worst = 0;
        for (size_t k = 0; k < e.level.size(); ++k) { double s = 0; for (int i = 0; i < hop; ++i) { const double v = m.l[k * (size_t) hop + (size_t) i]; s += v * v; } const double db = 10 * std::log10 (s / hop + 1e-20); if (db > -100) worst = std::max (worst, std::abs (db - e.level[k])); }
        check (worst <= 0.01, "Level: the last 10 ms as measured directly", num (worst, 4) + " dB");
    }
    // 9. Tempo and position: exactly the DAW's, never guessed
    {
        aemon::ear::Host h; h.known = true; h.bpm = 93.7; h.beat = 12.25; h.playing = true; h.num = 6; h.den = 8; const auto a = listen (mats[0].l, nullptr, fs, {}, 512, h); const auto b = listen (mats[0].l, nullptr, fs);
        check (a.host.known && a.host.bpm == 93.7 && a.host.beat == 12.25 && a.host.playing && a.host.num == 6 && a.host.den == 8, "Tempo and position: exactly the DAW's", num (a.host.bpm, 2) + " BPM at beat " + num (a.host.beat, 2));
        check (! b.host.known && b.host.bpm == 0, "No tempo from the DAW: none is guessed", "");
    }
    // 10. Nothing the ear does changes any module's sound: the input is untouched, the modules give the same samples with it listening
    {
        const auto& m = mats[0]; Vec l = m.l, r = m.r; Ear e; e.prepare (fs, 2, {}); bool untouched = true, same = true;
        auto run = [&] (bool withEar)
        {
            Vec a = l, b = r; aemon::tune::Engine t; t.prepare (fs, 2, true, 65); aemon::tune::Params tp; tp.manner = aemon::tune::along (0.8); aemon::deess::Engine d; aemon::deess::Params dp; dp.amount = 0.6; d.setParams (dp); d.prepare (fs); aemon::rider::Engine rd; aemon::rider::Params rp; rp.even = 1; rd.setParams (rp); rd.prepare (fs);
            for (size_t i = 0; i < a.size(); i += 256)
            {
                const int n = (int) std::min<size_t> (256, a.size() - i); Vec c0 (a.begin() + (long) i, a.begin() + (long) i + n), c1 (b.begin() + (long) i, b.begin() + (long) i + n);
                if (withEar) { e.process (a.data() + i, b.data() + i, n, {}); for (int k = 0; k < n; ++k) untouched &= a[i + (size_t) k] == c0[(size_t) k] && b[i + (size_t) k] == c1[(size_t) k]; }
                t.process (a.data() + i, b.data() + i, n, tp, [] (const aemon::tune::Engine::Frame&) {}); d.process (a.data() + i, b.data() + i, n); rd.process (a.data() + i, b.data() + i, n);
            }
            return std::pair { a, b };
        };
        const auto x = run (false), y = run (true); same = x == y;
        check (untouched && same, "Nothing the ear does changes a module's sound (Tune, De-esser, Rider in a row, with and without the ear)", untouched ? "input untouched" : "input changed");
    }
    // 11. The same at every block size
    {
        const auto& m = mats.back(); const auto a = listen (m.l, &m.r, fs, {}, 512), b = listen (m.l, &m.r, fs, {}, 1), c = listen (m.l, &m.r, fs, {}, 37), d = listen (m.l, &m.r, fs, {}, 4096);
        auto same = [] (const Said& x, const Said& y) { if (x.voice.size() != y.voice.size() || x.s != y.s || x.level != y.level || x.breaths != y.breaths || x.words.size() != y.words.size()) return false; for (size_t i = 0; i < x.voice.size(); ++i) if (x.voice[i].voice != y.voice[i].voice || x.voice[i].midi != y.voice[i].midi) return false; for (size_t i = 0; i < x.words.size(); ++i) if (x.words[i].words != y.words[i].words || x.words[i].db != y.words[i].db) return false; return x.key.root == y.key.root && x.key.sure == y.key.sure; };
        check (same (a, b) && same (a, c) && same (a, d), "The same at every block size (1, 37, 512, 4096)", "");
    }
    // 12. Anything thrown at it: finite, and silence stays silence
    {
        tunevoice::Rnd r; bool fine = true; Vec x ((size_t) (2 * fs)); for (int k = 0; k < 4; ++k)
        {
            for (size_t i = 0; i < x.size(); ++i) x[i] = k == 0 ? (float) r.next() : (k == 1 ? (float) (0.9 * std::sin (2 * tunevoice::pi * (40 + 9000.0 * (double) i / fs) * (double) i / fs)) : (k == 2 ? (i % 9000 < 4500 ? 1.0f : -1.0f) : 1e-38f));
            Ear e; e.prepare (fs, 1, {}); e.process (x.data(), nullptr, (int) x.size(), {}, [&] (Part, const Heard& h) { fine &= std::isfinite (h.midi) && std::isfinite (h.s) && std::isfinite (h.wordsDb) && std::isfinite (h.levelDb) && ! std::isnan (h.momentary) && ! std::isnan (h.integrated); });
        }
        check (fine, "Noise, sweeps, squares and tiny numbers: everything it says is a number", "");
    }
    // 13. The cost: listening once against the modules listening apart (Tune's ear and key, the De-esser's detector, the Rider's words, the meter)
    for (double rate : { 48000.0, 96000.0, 192000.0 })
    {
        const auto t = earvoice::rap (rate, 10, {}); const Vec l = t.x, r = earvoice::room (t.x, rate, -16, 14, 5); const double secs = (double) l.size() / rate;
        auto time = [&] (auto f) { double best = 1e9; for (int k = 0; k < 3; ++k) { const auto a = std::chrono::steady_clock::now(); f(); best = std::min (best, std::chrono::duration<double> (std::chrono::steady_clock::now() - a).count()); } return 100 * best / secs; };
        const double once = time ([&] { Ear e; e.prepare (rate, 2, {}); for (size_t i = 0; i < l.size(); i += 512) e.process (l.data() + i, r.data() + i, (int) std::min<size_t> (512, l.size() - i), {}); });
        const double apart = time ([&]
        {
            aemon::tune::Listener tl; tl.patience = 1; tl.lowest = 65; tl.prepare (rate); aemon::tune::Heard th; aemon::tune::KeyFinder kf; double last = 0;
            aemon::deess::Bands b; b.prepare (rate); b.setRange (aemon::deess::bandLow (6500), aemon::deess::bandHigh (6500)); aemon::deess::Judge j; j.prepare (b.hopLength() / rate); aemon::deess::Params dp;
            aemon::rider::Listener rl; rl.prepare (rate, true); aemon::rider::Listener::Hop rh; aemon::rider::Judge rj; rj.prepare(); aemon::rider::Params rp; double lv = 0;
            aemon::LoudnessMeter u; u.prepare (rate, 2);
            for (size_t i = 0; i < l.size(); i += 512)
            {
                const int n = (int) std::min<size_t> (512, l.size() - i);
                for (int k = 0; k < n; ++k)
                {
                    const float a = l[i + (size_t) k], c = r[i + (size_t) k];
                    if (tl.push (0.5f * (a + c), th) && th.voiced) { const double s = 69 + 12 * std::log2 (th.hz / 440); kf.add (s, tl.hopLength() / rate, std::exp (-std::pow ((s - last) / 0.06, 2))); last = s; }
                    if (b.push (a, c, true)) j.step (b.sDb, b.bDb, dp);
                    if (rl.push (a, c, rh)) rj.step (rh, rp, lv);
                }
                const float* ch[2] { l.data() + i, r.data() + i }; u.process (ch, 2, n);
            }
        });
        check (once < apart, "Listening once costs less than the modules listening apart, " + num (rate / 1000, 0) + " kHz stereo", "once " + num (once, 2) + " %, apart " + num (apart, 2) + " % of one core");
    }
    std::printf ("\n%s\n", failures ? "SOME TESTS FAILED" : "ALL PASSED"); return failures ? 1 : 0;
}
