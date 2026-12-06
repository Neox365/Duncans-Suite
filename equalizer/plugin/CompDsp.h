#pragma once
// Duncan's Equalizer - Kompressor (Nachtmodus): reine Signalverarbeitung ohne Windows, damit sie testbar ist.
// Ein Pegelerkenner ueber beide Kanaele (gekoppelt, damit das Stereobild nicht wandert), Kennlinie mit weichem Knie,
// geglaettete Pegelabsenkung (Attack/Release), Ausgleich (Makeup) und am Ende ein Begrenzer, der die Spitzen nie ueber die Decke laesst.
#include <algorithm>
#include <cmath>

namespace compdsp {

struct Params {
    double thresholdDb = -24.0;   // ab diesem Pegel wird abgesenkt
    double ratio = 4.0;           // 4 = je 4 dB darueber kommt nur 1 dB heraus
    double attackMs = 10.0;       // so schnell wird abgesenkt
    double releaseMs = 250.0;     // so schnell kommt die Lautstaerke zurueck
    double makeupDb = 6.0;        // Ausgleich nach dem Absenken (macht Leises lauter)
    double ceilingDb = -1.0;      // Begrenzer: nichts geht darueber
    double kneeDb = 8.0;          // weicher Uebergang um die Schwelle
};

inline Params Clamp(Params p)
{
    p.thresholdDb = std::clamp(p.thresholdDb, -60.0, 0.0);
    p.ratio = std::clamp(p.ratio, 1.0, 20.0);
    p.attackMs = std::clamp(p.attackMs, 0.5, 200.0);
    p.releaseMs = std::clamp(p.releaseMs, 10.0, 2000.0);
    p.makeupDb = std::clamp(p.makeupDb, 0.0, 24.0);
    p.ceilingDb = std::clamp(p.ceilingDb, -12.0, 0.0);
    p.kneeDb = std::clamp(p.kneeDb, 0.0, 24.0);
    return p;
}

// Ausgangspegel (dB) der Kennlinie fuer den Eingangspegel inDb
inline double Curve(double inDb, const Params& p)
{
    const double over = inDb - p.thresholdDb;
    if (2.0 * over < -p.kneeDb)
        return inDb;
    if (2.0 * std::fabs(over) <= p.kneeDb) {
        const double x = over + p.kneeDb / 2.0;
        return inDb + (1.0 / p.ratio - 1.0) * x * x / (2.0 * p.kneeDb);
    }
    return p.thresholdDb + over / p.ratio;
}

class Compressor {
public:
    void SetSampleRate(double sr) { fs_ = std::max(8000.0, sr); Update(); }
    void SetParams(const Params& p) { p_ = Clamp(p); Update(); }
    const Params& GetParams() const { return p_; }
    void Reset() { grDb_ = 0.0; lim_ = 1.0; }

    // Verarbeitet n Abtastwerte in place; l und r duerfen derselbe Zeiger sein (Mono). r = nullptr: nur ein Kanal.
    void Process(float* l, float* r, int n)
    {
        for (int i = 0; i < n; ++i) {
            const double a = std::fabs(static_cast<double>(l[i]));
            const double b = r ? std::fabs(static_cast<double>(r[i])) : 0.0;
            const double level = std::max(a, b);
            const double inDb = 20.0 * std::log10(std::max(level, 1e-9));
            const double target = Curve(inDb, p_) - inDb;                       // <= 0
            const double coef = target < grDb_ ? atk_ : rel_;                   // mehr Absenkung: schnell, weniger: langsam
            grDb_ = coef * grDb_ + (1.0 - coef) * target;
            double g = std::pow(10.0, (grDb_ + p_.makeupDb) / 20.0);
            const double peak = level * g;                                       // Begrenzer: sofort runter, langsam zurueck
            const double need = peak > ceil_ ? ceil_ / peak : 1.0;
            lim_ = std::min(need, 1.0 - (1.0 - lim_) * limRel_);
            g *= lim_;
            l[i] = static_cast<float>(l[i] * g);
            if (r && r != l) r[i] = static_cast<float>(r[i] * g);
        }
    }

    double GainReductionDb() const { return grDb_; }

private:
    void Update()
    {
        atk_ = std::exp(-1.0 / (p_.attackMs * 0.001 * fs_));
        rel_ = std::exp(-1.0 / (p_.releaseMs * 0.001 * fs_));
        limRel_ = std::exp(-1.0 / (0.060 * fs_));
        ceil_ = std::pow(10.0, p_.ceilingDb / 20.0);
    }
    double fs_ = 48000.0;
    Params p_;
    double atk_ = 0.0, rel_ = 0.0, limRel_ = 0.0, ceil_ = 0.89;
    double grDb_ = 0.0, lim_ = 1.0;
};

// Bass-Fuelle (Bass-Enhancer): Aus den tiefen Toenen (unter ca. 110 Hz) werden Obertoene erzeugt und leise dazugemischt.
// Das Gehoer ergaenzt dazu den Grundton, der Bass klingt auch auf kleinen Lautsprechern und Kopfhoerern voll, ohne dass die Tiefen angehoben werden.
// Ablauf: Mono-Tiefen -> auf gleichen Pegel normieren -> weich verzerren (ungerade und gerade Obertoene) -> mit dem echten Pegel zurueckskalieren
// -> Band 100 ... 400 Hz (Hochpass 4. Ordnung, der Grundton bleibt draussen) -> zu beiden Kanaelen addieren. Das Original bleibt unveraendert, nur die Obertoene kommen dazu.
struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void Lowpass(double fs, double fc, double q = 0.70710678) { Set(fs, fc, q, false); }
    void Highpass(double fs, double fc, double q = 0.70710678) { Set(fs, fc, q, true); }
    void Reset() { z1 = z2 = 0; }
    double Tick(double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
private:
    void Set(double fs, double fc, double q, bool high)
    {
        const double w = 2.0 * 3.14159265358979 * std::min(fc, fs * 0.45) / fs, c = std::cos(w), al = std::sin(w) / (2.0 * q), a0 = 1.0 + al;
        const double h = high ? (1.0 + c) / 2.0 : (1.0 - c) / 2.0;
        b0 = h / a0; b1 = (high ? -(1.0 + c) : (1.0 - c)) / a0; b2 = h / a0;
        a1 = -2.0 * c / a0; a2 = (1.0 - al) / a0;
    }
};

class BassEnhancer {
public:
    void SetSampleRate(double sr) { fs_ = std::max(8000.0, sr); Update(); }
    void SetAmount(double a) { amount_ = std::clamp(a, 0.0, 1.0); }       // 0 = aus, 1 = stark
    double Amount() const { return amount_; }
    void Reset() { lpIn_.Reset(); hp_.Reset(); hp2_.Reset(); lpOut_.Reset(); env_ = 0.0; }

    // Verarbeitet n Abtastwerte in place; r = nullptr oder r == l: nur ein Kanal
    void Process(float* l, float* r, int n)
    {
        if (amount_ <= 0.0) return;
        const bool two = r && r != l;
        for (int i = 0; i < n; ++i) {
            const double m = two ? 0.5 * (static_cast<double>(l[i]) + static_cast<double>(r[i])) : static_cast<double>(l[i]);
            const double low = lpIn_.Tick(m);
            const double a = std::fabs(low);
            env_ = (a > env_ ? atk_ : rel_) * env_ + (1.0 - (a > env_ ? atk_ : rel_)) * a;
            const double xn = std::clamp(low / std::max(env_, 0.02), -3.0, 3.0);          // auf gleichen Pegel gebracht: Obertoene auch bei leisem Bass
            const double y = (std::tanh(2.0 * xn) + 0.35 * std::fabs(xn)) * env_;          // ungerade und gerade Obertoene, wieder so laut wie der echte Bass
            const double h = lpOut_.Tick(hp2_.Tick(hp_.Tick(y))) * amount_;
            l[i] = static_cast<float>(l[i] + h);
            if (two) r[i] = static_cast<float>(r[i] + h);
        }
    }

private:
    void Update()
    {
        lpIn_.Lowpass(fs_, 110.0); hp_.Highpass(fs_, 100.0); hp2_.Highpass(fs_, 100.0); lpOut_.Lowpass(fs_, 400.0);
        atk_ = std::exp(-1.0 / (0.004 * fs_));
        rel_ = std::exp(-1.0 / (0.080 * fs_));
    }
    double fs_ = 48000.0, amount_ = 0.0, atk_ = 0.0, rel_ = 0.0, env_ = 0.0;
    Biquad lpIn_, hp_, hp2_, lpOut_;
};

// Hoehen-Glanz (Exciter): Die Hoehen ab ca. 5 kHz werden gleichgerichtet (das erzeugt gerade Obertoene bei der doppelten Frequenz), nur der Teil
// ueber ca. 7 kHz bleibt uebrig und wird leise zum Original addiert. Dumpfe Aufnahmen bekommen so wieder "Luft"; arbeitet je Kanal, der Pegel folgt den Hoehen.
class AirExciter {
public:
    void SetSampleRate(double sr) { fs_ = std::max(8000.0, sr); Update(); }
    void SetAmount(double a) { amount_ = std::clamp(a, 0.0, 1.0); }      // 0 = aus, 1 = stark
    double Amount() const { return amount_; }
    void Reset() { for (int c = 0; c < 2; ++c) { in_[c].Reset(); o1_[c].Reset(); o2_[c].Reset(); } }

    void Process(float* l, float* r, int n)
    {
        if (amount_ <= 0.0) return;
        for (int i = 0; i < n; ++i) {
            l[i] = static_cast<float>(l[i] + One(0, l[i]));
            if (r && r != l) r[i] = static_cast<float>(r[i] + One(1, r[i]));
        }
    }

private:
    double One(int c, double x)
    {
        const double hp = in_[c].Tick(x);
        const double h = o2_[c].Tick(o1_[c].Tick(std::fabs(hp)));          // Betrag: gerade Obertoene; Hochpass 4. Ordnung: nur das Obere bleibt
        return h * amount_ * 1.2;
    }
    void Update() { for (int c = 0; c < 2; ++c) { in_[c].Highpass(fs_, 5000.0); o1_[c].Highpass(fs_, 7000.0); o2_[c].Highpass(fs_, 7000.0); } }
    double fs_ = 48000.0, amount_ = 0.0;
    Biquad in_[2], o1_[2], o2_[2];
};

}  // namespace compdsp
