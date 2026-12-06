#pragma once
// Duncan's Equalizer - Fenster "Raum-Messung": Mikrofon waehlen, Messung starten, Ergebnis im Diagramm sehen, Korrektur uebernehmen.
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace room {

// Zeigt das Fenster (modal). mics: Namen der Aufnahmegeraete; preselect: dieses vorwaehlen (leer = Standard-Mikrofon).
// setBypass(true) schaltet waehrend der Messung den Equalizer aus (die Messung soll den Raum messen, nicht den Equalizer), setBypass(false) danach wieder ein.
// replacesExisting: das Profil hat schon eine Korrektur (z. B. AutoEq); der Hinweis steht im Fenster.
// Bei "Korrektur uebernehmen": Rueckgabe true und lines = Zeilen fuer die Korrektur des Profils.
bool RunRoomDialog(HWND owner, HFONT font, UINT dpi, const std::vector<std::wstring>& mics, const std::wstring& preselect,
                   const std::function<void(bool)>& setBypass, bool replacesExisting, std::vector<std::string>& lines);

}  // namespace room
