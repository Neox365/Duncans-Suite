#pragma once
// Duncan's Control - PC-Check: liest typische Leistungsbremsen aus (RAM-Takt, Hertz, Energieplan, Grafikkarte, Hintergrund ...) und erklaert sie.
// Der Check aendert nichts. Read() misst etwa 3 Sekunden lang, Evaluate() bewertet nur die Werte (testbar, ohne Systemzugriff).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <vector>

namespace check {

struct Ram { int type = 0, rated = 0, running = 0, sizeMb = 0; std::wstring part; };    // type: SMBIOS-Speicherart, 0x1A DDR4, 0x22 DDR5
struct Monitor { std::wstring name; int width = 0, height = 0, hz = 0, maxHz = 0; };
struct Busy { std::wstring exe; double cores = 0; };                                    // CPU-Kerne im Schnitt der Messung

struct Disk { std::wstring name; int health = 0; };                                     // 0 in Ordnung, 1 Warnung, 2 defekt

struct Facts {
    std::vector<Ram> ram;
    std::vector<Monitor> monitors;
    std::vector<Busy> busy;
    int plan = -1;                      // 0 Energiesparen, 1 ausbalanciert, 2 Hoechstleistung, -1 anderer
    bool laptop = false, onBattery = false;
    std::wstring screenGpu, bestGpu;    // Grafikkarte am Hauptbildschirm und staerkste Grafikkarte
    bool wrongGpu = false;              // Hauptbildschirm haengt an der eingebauten statt an der richtigen Grafikkarte
    int pcieWidth = 0, pcieMax = 0;     // nur NVIDIA, 0 = unbekannt
    unsigned long long barMb = 0, vramMb = 0;
    int gpuTemp = -1;
    bool gameModeOff = false, hvci = false, ssdKnown = false, ssd = false;
    unsigned long long freeMb = 0, diskMb = 0;
    int uptimeDays = 0;
    std::wstring cpu, windows;          // nur fuer den Bericht
    bool autostartKnown = false;
    std::vector<std::wstring> autostart;    // eingeschaltete Eintraege (Run-Schluessel und Autostart-Ordner, ohne Store-Apps)
    std::wstring driverDate;            // Grafiktreiber, "28.11.2026"
    int driverDays = -1;
    std::vector<Disk> disks;
    int net = 0, netMbit = 0;           // 1 LAN, 2 WLAN, 0 unbekannt (z. B. VPN)
    int blueScreens = -1, gpuResets = -1, hardOffs = -1;    // letzte 30 Tage, -1 = nicht lesbar
};

enum class Level { Bad, Tip, Ok, Info };
struct Item { Level level; std::wstring title, text, button, target; };                 // target: ms-settings:..., *.cpl oder "zocken"

int RatedFromPart(const std::wstring& part);                                            // "CMK64GX4M2E3200C16" -> 3200, sonst 0
std::vector<Ram> ParseSmbios(const unsigned char* table, size_t size);                  // Strukturen Typ 17 (Speicherriegel)
std::vector<Item> Evaluate(const Facts& f);                                             // wichtigste zuerst
std::wstring Report(const Facts& f, const std::vector<Item>& items, const std::wstring& version);   // Text zum Verschicken, passt in eine Discord-Nachricht
int DriverAge(const std::wstring& date, const SYSTEMTIME& now, std::wstring& german);   // "11-28-2026" -> Tage, -1 = unlesbar
int CountEvents(const std::wstring& xpath);                                             // Systemprotokoll, hoechstens 99, -1 = Fehler
bool NeverClose(const std::wstring& exeLower);                                          // Windows, Anti-Cheat, Virenschutz: nie zum Beenden vorschlagen
Facts Read(const std::vector<std::wstring>& ignoreExes);

}  // namespace check

namespace checkpage {
HWND Create(HINSTANCE inst, HWND parent, void (*openBoost)(), const wchar_t* version);
}
