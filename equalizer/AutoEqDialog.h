#pragma once
// Duncan's Equalizer - Fenster "AutoEq-Suche": Modell eintippen, in der Liste waehlen, Korrektur wird aus dem Internet geladen.
#include <windows.h>

#include <string>

namespace autoeq {

// Zeigt das Fenster (modal). cacheFile: hier wird die Modellliste zwischengespeichert (14 Tage). Bei "Uebernehmen" und erfolgreichem Download
// steht der Text der Korrekturdatei in text und eine Bezeichnung (Modell, Quelle) in label; Rueckgabe true. Sonst false.
bool RunSearchDialog(HWND owner, HFONT font, UINT dpi, const std::wstring& cacheFile, std::string& text, std::wstring& label);

}  // namespace autoeq
