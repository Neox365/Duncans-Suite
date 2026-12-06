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

}  // namespace compdsp
