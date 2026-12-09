#pragma once
// Duncan's Equalizer - Fenster "Blindvergleich": Equalizer und Original in gleicher Lautstaerke als A und B, ohne zu wissen, was was ist.
#include <windows.h>

#include <functional>

namespace blind {

// Zeigt das Fenster (modal). play(true) spielt das Original, play(false) den Equalizer. Nach dem Schliessen stellt der Aufrufer den Normalzustand her.
void RunBlindDialog(HWND owner, HFONT font, UINT dpi, const std::function<void(bool)>& play);

}  // namespace blind
