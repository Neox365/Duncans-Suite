#pragma once
// Duncan's Equalizer - Hoertest: reine Rechnung (ohne Oberflaeche und Ton). Aus den gemessenen Hoerschwellen je Ohr wird eine
// sanfte Anhebung/Absenkung je Frequenz. Keine medizinische Messung: Kopfhoerer und Windows-Lautstaerke sind nicht kalibriert,
// deshalb zaehlt nur die Form (Unterschiede zwischen Frequenzen und Ohren), nie der absolute Pegel.
#include <algorithm>
#include <cmath>

namespace hear {

constexpr int kFreqCount = 6;
constexpr int kFreqs[kFreqCount] = { 250, 500, 1000, 2000, 4000, 8000 };
constexpr int kMinGain = -4, kMaxGain = 8;
constexpr double kStartDb = -80.0, kStopDb = -20.0, kRisePerSec = 4.0;   // Ton steigt von sehr leise an; lauter als -20 dBFS wird er nie

// Hoerschwelle normalhoerender Menschen je Frequenz (ISO 226, dB SPL)
constexpr double kNormal[kFreqCount] = { 11.4, 4.4, 2.4, -1.3, -5.4, 12.6 };

// thr[ohr][i] = Pegel in dBFS, bei dem der Ton gehoert wurde. gain[ohr][i] = halber Hoerunterschied (etwas weniger), begrenzt.
inline void Gains(const double (&thr)[2][kFreqCount], int (&gain)[2][kFreqCount])
{
    double all[2 * kFreqCount];
    for (int e = 0; e < 2; ++e)
        for (int i = 0; i < kFreqCount; ++i)
            all[e * kFreqCount + i] = thr[e][i] - kNormal[i];
    std::sort(all, all + 2 * kFreqCount);
    const double base = 0.5 * (all[kFreqCount - 1] + all[kFreqCount]);       // Median: gleicht die unbekannte Lautstaerke aus
    for (int e = 0; e < 2; ++e)
        for (int i = 0; i < kFreqCount; ++i)
            gain[e][i] = std::clamp(static_cast<int>(std::lround(0.4 * (thr[e][i] - kNormal[i] - base))), kMinGain, kMaxGain);
}

}  // namespace hear
