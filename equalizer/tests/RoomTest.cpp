// Test des Raum-Messung-Rechenkerns mit einem kuenstlichen Raum (Einbruch/Ueberhoehung, Laufzeit, Reflexion, Rauschen).
// g++ -std=c++17 -O2 RoomTest.cpp ../EqLogic.cpp ../EqCurve.cpp ../Soundstage.cpp -lole32 -lshell32 -ladvapi32 -luuid -o RoomTest.exe
#include "../EqLogic.h"
#include "../RoomDsp.h"

#include <cstdio>
#include <cstdlib>

static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

// Peak-Filter (RBJ) in place
static void Peaking(std::vector<double>& x, double fs, double f0, double gainDb, double q)
{
    const double A = std::pow(10.0, gainDb / 40.0), w = 2.0 * room::kPi * f0 / fs, al = std::sin(w) / (2.0 * q), c = std::cos(w);
    const double b0 = 1 + al * A, b1 = -2 * c, b2 = 1 - al * A, a0 = 1 + al / A, a1 = -2 * c, a2 = 1 - al / A;
    double z1 = 0, z2 = 0;
    for (double& v : x) {
        const double in = v, y = (b0 / a0) * in + z1;
        z1 = (b1 / a0) * in - (a1 / a0) * y + z2;
        z2 = (b2 / a0) * in - (a2 / a0) * y;
        v = y;
    }
}

// Aufnahme eines kuenstlichen Raums: 1 s Vorlauf, der Sweep durch den Raum, 1 s Nachlauf
static std::vector<float> Record(double fs, double level, double delayMs, double noise, double reflAmp = 0.0)
{
    const std::vector<float> sw = room::MakeSweep(fs, room::kSweepSec, room::kF1, room::kF2, 0.1);
    const size_t lead = static_cast<size_t>(room::kLeadSec * fs), d = static_cast<size_t>(delayMs * 0.001 * fs), refl = static_cast<size_t>(0.007 * fs);
    std::vector<double> x(lead + sw.size() + static_cast<size_t>(fs) + d + refl, 0.0);
    for (size_t i = 0; i < sw.size(); ++i) { x[lead + d + i] += sw[i]; x[lead + d + refl + i] += reflAmp * sw[i]; }     // Direktschall plus (optional) eine Reflexion 7 ms spaeter
    Peaking(x, fs, 80.0, 6.0, 2.0);                                                                                  // Raummode: +6 dB bei 80 Hz
    std::vector<float> out(x.size());
    unsigned seed = 12345;
    for (size_t i = 0; i < x.size(); ++i) {
        seed = seed * 1664525u + 1013904223u;
        const double n = (static_cast<double>(seed >> 8) / 8388608.0 - 1.0) * noise;
        out[i] = static_cast<float>(x[i] * level + n);
    }
    return out;
}

int main()
{
    for (double fs : { 48000.0, 44100.0 }) {
        std::printf("--- %.0f Hz ---\n", fs);
        const std::vector<float> rec = Record(fs, 0.5, 12.0, 2e-4);               // sauberer Raum: nur die Ueberhoehung bei 80 Hz
        std::vector<double> db;
        std::string problem;
        double snr = 0, pk = 0;
        CHECK(room::MeasureSweep(rec, fs, db, problem, snr, pk));
        std::printf("SNR %.1f dB, Spitze %.3f\n", snr, pk);
        CHECK(snr > 30.0);
        const room::Result r = room::Combine({ db, db }, fs, snr, pk, room::Mode::Full);
        CHECK(r.ok && r.freq.size() > 100 && r.freq.size() == r.corrDb.size());
        auto at = [&](double f) { return room::CorrectionAt(r, f); };
        auto meas = [&](double f) { size_t best = 0; for (size_t i = 0; i < r.freq.size(); ++i) if (std::fabs(std::log(r.freq[i] / f)) < std::fabs(std::log(r.freq[best] / f))) best = i; return r.measDb[best]; };
        std::printf("gemessen: 80 Hz %+.1f, 200 Hz %+.1f, 1 kHz %+.1f, 10 kHz %+.1f dB | Korrektur: 80 Hz %+.1f, 1 kHz %+.1f, 10 kHz %+.1f dB\n", meas(80), meas(200), meas(1000), meas(10000), at(80), at(1000), at(10000));
        CHECK(meas(80) > 3.5 && meas(80) < 6.5);                       // die Ueberhoehung wird gesehen (durch die Glaettung etwas flacher)
        CHECK(std::fabs(meas(1000)) < 0.7 && std::fabs(meas(200)) < 1.0);
        CHECK(at(80) < -3.0 && at(80) > -6.5);                         // die Korrektur senkt sie ab
        CHECK(std::fabs(at(1000)) < 1.0 && std::fabs(at(10000)) < 1.0);
        CHECK(at(25) < 0.2);                                           // tiefste Toene: keine Anhebung
        for (double v : r.corrDb) CHECK(v <= room::kMaxBoostDb + 1e-9 && v >= -room::kMaxCutDb - 1e-9);
        const std::vector<std::string> lines = room::EqLines(r);
        CHECK(!lines.empty() && lines.back().compare(0, 11, "GraphicEQ: ") == 0);
        std::string text;
        for (const std::string& l : lines) text += l + "\n";
        int ignored = 0;
        const std::vector<std::string> parsed = eq::ParseFilterFile(text, ignored);
        CHECK(parsed.size() == lines.size() && ignored == 0);           // das nimmt der Equalizer als Korrektur an
        std::printf("%s\n", lines.back().c_str());
    }
    {   // Standardmodus (Resonanzen): die Raummode wird gedaempft; ein Mikrofon mit starkem Bassabfall und Mitten-Ueberhoehung wird NICHT 'korrigiert'
        const std::vector<float> rec = Record(48000.0, 0.5, 12.0, 2e-4);
        std::vector<double> db; std::string problem; double snr = 0, pk = 0;
        CHECK(room::MeasureSweep(rec, 48000.0, db, problem, snr, pk));
        const room::Result r = room::Combine({ db }, 48000.0, snr, pk);                               // Vorgabe = Resonanzen
        std::printf("Resonanzen: Korrektur 80 Hz %+.1f, 1 kHz %+.1f dB\n", room::CorrectionAt(r, 80), room::CorrectionAt(r, 1000));
        CHECK(room::CorrectionAt(r, 80) < -2.0 && room::CorrectionAt(r, 80) > -6.0 && std::fabs(room::CorrectionAt(r, 1000)) < 0.5);
        std::vector<double> tilt(db.size());                                                          // Mikrofon: Bass bis -20 dB, Mitten +8 dB (breit, glatt)
        for (size_t i = 0; i < db.size(); ++i) { const double f = r.freq[i]; tilt[i] = db[i] - 20.0 / (1.0 + std::pow(f / 150.0, 2.0)) + 8.0 * std::exp(-std::pow(std::log2(f / 2500.0) / 1.2, 2.0)); }
        const room::Result t2 = room::Combine({ tilt }, 48000.0, snr, pk);
        double worst = 0; for (size_t i = 0; i < t2.freq.size(); ++i) if (t2.freq[i] > 60.0) worst = std::max(worst, std::fabs(t2.corrDb[i]) - (std::fabs(room::CorrectionAt(r, t2.freq[i])) ));
        std::printf("Mikrofon-Neigung: groesste zusaetzliche Korrektur %.1f dB\n", worst);
        for (double v : t2.corrDb) CHECK(v <= 2.0 + 1e-9);                                          // hoechstens 2 dB Anhebung
        const room::Result tf = room::Combine({ tilt }, 48000.0, snr, pk, room::Mode::Full);
        double fullMax = 0; for (double v : tf.corrDb) fullMax = std::max(fullMax, std::fabs(v));
        double resMax = 0; for (double v : t2.corrDb) resMax = std::max(resMax, std::fabs(v));
        CHECK(fullMax > 3.0 && resMax < fullMax - 1.0);                                              // der Gesamtmodus wuerde das Mikrofon 'ausgleichen', der Resonanzmodus nicht
    }
    {   // Raum mit starker Reflexion (Kammfilter): bleibt stabil, die Grenzen gelten, im Hochton wird nicht gross eingegriffen
        const std::vector<float> rec = Record(48000.0, 0.5, 9.0, 2e-4, 0.5);
        std::vector<double> db; std::string problem; double snr = 0, pk = 0;
        CHECK(room::MeasureSweep(rec, 48000.0, db, problem, snr, pk));
        const room::Result r = room::Combine({ db }, 48000.0, snr, pk);
        CHECK(r.ok && r.maxBoostDb <= room::kMaxBoostDb + 1e-9);
        for (size_t i = 0; i < r.freq.size(); ++i) { CHECK(r.corrDb[i] == r.corrDb[i] && std::fabs(r.corrDb[i]) <= room::kMaxCutDb + 1e-9); if (r.freq[i] > 12000.0) CHECK(std::fabs(r.corrDb[i]) < 0.8); }
    }
    {   // Fehlerfaelle
        std::vector<double> db; std::string problem; double snr = 0, pk = 0;
        CHECK(!room::MeasureSweep(Record(48000.0, 8.0, 5.0, 2e-4), 48000.0, db, problem, snr, pk) && problem.find("übersteuert") != std::string::npos);   // zu laut
        CHECK(!room::MeasureSweep(Record(48000.0, 1e-5, 5.0, 2e-4), 48000.0, db, problem, snr, pk) && problem.find("nicht lauter als das Rauschen") != std::string::npos);  // zu leise
        CHECK(!room::MeasureSweep(std::vector<float>(1000, 0.f), 48000.0, db, problem, snr, pk) && problem.find("zu kurz") != std::string::npos);
        const room::Result bad = room::Combine({}, 48000.0, 0, 0);
        CHECK(!bad.ok && room::EqLines(bad).empty());
    }
    {   // Sweep: Laenge, Ein- und Ausblendung, Begrenzung
        const std::vector<float> s = room::MakeSweep(48000.0, 6.0, 20.0, 20000.0, 0.1);
        CHECK(s.size() == 288000 && std::fabs(s[0]) < 1e-6 && std::fabs(s.back()) < 1e-3);
        float mx = 0; for (float v : s) mx = std::max(mx, std::fabs(v)); CHECK(mx <= 0.1001f && mx > 0.099f);
        const std::vector<float> c = room::MakeSweep(16000.0, 6.0, 20.0, 20000.0, 1.0, 0.45 * 16000.0);
        float tail = 0; for (size_t i = c.size() * 9 / 10; i < c.size(); ++i) tail = std::max(tail, std::fabs(c[i])); CHECK(tail == 0.f);   // oberhalb der Grenze still
    }
    std::printf("%d Pruefungen, %d Fehler\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
