// Download-Cleaner.cpp  ("Duncan's Tidy")
// Raeumt Downloads, Temp, Papierkorb und Systemdateien auf. Ohne Argumente oeffnet sich das Fenster
// (Sidebar mit Kategorien); mit --auto laeuft der 30-Tage-Check fuer den Downloads-Ordner (still, bis etwas dran ist; dann mit Rueckfrage).
//
// Kompilieren (Developer Command Prompt fuer Visual Studio):  siehe Release.ps1
//
// Start:
//   (ohne Argumente)  Fenster
//   --auto            30-Tage-Check mit Rueckfrage (fuer die geplante Aufgabe)
//   --dry-run         zeigt nur an, was geloescht wuerde (Konsole)
//   --permanent       loescht endgueltig statt in den Papierkorb
//   --force           ignoriert die 30-Tage-Pruefung und fragt nicht nach

#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
using std::min;
using std::max;
#include <objidl.h>
#include <gdiplus.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <ctime>

#include <bcrypt.h>
#include <thread>
#include <mutex>
#include <chrono>
#include <atomic>
#include <functional>
#include <memory>
#include <set>
#include <vector>
#include <cmath>
#include <dwmapi.h>
#include "../../common/Diagnostics.h"   // Diagnose-Text fuer den Support (Einstellungen -> "Diagnose kopieren")
#include <uxtheme.h>
#include <commctrl.h>
#include <cstdio>
#include <tlhelp32.h>
#include <psapi.h>
#include <unordered_map>

#include "Dupes.h"  // doppelte Dateien im Downloads-Ordner finden
#include "public_key.inc"  // oeffentlicher Update-Schluessel, erzeugt von MakeSigningKey.ps1

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "version.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "msimg32.lib")
#pragma comment(lib, "gdiplus.lib")

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(linker, "/SUBSYSTEM:WINDOWS")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace fs = std::filesystem;

// Hintergrund-Thread, der keine Ausnahme nach aussen laesst: eine nicht abgefangene Ausnahme in einem Thread wuerde das ganze Programm beenden.
// done laeuft danach immer, auch wenn fn mit einem Fehler abbricht: dort gehoeren "laeuft"-Merker und die Fertig-Meldung hin, sonst bliebe die Anzeige haengen.
static void Bg(std::function<void()> fn, std::function<void()> done = {}) {
    auto run = [fn = std::move(fn), done] {
        try { fn(); } catch (...) {}
        try { if (done) done(); } catch (...) {}
    };
    try { std::thread(std::move(run)).detach(); }
    catch (...) { if (done) done(); }   // Windows gibt keinen Thread mehr her
}

static int AppBox(HWND owner, const wchar_t* text, const wchar_t* title, UINT flags);  // eigene MessageBox im App-Design (siehe unten)

// Alles in einer Uebersetzungseinheit: die Teile unten werden der Reihe nach eingebunden (Reihenfolge wichtig).
constexpr wchar_t kVersion[] = L"2.0.2";
#include "grundlagen.inc"
#include "reinigung.inc"
#include "signatur.inc"
#include "oberflaeche.inc"
#include "autostart_laufwerke.inc"
#include "programme.inc"
#include "seiten.inc"
#include "fenster.inc"
#include "dialoge.inc"
#include "hauptfenster.inc"
#include "start.inc"
