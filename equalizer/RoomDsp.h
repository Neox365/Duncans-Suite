#pragma once
// Duncan's Equalizer - Raum-Messung: Rechenkern (reine Logik ohne Windows, testbar).
// Ablauf: ein logarithmischer Sinus-Sweep (20 Hz ... 20 kHz) wird abgespielt und mit einem Mikrofon aufgenommen. Aus der Aufnahme und dem bekannten
// Sweep ergibt sich durch Entfaltung (Division im Frequenzbereich) die Impulsantwort von Lautsprecher, Raum und Mikrofon. Ein Zeitfenster um den
// Direktschall und die fruehen Reflexionen, 1/3-Oktav-Glaettung und die Normierung auf die Mitten ergeben den Frequenzgang. Die Korrektur ist das
// Gegenteil davon, aber vorsichtig: nur breite Abweichungen, hoechstens 4 dB Anhebung (schmale Einbrueche lassen sich nicht ausgleichen), bis 12 dB
// Absenkung, im Hochtonbereich nur teilweise (das Mikrofon ist nicht kalibriert) und keine Anhebung der tiefsten Toene.
// Zwei Arten: "Resonanzen" (Standard, fuer jedes Mikrofon): nur Abweichungen, die schmaler sind als etwa eine Oktave und unter ca. 500 Hz liegen
// (Raumresonanzen), werden gedaempft; der breite Verlauf, in dem sich auch der Frequenzgang eines Headset- oder Laptop-Mikrofons zeigt, bleibt unberuehrt.
// "Gesamt": der ganze Frequenzgang wird zur Mitte hin angeglichen; das stimmt nur mit einem Messmikrofon.
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <string>
#include <vector>

#include "SpectrumDsp.h"

namespace room {

constexpr double kPi = 3.14159265358979323846;
constexpr double kF1 = 20.0, kF2 = 20000.0;     // Bereich des Sweeps
constexpr double kSweepSec = 6.0;               // Dauer eines Sweeps
constexpr double kLeadSec = 1.0;                // Aufnahme vor dem Sweep (Grundrauschen)
constexpr double kMaxBoostDb = 4.0, kMaxCutDb = 12.0;

// Exponentieller Sweep. Ab fClip Hz bleibt es still (fuer Aufnahmen mit niedriger Abtastrate); 20 ms Ein- und Ausblendung.
inline std::vector<float> MakeSweep(double fs, double sec, double f1, double f2, double amp, double fClip = 1e9)
{
    const size_t n = static_cast<size_t>(sec * fs);
    std::vector<float> x(n);
    const double L = std::log(f2 / f1), K = 2.0 * kPi * f1 * sec / L;
    const size_t fade = static_cast<size_t>(0.02 * fs);
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / fs;
        const double f = f1 * std::exp(t / sec * L);
        double v = f > fClip ? 0.0 : amp * std::sin(K * (std::exp(t / sec * L) - 1.0));
        if (i < fade) v *= 0.5 * (1.0 - std::cos(kPi * static_cast<double>(i) / static_cast<double>(fade)));
        if (i + fade >= n) v *= 0.5 * (1.0 - std::cos(kPi * static_cast<double>(n - 1 - i) / static_cast<double>(fade)));
        x[i] = static_cast<float>(v);
    }
    return x;
}

// Auswertungsraster: 1/12 Oktave von 20 Hz bis 20 kHz
inline std::vector<double> Grid()
{
    std::vector<double> g;
    for (int i = 0; ; ++i) {
        const double f = kF1 * std::pow(2.0, i / 12.0);
        if (f > kF2 * 1.0001) break;
        g.push_back(f);
    }
    return g;
}

enum class Mode { Resonances, Full };

struct Result {
    std::vector<double> freq, measDb, corrDb, predDb;   // Frequenzgang (auf die Mitten normiert), Korrektur und der berechnete Verlauf danach
    double snrDb = 0, peak = 0, maxBoostDb = 0;
    std::vector<double> chanSnrDb;                      // Abstand zum Grundrauschen je Messung (links, rechts)
    bool ok = false;
    std::string problem;
};

// Eine Aufnahme (mono) auswerten: Pegel des Frequengangs je Rasterpunkt in dB (noch nicht normiert). false mit problem bei zu leise, uebersteuert, zu kurz.
inline bool MeasureSweep(const std::vector<float>& rec, double fs, std::vector<double>& outDb, std::string& problem, double& snrDb, double& peak, double sweepSec = kSweepSec, double minSnrDb = 0.0)
{
    const size_t need = static_cast<size_t>((kLeadSec + sweepSec) * fs);
    if (rec.size() < need) { problem = "Die Aufnahme ist zu kurz."; return false; }
    peak = 0;
    for (float v : rec) peak = std::max(peak, static_cast<double>(std::fabs(v)));
    if (peak >= 0.98) { problem = "Das Mikrofon ist übersteuert. Lautstärke senken oder das Mikrofon weiter weg stellen."; return false; }
    // Grundrauschen: die erste halbe Sekunde, noch vor dem Sweep
    double ns = 0;
    const size_t nn = static_cast<size_t>(0.5 * fs);
    for (size_t i = 0; i < nn; ++i) ns += static_cast<double>(rec[i]) * rec[i];
    const double noise = std::max(std::sqrt(ns / static_cast<double>(nn)), 1e-7);
    // Sweep-Pegel: das Fenster von der Laenge des Sweeps mit der meisten Energie
    const size_t win = static_cast<size_t>(sweepSec * fs);
    std::vector<double> cum(rec.size() + 1, 0.0);
    for (size_t i = 0; i < rec.size(); ++i) cum[i + 1] = cum[i] + static_cast<double>(rec[i]) * rec[i];
    double best = 0;
    const size_t step = std::max<size_t>(1, static_cast<size_t>(0.05 * fs));
    for (size_t s = 0; s + win <= rec.size(); s += step) best = std::max(best, cum[s + win] - cum[s]);
    const double totalP = best / static_cast<double>(win), noiseP = noise * noise;
    snrDb = 10.0 * std::log10(std::max(totalP - noiseP, 1e-18) / noiseP);          // Nutzsignal (ohne das Rauschen, das im Fenster auch steckt) gegen Grundrauschen
    if (snrDb < minSnrDb) { problem = "Der Sweep ist nicht lauter als das Rauschen (zu leise oder das Mikrofon ist stumm). Lautstärke erhöhen oder das Mikrofon näher an die Lautsprecher stellen."; return false; }

    // Entfaltung: H = Y * conj(X) / (|X|^2 + eps)
    const std::vector<float> ref = MakeSweep(fs, sweepSec, kF1, kF2, 1.0, 0.45 * fs);
    size_t N = 1;
    while (N < rec.size() + ref.size()) N <<= 1;
    std::vector<std::complex<double>> Y(N), X(N);
    for (size_t i = 0; i < rec.size(); ++i) Y[i] = rec[i];
    for (size_t i = 0; i < ref.size(); ++i) X[i] = ref[i];
    spectrum::Fft(Y);
    spectrum::Fft(X);
    double maxXX = 0;
    for (size_t k = 0; k < N; ++k) maxXX = std::max(maxXX, std::norm(X[k]));
    const double eps = 1e-6 * maxXX;
    for (size_t k = 0; k < N; ++k) Y[k] = std::conj(Y[k] * std::conj(X[k]) / (std::norm(X[k]) + eps));     // konjugiert: die Rueck-FFT geht dann ueber dieselbe Funktion
    spectrum::Fft(Y);
    std::vector<double> h(N / 2);
    size_t pk = 0;
    double pv = 0;
    for (size_t i = 0; i < N / 2; ++i) {
        h[i] = Y[i].real() / static_cast<double>(N);
        if (std::fabs(h[i]) > pv) { pv = std::fabs(h[i]); pk = i; }
    }
    // Zeitfenster: kurz vor dem Direktschall beginnen, bis 100 ms danach voll, dann weich bis 250 ms ausblenden
    const size_t pre = static_cast<size_t>(0.005 * fs), len = static_cast<size_t>(0.25 * fs), flat = pre + static_cast<size_t>(0.1 * fs), rise = static_cast<size_t>(0.002 * fs);
    const size_t start = pk > pre ? pk - pre : 0;
    const size_t offset = pk - start;                                         // Lage des Direktschalls im Fenster
    size_t M = 1;
    while (M < len) M <<= 1;
    M <<= 1;                                                                  // Nullen anhaengen: feinere Frequenzauflosung
    std::vector<std::complex<double>> seg(M);
    for (size_t j = 0; j < len && start + j < h.size(); ++j) {
        double w = 1.0;
        if (offset > rise && j + rise < offset) w = 0.5 * (1.0 - std::cos(kPi * static_cast<double>(j) / static_cast<double>(offset - rise)));
        else if (j >= flat) w = 0.5 * (1.0 + std::cos(kPi * static_cast<double>(j - flat) / static_cast<double>(len - flat)));
        seg[j] = h[start + j] * w;
    }
    spectrum::Fft(seg);
    const size_t half = M / 2;
    std::vector<double> cp(half + 2, 0.0);
    for (size_t k = 0; k <= half; ++k) cp[k + 1] = cp[k] + std::norm(seg[k]);
    const double df = fs / static_cast<double>(M);
    const std::vector<double> grid = Grid();
    outDb.assign(grid.size(), -200.0);
    for (size_t g = 0; g < grid.size(); ++g) {
        const double lo = grid[g] * std::pow(2.0, -1.0 / 6.0), hi = grid[g] * std::pow(2.0, 1.0 / 6.0);   // 1/3 Oktave
        long k0 = static_cast<long>(std::ceil(lo / df)), k1 = static_cast<long>(std::floor(hi / df));
        if (k1 < k0) k0 = k1 = static_cast<long>(std::lround(grid[g] / df));
        k0 = std::clamp<long>(k0, 1, static_cast<long>(half));
        k1 = std::clamp<long>(k1, k0, static_cast<long>(half));
        const double mean = (cp[static_cast<size_t>(k1) + 1] - cp[static_cast<size_t>(k0)]) / static_cast<double>(k1 - k0 + 1);
        outDb[g] = 10.0 * std::log10(mean + 1e-30);
    }
    return true;
}

// Gewicht der Korrektur: tief voll, ab den Mitten nur teilweise (das Mikrofon ist nicht kalibriert), oben aus
inline double Weight(double f)
{
    static const double fx[5] = { 20, 300, 1500, 6000, 12000 }, wv[5] = { 1.0, 1.0, 0.6, 0.3, 0.0 };
    if (f <= fx[0]) return wv[0];
    for (int i = 1; i < 5; ++i)
        if (f <= fx[i]) {
            const double t = (std::log2(f) - std::log2(fx[i - 1])) / (std::log2(fx[i]) - std::log2(fx[i - 1]));
            return wv[i - 1] + (wv[i] - wv[i - 1]) * t;
        }
    return 0.0;
}

// Mehrere Messungen (links, rechts) zusammenfassen und die Korrektur berechnen. fs: Abtastrate der Aufnahme (ueber 0,45 * fs wird nichts korrigiert)
inline Result Combine(const std::vector<std::vector<double>>& channels, double fs, double snrDb, double peak, Mode mode = Mode::Resonances)
{
    Result r;
    r.freq = Grid();
    const size_t n = r.freq.size();
    r.snrDb = snrDb;
    r.peak = peak;
    if (channels.empty()) { r.problem = "Keine Messung."; return r; }
    std::vector<double> db(n, 0.0);
    for (size_t i = 0; i < n; ++i) {                                        // Mittelwert der Leistung ueber die Kanaele
        double p = 0;
        for (const auto& c : channels) p += std::pow(10.0, c[i] / 10.0);
        db[i] = 10.0 * std::log10(p / static_cast<double>(channels.size()) + 1e-30);
    }
    double ref = 0;
    int cnt = 0;
    for (size_t i = 0; i < n; ++i)
        if (r.freq[i] >= 250.0 && r.freq[i] <= 4000.0) { ref += db[i]; ++cnt; }
    ref /= std::max(1, cnt);
    r.measDb.resize(n);
    for (size_t i = 0; i < n; ++i) r.measDb[i] = db[i] - ref;
    // Zielverlauf: "Gesamt" = flach; "Resonanzen" = der Median ueber anderthalb Oktaven (+-9 Rasterpunkte), so dass nur schmalere Abweichungen uebrig bleiben
    std::vector<double> target(n, 0.0);
    if (mode == Mode::Resonances)
        for (size_t i = 0; i < n; ++i) {
            const size_t a = i >= 9 ? i - 9 : 0, b = std::min(n - 1, i + 9);
            std::vector<double> w(r.measDb.begin() + static_cast<long>(a), r.measDb.begin() + static_cast<long>(b) + 1);
            std::nth_element(w.begin(), w.begin() + static_cast<long>(w.size() / 2), w.end());
            target[i] = w[w.size() / 2];                                   // Median: eine Resonanz ragt heraus und zieht den Vergleichswert nicht mit
        }
    std::vector<double> c(n, 0.0);
    for (size_t i = 0; i < n; ++i) {
        const double f = r.freq[i];
        const double dev = r.measDb[i] - target[i];
        double w = Weight(f);
        if (mode == Mode::Resonances) w = f <= 300.0 ? 1.0 : (f >= 800.0 ? 0.0 : 1.0 - (std::log2(f) - std::log2(300.0)) / (std::log2(800.0) - std::log2(300.0)));
        double v = -dev * w;
        if (v > 0) {
            v = mode == Mode::Resonances ? std::min(v * 0.5, 2.0) : std::min(v, kMaxBoostDb);                 // Einbrueche (oft Ausloeschungen): nur wenig anheben
            if (f < 35.0) v = 0; else if (f < 50.0) v *= (f - 35.0) / 15.0;                                  // keine Anhebung der tiefsten Toene
        } else v = std::max(v, -kMaxCutDb);
        if (f > 0.45 * fs) v = 0;
        c[i] = v;
    }
    r.corrDb.resize(n);
    for (size_t i = 0; i < n; ++i) {                                        // leicht glaetten: keine Stufen
        const double a = c[i > 0 ? i - 1 : i], b = c[i], d = c[i + 1 < n ? i + 1 : i];
        r.corrDb[i] = 0.25 * a + 0.5 * b + 0.25 * d;
    }
    r.predDb.resize(n);
    for (size_t i = 0; i < n; ++i) {
        r.predDb[i] = r.measDb[i] + r.corrDb[i];
        r.maxBoostDb = std::max(r.maxBoostDb, r.corrDb[i]);
    }
    r.ok = true;
    return r;
}

// Korrektur bei einer Frequenz (linear in log f zwischen den Rasterpunkten)
inline double CorrectionAt(const Result& r, double f)
{
    if (r.freq.empty()) return 0.0;
    if (f <= r.freq.front()) return r.corrDb.front();
    if (f >= r.freq.back()) return r.corrDb.back();
    size_t i = 1;
    while (i < r.freq.size() - 1 && r.freq[i] < f) ++i;
    const double t = (std::log2(f) - std::log2(r.freq[i - 1])) / (std::log2(r.freq[i]) - std::log2(r.freq[i - 1]));
    return r.corrDb[i - 1] + (r.corrDb[i] - r.corrDb[i - 1]) * t;
}

// Zeilen fuer die Korrektur des Profils: "Preamp: -x dB" (wegen der Anhebungen) und "GraphicEQ: f g; ..." (31 Punkte, 1/3-Oktav-Raster)
inline std::vector<std::string> EqLines(const Result& r)
{
    static const double iso[31] = { 20, 25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000 };
    std::vector<std::string> lines;
    if (!r.ok) return lines;
    char b[64];
    if (r.maxBoostDb > 0.05) {
        std::snprintf(b, sizeof b, "Preamp: -%.1f dB", std::ceil(r.maxBoostDb * 10.0) / 10.0);
        lines.push_back(b);
    }
    std::string g = "GraphicEQ: ";
    for (int i = 0; i < 31; ++i) {
        const double v = std::round(CorrectionAt(r, iso[i]) * 10.0) / 10.0;
        std::snprintf(b, sizeof b, "%s%g %.1f", i ? "; " : "", iso[i], v == 0.0 ? 0.0 : v);
        g += b;
    }
    lines.push_back(g);
    return lines;
}

}  // namespace room
