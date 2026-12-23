#pragma once
// Duncan's Equalizer - Logik: Regler/Voreinstellungen, Konfigurationstext fuer Equalizer APO, Speichern/Laden und
// Eintragen in den Equalizer-APO-Ordner. Keine Oberflaeche. Der Ton selbst wird von Equalizer APO (frei, eigener Audio-Filter)
// verarbeitet; dieses Programm schreibt nur dessen Konfiguration.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <vector>

#include "HearingTest.h"
#include "Soundstage.h"

namespace eq {

constexpr int kBands = 10;      // 31 Hz ... 16 kHz
constexpr int kMaxGain = 12;    // Regler: -12 ... +12 dB
constexpr int kMaxBalance = 12; // Balance: -12 ... +12 dB (negativ: links lauter, positiv: rechts lauter)
constexpr int kMaxDelay = 20;   // Verzoegerung einer Seite: bis 20 ms (negativ: links spaeter, positiv: rechts spaeter)
constexpr unsigned kMaxIrBytes = 24u << 20;   // groesste erlaubte Impulsantwort (WAV)
extern const int kFreqs[kBands];
const wchar_t* BandName(int band);   // kurzes Wort, z. B. "Waerme"
const wchar_t* BandHint(int band);   // ein Satz: was der Regler macht und was zu viel/zu wenig bewirkt

struct Settings {
    bool enabled = false;       // Equalizer an/aus
    int  gains[kBands] = {};    // dB je Band
    bool bass = false;          // zusaetzlicher Bass-Schub
    bool voice = false;         // Sprache klarer
    int  comp = 0;              // Kompressor (Plugin fuer Equalizer APO): 0 aus, 1 sanft, 2 normal, 3 stark; gleicht laute und leise Stellen an
    int  air = 0;               // Hoehen-Glanz (im Plugin): 0 aus ... 3 stark; zarte Obertoene fuer dumpfe Aufnahmen
    int  loud = 0;              // Lautheits-Ausgleich: 0 aus ... 3 stark; Bass und Hoehen hoch, damit leise Musik voll bleibt
    int  dialog = 0;            // Dialog-Verstaerker: 0 aus ... 3 stark; Mitte des Stereobilds und Center-Kanal hoch (Stimmen in Filmen)
    int  width = 0;             // Stereo-Breite: 0 aus, 1 breiter, 2 sehr breit, 3 enger
    bool subsonic = false;      // Tiefen-Schutzfilter: schneidet alles unter 30 Hz ab (schont kleine Lautsprecher)
    int  harm = 0;              // Bass-Fuelle (im Plugin): 0 aus, 1 leicht, 2 normal, 3 stark; Obertoene aus den Tiefen, Bass klingt auch auf kleinen Boxen voll
    int  cross = 0;             // Crossfeed fuer Kopfhoerer: 0 aus, 1 leicht, 2 normal, 3 stark; mischt Tiefen auf das andere Ohr (weniger Muede, natuerlicheres Stereobild)
    bool night = false;         // Nachtmodus: Tiefen und harte Hoehen runter, Sprache etwas hoch (leiser fuer Nachbarn, Dialoge verstaendlich)
    int  preamp = 0;            // Vorverstaerkung in dB (-12 ... +12), kommt zur automatischen Absenkung dazu
    bool hotkeys = true;        // globale Tastenkuerzel: Strg+Alt+F9 an/aus, F10 naechstes, F8 voriges Profil
    bool autoGain = false;      // Auto-Lautstaerke (Beta): Vorverstaerkung passt sich der Musik an
    bool spectrum = true;       // Live-Spektrum im Frequenzgang-Diagramm
    bool apoHint = true;        // Hinweis auf die Beispiel-Einstellung von Equalizer APO zeigen (false: weggeklickt)
    bool keepRunning = true;    // Fenster schliessen = im Infobereich weiterlaufen (Profilwechsel pro Geraet, Symbol)
    std::vector<std::string> extra;   // eingelesene Filterzeilen (z. B. AutoEq-Kopfhoerer-Korrektur), nur "Preamp:"/"Filter:"
    int  hear[2][::hear::kFreqCount] = {};   // Hoertest-Kurve in dB je Ohr (links, rechts) und Frequenz; alle 0 = keine
    bool steps = false;         // Schritte-Modus (Spiele): Explosionen und Dröhnen runter, Schritte und Nachladen hoch
    int  balance = 0;           // Links/Rechts-Ausgleich in dB: negativ = links lauter (rechts wird leiser), positiv = rechts lauter
    bool mono = false;          // beide Seiten bekommen denselben Ton (Mittelwert aus links und rechts)
    int  delay = 0;             // Laufzeitausgleich in ms: negativ = linke Seite spaeter, positiv = rechte Seite spaeter (z. B. ungleich aufgestellte Lautsprecher)
    int  micFx = 0;             // Mikrofon-Veredelung (Plugin): 0 aus, 1 leicht, 2 normal, 3 stark; Rauschfilter, Kompressor und De-Esser fuer das Mikrofon unten (micDevice). Gilt nur auf diesem PC
    int  micMode = 0;           // Mikrofon-Equalizer: 0 aus, 1 Stimme klarer, 2 Rumpeln weg (Hochpass), 3 beides. Gilt nur auf diesem PC, nicht in Profilen
    std::wstring micDevice;     // Anzeigename des Mikrofons, auf das micMode wirkt
    StageSettings stage;        // Raumklang (Crossfeed, Buehnenbreite, Raum); wird zu einer Impulsantwort gerechnet
    std::wstring irPath;        // Impulsantwort (WAV) fuer Raum-/Kopfhoerer-Korrektur per Faltung; leer = keine. Nur auf diesem PC (nicht in weitergegebenen Profilen)
};

// Ein Profil = ein Satz Einstellungen (Regler, Schalter, Korrektur) mit Namen und optional einem Ausgabegeraet,
// bei dem es automatisch gewaehlt wird. "enabled" in s wird nicht benutzt (Ein/Aus gilt global).
struct Profile {
    std::wstring name;
    std::wstring device;        // Anzeigename des Ausgabegeraets oder leer
    std::vector<std::wstring> apps;   // Programme (kleingeschriebener Dateiname ohne .exe): spielt eines Ton, wird dieses Profil gewaehlt
    Settings s;
};
constexpr int kMaxProfiles = 6;
constexpr size_t kMaxNameLen = 24;
constexpr size_t kMaxExtraLines = 40;

struct Preset {
    const wchar_t* name;
    int gains[kBands];
};

int PresetCount();
const Preset& PresetAt(int index);
int MatchPreset(const Settings& s);          // Index der Voreinstellung, die zu den Reglern passt, sonst -1
int ClampGain(int db);
bool HasHearing(const Settings& s);

// Automatische Vorverstaerkung (<= 0 dB): genau so viel, wie die lauteste Stelle der Gesamtkurve (Regler, Schalter, eigene Filter, Hoertest) braucht
int PreampDb(const Settings& s);
// Gesamt: automatische Absenkung plus eigener Regler, begrenzt auf -30 ... +12 dB; das schreibt BuildConfig
int TotalPreampDb(const Settings& s);

// Text der Konfigurationsdatei fuer Equalizer APO (ASCII, Zeilenende CRLF). irFile: absoluter Pfad der Impulsantwort, wie APO ihn lesen soll
// (leer = keine Faltung; unsichere Pfade werden verworfen). stageRates: weitere Abtastraten, fuer die es neben den Raumklang-Dateien (48 kHz) eigene gibt.
std::string BuildConfig(const Settings& s, const std::string& irFile = std::string(), const std::string& stageFile = std::string(), const std::string& fxFile = std::string(), const std::string& compFile = std::string(), const std::string& micFile = std::string(), const std::vector<int>& stageRates = std::vector<int>());
// Kompressor: Plugin (DuncansComp.dll in VSTPlugins) und seine Einstellungsdatei (config\duncans-comp.ini)
extern const wchar_t* const kCompDllName;
extern const wchar_t* const kCompIniName;
int ClampComp(int level);                        // 0 ... 3, sonst 0
const wchar_t* CompName(int level);              // "aus", "sanft", "normal", "stark"
std::string CompIniText(int level, int harm = 0, int air = 0);
extern const wchar_t* const kMicDllName;         // Kopie des Plugins fuer das Mikrofon (liest duncans-mic.ini)
extern const wchar_t* const kMicIniName;
std::string MicIniText(int level);               // Einstellungen der Mikrofon-Veredelung fuer die Stufe 0 ... 3              // Inhalt der Einstellungsdatei fuer die Stufe
int ClampLevel(int level);                       // Stufe 0 ... 3, sonst 0 (gilt fuer alle Veredelungs-Stufen)
int ClampHarm(int level);                        // 0 ... 3, sonst 0
const wchar_t* HarmName(int level);              // "aus", "leicht", "normal", "stark"
int ClampCross(int level);                       // 0 ... 3, sonst 0
const wchar_t* CrossName(int level);             // "aus", "leicht", "normal", "stark"
void SetCompDll(const void* data, size_t size);  // das eingebaute Plugin (aus den Programm-Ressourcen); ohne bleibt der Kompressor aus
extern const wchar_t* const kStageFxName;     // "duncans-room-fx.wav": Raum/Buehnenbreite fuer den Surround (2 Kanaele, Mitte/Seite)
extern const wchar_t* const kStageIrName;     // "duncans-room.wav": berechnete Raumklang-Impulsantwort im config-Ordner von Equalizer APO
// Name des Mikrofons, wie er in die APO-Konfiguration kommt: der laengste Abschnitt aus einfachen ASCII-Zeichen (APO findet Geraete ueber einen Namensteil); leer = unbrauchbar
std::string MicDeviceKey(const std::wstring& name);
std::vector<std::wstring> CaptureDeviceNames();   // Anzeigenamen der aktiven Mikrofone
std::vector<int> OutputSampleRates();             // Abtastraten der aktiven Ausgabegeraete, sortiert, ohne Doppelte
// Prueft eine Impulsantwort: vorhanden, hoechstens kMaxIrBytes, WAV-Kopf. err = Meldung fuer den Nutzer.
bool CheckImpulseFile(const std::wstring& path, std::wstring& err);
extern const wchar_t* const kIrCopyName;      // "duncans-ir.wav": Kopie der Impulsantwort im config-Ordner von Equalizer APO

// Profile (%LOCALAPPDATA%\DuncansEqualizer\profiles.txt)
std::wstring ProfilesPath();
bool LoadProfiles(std::vector<Profile>& list, int& active, const std::wstring& path);   // false: Datei fehlt (list bleibt leer, active = 0)
bool SaveProfiles(const std::vector<Profile>& list, int active, const std::wstring& path);
bool ParseProfiles(const std::string& data, std::vector<Profile>& list, int& active);   // Inhalt der Profildatei; false, wenn kein gueltiges Profil darin ist
// Ein einzelnes Profil als Textdatei weitergeben (ohne Geraetebindung) und wieder einlesen. Nur das erste Profil der Datei zaehlt; zu grosse Dateien (> 64 KB) werden abgelehnt.
std::string ProfileToText(const Profile& p);
bool ProfileFromText(const std::string& text, Profile& out);
// Name fuer ein eingelesenes Profil, der in list noch nicht vorkommt ("Name", "Name (2)", ...), auf kMaxNameLen gekuerzt
std::wstring UniqueProfileName(const std::vector<Profile>& list, const std::wstring& wanted);
std::wstring CleanName(std::wstring name);                                  // gekuerzt, ohne Steuer-/Sonderzeichen; leer = ungueltig
int FindProfile(const std::vector<Profile>& list, const std::wstring& name);   // ohne Gross-/Kleinschreibung, -1 wenn nicht da
int ProfileForDevice(const std::vector<Profile>& list, const std::wstring& device);   // -1 wenn keines gebunden

// Liest eine Parametric-EQ-Datei (z. B. von AutoEq): nur "Preamp:" und "Filter:"-Zeilen mit harmlosen Zeichen werden uebernommen
// ("Filter 3:" wird zu "Filter:"). ignored = Anzahl nicht uebernommener Zeilen.
std::vector<std::string> ParseFilterFile(const std::string& text, int& ignored);

// Profil fuer gerade Ton ausgebende Programme: das erste Profil, dessen Programmliste ein aktives Programm enthaelt; bleibt das
// bevorzugte Profil (preferred, meist das gerade aktive) passend, gewinnt es. -1, wenn keines passt.
int ProfileForApps(const std::vector<Profile>& list, const std::vector<std::wstring>& activeKeys, int preferred);
constexpr size_t kMaxProfileApps = 8;

// Profil-Vorlagen: fertige Einstellungen fuer typische Faelle (Film, Musik, Spiele, Nacht). Beim Anlegen werden Regler und Veredelungen gesetzt,
// Korrektur (AutoEq), Balance, Raumklang usw. bleiben wie im aktuellen Profil. TemplateApps: bekannte Programme dazu (Dateiname ohne .exe, klein).
int TemplateCount();
const wchar_t* TemplateName(int index);
const wchar_t* TemplateHint(int index);
void ApplyTemplate(Settings& s, int index);
std::vector<std::wstring> TemplateApps(int index);
// Auch eine einzelne "GraphicEQ: 20 -1.5; 25 ..."-Zeile (AutoEq GraphicEQ.txt) wird uebernommen.

// Fuer den A/B-Vergleich: Einstellungen "Original hoeren", nur mit der Vorverstaerkung (ungefaehr gleich laut wie mit Equalizer)
Settings BypassSettings(const Settings& s);

// Anzeigename des Standard-Ausgabegeraets (leer, wenn nicht ermittelbar)
std::wstring DefaultOutputName();

// Diagnose: laeuft Equalizer APO auf dem Standard-Ausgabegeraet? (Equalizer APO wirkt nur auf Geraeten, die im Geraete-Auswahlprogramm angehakt sind,
// und nur, solange die Windows-Audioverbesserungen des Geraets nicht ausgeschaltet sind.)
enum class ApoState { Unknown, Active, NotInstalled, EnhancementsOff };
struct DeviceDiag {
    std::wstring name;                      // Anzeigename des Geraets
    std::wstring id;                        // Kennung des Geraets (fuer "Ignorieren")
    ApoState state = ApoState::Unknown;
};
// fxValues: Textwerte aus dem Schluessel FxProperties des Geraets; disableSysFx: 1 = Verbesserungen aus, 0 = an, -1 = unbekannt
ApoState ClassifyApo(const std::vector<std::wstring>& fxValues, int disableSysFx);
std::wstring EndpointGuid(const std::wstring& endpointId);   // "{0.0.0.00000000}.{guid}" -> "{guid}", sonst leer
DeviceDiag DiagnoseDefaultDevice();

// Eigene Einstellungen (%LOCALAPPDATA%\DuncansEqualizer\settings.txt)
std::wstring SettingsPath();
bool LoadSettings(Settings& s, const std::wstring& path);   // false: Datei fehlt/unlesbar (s bleibt Standard)
bool SaveSettings(const Settings& s, const std::wstring& path);

// Autostart mit Windows (HKCU\Software\Microsoft\Windows\CurrentVersion\Run, Start mit --background)
bool GetAutostart(const wchar_t* valueName = L"DuncansEqualizer");
bool SetAutostart(bool on, const std::wstring& exePath, const wchar_t* valueName = L"DuncansEqualizer");

// Equalizer APO
extern const wchar_t* const kConfigFile;     // "duncans-equalizer.txt" im config-Ordner von Equalizer APO
std::wstring FindInstallDir();               // leer, wenn Equalizer APO nicht installiert ist
// PluginDenied: alles uebernommen, nur das Plugin (Kompressor, Glanz, Mikrofon-Veredelung) durfte nicht nach VSTPlugins kopiert werden
enum class ApplyResult { Applied = 0, NotInstalled = 1, AccessDenied = 2, Failed = 3, PluginDenied = 4 };
// Schreibt <installDir>\config\duncans-equalizer.txt und sorgt fuer die Include-Zeile in config.txt. outputRates: Abtastraten der Ausgabegeraete
// (Equalizer APO faltet nur mit Dateien in der Abtastrate des Geraets; 48 kHz gibt es immer).
ApplyResult ApplyToDir(const std::wstring& installDir, const Settings& s, const std::vector<int>& outputRates = std::vector<int>());

// Beispiel-Einstellung, die Equalizer APO bei der Installation in config.txt schreibt ("Preamp: -6 dB" und "Include: example.txt"). Sie wirkt auch bei
// ausgeschaltetem Equalizer. DisableApoExample setzt genau diese Zeilen auf Kommentar, alles andere bleibt.
bool HasApoExample(const std::string& configText);
std::string DisableApoExample(const std::string& configText);
bool ApoExampleActive(const std::wstring& installDir);
ApplyResult RemoveApoExample(const std::wstring& installDir);

}  // namespace eq
