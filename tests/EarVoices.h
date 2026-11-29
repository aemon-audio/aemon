// Spoken and rapped voices for the Rack's ear tests, with the place of every vowel, S, T, SH and breath known. Made here, no recording.
// Pulses through moving formants (as tests/TuneVoice.h), shaped noise for the consonants and the breaths. AGPL-3.0-or-later.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace earvoice
{
constexpr double pi = 3.14159265358979323846;
struct Rnd { unsigned s = 5; double next() { s = s * 1664525u + 1013904223u; return (double) s / 2147483648.0 - 1.0; } };
struct Res { double a = 0, b = 0; double run (double x, double f, double bw, double fs) { const double r = std::exp (-pi * bw / fs), c = 2 * r * std::cos (2 * pi * std::min (f, fs * 0.45) / fs), g = 1 - c + r * r; const double y = g * x + c * a - r * r * b; b = a; a = y; return y; } };
struct Bp { double a = 0, b = 0; double run (double x, double f, double q, double fs) { const double g = std::tan (pi * std::min (f, fs * 0.45) / fs), k = 1 / q, a1 = 1 / (1 + g * (g + k)), v1 = a1 * (a + g * (x - b)), v2 = b + g * v1; a = 2 * v1 - a; b = 2 * v2 - b; return v1 * k; } };

/** 'v' the vowel of a syllable, 's' S, 'x' SH, 't' T, 'b' a breath. */
struct Mark { char kind; int from, to; };
struct Take { std::vector<float> x; std::vector<double> hz; std::vector<Mark> marks; };

/** pitch: the speaking or rapping pitch in Hz. melodic: syllables rest on notes of a minor scale instead of falling like speech.
    breathDb: how far the breaths are under the vowels (RMS). */
struct Style { double pitch = 130, formant = 1, sFreq = 7000, level = 0.5, breathDb = -24; bool melodic = false; unsigned seed = 3; double syllable = 0.17; };

inline Take rap (double fs, double seconds, Style st = {})
{
    static const double F[5][4] { { 760, 1250, 2600, 3500 }, { 480, 1850, 2550, 3500 }, { 310, 2200, 2950, 3600 }, { 480, 880, 2500, 3500 }, { 340, 820, 2300, 3400 } }; static const double G[4] { 1, 0.6, 0.35, 0.2 }, BW[4] { 80, 100, 150, 220 };
    static const int minor[7] { 0, 2, 3, 5, 7, 8, 10 };
    Rnd r; r.s = st.seed; const int n = (int) (seconds * fs); Take t; t.x.assign ((size_t) n, 0.0f); t.hz.assign ((size_t) n, 0.0);
    // the plan of the take: phrases of six to ten syllables, a breath before each, a pause after
    struct Syl { int from, to; double f0, f1; int vowel; char cons; int consLen; };
    std::vector<Syl> syl; std::vector<Mark> breaths; int at = (int) (0.15 * fs);
    while (at < n - (int) (1.2 * fs))
    {
        const int bl = (int) ((0.28 + 0.12 * (0.5 + 0.5 * r.next())) * fs); breaths.push_back ({ 'b', at, at + bl }); at += bl + (int) (0.06 * fs);
        const int count = 6 + (int) ((0.5 + 0.5 * r.next()) * 4.99); const double base = st.pitch * std::pow (2.0, 0.08 * r.next());
        for (int k = 0; k < count && at < n - (int) (0.6 * fs); ++k)
        {
            Syl s; const double len = st.syllable * (0.7 + 0.6 * (0.5 + 0.5 * r.next())); const double u = 0.5 + 0.5 * r.next(); s.cons = u < 0.3 ? 's' : (u < 0.42 ? 'x' : (u < 0.6 ? 't' : 0));
            s.consLen = s.cons == 's' ? (int) (0.09 * fs) : (s.cons == 'x' ? (int) (0.08 * fs) : (s.cons == 't' ? (int) (0.025 * fs) : 0));
            s.from = at; s.to = at + s.consLen + (int) (len * fs); s.vowel = (int) ((0.5 + 0.5 * r.next()) * 4.99);
            if (st.melodic) { const int d = (int) ((0.5 + 0.5 * r.next()) * 6.99); s.f0 = s.f1 = base * std::pow (2.0, minor[d] / 12.0); }
            else { s.f0 = base * std::pow (2.0, (1.5 + 2 * r.next()) / 12.0); s.f1 = base * std::pow (2.0, (-2.5 + 1.5 * r.next()) / 12.0) * (k == count - 1 ? 0.9 : 1.0); }
            syl.push_back (s); at = s.to + (int) ((0.015 + 0.03 * (0.5 + 0.5 * r.next())) * fs);
        }
        at += (int) ((0.25 + 0.25 * (0.5 + 0.5 * r.next())) * fs);
    }
    // the voice
    std::vector<float> voice ((size_t) n, 0.0f), cons ((size_t) n, 0.0f), air ((size_t) n, 0.0f);
    Res f[4]; Bp c1, c2, a1, a2; double ph = 0, last = 0, env = 0, jit = 0, cur[4] { 760, 1250, 2600, 3500 }; size_t si = 0;
    for (int i = 0; i < n; ++i)
    {
        while (si < syl.size() && i >= syl[si].to) ++si;
        const bool in = si < syl.size() && i >= syl[si].from; const Syl* s = in ? &syl[si] : nullptr;
        const bool vowel = s && i >= s->from + s->consLen; double hz = 0;
        if (vowel) { const double u = (double) (i - s->from - s->consLen) / std::max (1, s->to - s->from - s->consLen); hz = s->f0 * std::pow (s->f1 / s->f0, u); jit += (r.next() - jit) * 0.002; hz *= std::pow (2.0, jit * 50 / 1200.0); }
        t.hz[(size_t) i] = hz; ph += hz / fs; if (ph >= 1) ph -= 1;
        const double gl = ph < 0.6 ? std::pow (std::sin (pi * std::pow (ph / 0.6, 1.6)), 2) : 0, src = (gl - last) * fs / 48000; last = gl;
        env += ((vowel ? 1.0 : 0.0) - env) * (1 - std::exp (-1 / (0.006 * fs)));
        if (s) for (int k = 0; k < 4; ++k) cur[k] += (F[s->vowel][k] * st.formant - cur[k]) * (1 - std::exp (-1 / (0.025 * fs)));
        double y = 0; for (int k = 0; k < 4; ++k) y += f[k].run (src * 8 * env, cur[k], BW[k], fs) * G[k] * (k % 2 ? -1 : 1) * cur[k] / 500;
        voice[(size_t) i] = (float) y;
        const double nz = r.next() * std::sqrt (fs / 48000);
        if (s && s->cons && i < s->from + s->consLen)
        {
            const int j = i - s->from; const double e = std::min (1.0, j / (0.012 * fs)) * std::min (1.0, (s->consLen - j) / (0.01 * fs));
            const double fq = s->cons == 's' ? st.sFreq : (s->cons == 'x' ? 3900 : 5200);
            cons[(size_t) i] = (float) (c2.run (c1.run (nz, fq, s->cons == 't' ? 0.8 : 1.2, fs), fq, 0.6, fs) * e * (s->cons == 't' ? 1.6 : 1.0));
        }
        air[(size_t) i] = (float) (a1.run (nz, 1700, 0.7, fs) + 0.8 * a2.run (nz, 4800, 0.6, fs));
    }
    // levels: consonants against the vowels, breaths `breathDb` under them
    double ev = 1e-20; long nv = 0; for (auto& s : syl) for (int i = s.from + s.consLen; i < s.to; ++i) { ev += (double) voice[(size_t) i] * voice[(size_t) i]; ++nv; } const double vr = std::sqrt (ev / std::max (1L, nv));
    double ec = 1e-20; long nc = 0; for (auto& s : syl) if (s.cons == 's') for (int i = s.from; i < s.from + s.consLen; ++i) { ec += (double) cons[(size_t) i] * cons[(size_t) i]; ++nc; } const double cg = nc ? vr * std::pow (10.0, -4.0 / 20) / std::sqrt (ec / nc) : 1;
    double ea = 1e-20; for (float v : air) ea += (double) v * v; const double ag = vr * std::pow (10.0, st.breathDb / 20) / std::sqrt (ea / n) * std::sqrt (2.0);
    for (int i = 0; i < n; ++i) t.x[(size_t) i] = voice[(size_t) i] + (float) (cg * cons[(size_t) i]);
    for (auto& b : breaths) for (int i = b.from; i < b.to; ++i) t.x[(size_t) i] += (float) (ag * air[(size_t) i] * std::sin (pi * (i - b.from) / (b.to - b.from)));
    double peak = 1e-9; for (float v : t.x) peak = std::max (peak, (double) std::abs (v));
    for (auto& v : t.x) v = (float) (v / peak * st.level);
    for (auto& s : syl) { if (s.cons) t.marks.push_back ({ s.cons, s.from, s.from + s.consLen }); t.marks.push_back ({ 'v', s.from + s.consLen, s.to }); }
    for (auto& b : breaths) t.marks.push_back (b);
    std::sort (t.marks.begin(), t.marks.end(), [] (const Mark& a, const Mark& b) { return a.from < b.from; });
    return t;
}

/** A room on one side: early echoes and a decaying tail, `db` under the sound, `decay` per second (14 small, 6 large). */
inline std::vector<float> room (const std::vector<float>& x, double fs, double db, double decay, unsigned seed)
{
    Rnd r; r.s = seed; std::vector<float> wet (x.size(), 0.0f); double ex = 1e-20; for (float v : x) ex += (double) v * v;
    const double len = 3.5 / decay; for (int k = 0; k < 700; ++k)
    {
        const double t = 0.003 + len * (0.5 + 0.5 * r.next()), g = r.next() * std::exp (-t * decay); const size_t d = (size_t) (t * fs);
        for (size_t i = d; i < x.size(); ++i) wet[i] += (float) (g * x[i - d]);
    }
    double ew = 1e-20; for (float v : wet) ew += (double) v * v; const double k = std::sqrt (ex / ew) * std::pow (10.0, db / 20);
    std::vector<float> y = x; for (size_t i = 0; i < x.size(); ++i) y[i] += (float) (k * wet[i]); return y;
}
} // namespace earvoice
