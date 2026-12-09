#pragma once
// Duncan's Control: Boost und Privacy Shield laufen als Seiten in einem Fenster. Die Funktionen hier stehen am Ende von
// boost/main.cpp bzw. privacy/main.cpp und sind nur beim Bau mit DUNCANS_CONTROL vorhanden.
#include <windows.h>

#include "../boost/LiveStats.h"

namespace boostpage {
struct Info {
    bool active = false, busy = false;
    int closeCount = 0;
    boostmode::Live live;
};
HWND Create(HINSTANCE inst, HWND parent);
Info Get();
void Toggle();          // Zock-Modus ein/aus (Rueckfrage erscheint auf der Zocken-Seite)
void Activated();       // Fenster wieder im Vordergrund
}  // namespace boostpage

namespace privacypage {
HWND Create(HINSTANCE inst, HWND parent);   // nur mit Administratorrechten aufrufen
void ApplyRecommended();
bool HandleReapply(int& exitCode);          // true: Aufruf mit --reapply (geplante Aufgabe), kein Fenster oeffnen
}  // namespace privacypage
