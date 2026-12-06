#include <string>
// Test des Kompressors (Nachtmodus): Signalverarbeitung und das Plugin als DLL (VST2-Schnittstelle).
// g++ -std=c++17 -I../plugin CompTest.cpp -o CompTest.exe -static     Aufruf: CompTest.exe [Pfad zu DuncansComp.dll]
#include "CompDsp.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

using namespace compdsp;

static double PeakDb(const std::vector<float>& v, size_t a, size_t b)
{
    double m = 1e-9;
    for (size_t i = a; i < b && i < v.size(); ++i) m = std::max(m, static_cast<double>(std::fabs(v[i])));
    return 20.0 * std::log10(m);
}

static std::vector<float> Sine(double amp, double sec, double fs, double f = 440.0)
{
    std::vector<float> v(static_cast<size_t>(sec * fs));
    for (size_t i = 0; i < v.size(); ++i) v[i] = static_cast<float>(amp * std::sin(2.0 * 3.14159265358979 * f * static_cast<double>(i) / fs));
    return v;
}

// Plugin-Schnittstelle (nur das Noetigste, gleiche Anordnung wie im Plugin)
struct AEffect;
typedef intptr_t (*Dispatcher)(AEffect*, int32_t, int32_t, intptr_t, void*, float);
struct AEffect {
    int32_t magic; Dispatcher dispatcher; void* process; void (*setParameter)(AEffect*, int32_t, float); float (*getParameter)(AEffect*, int32_t);
    int32_t numPrograms, numParams, numInputs, numOutputs, flags; intptr_t r1, r2; int32_t d, q, oq; float io; void* obj; void* user; int32_t id, ver;
    void (*processReplacing)(AEffect*, float**, float**, int32_t); void* dbl; char future[56];
};

int main(int argc, char** argv)
{
    const double fs = 48000.0;
    {   // Kennlinie
        Params p; p.thresholdDb = -20; p.ratio = 4; p.kneeDb = 0;
        CHECK(std::fabs(Curve(-30, p) - -30) < 1e-9);               // unter der Schwelle unveraendert
        CHECK(std::fabs(Curve(-8, p) - -17) < 1e-9);                // 12 dB darueber -> 3 dB
        p.kneeDb = 8; CHECK(Curve(-20, p) < -20 && Curve(-20, p) > -21);   // im Knie weich
        CHECK(Clamp(Params{ -99, 99, 0, 0, 99, 5, 99 }).ratio == 20.0 && Clamp(Params{ -99, 99, 0, 0, 99, 5, 99 }).ceilingDb == 0.0);
    }
    {   // laut/leise werden angeglichen
        Params p; p.thresholdDb = -30; p.ratio = 4; p.attackMs = 5; p.releaseMs = 200; p.makeupDb = 6; p.kneeDb = 6;
        Compressor c; c.SetSampleRate(fs); c.SetParams(p);
        std::vector<float> loud = Sine(0.7, 2.0, fs), quiet = Sine(0.03, 2.0, fs);
        std::vector<float> sig = loud; sig.insert(sig.end(), quiet.begin(), quiet.end());
        const double before = PeakDb(sig, static_cast<size_t>(1.5 * fs), static_cast<size_t>(2.0 * fs)) - PeakDb(sig, static_cast<size_t>(3.5 * fs), static_cast<size_t>(4.0 * fs));
        std::vector<float> out = sig;
        c.Process(out.data(), out.data(), static_cast<int>(out.size()));
        const double after = PeakDb(out, static_cast<size_t>(1.5 * fs), static_cast<size_t>(2.0 * fs)) - PeakDb(out, static_cast<size_t>(3.5 * fs), static_cast<size_t>(4.0 * fs));
        std::printf("Abstand laut/leise: vorher %.1f dB, nachher %.1f dB\n", before, after);
        CHECK(before > 25.0 && after < before - 12.0 && after > 0.0);
        CHECK(PeakDb(out, static_cast<size_t>(3.5 * fs), static_cast<size_t>(4.0 * fs)) > PeakDb(sig, static_cast<size_t>(3.5 * fs), static_cast<size_t>(4.0 * fs)) + 3.0);   // Leises wird lauter
    }
    {   // Begrenzer: auch ein lauter Knall geht nie ueber die Decke, Stereo bleibt gekoppelt
        Params p; p.thresholdDb = -40; p.ratio = 2; p.makeupDb = 24; p.ceilingDb = -3; p.attackMs = 50;
        Compressor c; c.SetSampleRate(fs); c.SetParams(p);
        std::vector<float> l = Sine(0.05, 0.5, fs), burst = Sine(1.0, 0.2, fs, 220.0), r;
        l.insert(l.end(), burst.begin(), burst.end()); r = l;
        for (float& x : r) x *= 0.5f;
        c.Process(l.data(), r.data(), static_cast<int>(l.size()));
        const double ceil = std::pow(10.0, -3.0 / 20.0);
        double mx = 0, ratioErr = 0;
        for (size_t i = 0; i < l.size(); ++i) { mx = std::max(mx, std::max<double>(std::fabs(l[i]), std::fabs(r[i]))); if (std::fabs(l[i]) > 0.01) ratioErr = std::max(ratioErr, std::fabs(r[i] / l[i] - 0.5)); }
        std::printf("hoechste Spitze %.3f (Decke %.3f)\n", mx, ceil);
        CHECK(mx <= ceil + 1e-6);
        CHECK(ratioErr < 0.02);
    }
    {   // Ruhe und Stille bleiben Stille, keine NaN
        Compressor c; c.SetSampleRate(fs); std::vector<float> z(4800, 0.f); c.Process(z.data(), z.data(), 4800);
        bool ok = true; for (float x : z) if (!(x == x) || x != 0.f) ok = false; CHECK(ok);
    }
    {   // Bass-Fuelle: Obertoene kommen dazu, Grundton und Mitten bleiben, aus = unveraendert, Stille bleibt Stille
        auto mag = [&](const std::vector<float>& v, double f) {          // Goertzel-aehnlich: Betrag der Frequenz f ueber die zweite Haelfte
            double re = 0, im = 0; const size_t a = v.size() / 2;
            for (size_t i = a; i < v.size(); ++i) { const double w = 2.0 * 3.14159265358979 * f * static_cast<double>(i) / fs; re += v[i] * std::cos(w); im += v[i] * std::sin(w); }
            return 2.0 * std::sqrt(re * re + im * im) / static_cast<double>(v.size() - a);
        };
        const std::vector<float> in60 = Sine(0.3, 1.0, fs, 60.0);
        std::vector<float> off = in60; BassEnhancer be0; be0.SetSampleRate(fs); be0.Process(off.data(), off.data(), static_cast<int>(off.size()));
        CHECK(off == in60);                                                        // Menge 0: nichts
        std::vector<float> on = in60; BassEnhancer be; be.SetSampleRate(fs); be.SetAmount(1.0); be.Process(on.data(), on.data(), static_cast<int>(on.size()));
        const double f1 = mag(on, 60.0), f1o = mag(in60, 60.0), h2 = mag(on, 120.0), h3 = mag(on, 180.0);
        std::printf("60 Hz: Grundton %.3f (vorher %.3f), 120 Hz %.3f, 180 Hz %.3f, Spitze %.1f -> %.1f dB\n", f1, f1o, h2, h3, PeakDb(in60, 24000, 48000), PeakDb(on, 24000, 48000));
        CHECK(h2 > 0.02 && h3 > 0.02);                                             // Obertoene sind da
        CHECK(std::fabs(20.0 * std::log10(f1 / f1o)) < 1.5);                       // Grundton kaum veraendert
        CHECK(PeakDb(on, 24000, 48000) < PeakDb(in60, 24000, 48000) + 3.0);        // Spitzen steigen hoechstens wenig
        const std::vector<float> in1k = Sine(0.3, 1.0, fs, 1000.0);
        std::vector<float> mid = in1k; be.Reset(); be.Process(mid.data(), mid.data(), static_cast<int>(mid.size()));
        CHECK(std::fabs(mag(mid, 1000.0) / mag(in1k, 1000.0) - 1.0) < 0.01);      // Mitten unberuehrt
        std::vector<float> q = Sine(0.02, 1.0, fs, 60.0); be.Reset(); be.Process(q.data(), q.data(), static_cast<int>(q.size()));
        CHECK(mag(q, 120.0) > 0.0008);                                             // auch leiser Bass bekommt Obertoene
        std::vector<float> z(4800, 0.f); be.Reset(); be.Process(z.data(), z.data(), 4800);
        bool ok = true; for (float x : z) if (!(x == x) || x != 0.f) ok = false; CHECK(ok);
        std::vector<float> sl = Sine(0.3, 0.5, fs, 60.0), sr = sl;                 // Stereo: beide Kanaele bekommen dasselbe dazu
        be.Reset(); be.Process(sl.data(), sr.data(), static_cast<int>(sl.size()));
        CHECK(sl == sr);
    }
    {   // Hoehen-Glanz: Obertoene ueber den Hoehen, Mitten und Tiefen unveraendert, aus = unveraendert
        auto mag = [&](const std::vector<float>& v, double f) {
            double re = 0, im = 0; const size_t a = v.size() / 2;
            for (size_t i = a; i < v.size(); ++i) { const double w = 2.0 * 3.14159265358979 * f * static_cast<double>(i) / fs; re += v[i] * std::cos(w); im += v[i] * std::sin(w); }
            return 2.0 * std::sqrt(re * re + im * im) / static_cast<double>(v.size() - a);
        };
        const std::vector<float> in6k = Sine(0.2, 1.0, fs, 6000.0);
        std::vector<float> off = in6k; AirExciter a0; a0.SetSampleRate(fs); a0.Process(off.data(), off.data(), static_cast<int>(off.size()));
        CHECK(off == in6k);
        std::vector<float> on = in6k; AirExciter a; a.SetSampleRate(fs); a.SetAmount(1.0); a.Process(on.data(), on.data(), static_cast<int>(on.size()));
        std::printf("6 kHz: Grundton %.3f (vorher %.3f), 12 kHz %.3f, Spitze %.1f -> %.1f dB\n", mag(on, 6000.0), mag(in6k, 6000.0), mag(on, 12000.0), PeakDb(in6k, 24000, 48000), PeakDb(on, 24000, 48000));
        CHECK(mag(on, 12000.0) > 0.01);                                              // Obertoene da
        CHECK(std::fabs(mag(on, 6000.0) / mag(in6k, 6000.0) - 1.0) < 0.2);          // Grundton ungefaehr gleich
        CHECK(PeakDb(on, 24000, 48000) < PeakDb(in6k, 24000, 48000) + 3.0);
        for (double f : { 100.0, 1000.0 }) {                                         // Tiefen und Mitten unberuehrt
            const std::vector<float> lo = Sine(0.3, 1.0, fs, f); std::vector<float> o = lo; a.Reset(); a.Process(o.data(), o.data(), static_cast<int>(o.size()));
            CHECK(std::fabs(mag(o, f) / mag(lo, f) - 1.0) < 0.01);
            CHECK(mag(o, 2.0 * f) < 0.003);
        }
        std::vector<float> z(4800, 0.f); a.Reset(); a.Process(z.data(), z.data(), 4800);
        bool ok = true; for (float x : z) if (!(x == x) || x != 0.f) ok = false; CHECK(ok);
    }
    {   // Rauschfilter: Leises wird abgesenkt, Sprache bleibt, kommt schnell wieder auf; aus = unveraendert
        auto seg = [&](double amp, double sec, double f) { return Sine(amp, sec, fs, f); };
        std::vector<float> in = seg(0.3, 1.0, 1000.0), q = seg(0.0005, 1.5, 300.0), t3 = seg(0.3, 1.0, 1000.0);
        in.insert(in.end(), q.begin(), q.end()); in.insert(in.end(), t3.begin(), t3.end());
        std::vector<float> off = in; Gate g0; g0.SetSampleRate(fs); g0.Process(off.data(), off.data(), static_cast<int>(off.size()));
        CHECK(off == in);                                                          // nicht aktiv: nichts
        std::vector<float> out = in; Gate g; g.SetSampleRate(fs); g.SetParams(-50.0, 30.0); g.Process(out.data(), out.data(), static_cast<int>(out.size()));
        const size_t s1 = static_cast<size_t>(fs), s2 = static_cast<size_t>(2.5 * fs);
        std::printf("Gate: Sprache %.1f -> %.1f dB, Rauschen %.1f -> %.1f dB, wieder auf %.1f dB\n", PeakDb(in, s1 / 2, s1), PeakDb(out, s1 / 2, s1), PeakDb(in, s1 + 48000, s2), PeakDb(out, s1 + 48000, s2), PeakDb(out, s2 + 24000, out.size()));
        CHECK(PeakDb(out, s1 / 2, s1) > PeakDb(in, s1 / 2, s1) - 0.3);                              // Sprache durch
        CHECK(PeakDb(out, s1 + 48000, s2) < PeakDb(in, s1 + 48000, s2) - 15.0);                    // Rauschen deutlich leiser
        CHECK(PeakDb(out, s2 + 24000, out.size()) > PeakDb(t3, 24000, t3.size()) - 0.3);           // nach 0,5 s wieder voll da
        std::vector<float> z(4800, 0.f); g.Reset(); g.Process(z.data(), z.data(), 4800);
        bool ok = true; for (float x : z) if (!(x == x) || x != 0.f) ok = false; CHECK(ok);
    }
    {   // De-Esser: ein lautes Zischen (7 kHz) wird leiser, Sprache (1 kHz) bleibt, aus = unveraendert
        const std::vector<float> s7 = Sine(0.3, 1.0, fs, 7000.0), s1k = Sine(0.3, 1.0, fs, 1000.0);
        std::vector<float> off = s7; DeEsser d0; d0.SetSampleRate(fs); d0.Process(off.data(), off.data(), static_cast<int>(off.size()));
        CHECK(off == s7);
        std::vector<float> o7 = s7, o1 = s1k; DeEsser d; d.SetSampleRate(fs); d.SetAmount(1.0);
        d.Process(o7.data(), o7.data(), static_cast<int>(o7.size()));
        DeEsser d2; d2.SetSampleRate(fs); d2.SetAmount(1.0); d2.Process(o1.data(), o1.data(), static_cast<int>(o1.size()));
        std::printf("De-Esser: 7 kHz %.1f -> %.1f dB, 1 kHz %.1f -> %.1f dB\n", PeakDb(s7, 24000, 48000), PeakDb(o7, 24000, 48000), PeakDb(s1k, 24000, 48000), PeakDb(o1, 24000, 48000));
        CHECK(PeakDb(o7, 24000, 48000) < PeakDb(s7, 24000, 48000) - 4.0 && PeakDb(o7, 24000, 48000) > PeakDb(s7, 24000, 48000) - 12.0);   // 4 bis 12 dB leiser (max. 10 dB Regelung)
        CHECK(std::fabs(PeakDb(o1, 24000, 48000) - PeakDb(s1k, 24000, 48000)) < 0.3);                                                       // Sprache unberuehrt
        std::vector<float> st = s7, st2 = s7; d.Reset(); d.Process(st.data(), st2.data(), static_cast<int>(st.size()));
        CHECK(st == st2);                                                          // Stereo: beide Kanaele gleich geregelt
    }
    if (argc > 1) {   // das Plugin selbst
        HMODULE m = LoadLibraryA(argv[1]);
        CHECK(m != nullptr);
        if (m) {
            typedef AEffect* (*Main)(void*);
            Main f = reinterpret_cast<Main>(GetProcAddress(m, "VSTPluginMain"));
            CHECK(f != nullptr);
            AEffect* e = f ? f(nullptr) : nullptr;
            CHECK(e && e->magic == 0x56737450 && e->numInputs == 2 && e->numOutputs == 2 && e->numParams == 12 && (e->flags & 16));
            if (e) {
                e->dispatcher(e, 0, 0, 0, nullptr, 0);
                e->dispatcher(e, 10, 0, 0, nullptr, static_cast<float>(fs));
                char nm[64] = {};
                e->dispatcher(e, 8, 0, 0, nm, 0);
                CHECK(std::string(nm) == "Thresh");
                CHECK(e->dispatcher(e, 58, 0, 0, nullptr, 0) == 2400);
                e->setParameter(e, 0, 0.5f);       // Threshold -30 dB
                e->setParameter(e, 1, 0.1578947f); // Ratio 4
                e->setParameter(e, 2, 0.0248f);    // Attack ~5 ms
                e->setParameter(e, 4, 0.25f);      // Makeup 6 dB
                CHECK(std::fabs(e->getParameter(e, 0) - 0.5f) < 1e-4f);
                std::vector<float> loud = Sine(0.7, 2.0, fs), quiet = Sine(0.03, 2.0, fs);
                std::vector<float> in = loud; in.insert(in.end(), quiet.begin(), quiet.end());
                std::vector<float> out(in.size()), in2 = in, out2(in.size());
                float* pin[2] = { in.data(), in2.data() }; float* pout[2] = { out.data(), out2.data() };
                for (size_t off = 0; off < in.size(); off += 512) {       // in Bloecken wie ein Audiodienst
                    const int n = static_cast<int>(std::min<size_t>(512, in.size() - off));
                    float* bi[2] = { pin[0] + off, pin[1] + off }; float* bo[2] = { pout[0] + off, pout[1] + off };
                    e->processReplacing(e, bi, bo, n);
                }
                const double before = PeakDb(in, static_cast<size_t>(1.5 * fs), static_cast<size_t>(2.0 * fs)) - PeakDb(in, static_cast<size_t>(3.5 * fs), static_cast<size_t>(4.0 * fs));
                const double after = PeakDb(out, static_cast<size_t>(1.5 * fs), static_cast<size_t>(2.0 * fs)) - PeakDb(out, static_cast<size_t>(3.5 * fs), static_cast<size_t>(4.0 * fs));
                std::printf("Plugin: Abstand laut/leise vorher %.1f dB, nachher %.1f dB\n", before, after);
                CHECK(after < before - 10.0);
                e->dispatcher(e, 1, 0, 0, nullptr, 0);
            }
            FreeLibrary(m);
        }
    }
    if (argc > 1) {   // die Mikrofon-Kopie (DuncansMic.dll) liest duncans-mic.ini aus dem Ordner config neben VSTPlugins und senkt Rauschen ab
        wchar_t tmp[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tmp);
        std::wstring base = std::wstring(tmp) + L"eqmictest" + std::to_wstring(GetCurrentProcessId());
        for (wchar_t& c : base) if (c == L'\\') c = L'/';
        CreateDirectoryW(base.c_str(), nullptr);
        CreateDirectoryW((base + L"/VSTPlugins").c_str(), nullptr);
        CreateDirectoryW((base + L"/config").c_str(), nullptr);
        const std::wstring dll = base + L"/VSTPlugins/DuncansMic.dll";
        wchar_t src[MAX_PATH] = {};
        MultiByteToWideChar(CP_ACP, 0, argv[1], -1, src, MAX_PATH);
        CHECK(CopyFileW(src, dll.c_str(), FALSE));
        const char* ini = "threshold=-24\r\nratio=1\r\nattack=10\r\nrelease=250\r\nmakeup=0\r\nceiling=-1\r\nbypass=1\r\nharm=0\r\nair=0\r\ngate=-50\r\ngaterange=30\r\ndeess=0\n";
        FILE* f = _wfopen((base + L"/config/duncans-mic.ini").c_str(), L"wb");
        if (f) { fwrite(ini, 1, strlen(ini), f); fclose(f); }
        HMODULE m = LoadLibraryW(dll.c_str());
        CHECK(m != nullptr);
        if (m) {
            typedef AEffect* (*Main)(void*);
            AEffect* e = reinterpret_cast<Main>(GetProcAddress(m, "VSTPluginMain"))(nullptr);
            e->dispatcher(e, 0, 0, 0, nullptr, 0);                           // open: findet und liest die Ini
            e->dispatcher(e, 10, 0, 0, nullptr, static_cast<float>(fs));
            Sleep(900);                                                      // der Hintergrund-Thread prueft alle 0,5 s
            std::vector<float> in = Sine(0.0005, 1.5, fs, 300.0), in2 = in, out(in.size()), out2(in.size());
            for (size_t off = 0; off < in.size(); off += 512) {
                const int n = static_cast<int>(std::min<size_t>(512, in.size() - off));
                float* bi[2] = { in.data() + off, in2.data() + off }; float* bo[2] = { out.data() + off, out2.data() + off };
                e->processReplacing(e, bi, bo, n);
            }
            std::printf("Mikrofon-Kopie: Rauschen %.1f -> %.1f dB\n", PeakDb(in, 48000, in.size()), PeakDb(out, 48000, out.size()));
            CHECK(PeakDb(out, 48000, out.size()) < PeakDb(in, 48000, in.size()) - 15.0);
            e->dispatcher(e, 1, 0, 0, nullptr, 0);
            FreeLibrary(m);
        }
        DeleteFileW((base + L"/config/duncans-mic.ini").c_str());
        DeleteFileW(dll.c_str());
        RemoveDirectoryW((base + L"/config").c_str());
        RemoveDirectoryW((base + L"/VSTPlugins").c_str());
        RemoveDirectoryW(base.c_str());
    }
    std::printf("%d Pruefungen, %d Fehler\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
