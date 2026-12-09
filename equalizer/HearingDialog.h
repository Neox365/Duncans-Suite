#pragma once
// Duncan's Equalizer - Fenster "Hoertest": spielt Toene je Ohr, der Nutzer meldet, ab wann er sie hoert.
#include <windows.h>

#include <functional>

#include "HearingTest.h"

namespace hear {

// Zeigt das Fenster (modal). setBypass(true) schaltet waehrend des Tests den Equalizer aus, setBypass(false) danach wieder ein.
// Bei "Kurve uebernehmen": Rueckgabe true und gain = Anhebung in dB je Ohr und Frequenz.
bool RunHearingDialog(HWND owner, HFONT font, UINT dpi, const std::function<void(bool)>& setBypass, int (&gain)[2][kFreqCount]);

}  // namespace hear
