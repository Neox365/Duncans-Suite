#pragma once
// Duncan's Equalizer - Raum-Messung: Ablauf (Sweep links und rechts abspielen, mit dem Mikrofon aufnehmen, auswerten).
// Blockiert und gehoert deshalb in einen Hintergrund-Thread. Der Rechenkern steht in RoomDsp.h.
#include <windows.h>

#include <atomic>
#include <functional>
#include <string>

#include "RoomDsp.h"

namespace room {

struct Options {
    std::wstring micName;       // Anzeigename des Mikrofons; leer = Standard-Aufnahmegeraet
    double minSnrDb = 0.0;      // so viel lauter als das Grundrauschen muss der Sweep mindestens sein
    Mode mode = Mode::Resonances;   // was korrigiert wird (siehe RoomDsp.h)
    double amp = 0.0;           // Pegel des Sweeps (linear); 0 = Vorgabe (Mikrofon 0,1 = -20 dBFS, Selbsttest 0,02)
    bool loopback = false;      // Selbsttest: statt des Mikrofons den Ausgang des Standardgeraets aufnehmen (zeigt einen flachen Frequenzgang)
};

struct Outcome {
    bool ok = false;
    std::wstring problem;       // Klartext, wenn etwas nicht ging
    Result result;
};

using ProgressFn = std::function<void(int percent, const std::wstring& text)>;

// Fuehrt die ganze Messung durch (etwa 20 Sekunden). cancel = true bricht ab.
Outcome RunMeasurement(const Options& opt, const ProgressFn& progress, std::atomic<bool>& cancel);

// WAV (48 kHz, 16 Bit, Stereo) mit dem Sweep nur links oder nur rechts, dazu etwas Stille am Ende
std::string SweepWav(double amp, bool left);

}  // namespace room
