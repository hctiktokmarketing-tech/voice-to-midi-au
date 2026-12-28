// Voice to MIDI engine: pitch detection + note forming + scale snapping.
// Plain C++17, no dependencies, no allocation after prepare().
// This is a line-for-line port of the engine in "Voice to MIDI.html".
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace v2m
{

//==============================================================================
struct ScaleDef { const char* name; int count; int iv[12]; };

static const int kNumScales = 25;
static const ScaleDef kScales[kNumScales] = {
    { "Major",                   7, { 0, 2, 4, 5, 7, 9, 11 } },
    { "Natural Minor",           7, { 0, 2, 3, 5, 7, 8, 10 } },
    { "Harmonic Minor",          7, { 0, 2, 3, 5, 7, 8, 11 } },
    { "Melodic Minor",           7, { 0, 2, 3, 5, 7, 9, 11 } },
    { "Major Pentatonic",        5, { 0, 2, 4, 7, 9 } },
    { "Minor Pentatonic",        5, { 0, 3, 5, 7, 10 } },
    { "Blues",                   6, { 0, 3, 5, 6, 7, 10 } },
    { "Major Blues",             6, { 0, 2, 3, 4, 7, 9 } },
    { "Dorian",                  7, { 0, 2, 3, 5, 7, 9, 10 } },
    { "Phrygian",                7, { 0, 1, 3, 5, 7, 8, 10 } },
    { "Lydian",                  7, { 0, 2, 4, 6, 7, 9, 11 } },
    { "Mixolydian",              7, { 0, 2, 4, 5, 7, 9, 10 } },
    { "Locrian",                 7, { 0, 1, 3, 5, 6, 8, 10 } },
    { "Harmonic Major",          7, { 0, 2, 4, 5, 7, 8, 11 } },
    { "Phrygian Dominant",       7, { 0, 1, 4, 5, 7, 8, 10 } },
    { "Lydian Dominant",         7, { 0, 2, 4, 6, 7, 9, 10 } },
    { "Double Harmonic",         7, { 0, 1, 4, 5, 7, 8, 11 } },
    { "Hungarian Minor",         7, { 0, 2, 3, 6, 7, 8, 11 } },
    { "Bebop Dominant",          8, { 0, 2, 4, 5, 7, 9, 10, 11 } },
    { "Whole Tone",              6, { 0, 2, 4, 6, 8, 10 } },
    { "Diminished (whole-half)", 8, { 0, 2, 3, 5, 6, 8, 9, 11 } },
    { "Diminished (half-whole)", 8, { 0, 1, 3, 4, 6, 7, 9, 10 } },
    { "Hirajoshi",               5, { 0, 2, 3, 7, 8 } },
    { "In Sen",                  5, { 0, 1, 5, 7, 10 } },
    { "Chromatic (no snapping)", 12, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 } },
};

static const int kNoNote = -1000;

inline bool inScale (int note, int root, const ScaleDef& s) noexcept
{
    const int pc = (((note - root) % 12) + 12) % 12;
    for (int i = 0; i < s.count; ++i)
        if (s.iv[i] == pc) return true;
    return false;
}

/** Nearest note of the scale to a fractional MIDI pitch. Ties go down. */
inline int snapToScale (double m, int root, const ScaleDef& s) noexcept
{
    int best = kNoNote;
    double bd = 1e9;
    const int base = (int) std::floor (m + 0.5);
    for (int n = base - 6; n <= base + 6; ++n)
    {
        if (! inScale (n, root, s)) continue;
        const double dist = std::fabs (m - n);
        if (dist < bd - 1e-9) { bd = dist; best = n; }
    }
    return best;
}

//==============================================================================
/** One pitch reading. f = 0 means silence. */
struct Hop
{
    double f = 0.0;     ///< Hz
    double c = 0.0;     ///< confidence 0..1
    double rms = 0.0;   ///< linear level
    double tMs = 0.0;   ///< time on the audio clock
};

/** YIN pitch detection on two window lengths: a long one that is accurate and can hold
    low notes, and a short one that takes over for the few milliseconds where a note has
    just started or changed and the long one is still looking at a mix of old and new. */
class PitchDetector
{
public:
    void prepare (double sampleRate)
    {
        dec = sampleRate > 100000.0 ? 4 : (sampleRate > 50000.0 ? 2 : 1);
        sr = sampleRate / dec;
        const double k = sr / 48000.0;
        Wm = (int) std::floor (768.0 * k + 0.5);
        Wf = (int) std::floor (384.0 * k + 0.5);
        tMin = std::max (2, (int) std::floor (sr / 1100.0));
        tMaxM = (int) std::ceil (sr / 62.0);
        tMaxF = (int) std::floor (sr / 200.0);
        N = Wm + tMaxM + 4;
        hop = 256;

        ring.assign ((size_t) N, 0.0f);
        x.assign ((size_t) N, 0.0f);
        cs.assign ((size_t) N + 1, 0.0);
        dm.assign ((size_t) tMaxM + 2, 0.0);
        df.assign ((size_t) tMaxF + 2, 0.0);

        w = 0; count = 0; acc = 0.0; accN = 0; samples = 0;
        prevTau = 0.0; prevFast = 0.0;

        const double pi = 3.14159265358979323846;
        const double rc = 1.0 / (2.0 * pi * 70.0);      // 70 Hz high-pass
        hpA = rc / (rc + 1.0 / sr); hpX = 0.0; hpY = 0.0;

        M = 1; while (M < N) M <<= 1;
        cosT.resize ((size_t) M / 2); sinT.resize ((size_t) M / 2);
        for (int i = 0; i < M / 2; ++i)
        {
            cosT[(size_t) i] = std::cos (2.0 * pi * i / M);
            sinT[(size_t) i] = std::sin (2.0 * pi * i / M);
        }
        rev.resize ((size_t) M);
        int bits = 0; while ((1 << bits) < M) ++bits;
        for (int i = 0; i < M; ++i)
        {
            int r = 0;
            for (int j = 0; j < bits; ++j) if (i & (1 << j)) r |= 1 << (bits - 1 - j);
            rev[(size_t) i] = r;
        }
        ar.assign ((size_t) M, 0.0); ai.assign ((size_t) M, 0.0);
        yr.assign ((size_t) M, 0.0); yi.assign ((size_t) M, 0.0);
        prepared = true;
    }

    bool isPrepared() const noexcept { return prepared; }

    /** Feed one mono sample. Returns true when a new reading was written to `out`. */
    bool push (float sample, Hop& out) noexcept
    {
        acc += sample;
        if (++accN < dec) return false;
        const double xin = acc / dec;
        acc = 0.0; accN = 0;
        hpY = hpA * (hpY + xin - hpX); hpX = xin;
        ring[(size_t) w] = (float) hpY;
        w = (w + 1) % N;
        ++samples;
        if (++count < hop) return false;
        count = 0;
        analyze (out);
        return true;
    }

private:
    void fft (std::vector<double>& re, std::vector<double>& im) noexcept
    {
        for (int i = 0; i < M; ++i)
        {
            const int r = rev[(size_t) i];
            if (r > i) { std::swap (re[(size_t) i], re[(size_t) r]); std::swap (im[(size_t) i], im[(size_t) r]); }
        }
        for (int size = 2; size <= M; size <<= 1)
        {
            const int half = size >> 1, step = M / size;
            for (int i = 0; i < M; i += size)
            {
                for (int j = 0, k = 0; j < half; ++j, k += step)
                {
                    const double wr = cosT[(size_t) k], wi = -sinT[(size_t) k];
                    const size_t p = (size_t) (i + j), q = p + (size_t) half;
                    const double tr = re[q] * wr - im[q] * wi, ti = re[q] * wi + im[q] * wr;
                    re[q] = re[p] - tr; im[q] = im[p] - ti; re[p] += tr; im[p] += ti;
                }
            }
        }
    }

    // YIN difference function, measured backwards from the newest sample so a lag of tau
    // only needs the newest W + tau samples: high notes are heard sooner than low ones.
    void yinFast (int W, int tMax, std::vector<double>& d) noexcept
    {
        const int b = N - W;
        double run = 0.0; d[0] = 1.0;
        for (int tau = 1; tau <= tMax; ++tau)
        {
            double sum = 0.0;
            const float* p = x.data() + b;
            const float* q = p - tau;
            for (int j = 0; j < W; ++j) { const double v = (double) p[j] - (double) q[j]; sum += v * v; }
            run += sum;
            d[(size_t) tau] = run > 0.0 ? sum * tau / run : 1.0;
        }
    }

    void yinMain (int W, int tMax, std::vector<double>& d) noexcept
    {
        const int b = N - W;
        std::fill (ar.begin(), ar.end(), 0.0); std::fill (ai.begin(), ai.end(), 0.0);
        std::fill (yr.begin(), yr.end(), 0.0); std::fill (yi.begin(), yi.end(), 0.0);
        for (int j = 0; j < W; ++j) ar[(size_t) j] = x[(size_t) (b + j)];
        for (int i = 0; i < N; ++i) yr[(size_t) i] = x[(size_t) i];
        fft (ar, ai); fft (yr, yi);
        for (size_t i = 0; i < (size_t) M; ++i)
        {
            const double pr = ar[i] * yr[i] + ai[i] * yi[i], pim = ar[i] * yi[i] - ai[i] * yr[i];
            ar[i] = pr; ai[i] = -pim;
        }
        fft (ar, ai);
        const double e0 = cs[(size_t) N] - cs[(size_t) b];
        double run = 0.0; d[0] = 1.0;
        for (int tau = 1; tau <= tMax; ++tau)
        {
            const double sum = std::max (0.0, e0 + (cs[(size_t) (N - tau)] - cs[(size_t) (b - tau)])
                                                  - 2.0 * ar[(size_t) (b - tau)] / M);
            run += sum;
            d[(size_t) tau] = run > 0.0 ? sum * tau / run : 1.0;
        }
    }

    // Shortest lag that is nearly as good as the best one. A plain fixed threshold picks an
    // octave too high whenever a vowel makes the second harmonic louder than the fundamental.
    int pick (const std::vector<double>& d, int tMax) const noexcept
    {
        double dmin = 1e9; int tmin = tMin;
        for (int t = tMin; t < tMax; ++t) if (d[(size_t) t] < dmin) { dmin = d[(size_t) t]; tmin = t; }
        const double thr = std::min (3.0 * dmin + 0.03, dmin + 0.06);
        for (int t = tMin; t < tMax; ++t)
        {
            if (d[(size_t) t] < thr)
            {
                while (t + 1 < tMax && d[(size_t) t + 1] < d[(size_t) t]) ++t;
                return t;
            }
        }
        return tmin;
    }

    int valley (const std::vector<double>& d, int t, int tMax) const noexcept
    {
        int q = t;
        for (int i = std::max (tMin, t - 2); i <= std::min (tMax - 1, t + 2); ++i)
            if (d[(size_t) i] < d[(size_t) q]) q = i;
        return q;
    }

    // An apparent jump of exactly one octave from the last hop is usually a harmonic mix-up.
    int guard (const std::vector<double>& d, int tau, int tMax) const noexcept
    {
        const int p = (int) std::floor (prevTau + 0.5);
        if (p < tMin || p >= tMax) return tau;
        const double r = (double) tau / p;
        if (r > 0.47 && r < 0.53)      { const int q = valley (d, p, tMax); if (d[(size_t) q] < 0.6 * d[(size_t) tau]) return q; }
        else if (r > 1.9 && r < 2.1)   { const int q = valley (d, p, tMax); if (d[(size_t) q] < 0.3 && d[(size_t) q] < d[(size_t) tau] + 0.1) return q; }
        return tau;
    }

    double refine (const std::vector<double>& d, int tau, int tMax) const noexcept
    {
        if (tau > 1 && tau < tMax)
        {
            const double a = d[(size_t) tau - 1], b = d[(size_t) tau], c = d[(size_t) tau + 1], den = a - 2.0 * b + c;
            if (den != 0.0) return tau + 0.5 * (a - c) / den;
        }
        return tau;
    }

    void analyze (Hop& out) noexcept
    {
        const double t = (double) samples / sr * 1000.0;
        cs[0] = 0.0;
        for (int i = 0; i < N; ++i)
        {
            const float v = ring[(size_t) ((w + i) % N)];
            x[(size_t) i] = v;
            cs[(size_t) i + 1] = cs[(size_t) i] + (double) v * (double) v;
        }
        const double rms = std::sqrt ((cs[(size_t) N] - cs[(size_t) (N - Wm)]) / Wm);
        if (rms < 1e-4)
        {
            prevTau = 0.0; prevFast = 0.0;
            out.f = 0.0; out.c = 0.0; out.rms = rms; out.tMs = t;
            return;
        }
        yinMain (Wm, tMaxM, dm);
        const int tm = guard (dm, pick (dm, tMaxM), tMaxM);
        const double cm = 1.0 - dm[(size_t) tm];
        double bt = refine (dm, tm, tMaxM), c = cm;
        if (cm < 0.85)
        {
            // The long window is unsure: a note has just started or changed. Trust the short
            // window if it has been sure of the same pitch two hops running.
            yinFast (Wf, tMaxF, df);
            const int tf = pick (df, tMaxF);
            const double cf = 1.0 - df[(size_t) tf];
            const bool steady = prevFast > 0.0 && std::fabs (12.0 * std::log2 ((double) tf / prevFast)) < 0.5;
            prevFast = cf >= 0.9 ? (double) tf : 0.0;
            if (cf >= 0.9 && steady) { bt = refine (df, tf, tMaxF); c = cf; }
        }
        else prevFast = 0.0;

        prevTau = c >= 0.8 ? bt : 0.0;
        out.f = sr / bt; out.c = c; out.rms = rms; out.tMs = t;
    }

    bool prepared = false;
    int dec = 1, Wm = 0, Wf = 0, tMin = 2, tMaxM = 0, tMaxF = 0, N = 0, hop = 256, M = 0;
    double sr = 48000.0;
    std::vector<float> ring, x;
    std::vector<double> cs, dm, df, cosT, sinT, ar, ai, yr, yi;
    std::vector<int> rev;
    int w = 0, count = 0, accN = 0;
    double acc = 0.0;
    std::int64_t samples = 0;
    double prevTau = 0.0, prevFast = 0.0;
    double hpA = 0.0, hpX = 0.0, hpY = 0.0;
};

//==============================================================================
struct Settings
{
    int root = 0;            ///< 0 = C
    int scale = 0;           ///< index into kScales
    int octave = 0;
    double gateDb = -45.0;
    double responseMs = 30.0;
    int velocity = 100;
    bool dynamicVelocity = false;
    bool retrigger = true;
};

/** Turns a stream of pitch readings into clean note on/off events.
    A note is only named once the voice has held steady, and it is named after the
    average of that steady stretch, so scoops and slides do not spray extra notes. */
class NoteTracker
{
public:
    int currentNote() const noexcept { return cur; }   ///< kNoNote when silent
    double lastLevelDb() const noexcept { return lastDb; }

    /** on(note, velocity), off(note). */
    template <typename On, typename Off>
    void feed (const Hop& h, const Settings& S, On&& on, Off&& off) noexcept
    {
        const double now = h.tMs;
        const double db = 20.0 * std::log10 (h.rms + 1e-9);
        lastDb = db;
        const bool hasM = h.f > 0.0;
        const double m = hasM ? 69.0 + 12.0 * std::log2 (h.f / 440.0) + 12.0 * S.octave : 0.0;
        const ScaleDef& sc = kScales[std::clamp (S.scale, 0, kNumScales - 1)];

        // Starting a note needs a clear, loud enough pitch. Holding one is more forgiving,
        // so breathy tails and fades do not chatter on and off.
        bool voiced = false;
        if (hasM)
            voiced = (cur == kNoNote || std::fabs (m - cur) > 1.0) ? (db > S.gateDb && h.c >= 0.8)
                                                                   : (db > S.gateDb - 6.0 && h.c >= 0.6);

        auto vel = [&S] (double d) noexcept
        {
            int v = S.velocity;
            if (S.dynamicVelocity) v = (int) std::floor (40.0 + 87.0 * (d - S.gateDb) / (-6.0 - S.gateDb) + 0.5);
            return std::clamp (v, 1, 127);
        };
        auto pick = [this, &S, &sc] (double xm) noexcept
        {
            int t = snapToScale (xm, S.root, sc);
            // stickiness: don't flip-flop when the voice sits between two notes
            if (cur != kNoNote && t != kNoNote && t != cur && std::fabs (xm - cur) - std::fabs (xm - t) < 0.3) t = cur;
            return t;
        };

        // "da-da-da" on one pitch: the level dips and comes back, the pitch never moves
        if (cur != kNoNote && S.retrigger)
        {
            peak = std::max (peak - 0.005 * std::max (0.0, now - lastNow), db);
            if (! dipped && db < peak - 8.0) { dipped = true; low = db; lowAt = now; }
            if (dipped)
            {
                if (db < low) { low = db; lowAt = now; }
                if (voiced && db > low + 5.0) { off (cur); on (cur, vel (db)); peak = db; dipped = false; }
                else if (now - lowAt > 250.0) { peak = db; dipped = false; }
            }
        }

        if (voiced)
        {
            lastV = now;
            const double spread = cur == kNoNote ? 0.6 : 0.5;
            if (run.active && std::max (run.hi, m) - std::min (run.lo, m) <= spread)
            {
                run.sum += m; ++run.n; run.lo = std::min (run.lo, m); run.hi = std::max (run.hi, m);
                run.peak = std::max (run.peak, db); run.hasOdd = false;
            }
            else if (run.active && run.n >= 2 && ! run.hasOdd)
            {
                run.hasOdd = true; run.oddM = m; run.oddDb = db; run.oddNow = now;   // one stray reading is ignored
            }
            else
            {
                const bool o = run.active && run.hasOdd;
                if (o && std::fabs (run.oddM - m) <= spread)
                {
                    const double om = run.oddM, odb = run.oddDb, onow = run.oddNow;
                    run.first = om; run.sum = om + m; run.n = 2; run.lo = std::min (om, m); run.hi = std::max (om, m);
                    run.since = onow; run.peak = std::max (odb, db);
                }
                else
                {
                    run.first = m; run.sum = m; run.n = 1; run.lo = m; run.hi = m; run.since = now; run.peak = db;
                }
                run.active = true; run.hasOdd = false;
            }

            const int t = pick (run.sum / run.n), tf = pick (m);
            if (tf == cur || tf == kNoNote) cand = kNoNote;
            else if (cand != tf) { cand = tf; candSince = now; }

            int go = kNoNote;
            const bool gliding = std::fabs (m - run.first) > 0.35;   // still sliding: wait for it to land
            if (t != kNoNote && t != cur && now - run.since >= S.responseMs && ! gliding) go = t;
            else if (cand != kNoNote && now - candSince >= 3.0 * S.responseMs) go = cand;

            if (go != kNoNote && go >= 0 && go <= 127)
            {
                const int old = cur; cur = go;
                on (go, vel (run.peak));
                if (old != kNoNote) off (old);
                peak = db; dipped = false; cand = kNoNote;
            }
        }
        else
        {
            run.active = false; cand = kNoNote;
            if (cur != kNoNote && now - lastV > 60.0) { off (cur); cur = kNoNote; }
        }
        lastNow = now;
    }

    /** Ends any sounding note. */
    template <typename Off>
    void reset (Off&& off) noexcept
    {
        if (cur != kNoNote) off (cur);
        cur = kNoNote; run.active = false; cand = kNoNote; dipped = false;
    }

private:
    struct Run
    {
        bool active = false, hasOdd = false;
        double first = 0, sum = 0, lo = 0, hi = 0, since = 0, peak = -120;
        int n = 0;
        double oddM = 0, oddDb = 0, oddNow = 0;
    };

    int cur = kNoNote, cand = kNoNote;
    Run run;
    double lastV = 0, candSince = 0, peak = -120, low = 0, lowAt = 0, lastNow = 0, lastDb = -120;
    bool dipped = false;
};

} // namespace v2m
