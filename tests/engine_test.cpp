// Self-check for the engine. Builds with any C++17 compiler: c++ -std=c++17 -O2 -Iengine tests/engine_test.cpp
// With a file argument it reads raw mono float32 audio and prints note events (used to compare with the JS engine).
#include "V2MEngine.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace v2m;

static std::string runEngine (const std::vector<float>& sig, double sr, const Settings& S)
{
    PitchDetector det; det.prepare (sr);
    NoteTracker tr; Hop h; std::string ev; char buf[64];
    for (float s : sig)
        if (det.push (s, h))
            tr.feed (h, S,
                     [&] (int n, int v) { std::snprintf (buf, sizeof buf, "on%d@%.0f ", n, h.tMs); ev += buf; (void) v; },
                     [&] (int n) { std::snprintf (buf, sizeof buf, "off%d@%.0f ", n, h.tMs); ev += buf; });
    return ev;
}

static std::vector<float> tone (double sr, double secs, double hz, double amp, double onFrom, double onTo)
{
    std::vector<float> s ((size_t) (sr * secs));
    double ph = 0;
    for (size_t i = 0; i < s.size(); ++i)
    {
        const double t = i / sr; ph += hz / sr;
        const double a = (t >= onFrom && t < onTo) ? amp : 0.0;
        s[i] = (float) (a * (0.5 * std::sin (6.283185307179586 * ph) + 0.25 * std::sin (12.566370614359172 * ph) + 0.15 * std::sin (18.84955592153876 * ph)));
    }
    return s;
}

int main (int argc, char** argv)
{
    if (argc >= 3)
    {
        Settings S; S.scale = std::atoi (argv[2]);
        if (argc >= 4) S.responseMs = std::atof (argv[3]);
        std::vector<float> sig;
        if (FILE* f = std::fopen (argv[1], "rb"))
        {
            float b[4096]; size_t n;
            while ((n = std::fread (b, sizeof (float), 4096, f)) > 0) sig.insert (sig.end(), b, b + n);
            std::fclose (f);
        }
        std::printf ("%s\n", runEngine (sig, 48000.0, S).c_str());
        return 0;
    }

    int fails = 0;
    auto expectNotes = [&] (const char* name, const std::string& ev, std::vector<int> want)
    {
        std::vector<int> got;
        for (size_t p = 0; (p = ev.find ("on", p)) != std::string::npos; p += 2) got.push_back (std::atoi (ev.c_str() + p + 2));
        const bool ok = got == want;
        std::printf ("%s %s: %s\n", ok ? "PASS" : "FAIL", name, ev.c_str());
        if (! ok) ++fails;
    };

    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        Settings chroma; chroma.scale = kNumScales - 1;
        expectNotes ("A3 chromatic", runEngine (tone (sr, 1.0, 220.0, 0.4, 0.2, 0.8), sr, chroma), { 57 });
        expectNotes ("E2 chromatic", runEngine (tone (sr, 1.0, 82.41, 0.4, 0.2, 0.8), sr, chroma), { 40 });
        expectNotes ("D5 chromatic", runEngine (tone (sr, 1.0, 587.33, 0.4, 0.2, 0.8), sr, chroma), { 74 });
        Settings cmaj;   // a flat C#4 (30 cents under) is not in C major: it snaps down to C4
        expectNotes ("flat C#4 in C major", runEngine (tone (sr, 1.0, 272.42, 0.4, 0.2, 0.8), sr, cmaj), { 60 });
        expectNotes ("sharp C#4 in C major", runEngine (tone (sr, 1.0, 282.03, 0.4, 0.2, 0.8), sr, cmaj), { 62 });
        Settings dpent; dpent.scale = 5; dpent.root = 2;   // E4 in D minor pentatonic (D F G A C) -> F4
        expectNotes ("E4 in D minor pentatonic", runEngine (tone (sr, 1.0, 332.0, 0.4, 0.2, 0.8), sr, dpent), { 65 });
    }
    std::printf (fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
