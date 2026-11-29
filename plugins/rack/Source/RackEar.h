// Aemon Rack: the one ear. Listens once to the vocal, before the first stage, and tells every stage what it heard. Plain C++, no JUCE,
// no allocation while listening. It only reads the sound: what it is given is never written to. AGPL-3.0-or-later.
//
// It is made of the modules' own hearing, so a stage that is told what the ear heard is told what it would have heard itself:
//   voice or not, pitch, key   Tune's Listener (mixing, the surest answer) and Tune's KeyFinder, fed exactly as Tune feeds it
//   S                          the De-esser's detector (its Bands and Judge, default where and how strict)
//   words                      the Rider's level, its test for what is brighter than it is loud, and its judgement of words; voice or not
//                              is the ear's (Tune's) over the Rider's 30 ms window, not a second pitch check
//   loudness                   the Utility meter's measure (BS.1770-4: momentary, short-term, integrated, true peak)
//   breath, level              the ear's own (no module had them)
// Tempo and position come from the host, never guessed.
#pragma once
#include "../../tune/Source/TuneEngine.h"
#include "../../deesser/Source/DeessEngine.h"
#include "../../rider/Source/RiderEngine.h"
#include <cstdint>
#include <functional>

namespace aemon::ear
{
/** What the host says. known false: it said nothing, and nothing is guessed. beat: the position in quarter notes. */
struct Host { bool known = false; double bpm = 0, beat = 0; bool playing = false; int num = 4, den = 4; };

struct Settings
{
    double lowest = 65;          // Hz, Tune's voice setting (Low 65, Middle 100, High 130): the Rack passes Tune's on
    double sFreq = 6500;         // where the S sits, as the De-esser's default
    double strictness = 0.5;     // the De-esser's default
    double wordsMs = 300;        // the Rider's default
};

/** Everything it knows, as of the last thing it said. Each part says which sample (counted from prepare) it speaks about. */
struct Heard
{
    bool voice = false; double hz = 0, midi = 0, sure = 0; int64_t voiceAt = -1;     // midi as Tune counts it (A4 = 440 Hz)
    int root = -1; bool minor = false; double keySure = 0, keySeconds = 0, tuning = 0; bool keyClaimed = false;
    double s = 0; bool isS = false; int64_t sAt = -1;                                   // s: how much it is an S, 0..1
    bool breath = false; int64_t breathFrom = -1, breathTo = -1;
    bool words = false, wordsHas = false; double wordsDb = -200; int64_t wordsAt = -1;  // wordsDb: the level of the last words (Rider's measure)
    double levelDb = -200; int64_t levelAt = -1;                                        // the last 10 ms, whole band
    double momentary = -INFINITY, shortTerm = -INFINITY, integrated = -INFINITY, truePeak = -INFINITY;
    Host host;
};
enum class Part { voice, s, breath, words, level, loudness };

/** BS.1770-4 as the Utility's meter measures it (shared/aemon_core/dsp/aemon_Loudness.cpp), number for number, without JUCE. */
class Loudness
{
public:
    void prepare (double rate)
    {
        fs = rate; blockLen = std::max (1, (int) std::round (fs * 0.1));
        { const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196, K = std::tan (tune::pi * f0 / fs), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416), a0 = 1.0 + K / Q + K * K;
          Bq s; s.b0 = (Vh + Vb * K / Q + K * K) / a0; s.b1 = 2.0 * (K * K - Vh) / a0; s.b2 = (Vh - Vb * K / Q + K * K) / a0; s.a1 = 2.0 * (K * K - 1.0) / a0; s.a2 = (1.0 - K / Q + K * K) / a0; for (auto& c : k) c[0] = s; }
        { const double f0 = 38.13547087602444, Q = 0.5003270373238773, K = std::tan (tune::pi * f0 / fs), a0 = 1.0 + K / Q + K * K;
          Bq s; s.b0 = 1.0; s.b1 = -2.0; s.b2 = 1.0; s.a1 = 2.0 * (K * K - 1.0) / a0; s.a2 = (1.0 - K / Q + K * K) / a0; for (auto& c : k) c[1] = s; }
        phases = fs < 96000.0 ? 4 : (fs < 176400.0 ? 2 : 1); reset();
    }
    void reset()
    {
        for (auto& c : k) for (auto& b : c) b.z1 = b.z2 = 0; for (auto& h : hist) h.fill (0.0f); tpPos.fill (0);
        sum = 0; count = 0; blocks.fill (0); written = 0; binCount.fill (0); binPower.fill (0); sinceInt = 0; peak = 0;
        momentary = shortTerm = integrated = truePeak = -INFINITY;
    }
    /** One sample of one or two channels. True when a 100 ms block is finished. */
    bool push (float l, float r, int chans) noexcept
    {
        double s = 0; const float x[2] { l, r };
        for (int c = 0; c < chans; ++c) { double y = k[(size_t) c][0].run (x[c]); y = k[(size_t) c][1].run (y); s += y * y; peak = std::max (peak, tp (c, x[c])); }
        sum += s; if (++count < blockLen) return false;
        finish(); return true;
    }
    double momentary = -INFINITY, shortTerm = -INFINITY, integrated = -INFINITY, truePeak = -INFINITY;

private:
    struct Bq { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0; double run (double x) noexcept { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; } };
    static float lufs (double p) noexcept { return p > 1.0e-15 ? (float) (-0.691 + 10.0 * std::log10 (p)) : -INFINITY; }
    float tp (int c, float x) noexcept
    {
        static constexpr float co[4][12] {
            { 0.0017089843750f, 0.0109863281250f, -0.0196533203125f, 0.0332031250000f, -0.0594482421875f, 0.1373291015625f, 0.9721679687500f, -0.1022949218750f, 0.0476074218750f, -0.0266113281250f, 0.0148925781250f, -0.0083007812500f },
            { -0.0291748046875f, 0.0292968750000f, -0.0517578125000f, 0.0891113281250f, -0.1665039062500f, 0.4650878906250f, 0.7797851562500f, -0.2003173828125f, 0.1015625000000f, -0.0582275390625f, 0.0330810546875f, -0.0189208984375f },
            { -0.0189208984375f, 0.0330810546875f, -0.0582275390625f, 0.1015625000000f, -0.2003173828125f, 0.7797851562500f, 0.4650878906250f, -0.1665039062500f, 0.0891113281250f, -0.0517578125000f, 0.0292968750000f, -0.0291748046875f },
            { -0.0083007812500f, 0.0148925781250f, -0.0266113281250f, 0.0476074218750f, -0.1022949218750f, 0.9721679687500f, 0.1373291015625f, -0.0594482421875f, 0.0332031250000f, -0.0196533203125f, 0.0109863281250f, 0.0017089843750f } };
        auto& h = hist[(size_t) c]; int& pos = tpPos[(size_t) c]; h[(size_t) pos] = x; float p = std::abs (x);
        if (phases > 1) { const int step = 4 / phases; for (int ph = 0; ph < 4; ph += step) { float acc = 0.0f; int idx = pos; for (int j = 0; j < 12; ++j) { acc += co[ph][j] * h[(size_t) idx]; idx = idx == 0 ? 11 : idx - 1; } p = std::max (p, std::abs (acc)); } }
        pos = (pos + 1) % 12; return p;
    }
    void finish() noexcept
    {
        blocks[(size_t) (written % 30)] = sum / count; ++written; sum = 0; count = 0;
        const int have = std::min (written, 30);
        const auto last = [&] (int n) { n = std::min (n, have); double s = 0; for (int j = 0; j < n; ++j) s += blocks[(size_t) ((written - 1 - j) % 30)]; return s / n; };
        if (written >= 4) { const double pm = last (4); const float lm = lufs (pm); momentary = lm; if (lm > -70.0f) { const int bin = std::clamp ((int) ((lm + 70.0f) * 10.0f), 0, bins - 1); ++binCount[(size_t) bin]; binPower[(size_t) bin] += pm; } }
        shortTerm = written >= 30 ? lufs (last (30)) : (written >= 4 ? lufs (last (have)) : -INFINITY);
        const float tpDb = peak > 0.0f ? std::max (-200.0f, 20.0f * std::log10 (peak)) : -INFINITY; if (tpDb > truePeak) truePeak = tpDb; peak = 0.0f;
        if (++sinceInt >= 5)
        {
            sinceInt = 0; double p = 0; uint64_t n = 0; for (int b = 0; b < bins; ++b) { p += binPower[(size_t) b]; n += binCount[(size_t) b]; }
            if (n == 0) integrated = -INFINITY;
            else { const float rel = lufs (p / (double) n) - 10.0f; double p2 = 0; uint64_t n2 = 0; for (int b = 0; b < bins; ++b) if (-70.0f + (float) b * 0.1f + 0.1f > rel) { p2 += binPower[(size_t) b]; n2 += binCount[(size_t) b]; } integrated = n2 ? lufs (p2 / (double) n2) : -INFINITY; }
        }
    }
    static constexpr int bins = 800;
    double fs = 48000, sum = 0; int blockLen = 4800, count = 0, written = 0, sinceInt = 0, phases = 4; float peak = 0;
    std::array<std::array<Bq, 2>, 2> k; std::array<std::array<float, 12>, 2> hist {}; std::array<int, 2> tpPos {};
    std::array<double, 30> blocks {}; std::array<uint32_t, bins> binCount {}; std::array<double, bins> binPower {};
};

class Ear
{
public:
    void prepare (double rate, int channels, Settings s = {})
    {
        fs = rate; chans = std::clamp (channels, 1, 2); set = s;
        tl.patience = 1; tl.lowest = set.lowest; tl.prepare (fs); hop = tl.hopLength();
        bands.prepare (fs); bands.setRange (deess::bandLow (set.sFreq), deess::bandHigh (set.sFreq)); sHop = bands.hopLength(); judge.prepare (sHop / fs); dp = {}; dp.freq = set.sFreq; dp.strictness = set.strictness;
        rl.prepare (fs, false); rHop = rl.hopLength(); for (auto& f : hiF) f.set (true, 4500, 0.7071, fs); rp = {}; rp.hears = rider::Hears::voice; rp.target = -50; rp.below = 20; rp.words = set.wordsMs;
        // the breath is told from its colour, which lies under 5 kHz: about 48 kHz is enough to hear it
        bStep = std::max (1, (int) std::lround (fs / 48000.0)); const double fb = fs / bStep; air.set (true, 2500, 0.7071, fb); bodyHp.set (true, 150, 0.7071, fb); bodyLp.set (false, 1500, 0.7071, fb);
        loud.prepare (fs);
        restart();
    }
    /** Forgets everything heard; allocates nothing. */
    void restart() noexcept
    {
        tl.restart(); finder.reset(); bands.reset(); judge.reset(); rj.prepare(); loud.reset(); for (auto& f : hiF) f.reset(); accHi = 0; air.reset(); bodyHp.reset(); bodyLp.reset();
        rl.prepare (fs, false);
        n = 0; slot = 0; slotPhase = 0; wasVoiced = false; lastVoiced = -1; settle = (int) std::lround (0.08 * fs / hop); colourSlots = std::max (1, (int) std::lround (0.02 * fs / hop)); bPhase = 0; lastSung = 0; known = -1; nextSlot = 0; slots.fill ({}); pending = 0; pendHead = 0; sinceKey = 0; levelAcc = 0; levelCount = 0;
        voiceRef = -200; lastBreathDb = 999; lastBreathEnd = -1000000; run = 0; runFrom = 0; gap = 0; inBreath = false; heard = {};
    }
    void forgetKey() noexcept { finder.reset(); }
    /** The key as it stands now (also in now(), refreshed four times a second). Claimed: sure over 0.75, as Tune's window says "sure". */
    tune::KeyFinder::Key key() const noexcept { return finder.find(); }
    const Heard& now() const noexcept { return heard; }

    /** Listens to a block (R may be null). told (Part, const Heard&) is called for each thing it says, in order. Nothing is written to L or R. */
    template <typename F> void process (const float* L, const float* R, int count, const Host& host, F&& told) noexcept
    {
        heard.host = host.known ? host : Host {};
        for (int i = 0; i < count; ++i)
        {
            const float l = L[i], r = chans > 1 && R != nullptr ? R[i] : l;
            // what each slot of Tune's hop is made of, for the breath
            Slot& sl = slots[(size_t) (slot & slotMask)]; if (slotPhase == 0) sl = {};
            const float mono = chans > 1 ? 0.5f * (l + r) : l;
            if (++bPhase >= bStep) { bPhase = 0; const double m = mono, a = air.run (m), b = bodyLp.run (bodyHp.run (m)); sl.power += m * m; sl.air += a * a; sl.body += b * b; ++sl.count; }
            // voice, pitch, key: Tune's ear
            tune::Heard h; const bool tuneHop = tl.push (mono, h); if (tuneHop) voiceHop (h, told);
            // S: the De-esser's detector, on both sides as it listens in stereo
            if (bands.push (l, r, chans > 1)) sHopStep (told);
            // words and level: the Rider's measure, 10 ms at a time
            { const double a = hiF[0].run (l), b = hiF[1].run (r); accHi += 0.5 * (a * a + b * b); }      // the Rider's top band, as it hears it
            levelAcc += chans > 1 ? 0.5 * ((double) l * l + (double) r * r) : (double) l * l;
            rider::Listener::Hop rh; if (rl.push (l, r, rh)) { if (pending < (int) queue.size()) queue[(size_t) ((pendHead + pending++) % (int) queue.size())] = { rh.level, n + 1 - rHop, rider::dbOf (accHi / rHop) > rh.level - 2.0 }; accHi = 0; const double lv = 10 * std::log10 (levelAcc / rHop + 1e-20); levelAcc = 0; heard.levelDb = lv; heard.levelAt = n + 1 - rHop; told (Part::level, heard); }
            if (loud.push (l, r, chans)) { heard.momentary = loud.momentary; heard.shortTerm = loud.shortTerm; heard.integrated = loud.integrated; heard.truePeak = loud.truePeak; told (Part::loudness, heard); }
            ++n; if (++slotPhase >= hop) { slotPhase = 0; ++slot; }
            if (tuneHop) { judgeSlots (told); judgeWords (told); }
        }
        if ((sinceKey += count) > (int) (0.25 * fs)) { sinceKey = 0; refreshKey(); }
    }
    void process (const float* L, const float* R, int count, const Host& host) noexcept { process (L, R, count, host, [] (Part, const Heard&) {}); }

private:
    struct Slot { double power = 0, air = 0, body = 0; int count = 0; bool voiced = false; };
    void refreshKey() noexcept { const auto k = finder.find(); heard.root = k.root; heard.minor = k.minor; heard.keySure = k.sure; heard.keySeconds = k.seconds; heard.tuning = k.tuning; heard.keyClaimed = k.root >= 0 && k.sure > 0.75; }

    template <typename F> void voiceHop (const tune::Heard& h, F&& told) noexcept
    {
        // as Tune's engine: the moment spoken about, the sung note, and the key fed with how still the voice is
        const int64_t at = std::max<int64_t> (0, n - h.age);
        heard.voice = h.voiced; heard.sure = h.sure; heard.voiceAt = at;
        if (h.voiced) { const double s = 69 + 12 * std::log2 (h.hz / 440.0); heard.hz = h.hz; heard.midi = s; finder.add (s, (double) hop / fs, std::exp (-std::pow ((s - lastSung) / 0.06, 2))); lastSung = s; }
        else { heard.hz = 0; heard.midi = 0; }
        // what Tune knows, slot by slot: up to the moment it speaks about. As Tune's engine does, the first 30 ms before a voice is sure are the
        // same voice; and when it is lost, the stretch it said nothing about is shared between the voice and what follows
        const int64_t s = at / hop, oldest = std::max (nextSlot, slot - slotMask + 2);
        const auto mark = [&] (int64_t from, int64_t to, bool v) { for (int64_t q = std::max (from, oldest); q <= to; ++q) slots[(size_t) (q & slotMask)].voiced = v; };
        // (back from the voice, only over what sounds like it: more body than air, so the S or T before a vowel stays what it is)
        if (h.voiced && ! wasVoiced) for (int64_t q = s, first = std::max (oldest, s - (int64_t) std::lround (0.03 * fs / hop)); q >= first; --q) { auto& z = slots[(size_t) (q & slotMask)]; if (z.air > z.body) break; z.voiced = true; }
        if (s > known) { if (! h.voiced && wasVoiced && lastVoiced < s) { const int64_t mid = (lastVoiced + s) / 2; mark (known + 1, mid, true); mark (std::max (known, mid) + 1, s, false); } else mark (known + 1, s, h.voiced); known = s; }
        else mark (s, s, h.voiced);
        wasVoiced = h.voiced; if (h.voiced) lastVoiced = s;
        told (Part::voice, heard);
    }
    template <typename F> void sHopStep (F&& told) noexcept
    {
        judge.step (bands.sDb, bands.bDb, dp);
        // the levels are those of half a window ago
        const int64_t at = std::max<int64_t> (0, n - (int64_t) (bands.halfWindow() * sHop) - sHop / 2);
        heard.s = judge.sib; heard.isS = judge.sib > 0.5; heard.sAt = at;
        told (Part::s, heard);
    }
    /** A breath: not a voice, 14 to 50 dB under it, with air in it (noise, not the tail of a vowel), for 80 ms and more. The De-esser's detector hears a
        breath as S-like too (it cuts only what is too loud): what tells them apart is the level and the length, so an S flag does not stop a breath.
        The colour is judged on the last 20 ms as well as on the slot: a room's tail is the voice's colour (more body than air), a breath is not. */
    template <typename F> void judgeSlots (F&& told) noexcept
    {
        while (nextSlot < known - settle && nextSlot < slot - 1)
        {
            const Slot& s = slots[(size_t) (nextSlot & slotMask)]; const double lv = 10 * std::log10 (s.power / std::max (1, s.count) + 1e-20), ratio = 10 * std::log10 ((s.air + 1e-20) / (s.body + 1e-20));
            if (s.voiced && lv > -90) voiceRef += (lv - voiceRef) * (voiceRef < -150 ? 1.0 : (lv > voiceRef ? 0.2 : 0.004));
            const bool level = voiceRef < -150 ? (lv > -75 && lv < -25) : (lv > std::max (-75.0, voiceRef - 50) && lv < voiceRef - 14);
            // what comes in much louder than the breath so far (the S or the word after it) is not the breath
            const double was = std::min (run > 0 ? 10 * std::log10 (breathPower / std::max (1, run) + 1e-20) : 999.0, nextSlot - lastBreathEnd < (int64_t) (0.5 * fs / hop) ? lastBreathDb : 999.0);
            double wa = 0, wb = 0; for (int j = 0; j < colourSlots; ++j) { const Slot& z = slots[(size_t) ((nextSlot - j) & slotMask)]; wa += z.air; wb += z.body; }
            const bool louder = lv > was + 10, airy = wa > wb;
            const bool cand = ! s.voiced && level && ratio > -12 && airy && ! louder;
            const int need = (int) std::lround (0.080 * fs / hop), tolerate = (int) std::lround (0.010 * fs / hop), let = (int) std::lround (0.030 * fs / hop);
            if (! inBreath)
            {
                if (cand) { if (run == 0) { runFrom = nextSlot; breathPower = 0; } ++run; breathPower += std::pow (10.0, lv / 10); gap = 0; } else if (run > 0 && (louder || ++gap > tolerate)) { run = 0; gap = 0; }
                if (run >= need) { inBreath = true; gap = 0; heard.breath = true; heard.breathFrom = runFrom * hop; heard.breathTo = -1; told (Part::breath, heard); }
            }
            else if (! s.voiced && level && ! louder) { gap = 0; ++run; breathPower += std::pow (10.0, lv / 10); }
            else if (s.voiced || louder || ++gap > let) { lastBreathDb = 10 * std::log10 (breathPower / std::max (1, run) + 1e-20); lastBreathEnd = nextSlot; inBreath = false; run = 0; heard.breath = false; heard.breathTo = (nextSlot - gap) * hop; told (Part::breath, heard); gap = 0; }
            ++nextSlot;
        }
    }
    /** The Rider's judgement of words, hop by hop, once the ear knows whether there was a voice in the 30 ms the Rider's pitch window looks at (the hop
        and 10 ms on each side). As the Rider: what is brighter than it is loud, in the hop or the next, is not words (an S, sung or not). */
    template <typename F> void judgeWords (F&& told) noexcept
    {
        while (pending > 0)
        {
            if (pending < 2) return;
            const auto& q = queue[(size_t) pendHead]; const int64_t last = (q.from + 2 * rHop - 1) / hop; if (last > known - settle || last > slot - 1) return;
            const bool bright = q.bright || queue[(size_t) ((pendHead + 1) % (int) queue.size())].bright;
            bool v = false; for (int64_t z = std::max<int64_t> ({ 0, (q.from - rHop) / hop, slot - slotMask + 2 }); z <= last && ! v; ++z) v = slots[(size_t) (z & slotMask)].voiced;
            v = v && ! bright;
            double level = 0; rider::Listener::Hop h; h.level = q.level; h.pitch = v ? 1.0 : 0.0; const bool has = rj.step (h, rp, level);
            heard.words = rj.voiced; heard.wordsHas = has; if (has) heard.wordsDb = level; heard.wordsAt = q.from; told (Part::words, heard);
            pendHead = (pendHead + 1) % (int) queue.size(); --pending;
        }
    }

    static constexpr int slotMask = 1023;
    double fs = 48000, lastSung = 0, levelAcc = 0, voiceRef = -200, breathPower = 0, lastBreathDb = 999; int chans = 1, hop = 120, sHop = 16, rHop = 480, levelCount = 0, sinceKey = 0, pending = 0, pendHead = 0, run = 0, gap = 0; int64_t n = 0, slot = 0, known = -1, nextSlot = 0, runFrom = 0; int slotPhase = 0, bPhase = 0, bStep = 1, settle = 32, colourSlots = 8; int64_t lastVoiced = -1, lastBreathEnd = -1000000; bool wasVoiced = false; bool inBreath = false;
    Settings set; Heard heard;
    tune::Listener tl; tune::KeyFinder finder;
    deess::Bands bands; deess::Judge judge; deess::Params dp;
    rider::Listener rl; rider::Judge rj; rider::Params rp;
    tune::Biquad air, bodyHp, bodyLp; Loudness loud;
    std::array<Slot, slotMask + 1> slots {};
    struct Pend { double level = -200; int64_t from = 0; bool bright = false; }; std::array<Pend, 128> queue {};
    rider::Biquad hiF[2]; double accHi = 0;
};
} // namespace aemon::ear
