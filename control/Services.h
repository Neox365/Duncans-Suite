#pragma once
// Duncan's Control - Dienste anderer Programme: auflisten, "nur bei Bedarf" stellen und beim Zocken anhalten.
// Windows-Dienste, Schutzprogramme, Anti-Cheat, Audio, Netzwerk, Treiber und Spiele-Launcher sind fest gesperrt (LockReason).
// Die Auswahl liegt in %ProgramData%\DuncansSuite\services.ini (nur Administratoren duerfen schreiben). Damit der Zock-Modus ohne
// Rueckfrage umschalten kann, fuehren zwei geplante Aufgaben eine geschuetzte Kopie des Programms mit festen Argumenten aus.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <vector>

namespace services {

struct Info {
    std::wstring name, title, about, lockReason;   // lockReason leer = darf geaendert werden
    std::wstring exe;                              // Pfad der EXE (ohne Argumente)
    DWORD state = SERVICE_STOPPED, start = SERVICE_DEMAND_START;
    bool delayed = false;
    unsigned long long ram = 0;                    // privater Arbeitsspeicher wie im Task-Manager
    bool demandAllowed = true;                     // false: nur anhalten (dauerhaft abschalten geht unter Privatsphaere)
    bool demandByUs = false;                       // von Control auf "nur bei Bedarf" gestellt (Original gesichert)
    bool pause = false;                            // beim Zocken anhalten
    bool paused = false;                           // gerade vom Zock-Modus angehalten
};

// ---- reine Logik (testbar) ----
std::wstring ExeFromCommand(const std::wstring& command);                                        // "C:\a b\x.exe" -arg -> C:\a b\x.exe
bool IsWindowsExe(const std::wstring& exe, const std::wstring& winDir);
std::wstring LockReason(const std::wstring& name, const std::wstring& title, const std::wstring& exe, const std::wstring& winDir, bool launchProtected);
std::wstring About(const std::wstring& name, const std::wstring& exe);                           // kurze Erklaerung bekannter Dienste, sonst ""

struct Backend {                                   // Zugriff auf die Dienstverwaltung; im Test durch eine Attrappe ersetzt
    virtual ~Backend() = default;
    virtual bool Exists(const std::wstring& name) = 0;
    virtual bool Running(const std::wstring& name) = 0;
    virtual bool Disabled(const std::wstring& name) = 0;
    virtual bool Locked(const std::wstring& name) = 0;
    virtual std::vector<std::wstring> ActiveDependents(const std::wstring& name) = 0;   // in Stopp-Reihenfolge
    virtual bool Stop(const std::wstring& name) = 0;       // wartet, bis der Dienst steht
    virtual bool Start(const std::wstring& name) = 0;      // wartet, bis der Dienst laeuft
};
// Haelt die Dienste an. paused wird vor jedem Stopp ueber save gesichert (Absturz: alles laesst sich fortsetzen). Rueckgabe: Zahl der Fehler.
int PauseAll(Backend& b, const std::vector<std::wstring>& wanted, std::vector<std::wstring>& paused, bool (*save)(const std::vector<std::wstring>&));
// Startet angehaltene Dienste in umgekehrter Reihenfolge; nicht startbare bleiben in paused. Rueckgabe: Zahl der Fehler.
int ResumeAll(Backend& b, std::vector<std::wstring>& paused, bool (*save)(const std::vector<std::wstring>&));

// ---- System ----
std::vector<Info> List();                          // ohne Administratorrechte nutzbar; nach RAM absteigend, gesperrte zuletzt
std::vector<std::wstring> PauseList();             // ausgewaehlte Dienste
std::vector<std::wstring> PausedList();            // gerade angehaltene
void SetIniForTest(const std::wstring& path);

// Aendern (nur mit Administratorrechten; kann dauern, nicht im UI-Thread)
bool SetPause(const std::wstring& name, bool on, std::wstring& error);
bool SetDemand(const std::wstring& name, bool on, std::wstring& error);
bool StartNow(const std::wstring& name, std::wstring& error);
bool StopNow(const std::wstring& name, std::wstring& error);
bool ResetAll(std::wstring& error);                // Starttypen zuruecksetzen, angehaltene starten, Auswahl und Aufgaben entfernen
void RefreshCopy();                                // haelt die geschuetzte Programmkopie aktuell

// Zock-Modus (ohne Administratorrechte ueber die geplanten Aufgaben). note: kurze Meldung oder leer, wenn nichts zu tun war.
bool Pause(std::wstring& note);
bool Resume(std::wstring& note);

bool HandleCommandLine(int& exitCode);             // true: Aufruf durch die geplante Aufgabe, kein Fenster oeffnen

}  // namespace services

namespace servicespage {
HWND Create(HINSTANCE inst, HWND parent, bool elevated, void (*elevate)());
void Refresh();
}  // namespace servicespage
