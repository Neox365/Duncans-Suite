// Duncan's Equalizer (Win32 + GDI/GDI+, dunkle Oberflaeche).
// Zehn Regler, Voreinstellungen, Bass-Schub und "Sprache klarer" fuer den ganzen PC. Der Ton wird von Equalizer APO
// (freier Audio-Filter) verarbeitet; dieses Programm ist die einfache Bedienung dafuer und schreibt nur dessen Konfiguration.
// Laeuft ohne Administratorrechte; nur wenn Windows den Ordner von Equalizer APO schuetzt, kann man die Einstellung
// einmalig mit Administratorrechten uebernehmen (--apply).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <mmsystem.h>
#include <commdlg.h>

#include <algorithm>
#include <cwctype>
#include <cmath>
#include <string>
#include <vector>

using std::max;
using std::min;
#include <objbase.h>
#include <propidl.h>
#include <gdiplus.h>

#include "../common/DarkMenus.h"
#include "../src/Icons.h"
#include "../common/Theme.h"
#include "../common/Gfx.h"
#include "EqCurve.h"
#include "AppMixer.h"
#include "AutoEqDialog.h"
#include "RoomDialog.h"
#include "HearingDialog.h"
#include "BlindDialog.h"
#include "AutoGain.h"
#include "EqLogic.h"
#include "FilterEditor.h"
#include "Spectrum.h"

#ifndef APP_VERSION
#define APP_VERSION L"0.32.1"   // normalerweise aus CMake
#endif

#ifdef _MSC_VER
#pragma comment(lib, "gdiplus.lib")
#endif

namespace {

using namespace theme;
using gfx::Blend;
using gfx::TextWidth;
const COLORREF kCard = kCardRaised;
const COLORREF kBorderHot = kBorderHover;
const COLORREF kEq = RGB(125, 211, 252);            // Akzent dieses Programms (Himmelblau)
const COLORREF kOnEq = RGB(8, 24, 34);              // Schrift auf dem Akzent

const wchar_t* kTitle = L"Duncan's Equalizer";
const UINT_PTR kTimerApply = 1, kTimerDevice = 2, kTimerDisarm = 3, kTimerMixer = 4, kTimerSpectrum = 5, kTimerApps = 6;
constexpr int kFxRows = 3;                          // Zeilen der Karte "Klang-Veredelung"
constexpr int kMixRows = 8;                         // so viele Programme zeigt die Karte "Programme"
const UINT WM_TRAY = WM_APP + 2;                // Symbol im Infobereich
const UINT WM_SHOWMAIN = WM_APP + 3;            // zweiter Start: bestehendes Fenster zeigen
const UINT WM_NAME_DONE = WM_APP + 1;      // wParam = 1: Name uebernehmen, 0: abbrechen

enum HitId {
    H_NONE = -1, H_HERO = 1, H_BASS = 2, H_VOICE = 3, H_NIGHT = 8, H_DOWNLOAD = 4, H_RECHECK = 5, H_CONFIGURATOR = 6, H_ADMIN = 7,
    H_AUTOSTART = 220, H_KEEP = 221,
    H_DIAG = 232, H_DIAGIGNORE = 233,   // Hinweisleiste: Geraet einrichten (oder Windows-Einstellungen), Hinweis ignorieren
    H_CROSS = 230,      // Crossfeed-Karte auf der Seite Raumklang
    H_FX = 400,         // 400 .. 411: Karte Klang-Veredelung, je Zeile vier Stufen (Zeile * 4 + Stufe)
    H_PRESET = 10,      // 10 .. 10 + Anzahl Voreinstellungen
    H_PROFILE = 200,    // 200 .. 205: Profil waehlen
    H_PROFNEW = 210, H_BIND = 211, H_IMPORT = 212, H_PROFDEL = 213, H_SHARE = 214, H_OPTIONS = 215,
    H_BAND = 100,       // 100 .. 109 = Baender, 110 = Preamp
    H_AB = 331, H_AUTOEQ = 332, H_AUTOGAIN = 333,
    H_SPECTRUM = 330,   // Schalter "Spektrum" im Diagramm
    H_MIXSLIDER = 310,  // 310 .. 314: Lautstaerke-Regler je Programm
    H_MIXMUTE = 320,    // 320 .. 324: Stumm-Knopf je Programm
    H_RESET = 121,
    H_TAB = 340,        // 340 Equalizer, 341 Raumklang
    H_STAGEON = 345,    // Schalter "Raumklang aktivieren"
    H_ABSTAGE = 349,    // Knopf "Ohne Raumklang" (gedrueckt halten)
    H_STAGETEST = 346,  // Knopf "Hoerprobe"
    H_STAGEHEAD = 347,  // Schalter "Kopfmodell"
    H_STAGESURR = 348,  // Schalter "Surround 7.1"
    H_ROOM = 350,       // 350 .. 357: Raum-Voreinstellungen
    H_SLIDER = 360      // 360 .. 366: Buehnenbreite, Crossfeed, Raumtiefe, Lautstaerke-Ausgleich, Winkel, Bass, Dialog
};

constexpr int kStageSliders = 8;
int& StageSliderInfo(int i, int& lo, int& hi, int& neutral, const wchar_t*& unit);

struct App {
    HWND hwnd = nullptr;
    UINT dpi = 96;
    HFONT fTitle = nullptr, fHead = nullptr, fBody = nullptr, fSmall = nullptr, fBold = nullptr;
    eq::Settings cfg;
    std::wstring settingsPath;
    std::wstring installDir;                       // leer = Equalizer APO nicht gefunden
    eq::DeviceDiag diag;                           // Diagnose: laeuft Equalizer APO auf dem Standard-Ausgabegeraet?
    std::wstring diagIgnored;                      // fuer dieses Geraet (Kennung) wurde der Hinweis weggeklickt
    bool apoExample = false;                       // die Beispiel-Einstellung von Equalizer APO ist noch aktiv (macht alles leiser, auch bei "aus")
    std::vector<int> rates;                        // Abtastraten der Ausgabegeraete (fuer die Raumklang-Dateien)
    int hold = 0;                                  // > 0: ein Menue oder Fenster ist offen, das zum aktiven Profil gehoert; so lange kein automatischer Wechsel
    RECT diagBar{}, diagBtn{}, diagIgnoreBtn{};
    bool needAdmin = false;                        // Schreiben im Ordner von Equalizer APO wurde verweigert
    RECT hero{}, heroToggle{}, adminBar{}, adminBtn{}, presetRect[8]{}, panel{}, band[eq::kBands + 1]{}, btnReset{}, cardBass{}, cardVoice{}, cardNight{}, cardCross{}, fxCard{}, btnOptions{}, confBtn{},
         setup{}, dlBtn{}, recheckBtn{}, footer{};
    std::vector<eq::Profile> profiles;             // immer mindestens eines
    int active = 0;                                // aktives Profil (Regler, Schalter und Korrektur werden darin gespeichert)
    std::wstring profilesPath;
    std::wstring lastDevice;                       // zuletzt gesehenes Standard-Ausgabegeraet
    RECT profCard{}, profChip[eq::kMaxProfiles]{}, profNew{}, btnBind{}, btnImport{}, btnShare{}, btnDel{}, nameRect{};
    bool hotkeysOk = false;                        // globale Tastenkuerzel sind registriert
    HWND nameEdit = nullptr;                       // Eingabefeld fuer den Namen eines neuen Profils
    WNDPROC nameOldProc = nullptr;
    RECT btnAuto{}, btnKeep{};
    RECT graph{}, info{};                          // rechte Spalte (nur bei breitem Fenster): Frequenzgang und Kurven-Infos
    int mx = -1, my = -1;                          // Mausposition (fuer die Anzeige im Diagramm)
    RECT specBtn{};                                // Schalter fuer das Live-Spektrum
    RECT btnAB{}, btnAutoEq{};                     // A/B-Vergleich (halten = Original) und AutoEq-Datei laden
    RECT autoCard{};                               // Karte "Auto-Lautstaerke" (Schalter) in der rechten Spalte
    eq::AutoGain autoCtl;                          // Regelung der Auto-Lautstaerke
    int autoExtra = 0;                             // aktuelle Anhebung der Vorverstaerkung durch die Auto-Lautstaerke (dB)
    bool appAuto = false;                          // das aktive Profil wurde wegen eines abspielenden Programms gewaehlt
    int appPrev = -1;                              // Profil davor (dahin geht es zurueck, wenn das Programm aufhoert)
    bool appLocked = false, switchingAuto = false; // von Hand gewaehlt: Automatik ruht, bis sich etwas aendert
    std::wstring appSig, appLockSig;               // welche zugeordneten Programme gerade spielen (zum Erkennen von Aenderungen)
    bool abStage = false;                          // A/B: gerade wird ohne Raumklang gespielt (Equalizer bleibt)
    RECT stageAB{};
    bool roomMeasuring = false;                    // Raum-Messung laeuft: der Equalizer bleibt aus, auch wenn das Fenster den Fokus verliert
    bool blind = false, blindOriginal = false;     // Blindvergleich laeuft / spielt gerade das Original
    bool abBypass = false;                         // A/B: gerade wird das Original (ohne Equalizer) gespielt
    RECT fxSeg[kFxRows][4]{};                      // Veredelungen: drei Zeilen mit je vier Stufen-Knoepfen
    int mixVisible = 4;                            // so viele Programmzeilen passen in die Karte
    RECT mix{}, mixName[kMixRows]{}, mixSlider[kMixRows]{}, mixPct[kMixRows]{}, mixMute[kMixRows]{};   // Karte "Programme"
    std::vector<mixer::Entry> mixEntries;          // Programme, die gerade Ton ausgeben
    int mixDrag = -1;                              // Regler, der gerade gezogen wird
    int page = 0;                                  // 0 = Equalizer, 1 = Raumklang
    RECT tabRect[2]{}, stageCard{}, stageOn{}, stageTest{}, stageHead{}, stageSurr{}, roomChip[eq::kRoomCount]{}, sliderRect[kStageSliders]{}, sliderCard{}, stagePrev{};
    int stageDrag = -1;                            // Raumklang-Regler, der gerade gezogen wird
    NOTIFYICONDATAW nid{};
    bool autostartOn = false, quitting = false, balloonShown = false;
    bool delArmed = false;                         // "Loeschen" wurde einmal geklickt, zweiter Klick loescht
    int hover = H_NONE, press = H_NONE, drag = -1;
    bool tracking = false;
    std::wstring status;
    COLORREF statusColor = kTextDim;
} g;

struct Hold { Hold() { ++g.hold; } ~Hold() { --g.hold; } Hold(const Hold&) = delete; Hold& operator=(const Hold&) = delete; };

// Profil jetzt nicht automatisch wechseln: Menue, Fenster, Test oder Namenseingabe offen, oder ein Regler wird gerade gezogen
bool ProfileHeld() { return g.hold > 0 || g.roomMeasuring || g.nameEdit || GetCapture() == g.hwnd; }

int S(int v) { return MulDiv(v, static_cast<int>(g.dpi), 96); }

void MakeFonts() {
    for (HFONT* f : { &g.fTitle, &g.fHead, &g.fBody, &g.fSmall, &g.fBold }) if (*f) { DeleteObject(*f); *f = nullptr; }
    auto make = [](int pt, int weight) {
        return CreateFontW(-MulDiv(pt, static_cast<int>(g.dpi), 72), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    };
    g.fTitle = make(20, FW_SEMIBOLD); g.fHead = make(11, FW_SEMIBOLD); g.fBody = make(10, FW_NORMAL);
    g.fSmall = make(9, FW_NORMAL); g.fBold = make(10, FW_SEMIBOLD);
}

void DrawText2(HDC dc, HFONT f, COLORREF c, RECT r, const std::wstring& t, UINT flags = DT_LEFT | DT_TOP | DT_SINGLELINE) {
    HGDIOBJ old = SelectObject(dc, f);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, t.c_str(), -1, &r, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

void FillRound(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF border) { DrawPanelAA(dc, r, radius, fill, border); }

void SetStatus(const std::wstring& t, COLORREF c = kTextDim) { g.status = t; g.statusColor = c; InvalidateRect(g.hwnd, nullptr, FALSE); }

// Equalizer APO suchen. Nur zum Testen der Oberflaeche: DUNCANS_EQ_TESTDIR zeigt auf einen nachgebildeten Ordner mit "config"
// (gilt nie im --apply-Modus mit Administratorrechten).
std::wstring Detect() {
    wchar_t t[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"DUNCANS_EQ_TESTDIR", t, MAX_PATH) && t[0]) return t;
    return eq::FindInstallDir();
}

// ---------- Einstellungen anwenden ----------
void SyncActive() {                                 // aktuelle Regler/Schalter/Korrektur ins aktive Profil schreiben
    eq::Profile& p = g.profiles[static_cast<size_t>(g.active)];
    for (int b = 0; b < eq::kBands; ++b) p.s.gains[b] = g.cfg.gains[b];
    p.s.preamp = g.cfg.preamp;
    p.s.bass = g.cfg.bass; p.s.voice = g.cfg.voice; p.s.night = g.cfg.night; p.s.comp = g.cfg.comp; p.s.harm = g.cfg.harm; p.s.air = g.cfg.air; p.s.loud = g.cfg.loud; p.s.dialog = g.cfg.dialog; p.s.width = g.cfg.width; p.s.subsonic = g.cfg.subsonic; p.s.cross = g.cfg.cross; p.s.extra = g.cfg.extra; std::memcpy(p.s.hear, g.cfg.hear, sizeof(p.s.hear)); p.s.steps = g.cfg.steps;
    p.s.balance = g.cfg.balance; p.s.mono = g.cfg.mono; p.s.delay = g.cfg.delay; p.s.irPath = g.cfg.irPath; p.s.stage = g.cfg.stage;
}

void LoadActive() {                                 // Einstellungen des aktiven Profils uebernehmen (Ein/Aus bleibt)
    const eq::Profile& p = g.profiles[static_cast<size_t>(g.active)];
    for (int b = 0; b < eq::kBands; ++b) g.cfg.gains[b] = p.s.gains[b];
    g.cfg.preamp = p.s.preamp;
    g.cfg.bass = p.s.bass; g.cfg.voice = p.s.voice; g.cfg.night = p.s.night; g.cfg.comp = p.s.comp; g.cfg.harm = p.s.harm; g.cfg.air = p.s.air; g.cfg.loud = p.s.loud; g.cfg.dialog = p.s.dialog; g.cfg.width = p.s.width; g.cfg.subsonic = p.s.subsonic; g.cfg.cross = p.s.cross; g.cfg.extra = p.s.extra; std::memcpy(g.cfg.hear, p.s.hear, sizeof(g.cfg.hear)); g.cfg.steps = p.s.steps;
    g.cfg.balance = p.s.balance; g.cfg.mono = p.s.mono; g.cfg.delay = p.s.delay; g.cfg.irPath = p.s.irPath; g.cfg.stage = p.s.stage;
}

void SaveCfg() {
    SyncActive();
    eq::SaveSettings(g.cfg, g.settingsPath);
    eq::SaveProfiles(g.profiles, g.active, g.profilesPath);
}

// Einstellungen, wie sie in die Datei fuer Equalizer APO gehen: Regler plus die Anhebung der Auto-Lautstaerke
eq::Settings Effective() {
    eq::Settings e = g.cfg;
    e.preamp = std::clamp(e.preamp + g.autoExtra, -eq::kMaxGain, eq::kMaxGain);
    if (g.abStage) e.stage.on = false;             // A/B fuer den Raumklang: Rest bleibt, nur der Raumklang ist kurz aus
    return e;
}

void Layout();
void ApplyNow() {
    KillTimer(g.hwnd, kTimerApply);
    if (g.installDir.empty()) return;
    const eq::Settings applied = g.blind && g.blindOriginal ? eq::MatchedBypass(Effective()) : g.abBypass ? eq::BypassSettings(Effective()) : Effective();      // A/B: Original, ungefaehr gleich laut
    const eq::ApplyResult result = eq::ApplyToDir(g.installDir, applied, g.rates);
    const bool admin = result == eq::ApplyResult::AccessDenied || result == eq::ApplyResult::PluginDenied;
    if (admin != g.needAdmin) { g.needAdmin = admin; Layout(); }        // Leiste mit dem Administrator-Knopf ein- oder ausblenden
    switch (result) {
    case eq::ApplyResult::Applied:
        if (g.blind) SetStatus(L"Blindvergleich läuft", kOrange);        // nichts verraten
        else if (g.abBypass) SetStatus(L"Original (Lautstärke ungefähr angeglichen) – loslassen für den Equalizer", kOrange);
        else if (g.abStage) SetStatus(L"Ohne Raumklang – loslassen für den Raumklang", kOrange);
        else SetStatus(g.cfg.enabled ? L"Übernommen – wirkt sofort" : L"Equalizer ist aus", kGreen);
        break;
    case eq::ApplyResult::PluginDenied:
        if (g.blind) SetStatus(L"Blindvergleich läuft", kOrange);
        else SetStatus(L"Übernommen – nur das Plugin für Kompressor, Glanz und Mikrofon braucht noch Administratorrechte", kOrange);
        break;
    case eq::ApplyResult::AccessDenied:
        SetStatus(L"Noch nicht übernommen: Windows schützt den Ordner von Equalizer APO", kOrange);
        break;
    case eq::ApplyResult::NotInstalled:
        g.installDir.clear();
        SetStatus(L"Equalizer APO wurde nicht mehr gefunden", kRed);
        break;
    default:
        SetStatus(L"Die Einstellung konnte nicht geschrieben werden", kRed);
        break;
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void Layout();
void UpdateTray();
void Changed() {                                    // speichern, kurz warten (Regler ziehen), dann uebernehmen
    SaveCfg();
    Layout();
    UpdateTray();
    SetTimer(g.hwnd, kTimerApply, 350, nullptr);
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void ApplyAsAdmin() {                               // dasselbe noch einmal, aber mit Administratorrechten (UAC-Abfrage)
    SaveCfg();
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const std::wstring file = g.settingsPath + L".apply";      // genau das, was auch ohne Administratorrechte geschrieben wuerde (samt Auto-Lautstaerke)
    if (!eq::SaveSettings(Effective(), file)) { SetStatus(L"Die Einstellung konnte nicht geschrieben werden", kRed); return; }
    const std::wstring params = L"--apply \"" + file + L"\"";
    SHELLEXECUTEINFOW sei{ sizeof(sei) };
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = g.hwnd;
    sei.lpVerb = L"runas";
    sei.lpFile = exe;
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) { DeleteFileW(file.c_str()); SetStatus(L"Abgebrochen – nichts geändert", kTextDim); return; }
    WaitForSingleObject(sei.hProcess, 20000);
    DWORD code = 3;
    GetExitCodeProcess(sei.hProcess, &code);
    CloseHandle(sei.hProcess);
    DeleteFileW(file.c_str());
    if (code == static_cast<DWORD>(eq::ApplyResult::Applied)) { g.needAdmin = false; SetStatus(L"Übernommen – wirkt sofort", kGreen); }
    else SetStatus(L"Auch mit Administratorrechten nicht möglich (Fehler " + std::to_wstring(code) + L")", kRed);
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void Recheck() {
    g.installDir = Detect();
    if (g.installDir.empty()) SetStatus(L"Equalizer APO wurde noch nicht gefunden", kOrange);
    else { SetStatus(L"Equalizer APO gefunden", kGreen); ApplyNow(); }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

// ---------- Infobereich ----------
UINT g_taskbarCreated = 0;

void ShowMain() {
    ShowWindow(g.hwnd, SW_SHOW);
    ShowWindow(g.hwnd, SW_RESTORE);
    SetForegroundWindow(g.hwnd);
}

void UpdateTray() {
    if (!g.nid.hWnd) return;
    std::wstring tip = L"Duncan's Equalizer – " + g.profiles[static_cast<size_t>(g.active)].name + (g.cfg.enabled ? L" (an)" : L" (aus)");
    wcsncpy_s(g.nid.szTip, tip.c_str(), _TRUNCATE);
    g.nid.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &g.nid);
}

// ---------- Globale Tastenkuerzel: Strg+Alt+F9 an/aus, F10 naechstes Profil, F8 voriges Profil ----------
// F-Tasten statt Buchstaben: Strg+Alt ist auf deutschen Tastaturen AltGr, und AltGr+E (Euro) oder AltGr+Q (@) soll weiter tippbar bleiben.
constexpr int kHkToggle = 1, kHkNext = 2, kHkPrev = 3, kHkStage = 4, kHkNight = 5;

void Toast(const std::wstring& text) {              // kurze Meldung neben dem Symbol im Infobereich, damit man auch ohne Fenster sieht, was passiert ist
    if (!g.nid.hWnd) return;
    g.nid.uFlags = NIF_INFO;
    wcscpy_s(g.nid.szInfoTitle, L"Duncan's Equalizer");
    wcsncpy_s(g.nid.szInfo, text.c_str(), _TRUNCATE);
    g.nid.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    Shell_NotifyIconW(NIM_MODIFY, &g.nid);
}

void UnregisterHotkeys() {
    for (int id : { kHkToggle, kHkNext, kHkPrev, kHkStage, kHkNight }) UnregisterHotKey(g.hwnd, id);
    g.hotkeysOk = false;
}

// Meldet die Kuerzel an; gibt die Namen der belegten zurueck (leer = alles in Ordnung oder ausgeschaltet)
std::wstring RegisterHotkeys() {
    UnregisterHotkeys();
    if (!g.cfg.hotkeys) return L"";
    std::wstring busy;
    const struct { int id; UINT vk; const wchar_t* name; } keys[] = { { kHkToggle, VK_F9, L"Strg+Alt+F9" }, { kHkNext, VK_F10, L"Strg+Alt+F10" }, { kHkPrev, VK_F8, L"Strg+Alt+F8" }, { kHkStage, VK_F11, L"Strg+Alt+F11" }, { kHkNight, VK_F12, L"Strg+Alt+F12" } };
    for (const auto& k : keys)
        if (!RegisterHotKey(g.hwnd, k.id, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, k.vk)) busy += (busy.empty() ? L"" : L", ") + std::wstring(k.name);
    g.hotkeysOk = busy.empty();
    return busy;
}

void AddTray(HINSTANCE inst) {
    g.nid = NOTIFYICONDATAW{};
    g.nid.cbSize = sizeof(g.nid);
    g.nid.hWnd = g.hwnd;
    g.nid.uID = 1;
    g.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g.nid.uCallbackMessage = WM_TRAY;
    g.nid.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wcscpy_s(g.nid.szTip, L"Duncan's Equalizer");
    Shell_NotifyIconW(NIM_ADD, &g.nid);
    UpdateTray();
}

void Changed();
void SwitchProfile(int i, const std::wstring& why);

void TrayMenu() {
    const UINT lockTest = g.roomMeasuring ? MF_GRAYED : 0, lockProfile = ProfileHeld() ? MF_GRAYED : 0;      // solange ein Test oder Fenster offen ist
    Hold hold;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Öffnen");
    AppendMenuW(menu, MF_STRING | lockTest | (g.cfg.enabled ? MF_CHECKED : 0), 2, L"Equalizer an");
    AppendMenuW(menu, MF_STRING | lockTest | (g.cfg.stage.on ? MF_CHECKED : 0), 5, L"Raumklang an");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < g.profiles.size(); ++i)
        AppendMenuW(menu, MF_STRING | lockProfile | (static_cast<int>(i) == g.active ? MF_CHECKED : 0), static_cast<UINT_PTR>(100 + i), (L"Profil: " + g.profiles[i].name).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (g.cfg.hotkeys ? MF_CHECKED : 0), 4, L"Tastenkürzel: Strg+Alt+F9 an/aus, F11 Raumklang, F12 Nachtmodus, F10/F8 Profil");
    AppendMenuW(menu, MF_STRING, 3, L"Beenden");
    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(g.hwnd);
    const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g.hwnd, nullptr);
    PostMessageW(g.hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (cmd == 1) ShowMain();
    else if (cmd == 2) { g.cfg.enabled = !g.cfg.enabled; Changed(); }
    else if (cmd == 5) { g.cfg.stage.on = !g.cfg.stage.on; if (g.cfg.stage.on && !g.cfg.enabled) g.cfg.enabled = true; Changed(); }
    else if (cmd >= 100 && cmd < 100 + static_cast<int>(g.profiles.size())) SwitchProfile(cmd - 100, L"");
    else if (cmd == 3) { g.quitting = true; DestroyWindow(g.hwnd); }
    else if (cmd == 4) {
        g.cfg.hotkeys = !g.cfg.hotkeys;
        SaveCfg();
        const std::wstring busy = RegisterHotkeys();
        if (!g.cfg.hotkeys) SetStatus(L"Tastenkürzel aus", kTextDim);
        else if (!busy.empty()) SetStatus(L"Tastenkürzel schon von einem anderen Programm belegt: " + busy, kOrange);
        else SetStatus(L"Tastenkürzel an: Strg+Alt+F9 an/aus, F11 Raumklang, F12 Nachtmodus, F10 nächstes, F8 voriges Profil", kGreen);
    }
}

void HandleHotkey(int id) {
    if (g.roomMeasuring || ((id == kHkNext || id == kHkPrev) && ProfileHeld())) { Toast(L"Geht gerade nicht: Im Equalizer ist noch ein Test, Menü oder Fenster offen"); return; }
    if (id == kHkToggle) {
        g.cfg.enabled = !g.cfg.enabled;
        Changed();
        Toast(g.cfg.enabled ? L"Equalizer an" : L"Equalizer aus");
    } else if (id == kHkStage) {
        g.cfg.stage.on = !g.cfg.stage.on;
        if (g.cfg.stage.on && !g.cfg.enabled) g.cfg.enabled = true;
        Changed();
        Toast(g.cfg.stage.on ? L"Raumklang an" : L"Raumklang aus");
    } else if (id == kHkNight) {
        g.cfg.night = !g.cfg.night;
        if (g.cfg.night && !g.cfg.enabled) g.cfg.enabled = true;
        Changed();
        Toast(g.cfg.night ? L"Nachtmodus an" : L"Nachtmodus aus");
    } else if (id == kHkNext || id == kHkPrev) {
        const int n = static_cast<int>(g.profiles.size());
        if (n < 2) { Toast(L"Es gibt nur ein Profil"); return; }
        SwitchProfile((g.active + (id == kHkNext ? 1 : n - 1)) % n, L"");
        Toast(L"Profil: " + g.profiles[static_cast<size_t>(g.active)].name);
    }
}

// ---------- Profile ----------
void StopNameEdit() {
    if (!g.nameEdit) return;
    HWND e = g.nameEdit;
    g.nameEdit = nullptr;
    SetWindowLongPtrW(e, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g.nameOldProc));
    DestroyWindow(e);
    SetFocus(g.hwnd);
}

void SwitchProfile(int i, const std::wstring& why = L"") {
    if (i < 0 || i >= static_cast<int>(g.profiles.size()) || i == g.active) return;
    if (!g.switchingAuto) { g.appAuto = false; g.appLocked = true; g.appLockSig = g.appSig; }    // von Hand: die Programm-Automatik wartet auf die naechste Aenderung
    SyncActive();
    g.active = i;
    LoadActive();
    g.delArmed = false;
    SaveCfg();
    UpdateTray();
    SetTimer(g.hwnd, kTimerApply, 150, nullptr);
    if (!why.empty()) SetStatus(why, kGreen);
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

LRESULT CALLBACK NameProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN && (w == VK_RETURN || w == VK_ESCAPE)) { PostMessageW(g.hwnd, WM_NAME_DONE, w == VK_RETURN ? 1 : 0, 0); return 0; }
    if (m == WM_CHAR && (w == VK_RETURN || w == VK_ESCAPE)) return 0;
    if (m == WM_KILLFOCUS) PostMessageW(g.hwnd, WM_NAME_DONE, 0, 0);
    return CallWindowProcW(g.nameOldProc, h, m, w, l);
}

void BeginNewProfile() {
    if (g.nameEdit || static_cast<int>(g.profiles.size()) >= eq::kMaxProfiles) return;
    g.nameEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, g.nameRect.left, g.nameRect.top,
                                 g.nameRect.right - g.nameRect.left, g.nameRect.bottom - g.nameRect.top, g.hwnd, nullptr,
                                 GetModuleHandleW(nullptr), nullptr);
    SendMessageW(g.nameEdit, WM_SETFONT, reinterpret_cast<WPARAM>(g.fBody), TRUE);
    SendMessageW(g.nameEdit, EM_SETLIMITTEXT, eq::kMaxNameLen, 0);
    SendMessageW(g.nameEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(S(10), S(10)));
    g.nameOldProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(g.nameEdit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(NameProc)));
    SetFocus(g.nameEdit);
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

// Neues Profil aus einer Vorlage (Film, Musik, Spiele, Nacht): Regler und Veredelungen gesetzt, bekannte Programme gleich zugeordnet
void CreateTemplateProfile(int t) {
    if (static_cast<int>(g.profiles.size()) >= eq::kMaxProfiles) { SetStatus(L"Es sind schon sechs Profile vorhanden – bitte erst eines löschen", kOrange); return; }
    SyncActive();
    eq::Profile p = g.profiles[static_cast<size_t>(g.active)];       // Korrektur, Balance, Raumklang usw. bleiben
    p.name = eq::UniqueProfileName(g.profiles, eq::TemplateName(t));
    if (p.name.empty()) { SetStatus(L"Der Profilname ist ungültig", kOrange); return; }
    p.device.clear();
    p.apps.clear();
    eq::ApplyTemplate(p.s, t);
    for (const std::wstring& a : eq::TemplateApps(t)) {
        bool taken = false;
        for (const eq::Profile& o : g.profiles) for (const std::wstring& x : o.apps) if (x == a) taken = true;
        if (!taken && p.apps.size() < eq::kMaxProfileApps) p.apps.push_back(a);
    }
    g.profiles.push_back(p);
    g.active = static_cast<int>(g.profiles.size()) - 1;
    LoadActive();
    g.delArmed = false;
    g.appLocked = false;
    SaveCfg();
    Layout();                                       // der Knopf des neuen Profils bekommt seinen Platz
    UpdateTray();
    SetTimer(g.hwnd, kTimerApply, 150, nullptr);
    SetStatus(L"Profil „" + p.name + L"“ angelegt" + (p.apps.empty() ? std::wstring(L" – Programme zuordnen über Optionen, Binden") : L" und " + std::to_wstring(p.apps.size()) + L" bekannte Programme zugeordnet (Optionen, Binden)"), kGreen);
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void NewProfileMenu() {
    if (g.nameEdit) return;
    Hold hold;
    if (static_cast<int>(g.profiles.size()) >= eq::kMaxProfiles) { SetStatus(L"Es sind schon sechs Profile vorhanden – bitte erst eines löschen", kOrange); return; }
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Leeres Profil (Kopie der aktuellen Einstellungen) …");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (int i = 0; i < eq::TemplateCount(); ++i) {
        const std::wstring label = std::wstring(L"Vorlage ") + eq::TemplateName(i) + L"  –  " + eq::TemplateHint(i);
        AppendMenuW(menu, MF_STRING, static_cast<UINT_PTR>(10 + i), label.c_str());
    }
    POINT pt{ g.profNew.left, g.profNew.bottom };
    ClientToScreen(g.hwnd, &pt);
    const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_TOPALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, g.hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd == 1) BeginNewProfile();
    else if (cmd >= 10 && cmd < 10 + eq::TemplateCount()) CreateTemplateProfile(cmd - 10);
}

void FinishNewProfile(bool ok) {
    if (!g.nameEdit) return;
    wchar_t buf[64] = {};
    GetWindowTextW(g.nameEdit, buf, 64);
    StopNameEdit();
    if (ok) {
        const std::wstring name = eq::CleanName(buf);
        if (name.empty()) SetStatus(L"Bitte einen Namen eingeben", kOrange);
        else if (eq::FindProfile(g.profiles, name) >= 0) SetStatus(L"Ein Profil mit diesem Namen gibt es schon", kOrange);
        else {
            SyncActive();
            eq::Profile p = g.profiles[static_cast<size_t>(g.active)];      // Kopie der aktuellen Einstellungen
            p.name = name;
            p.device.clear();
            g.profiles.push_back(p);
            g.active = static_cast<int>(g.profiles.size()) - 1;
            SaveCfg();
            Layout();
            UpdateTray();
            SetStatus(L"Profil „" + name + L"“ angelegt", kGreen);
        }
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void BindDevice() {
    eq::Profile& p = g.profiles[static_cast<size_t>(g.active)];
    if (!p.device.empty()) { p.device.clear(); SaveCfg(); SetStatus(L"Gerät gelöst – dieses Profil wird nicht mehr automatisch gewählt", kTextDim); return; }
    if (g.lastDevice.empty()) { SetStatus(L"Kein Ausgabegerät erkannt", kOrange); return; }
    for (eq::Profile& o : g.profiles) if (&o != &p && o.device == g.lastDevice) o.device.clear();      // ein Gerät gehört zu einem Profil
    p.device = g.lastDevice;
    SaveCfg();
    SetStatus(L"Wird jetzt automatisch gewählt, sobald „" + g.lastDevice + L"“ das Standardgerät ist", kGreen);
}

std::wstring AppDisplay(const std::wstring& key) {
    std::wstring n = key;
    if (!n.empty()) n[0] = static_cast<wchar_t>(std::towupper(n[0]));
    return n;
}

// Programme, die ein Profil auswaehlen, sobald sie Ton abspielen
void BindMenu() {
    eq::Profile& p = g.profiles[static_cast<size_t>(g.active)];
    const std::vector<mixer::Entry> now = mixer::List();
    HMENU menu = CreatePopupMenu();
    const std::wstring devLabel = p.device.empty() ? (g.lastDevice.empty() ? std::wstring(L"An das Ausgabegerät binden (keines erkannt)") : L"An das Ausgabegerät binden: " + g.lastDevice)
                                                  : L"Vom Ausgabegerät lösen: " + p.device;
    AppendMenuW(menu, MF_STRING | (p.device.empty() && g.lastDevice.empty() ? MF_GRAYED : 0), 1, devLabel.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Spielt eines dieser Programme Ton, wird dieses Profil gewählt:");
    std::vector<std::pair<std::wstring, std::wstring>> items;          // Schluessel, Anzeige
    for (const mixer::Entry& e : now) if (e.key != L"#system") items.push_back({ e.key, e.name });
    for (const std::wstring& a : p.apps) {
        bool have = false;
        for (const auto& it : items) if (it.first == a) have = true;
        if (!have) items.push_back({ a, AppDisplay(a) + L" (spielt gerade nicht)" });
    }
    if (items.empty()) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Gerade gibt kein Programm Ton aus – starte eines, dann erscheint es hier");
    for (size_t i = 0; i < items.size() && i < 40; ++i) {
        bool mine = false;
        for (const std::wstring& a : p.apps) if (a == items[i].first) mine = true;
        std::wstring label = items[i].second;
        if (!mine)
            for (const eq::Profile& o : g.profiles)
                if (&o != &p) for (const std::wstring& a : o.apps) if (a == items[i].first) label += L"  (bisher: " + o.name + L")";
        AppendMenuW(menu, MF_STRING | (mine ? MF_CHECKED : 0), static_cast<UINT_PTR>(100 + i), label.c_str());
    }
    POINT pt{ g.btnBind.left, g.btnBind.bottom };
    ClientToScreen(g.hwnd, &pt);
    const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_TOPALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, g.hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd == 1) { BindDevice(); return; }
    if (cmd < 100 || cmd >= 100 + static_cast<int>(items.size())) return;
    const std::wstring key = items[static_cast<size_t>(cmd - 100)].first, name = AppDisplay(key);
    auto it = std::find(p.apps.begin(), p.apps.end(), key);
    if (it != p.apps.end()) {
        p.apps.erase(it);
        SetStatus(name + L" wählt dieses Profil nicht mehr aus", kTextDim);
    } else {
        if (p.apps.size() >= eq::kMaxProfileApps) { SetStatus(L"Mehr als acht Programme pro Profil sind nicht möglich", kOrange); return; }
        for (eq::Profile& o : g.profiles) if (&o != &p) o.apps.erase(std::remove(o.apps.begin(), o.apps.end(), key), o.apps.end());   // ein Programm gehört zu einem Profil
        p.apps.push_back(key);
        SetStatus(L"Spielt " + name + L" Ton, wird jetzt das Profil „" + p.name + L"“ gewählt", kGreen);
    }
    g.appLocked = false;
    SaveCfg();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

// Alle paar Sekunden: spielt ein zugeordnetes Programm Ton, dessen Profil waehlen; hoert es auf, zurueck zum vorherigen
void PollApps() {
    if (ProfileHeld()) return;                      // wird beim naechsten Mal nachgeholt
    bool any = false;
    for (const eq::Profile& p : g.profiles) if (!p.apps.empty()) any = true;
    if (!any) { g.appAuto = false; g.appSig.clear(); return; }
    const std::vector<mixer::Entry> now = mixer::List();
    std::vector<std::wstring> keys;
    for (const mixer::Entry& e : now) keys.push_back(e.key);
    std::wstring sig;
    for (const eq::Profile& p : g.profiles) for (const std::wstring& a : p.apps) for (const std::wstring& k : keys) if (a == k) sig += a + L"|";
    g.appSig = sig;
    if (g.appLocked) { if (sig == g.appLockSig) return; g.appLocked = false; }        // von Hand gewaehlt: erst bei einer Aenderung wieder eingreifen
    const int idx = eq::ProfileForApps(g.profiles, keys, g.active);
    if (idx >= 0) {
        if (idx == g.active) return;
        std::wstring who;
        for (const mixer::Entry& e : now) for (const std::wstring& a : g.profiles[static_cast<size_t>(idx)].apps) if (e.key == a && who.empty()) who = e.name;
        if (!g.appAuto) g.appPrev = g.active;
        g.switchingAuto = true;
        SwitchProfile(idx, L"Profil „" + g.profiles[static_cast<size_t>(idx)].name + L"“ gewählt (" + who + L" spielt)");
        g.switchingAuto = false;
        g.appAuto = true;
    } else if (g.appAuto) {
        g.appAuto = false;
        if (g.appPrev >= 0 && g.appPrev < static_cast<int>(g.profiles.size()) && g.appPrev != g.active) {
            g.switchingAuto = true;
            SwitchProfile(g.appPrev, L"Zurück zum Profil „" + g.profiles[static_cast<size_t>(g.appPrev)].name + L"“ (kein zugeordnetes Programm spielt)");
            g.switchingAuto = false;
        }
    }
}

// ---------- Profil weitergeben (Datei) ----------
void ExportProfile() {
    SyncActive();
    const eq::Profile& p = g.profiles[static_cast<size_t>(g.active)];
    wchar_t file[MAX_PATH] = {};
    wcsncpy_s(file, (p.name + L".eqprofil").c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g.hwnd;
    ofn.lpstrFilter = L"Equalizer-Profil (*.eqprofil)\0*.eqprofil\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"eqprofil";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return;
    const std::string text = eq::ProfileToText(p);
    HANDLE h = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD n = 0;
    const bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &n, nullptr) && n == text.size();
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (ok) SetStatus(L"Profil „" + p.name + L"“ gespeichert (ohne Gerätebindung)", kGreen);
    else SetStatus(L"Die Datei konnte nicht geschrieben werden", kRed);
}

// Korrektur-Text (ParametricEQ.txt oder GraphicEQ.txt) pruefen und als Korrektur des Profils uebernehmen
void ApplyAutoEq(const std::string& text, const std::wstring& what) {
    int ignored = 0;
    const std::vector<std::string> lines = eq::ParseFilterFile(text, ignored);
    if (lines.empty()) { SetStatus(L"In den Daten stehen keine nutzbaren AutoEq-Zeilen (erwartet: Preamp:, Filter: oder GraphicEQ:)", kOrange); return; }
    const bool replaced = !g.cfg.extra.empty();
    g.cfg.extra = lines;
    Changed();
    std::wstring msg = what + L": " + std::to_wstring(lines.size()) + L" Zeilen übernommen";
    if (replaced) msg += L" (ersetzt die bisherige Korrektur)";
    if (ignored) msg += L", " + std::to_wstring(ignored) + L" ignoriert";
    SetStatus(msg, kGreen);
}

// AutoEq-Korrektur (Kopfhoerer-Entzerrung) aus einer Datei: ParametricEQ.txt (Preamp/Filter) oder GraphicEQ.txt; ersetzt die bisherige Korrektur des Profils
void ImportAutoEq() {
    wchar_t file[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g.hwnd;
    ofn.lpstrFilter = L"AutoEq-Dateien (*.txt)\0*.txt\0Alle Dateien\0*.*\0";
    ofn.lpstrTitle = L"AutoEq-Korrektur laden (ParametricEQ.txt oder GraphicEQ.txt)";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { SetStatus(L"Die Datei konnte nicht gelesen werden", kRed); return; }
    std::string text;
    char buf[8192];
    DWORD n = 0;
    while (text.size() <= 256 * 1024 && ReadFile(h, buf, sizeof(buf), &n, nullptr) && n) text.append(buf, n);
    CloseHandle(h);
    ApplyAutoEq(text, L"AutoEq");
}

// Raum-Messung: Sweep ueber die Lautsprecher abspielen, mit dem Mikrofon aufnehmen, Korrektur berechnen und als Korrektur des Profils uebernehmen
void MeasureRoom() {
    if (g.installDir.empty()) { SetStatus(L"Equalizer APO fehlt noch", kOrange); return; }
    const std::vector<std::wstring> mics = eq::CaptureDeviceNames();
    std::vector<std::string> lines;
    auto bypass = [](bool on) { g.roomMeasuring = on; g.abBypass = on; ApplyNow(); };       // waehrend der Messung: Original ohne Equalizer
    const bool had = !g.cfg.extra.empty();
    const bool ok = room::RunRoomDialog(g.hwnd, g.fBody, g.dpi, mics, g.cfg.micDevice, bypass, had, lines);
    g.roomMeasuring = false;
    if (g.abBypass) { g.abBypass = false; ApplyNow(); }
    if (ok) {
        std::string text;
        for (const std::string& l : lines) text += l + "\n";
        ApplyAutoEq(text, L"Raum-Messung");
    }
}

// Hoertest: Toene je Ohr, daraus eine eigene Kurve fuer dieses Profil
void HearingTestRun() {
    if (g.installDir.empty()) { SetStatus(L"Equalizer APO fehlt noch", kOrange); return; }
    auto bypass = [](bool on) { g.roomMeasuring = on; g.abBypass = on; ApplyNow(); };       // waehrend des Tests: ohne Equalizer
    int gain[2][hear::kFreqCount] = {};
    const bool ok = hear::RunHearingDialog(g.hwnd, g.fBody, g.dpi, bypass, gain);
    g.roomMeasuring = false;
    if (g.abBypass) { g.abBypass = false; ApplyNow(); }
    if (ok) {
        std::memcpy(g.cfg.hear, gain, sizeof(g.cfg.hear));
        Changed();
        SetStatus(eq::HasHearing(g.cfg) ? L"Hörtest-Kurve übernommen" : L"Hörtest: kein Ausgleich nötig", kGreen);
    }
}

// Blindvergleich: Equalizer gegen Original in gleicher Lautstaerke, ohne zu wissen, was laeuft
void BlindTestRun() {
    if (g.installDir.empty()) { SetStatus(L"Equalizer APO fehlt noch", kOrange); return; }
    if (!g.cfg.enabled) { SetStatus(L"Für den Blindvergleich bitte erst den Equalizer anschalten", kOrange); return; }
    g.roomMeasuring = true;                          // kein automatischer Profilwechsel waehrenddessen
    g.blind = true;
    g.blindOriginal = false;
    ApplyNow();
    blind::RunBlindDialog(g.hwnd, g.fBody, g.dpi, [](bool original) { g.blindOriginal = original; ApplyNow(); });
    g.blind = g.blindOriginal = g.roomMeasuring = false;
    ApplyNow();
}

// AutoEq-Suche: Modell im Verzeichnis suchen, die Korrektur aus dem Internet laden und uebernehmen
void SearchAutoEq() {
    std::wstring dir = g.settingsPath;
    const size_t cut = dir.find_last_of(static_cast<wchar_t>(92));
    dir = cut == std::wstring::npos ? std::wstring() : dir.substr(0, cut + 1);
    std::string text;
    std::wstring label;
    if (autoeq::RunSearchDialog(g.hwnd, g.fBody, g.dpi, dir + L"autoeq-liste.txt", text, label)) ApplyAutoEq(text, L"AutoEq " + label);
}

void ImportProfile() {
    if (static_cast<int>(g.profiles.size()) >= eq::kMaxProfiles) { SetStatus(L"Es sind schon sechs Profile vorhanden – bitte erst eines löschen", kOrange); return; }
    wchar_t file[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g.hwnd;
    ofn.lpstrFilter = L"Equalizer-Profil (*.eqprofil)\0*.eqprofil\0Alle Dateien\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { SetStatus(L"Die Datei konnte nicht gelesen werden", kRed); return; }
    std::string text;
    char buf[8192];
    DWORD n = 0;
    while (text.size() <= 64 * 1024 && ReadFile(h, buf, sizeof(buf), &n, nullptr) && n) text.append(buf, n);
    CloseHandle(h);
    eq::Profile p;
    if (!eq::ProfileFromText(text, p)) { SetStatus(L"Das ist keine gültige Profil-Datei", kOrange); return; }
    const std::wstring name = eq::UniqueProfileName(g.profiles, p.name);
    if (name.empty()) { SetStatus(L"Der Profilname ist ungültig", kOrange); return; }
    p.name = name;
    SyncActive();
    g.profiles.push_back(p);
    g.active = static_cast<int>(g.profiles.size()) - 1;
    LoadActive();
    g.delArmed = false;
    SaveCfg();
    Layout();
    SetTimer(g.hwnd, kTimerApply, 150, nullptr);
    SetStatus(L"Profil „" + name + L"“ geladen und ausgewählt", kGreen);
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void ShareMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Aktuelles Profil als Datei speichern …");
    AppendMenuW(menu, MF_STRING | (static_cast<int>(g.profiles.size()) >= eq::kMaxProfiles ? MF_GRAYED : 0), 2, L"Profil aus Datei laden …");
    AppendMenuW(menu, MF_STRING, 3, L"AutoEq-Korrektur laden (ParametricEQ.txt / GraphicEQ.txt) …");
    POINT pt{ g.btnShare.left, g.btnShare.bottom };
    ClientToScreen(g.hwnd, &pt);
    const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_TOPALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, g.hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd == 1) ExportProfile();
    else if (cmd == 2) ImportProfile();
    else if (cmd == 3) ImportAutoEq();
}

void EditFilters() {                                // Fenster mit Frequenzkurve, eigenen Filtern und Datei-Korrektur
    if (eq::ShowFilterEditor(g.hwnd, g.cfg)) {
        Changed();
        Layout();
        SetStatus(g.cfg.extra.empty() ? L"Filter und Korrektur entfernt" : std::to_wstring(g.cfg.extra.size()) + L" Filterzeilen übernommen", kGreen);
    }
}

std::wstring BaseName(const std::wstring& path) {
    const size_t k = path.find_last_of(L"\\/");
    return k == std::wstring::npos ? path : path.substr(k + 1);
}

std::wstring BalanceText(int b) {
    if (b == 0) return L"Mitte";
    return b < 0 ? L"links lauter (" + std::to_wstring(-b) + L" dB)" : L"rechts lauter (" + std::to_wstring(b) + L" dB)";
}

std::wstring DelayText(int d) {
    if (d == 0) return L"keine";
    return (d < 0 ? L"links " : L"rechts ") + std::to_wstring(std::abs(d)) + L" ms später";
}

void PickImpulse() {                                // Impulsantwort (WAV) fuer Raum-/Kopfhoerer-Korrektur waehlen
    wchar_t file[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g.hwnd;
    ofn.lpstrFilter = L"Impulsantworten (*.wav)\0*.wav\0Alle Dateien\0*.*\0";
    ofn.lpstrTitle = L"Impulsantwort laden (WAV, höchstens 24 MB)";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    std::wstring why;
    if (!eq::CheckImpulseFile(file, why)) { SetStatus(why, kOrange); return; }
    g.cfg.irPath = file;
    Changed();
    SetStatus(L"Impulsantwort „" + BaseName(file) + L"“ geladen (Faltung, kann etwas Rechenzeit brauchen)", kGreen);
}

void ClearImpulse() {
    g.cfg.irPath.clear();
    if (!g.installDir.empty()) DeleteFileW((g.installDir + L"\\config\\" + eq::kIrCopyName).c_str());   // Kopie im APO-Ordner aufraeumen (ohne Rechte bleibt sie, ist aber unbenutzt)
    Changed();
    SetStatus(L"Impulsantwort entfernt", kTextDim);
}

void SoundMenu() {                                  // Knopf "Klang ...": Filter, Impulsantwort, Balance, Mono
    static const int kSteps[] = { -9, -6, -3, 0, 3, 6, 9 };
    HMENU bal = CreatePopupMenu();
    for (int i = 0; i < static_cast<int>(sizeof(kSteps) / sizeof(kSteps[0])); ++i) {
        const std::wstring label = kSteps[i] == 0 ? L"Mitte" : (kSteps[i] < 0 ? L"Links lauter um " + std::to_wstring(-kSteps[i]) + L" dB" : L"Rechts lauter um " + std::to_wstring(kSteps[i]) + L" dB");
        AppendMenuW(bal, MF_STRING | (g.cfg.balance == kSteps[i] ? MF_CHECKED : 0), static_cast<UINT_PTR>(100 + i), label.c_str());
    }
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Filter und Korrektur bearbeiten …");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 2, g.cfg.irPath.empty() ? L"Impulsantwort laden … (Raum-/Kopfhörerkorrektur aus WAV)" : (L"Impulsantwort ändern … (" + BaseName(g.cfg.irPath) + L")").c_str());
    if (!g.cfg.irPath.empty()) AppendMenuW(menu, MF_STRING, 3, L"Impulsantwort entfernen");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_POPUP | (g.cfg.balance != 0 ? MF_CHECKED : 0), reinterpret_cast<UINT_PTR>(bal), (L"Balance: " + BalanceText(g.cfg.balance)).c_str());
    AppendMenuW(menu, MF_STRING | (g.cfg.mono ? MF_CHECKED : 0), 4, L"Mono (beide Seiten gleich)");
    static const int kDelays[] = { -20, -10, -5, -2, -1, 0, 1, 2, 5, 10, 20 };
    HMENU dly = CreatePopupMenu();
    for (int i = 0; i < static_cast<int>(sizeof(kDelays) / sizeof(kDelays[0])); ++i) {
        const std::wstring label = kDelays[i] == 0 ? L"Keine" : (kDelays[i] < 0 ? L"Links später um " : L"Rechts später um ") + std::to_wstring(std::abs(kDelays[i])) + L" ms";
        AppendMenuW(dly, MF_STRING | (g.cfg.delay == kDelays[i] ? MF_CHECKED : 0), static_cast<UINT_PTR>(200 + i), label.c_str());
    }
    AppendMenuW(menu, MF_POPUP | (g.cfg.delay != 0 ? MF_CHECKED : 0), reinterpret_cast<UINT_PTR>(dly), (L"Verzögerung: " + DelayText(g.cfg.delay)).c_str());
    static const wchar_t* const kMicModes[] = { L"Aus", L"Stimme klarer", L"Rumpeln weg (Tiefen unter 90 Hz)", L"Beides" };
    const std::vector<std::wstring> mics = eq::CaptureDeviceNames();
    HMENU mic = CreatePopupMenu();
    for (int i = 0; i < 4; ++i)
        AppendMenuW(mic, MF_STRING | (g.cfg.micMode == i ? MF_CHECKED : 0), static_cast<UINT_PTR>(300 + i), kMicModes[i]);
    AppendMenuW(mic, MF_SEPARATOR, 0, nullptr);
    if (mics.empty()) AppendMenuW(mic, MF_STRING | MF_GRAYED, 0, L"Kein Mikrofon gefunden");
    for (size_t i = 0; i < mics.size(); ++i)
        AppendMenuW(mic, MF_STRING | (g.cfg.micDevice == mics[i] ? MF_CHECKED : 0), static_cast<UINT_PTR>(400 + i), mics[i].c_str());
    AppendMenuW(menu, MF_POPUP | (g.cfg.micMode != 0 ? MF_CHECKED : 0), reinterpret_cast<UINT_PTR>(mic), g.cfg.micMode ? (std::wstring(L"Mikrofon: ") + kMicModes[g.cfg.micMode]).c_str() : L"Mikrofon-Equalizer");
    static const wchar_t* const kMicFx[] = { L"Aus", L"Leicht", L"Normal", L"Stark" };
    HMENU mfx = CreatePopupMenu();
    for (int i = 0; i < 4; ++i)
        AppendMenuW(mfx, MF_STRING | (g.cfg.micFx == i ? MF_CHECKED : 0), static_cast<UINT_PTR>(500 + i), kMicFx[i]);
    AppendMenuW(menu, MF_POPUP | (g.cfg.micFx != 0 ? MF_CHECKED : 0), reinterpret_cast<UINT_PTR>(mfx),
                g.cfg.micFx ? (std::wstring(L"Mikrofon-Veredelung: ") + kMicFx[g.cfg.micFx]).c_str() : L"Mikrofon-Veredelung (Rauschfilter, Kompressor, De-Esser)");
    POINT pt{ g.btnImport.left, g.btnImport.bottom };
    ClientToScreen(g.hwnd, &pt);
    const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_TOPALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, g.hwnd, nullptr);
    DestroyMenu(menu);                              // zerstoert auch das Untermenue
    if (cmd == 1) EditFilters();
    else if (cmd == 2) PickImpulse();
    else if (cmd == 3) ClearImpulse();
    else if (cmd == 4) { g.cfg.mono = !g.cfg.mono; Changed(); SetStatus(g.cfg.mono ? L"Mono an: beide Seiten bekommen denselben Ton" : L"Mono aus", kTextDim); }
    else if (cmd >= 200 && cmd < 200 + static_cast<int>(sizeof(kDelays) / sizeof(kDelays[0]))) {
        g.cfg.delay = kDelays[cmd - 200];
        Changed();
        SetStatus(L"Verzögerung: " + DelayText(g.cfg.delay), kTextDim);
    }
    else if (cmd >= 300 && cmd < 304) {
        g.cfg.micMode = cmd - 300;
        if (g.cfg.micMode && (g.cfg.micDevice.empty() || eq::MicDeviceKey(g.cfg.micDevice).empty()) && !mics.empty()) g.cfg.micDevice = mics[0];
        Changed();
        if (g.cfg.micMode && eq::MicDeviceKey(g.cfg.micDevice).empty()) SetStatus(L"Der Name dieses Mikrofons enthält zu wenige einfache Zeichen; bitte ein anderes wählen", kOrange);
        else SetStatus(g.cfg.micMode ? L"Mikrofon-Filter an. Equalizer APO muss auch für das Mikrofon eingerichtet sein (Configurator → Capture devices)" : L"Mikrofon-Filter aus", g.cfg.micMode ? kGreen : kTextDim);
    }
    else if (cmd >= 500 && cmd < 504) {
        g.cfg.micFx = cmd - 500;
        if (g.cfg.micFx && (g.cfg.micDevice.empty() || eq::MicDeviceKey(g.cfg.micDevice).empty()) && !mics.empty()) g.cfg.micDevice = mics[0];
        Changed();
        if (g.cfg.micFx && eq::MicDeviceKey(g.cfg.micDevice).empty()) SetStatus(L"Es ist kein passendes Mikrofon gewählt; bitte unter „Mikrofon-Equalizer“ eines wählen", kOrange);
        else if (g.cfg.micFx) SetStatus(L"Mikrofon-Veredelung an für „" + g.cfg.micDevice + L"“. Equalizer APO muss auch für das Mikrofon eingerichtet sein (Geräteauswahl, Aufnahmegeräte)", kGreen);
        else SetStatus(L"Mikrofon-Veredelung aus", kTextDim);
    }
    else if (cmd >= 400 && cmd < 400 + static_cast<int>(mics.size())) {
        g.cfg.micDevice = mics[static_cast<size_t>(cmd - 400)];
        if (g.cfg.micMode == 0) g.cfg.micMode = 1;
        Changed();
        SetStatus(L"Mikrofon: " + g.cfg.micDevice, kGreen);
    }
    else if (cmd >= 100 && cmd < 100 + static_cast<int>(sizeof(kSteps) / sizeof(kSteps[0]))) {
        g.cfg.balance = kSteps[cmd - 100];
        Changed();
        SetStatus(L"Balance: " + BalanceText(g.cfg.balance), kTextDim);
    }
}

void DeleteProfile() {
    if (g.profiles.size() <= 1) { SetStatus(L"Das letzte Profil bleibt erhalten", kOrange); return; }
    if (!g.delArmed) { g.delArmed = true; SetTimer(g.hwnd, kTimerDisarm, 3000, nullptr); return; }
    g.delArmed = false;
    KillTimer(g.hwnd, kTimerDisarm);
    const std::wstring name = g.profiles[static_cast<size_t>(g.active)].name;
    g.profiles.erase(g.profiles.begin() + g.active);
    g.active = 0;
    g.appAuto = false; g.appPrev = -1;               // die Nummern der Profile haben sich verschoben
    LoadActive();
    SaveCfg();
    UpdateTray();
    SetTimer(g.hwnd, kTimerApply, 150, nullptr);
    SetStatus(L"Profil „" + name + L"“ gelöscht", kTextDim);
}

void PollRates() {                                  // andere Abtastrate oder neues Geraet: der Raumklang braucht dafuer eigene Dateien
    std::vector<int> now = eq::OutputSampleRates();
    if (now == g.rates) return;
    g.rates = std::move(now);
    if (g.cfg.enabled && eq::StageActive(g.cfg.stage) && !g.roomMeasuring && !g.abBypass && !g.abStage) SetTimer(g.hwnd, kTimerApply, 150, nullptr);
}

void PollDevice() {                                 // Geraetewechsel erkennen und ein daran gebundenes Profil waehlen
    if (ProfileHeld()) return;                      // wird beim naechsten Mal nachgeholt
    const std::wstring now = eq::DefaultOutputName();
    if (now.empty() || now == g.lastDevice) return;
    g.lastDevice = now;
    const int idx = eq::ProfileForDevice(g.profiles, now);
    if (idx >= 0 && idx != g.active)
        SwitchProfile(idx, L"Profil „" + g.profiles[static_cast<size_t>(idx)].name + L"“ gewählt (" + now + L")");
    else InvalidateRect(g.hwnd, nullptr, FALSE);
}

// Klang-Veredelung: drei Zeilen (Kompressor, Hoehen-Glanz, Stereo-Breite), je vier Stufen
int& FxValue(int row) {
    switch (row) {
    case 0: return g.cfg.comp;
    case 1: return g.cfg.air;
    default: return g.cfg.width;
    }
}

void LayoutFx() {
    for (auto& row : g.fxSeg) for (RECT& r : row) r = RECT{};
    if (g.fxCard.right <= g.fxCard.left) return;
    const int sx0 = g.fxCard.left + S(150), sx1 = g.fxCard.right - S(18), gap = S(4);
    const int segW = (sx1 - sx0 - 3 * gap) / 4;
    for (int r = 0; r < kFxRows; ++r) {
        const int y0 = g.fxCard.top + S(48) + r * S(40);
        for (int k = 0; k < 4; ++k) g.fxSeg[r][k] = { sx0 + k * (segW + gap), y0, sx0 + k * (segW + gap) + segW, y0 + S(34) };
    }
}

// Profil-Optionen: Binden, Klang, Teilen, AutoEq und Loeschen in einem Menue unter dem Knopf "Optionen"
bool SoundActive() { return g.cfg.balance != 0 || g.cfg.mono || g.cfg.delay != 0 || g.cfg.micMode != 0 || !g.cfg.irPath.empty(); }

void Activate(int id);

void OptionsMenu() {
    Hold hold;                                      // gilt auch fuer alle Fenster und Fragen, die von hier aufgehen
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Binden …");
    AppendMenuW(menu, MF_STRING | (SoundActive() ? MF_CHECKED : 0), 2, L"Klang …");
    AppendMenuW(menu, MF_STRING, 3, L"Teilen …");
    AppendMenuW(menu, MF_STRING, 8, L"Raum-Messung (Mikrofon): Lautsprecher und Raum ausgleichen …");
    AppendMenuW(menu, MF_STRING | (g.cfg.steps ? MF_CHECKED : 0), 11, L"Schritte-Modus (Spiele): Schritte lauter, Explosionen leiser");
    AppendMenuW(menu, MF_STRING, 12, L"Blindvergleich: Equalizer gegen Original …");
    AppendMenuW(menu, MF_STRING, 9, L"Hörtest: Kurve für dein Gehör …");
    if (eq::HasHearing(g.cfg)) AppendMenuW(menu, MF_STRING, 10, L"Hörtest-Kurve entfernen");
    AppendMenuW(menu, MF_STRING, 7, L"AutoEq-Suche: Kopfhörer-Modell …");
    AppendMenuW(menu, MF_STRING, 4, L"AutoEq-Datei laden …");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (g.cfg.subsonic ? MF_CHECKED : 0), 6, L"Tiefen-Schutzfilter (alles unter 30 Hz weg)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (g.profiles.size() <= 1 ? MF_GRAYED : 0), 5, L"Profil löschen …");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 13, L"Geräte auswählen (Equalizer APO) …");
    AppendMenuW(menu, MF_STRING | (g.autostartOn ? MF_CHECKED : 0), 14, L"Mit Windows starten");
    AppendMenuW(menu, MF_STRING | (g.cfg.keepRunning ? MF_CHECKED : 0), 15, L"Im Hintergrund weiterlaufen (Infobereich)");
    POINT pt{ g.btnOptions.right, g.btnOptions.bottom };
    ClientToScreen(g.hwnd, &pt);
    const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_TOPALIGN | TPM_RIGHTALIGN, pt.x, pt.y, 0, g.hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd == 1) BindMenu();
    else if (cmd == 2) SoundMenu();
    else if (cmd == 3) ShareMenu();
    else if (cmd == 4) ImportAutoEq();
    else if (cmd == 7) SearchAutoEq();
    else if (cmd == 8) MeasureRoom();
    else if (cmd == 9) HearingTestRun();
    else if (cmd == 11) { g.cfg.steps = !g.cfg.steps; Changed(); }
    else if (cmd == 12) BlindTestRun();
    else if (cmd == 10) { std::memset(g.cfg.hear, 0, sizeof(g.cfg.hear)); Changed(); SetStatus(L"Hörtest-Kurve entfernt", kGreen); }
    else if (cmd == 6) { g.cfg.subsonic = !g.cfg.subsonic; Changed(); }
    else if (cmd == 13) Activate(H_CONFIGURATOR);
    else if (cmd == 14) Activate(H_AUTOSTART);
    else if (cmd == 15) Activate(H_KEEP);
    else if (cmd == 5) {
        const std::wstring q = L"Profil „" + g.profiles[static_cast<size_t>(g.active)].name + L"“ wirklich löschen?";
        if (MessageBoxW(g.hwnd, q.c_str(), L"Profil löschen", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) { g.delArmed = true; DeleteProfile(); Layout(); }
    }
}

// ---------- Layout ----------
int TrackTop() { return g.panel.top + S(42); }
int TrackBottom() { return g.panel.bottom - S(106); }

// ---------- Programme (Lautstaerke je Programm) ----------
void LayoutMixerRows() {
    for (int i = 0; i < kMixRows; ++i) g.mixName[i] = g.mixSlider[i] = g.mixPct[i] = g.mixMute[i] = RECT{};
    if (g.mix.right <= g.mix.left) return;
    const int pitch = S(42), h = S(34);
    g.mixVisible = std::clamp((static_cast<int>(g.mix.bottom - g.mix.top) - S(58) - S(40)) / pitch, 1, kMixRows);
    const int n = std::min(static_cast<int>(g.mixEntries.size()), g.mixVisible);
    for (int i = 0; i < n; ++i) {
        const int y0 = g.mix.top + S(56) + i * pitch;
        const int l = g.mix.left + S(22), r = g.mix.right - S(22);
        g.mixMute[i] = { r - S(70), y0, r, y0 + h };
        g.mixPct[i] = { g.mixMute[i].left - S(56), y0, g.mixMute[i].left - S(8), y0 + h };
        g.mixName[i] = { l, y0, l + S(150), y0 + h };
        g.mixSlider[i] = { g.mixName[i].right + S(10), y0, g.mixPct[i].left - S(10), y0 + h };
    }
}

void RefreshMixer() {
    if (g.mix.right <= g.mix.left || g.mixDrag >= 0) return;
    std::vector<mixer::Entry> now = mixer::List();
    bool same = now.size() == g.mixEntries.size();
    for (size_t i = 0; same && i < now.size(); ++i)
        same = now[i].key == g.mixEntries[i].key && now[i].muted == g.mixEntries[i].muted && std::fabs(now[i].volume - g.mixEntries[i].volume) < 0.005f;
    if (same) return;
    g.mixEntries = std::move(now);
    LayoutMixerRows();
    InvalidateRect(g.hwnd, &g.mix, FALSE);
}

void SetMixVolume(int i, float v) {
    if (i < 0 || i >= static_cast<int>(g.mixEntries.size()) || i >= kMixRows) return;
    mixer::Entry& e = g.mixEntries[static_cast<size_t>(i)];
    e.volume = std::clamp(v, 0.f, 1.f);
    if (e.muted && e.volume > 0) { e.muted = false; mixer::SetMuted(e.key, false); }      // Regler anfassen hebt Stumm auf
    mixer::SetVolume(e.key, e.volume);
    InvalidateRect(g.hwnd, &g.mix, FALSE);
}

float MixFromX(int i, int x) {
    const RECT& r = g.mixSlider[i];
    return r.right > r.left ? std::clamp(static_cast<float>(x - r.left) / static_cast<float>(r.right - r.left), 0.f, 1.f) : 0.f;
}

bool ShowDeviceDiag() {
    return !g.installDir.empty() && (g.diag.state == eq::ApoState::NotInstalled || g.diag.state == eq::ApoState::EnhancementsOff) && g.diag.id != g.diagIgnored;
}
bool ShowExample() { return !g.installDir.empty() && g.apoExample && g.cfg.apoHint && !ShowDeviceDiag(); }      // dieselbe Leiste; das Geraet geht vor
bool ShowDiag() { return ShowDeviceDiag() || ShowExample(); }

void CheckExample() {
    const bool now = eq::ApoExampleActive(g.installDir);
    if (now == g.apoExample) return;
    g.apoExample = now;
    Layout();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void DisableExample() {                             // auf Knopfdruck: die zwei Beispiel-Zeilen in config.txt auf Kommentar setzen
    const eq::ApplyResult r = eq::RemoveApoExample(g.installDir);
    CheckExample();
    if (r == eq::ApplyResult::Applied) SetStatus(L"Beispiel-Einstellung ausgeschaltet – der Ton ist jetzt etwa 6 dB lauter", kGreen);
    else SetStatus(L"Die Datei config.txt von Equalizer APO konnte nicht geändert werden", kRed);
}

void RefreshDiag() {                                // Standard-Ausgabegeraet pruefen; bei einer Aenderung die Oberflaeche neu anordnen
    eq::DeviceDiag now = eq::DiagnoseDefaultDevice();
    wchar_t fake[8] = {};
    if (GetEnvironmentVariableW(L"DUNCANS_EQ_FAKEDIAG", fake, 8) > 0 && fake[0]) {       // nur zum Testen der Hinweisleiste: "none" oder "off"
        now.state = fake[0] == L'o' ? eq::ApoState::EnhancementsOff : eq::ApoState::NotInstalled;
        if (now.name.empty()) now.name = L"Testgerät";
        if (now.id.empty()) now.id = L"test";
    }
    if (now.id == g.diag.id && now.state == g.diag.state && now.name == g.diag.name) return;
    g.diag = now;
    Layout();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void Layout() {
    RECT cr; GetClientRect(g.hwnd, &cr);
    const bool wide = cr.right >= S(900);
    const int R = wide ? S(640) : static_cast<int>(cr.right);          // rechter Rand der linken Spalte
    const int m = S(28);
    g.footer = { m, cr.bottom - S(34), cr.right - m, cr.bottom - S(8) };
    const int heroH = g.page == 1 ? 0 : S(96);
    g.hero = { m, S(84), R - m, S(84) + heroH };
    g.heroToggle = heroH ? RECT{ g.hero.right - S(18) - S(64), g.hero.top + (S(96) - S(34)) / 2, g.hero.right - S(18), g.hero.top + (S(96) - S(34)) / 2 + S(34) } : RECT{};
    int y = g.hero.bottom + S(14);
    g.adminBar = g.adminBtn = RECT{};
    g.diagBar = g.diagBtn = g.diagIgnoreBtn = RECT{};
    g.tabRect[0] = g.tabRect[1] = g.stageAB = g.stageCard = g.stageOn = g.stageTest = g.stageHead = g.stageSurr = g.sliderCard = g.stagePrev = RECT{};
    g.cardCross = g.fxCard = g.autoCard = RECT{};
    for (RECT& r : g.roomChip) r = RECT{};
    for (RECT& r : g.sliderRect) r = RECT{};
    HDC dc = GetDC(g.hwnd);
    if (g.installDir.empty()) {
        g.setup = { m, y, R - m, y + S(292) };
        const int bh = S(40);
        const int dlW = std::max(S(220), TextWidth(dc, g.fBold, L"Equalizer APO herunterladen") + S(40));
        const int rcW = std::max(S(140), TextWidth(dc, g.fBold, L"Erneut prüfen") + S(40));
        g.dlBtn = { g.setup.left + S(22), g.setup.bottom - S(22) - bh, g.setup.left + S(22) + dlW, g.setup.bottom - S(22) };
        g.recheckBtn = { g.dlBtn.right + S(12), g.dlBtn.top, g.dlBtn.right + S(12) + rcW, g.dlBtn.bottom };
        ReleaseDC(g.hwnd, dc);
        return;
    }
    g.setup = g.dlBtn = g.recheckBtn = RECT{};
    if (g.needAdmin) {
        g.adminBar = { m, y, R - m, y + S(54) };
        const int w = std::max(S(250), TextWidth(dc, g.fBold, L"Mit Administratorrechten übernehmen") + S(36));
        g.adminBtn = { g.adminBar.right - S(10) - w, g.adminBar.top + S(7), g.adminBar.right - S(10), g.adminBar.bottom - S(7) };
        y = g.adminBar.bottom + S(14);
    }
    // Voreinstellungen als Reihe von Schaltflaechen
    int x = m;
    const int ph = S(36);
    for (int i = 0; i < eq::PresetCount() && i < 8; ++i) {
        const int w = TextWidth(dc, g.fBold, eq::PresetAt(i).name) + S(34);
        g.presetRect[i] = { x, y, x + w, y + ph };
        x += w + S(8);
    }
    g.btnAB = { R - m - S(104), y, R - m, y + ph };
    y += ph + S(14);
    g.panel = { m, y, R - m, y + S(292) };
    const int inner = (g.panel.right - g.panel.left) - 2 * S(14);
    for (int slot = 0; slot <= eq::kBands; ++slot) {              // Spalte 0 = Preamp, danach die zehn Baender
        const int x0 = g.panel.left + S(14) + inner * slot / (eq::kBands + 1), x1 = g.panel.left + S(14) + inner * (slot + 1) / (eq::kBands + 1);
        g.band[slot == 0 ? eq::kBands : slot - 1] = { x0, g.panel.top + S(8), x1, g.panel.bottom - S(8) };
    }
    g.btnReset = { g.panel.right - S(14) - S(150), g.panel.bottom - S(40), g.panel.right - S(14), g.panel.bottom - S(10) };
    y = g.panel.bottom + S(14);
    const int third = (R - 2 * m - 2 * S(12)) / 3;
    g.cardBass = { m, y, m + third, y + S(96) };                    // drei Schnell-Schalter in einer Reihe
    g.cardVoice = { m + third + S(12), y, m + 2 * third + S(12), y + S(96) };
    g.cardNight = { m + 2 * third + 2 * S(12), y, R - m, y + S(96) };
    y = g.cardBass.bottom + S(14);
    if (!wide) { g.fxCard = { m, y, R - m, y + S(214) }; y = g.fxCard.bottom + S(14); }   // schmales Fenster: die Veredelungen unter den Schaltern (sonst in der rechten Spalte)   // schmales Fenster: Kompressor unter den Schaltern (sonst in der rechten Spalte)

    // Profile: Titelzeile, Reihe mit Profil-Schaltflaechen, Reihe mit drei Knoepfen
    g.profCard = { m, y, R - m, y + S(86) };
    const int ix = g.profCard.left + S(18), ir = g.profCard.right - S(18);
    const int n = static_cast<int>(g.profiles.size());
    const bool canNew = n < eq::kMaxProfiles;
    const int row1 = g.profCard.top + S(40), h1 = S(34);
    const int optW = TextWidth(dc, g.fBold, L"Optionen ▾") + S(30);
    g.btnOptions = { ir - optW, row1, ir, row1 + h1 };
    g.btnBind = g.btnImport = g.btnShare = g.btnOptions;             // die Untermenues klappen unter "Optionen" auf
    g.btnDel = g.btnAutoEq = RECT{};
    const int avail = (ir - ix) - optW - S(8) - (canNew ? S(78) + S(8) : 0) - (n - 1) * S(8);
    std::vector<int> w(static_cast<size_t>(n));
    int sum = 0;
    for (int i = 0; i < n; ++i) { w[static_cast<size_t>(i)] = TextWidth(dc, g.fBold, g.profiles[static_cast<size_t>(i)].name) + S(30); sum += w[static_cast<size_t>(i)]; }
    for (int i = 0; i < n; ++i) {
        int wi = sum > avail ? std::max(S(56), w[static_cast<size_t>(i)] * avail / std::max(1, sum)) : w[static_cast<size_t>(i)];
        w[static_cast<size_t>(i)] = wi;
    }
    int px = ix;
    for (int i = 0; i < n && i < eq::kMaxProfiles; ++i) {
        g.profChip[i] = { px, row1, px + w[static_cast<size_t>(i)], row1 + h1 };
        px += w[static_cast<size_t>(i)] + S(8);
    }
    for (int i = n; i < eq::kMaxProfiles; ++i) g.profChip[i] = RECT{};
    g.profNew = canNew ? RECT{ px, row1, px + S(78), row1 + h1 } : RECT{};
    g.nameRect = { ix, row1, ir, row1 + h1 };
    y = g.profCard.bottom + S(14);
    // Geraeteauswahl, Autostart und Hintergrund liegen im Menue "Optionen" (keine Fussleiste mehr)
    g.confBtn = g.btnAuto = g.btnKeep = RECT{};
    const int leftBottom = y - S(14);   // Unterkante der linken Spalte
    ReleaseDC(g.hwnd, dc);
    if (wide && !g.installDir.empty() && g.profCard.bottom > 0) {   // rechte Spalte: Auto-Lautstaerke, Kompressor und Programme, bis zur Unterkante der linken Spalte
        const int x0 = R + S(2), x1 = cr.right - m;
        g.autoCard = { x0, g.hero.top, x1, g.hero.top + S(72) };
        g.fxCard = { x0, g.autoCard.bottom + S(12), x1, g.autoCard.bottom + S(12) + S(214) };
        g.mix = { x0, g.fxCard.bottom + S(14), x1, leftBottom };
    } else g.mix = RECT{};
    {   // Reiter "Equalizer" | "Raumklang" oben rechts neben dem Titel und die Seite "Raumklang"
        HDC tdc = GetDC(g.hwnd);
        const int w1 = TextWidth(tdc, g.fBold, L"Equalizer") + S(34), w2 = TextWidth(tdc, g.fBold, L"Raumklang") + S(34);
        ReleaseDC(g.hwnd, tdc);
        g.tabRect[1] = { cr.right - m - w2, S(26), cr.right - m, S(26) + S(34) };
        g.tabRect[0] = { g.tabRect[1].left - S(8) - w1, S(26), g.tabRect[1].left - S(8), S(26) + S(34) };
        if (g.page == 1) {
            const int ys = g.needAdmin ? g.adminBar.bottom + S(14) : g.hero.top;
            g.stageCard = { m, ys, R - m, ys + S(174) };
            g.stageOn = { g.stageCard.right - S(18) - S(64), g.stageCard.top + S(14), g.stageCard.right - S(18), g.stageCard.top + S(14) + S(34) };
            HDC cdc = GetDC(g.hwnd);
            g.stageTest = { g.stageOn.left - S(12) - TextWidth(cdc, g.fBold, L"Hörprobe") - S(30), g.stageOn.top, g.stageOn.left - S(12), g.stageOn.bottom };
            {
                const int hw = std::max(TextWidth(cdc, g.fBold, L"Kopfmodell: an"), TextWidth(cdc, g.fBold, L"Kopfmodell: aus")) + S(22);
                g.stageHead = { g.stageTest.left - S(10) - hw, g.stageOn.top, g.stageTest.left - S(10), g.stageOn.bottom };
                const int sw = std::max(TextWidth(cdc, g.fBold, L"Surround: an"), TextWidth(cdc, g.fBold, L"Surround: aus")) + S(22);
                g.stageSurr = { g.stageHead.left - S(10) - sw, g.stageOn.top, g.stageHead.left - S(10), g.stageOn.bottom };
            }
            int cx = g.stageCard.left + S(18), row = 0;
            for (int i = 0; i < eq::kRoomCount; ++i) {
                const int w = TextWidth(cdc, g.fBold, eq::RoomName(i)) + S(30);
                if (cx + w > g.stageCard.right - S(18)) { cx = g.stageCard.left + S(18); row = 1; }     // zweite Zeile, wenn eine nicht reicht
                const int y = g.stageCard.top + S(66) + row * S(44);
                g.roomChip[i] = { cx, y, cx + w, y + S(36) };
                cx += w + S(8);
            }
            if (row > 0) g.stageCard.bottom += S(44);
            ReleaseDC(g.hwnd, cdc);
            g.sliderCard = { m, g.stageCard.bottom + S(14), R - m, g.stageCard.bottom + S(14) + S(12) + kStageSliders * S(60) };
            for (int i = 0; i < kStageSliders; ++i) {
                const int top = g.sliderCard.top + S(10) + i * S(60);
                g.sliderRect[i] = { g.sliderCard.left + S(26), top + S(26), g.sliderCard.right - S(26), top + S(50) };
            }
            if (wide) {                                   // rechts: Buehnenansicht, darunter der einfache Crossfeed
                g.stagePrev = { R + S(2), g.hero.top, cr.right - m, g.sliderCard.bottom - S(86) };
                g.cardCross = { R + S(2), g.stagePrev.bottom + S(14), cr.right - m, g.sliderCard.bottom };
            } else {
                g.stagePrev = { m, g.sliderCard.bottom + S(14), R - m, g.sliderCard.bottom + S(14) + S(172) };
                g.cardCross = { m, g.stagePrev.bottom + S(14), R - m, g.stagePrev.bottom + S(14) + S(72) };
            }
        }
    }
    if (g.stagePrev.right > g.stagePrev.left) {   // "Ohne Raumklang (halten)" oben rechts in der Bühnenansicht
        HDC bdc = GetDC(g.hwnd);
        const int bw = TextWidth(bdc, g.fBold, L"Ohne Raumklang") + S(30);
        ReleaseDC(g.hwnd, bdc);
        g.stageAB = { g.stagePrev.right - S(14) - bw, g.stagePrev.top + S(10), g.stagePrev.right - S(14), g.stagePrev.top + S(10) + S(34) };
    }
    {   // Hinweis "Equalizer APO laeuft auf dem Standardgeraet nicht": in der Kopfzeile zwischen Titel und Reitern, damit nichts nach unten rutscht
        g.diagBar = g.diagBtn = g.diagIgnoreBtn = RECT{};
        if (ShowDiag()) {
            HDC hdc = GetDC(g.hwnd);
            const bool off = g.diag.state == eq::ApoState::EnhancementsOff;
            const int tx = S(28) + TextWidth(hdc, g.fTitle, kTitle) + S(28);
            const int bw = TextWidth(hdc, g.fBold, ShowExample() ? L"Ausschalten" : off ? L"Einstellungen" : L"Einrichten") + S(28), iw = TextWidth(hdc, g.fBold, L"Ignorieren") + S(28);
            ReleaseDC(g.hwnd, hdc);
            const int right = g.tabRect[0].left - S(16);
            if (right - tx >= S(440)) {
                g.diagBar = { tx, S(20), right, S(66) };
                g.diagIgnoreBtn = { right - S(8) - iw, g.diagBar.top + S(7), right - S(8), g.diagBar.bottom - S(7) };
                g.diagBtn = { g.diagIgnoreBtn.left - S(8) - bw, g.diagIgnoreBtn.top, g.diagIgnoreBtn.left - S(8), g.diagIgnoreBtn.bottom };
            }
        }
    }
    LayoutFx();
    LayoutMixerRows();
}

// ---------- Zeichnen ----------
void DrawToggle(HDC dc, RECT r, bool on, bool hot) {
    Gdiplus::Graphics gr(dc);
    gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const COLORREF track = on ? kEq : Blend(kCard, RGB(255, 255, 255), hot ? 22 : 14);
    Gdiplus::SolidBrush tb(Gdiplus::Color(255, GetRValue(track), GetGValue(track), GetBValue(track)));
    const float h = static_cast<float>(r.bottom - r.top);
    Gdiplus::GraphicsPath p;
    p.AddArc(static_cast<float>(r.left), static_cast<float>(r.top), h, h, 90, 180);
    p.AddArc(static_cast<float>(r.right) - h, static_cast<float>(r.top), h, h, 270, 180);
    p.CloseFigure();
    gr.FillPath(&tb, &p);
    const float k = h - 8.0f * g.dpi / 96.0f;
    const float kx = on ? r.right - k - 4.0f * g.dpi / 96.0f : r.left + 4.0f * g.dpi / 96.0f;
    Gdiplus::SolidBrush knob(on ? Gdiplus::Color(255, 18, 19, 22) : Gdiplus::Color(255, 235, 237, 242));
    gr.FillEllipse(&knob, kx, r.top + (h - k) / 2, k, k);
}

void DrawButton(HDC dc, const RECT& r, const std::wstring& text, bool primary, bool hot, bool pressed) {
    COLORREF fill = primary ? (pressed ? Blend(kEq, RGB(0, 0, 0), 25) : hot ? Blend(kEq, RGB(255, 255, 255), 14) : kEq)
                            : (pressed ? Blend(kCard, RGB(0, 0, 0), 18) : hot ? kCardHover : kCard);
    FillRound(dc, r, S(12), fill, primary ? fill : (hot ? kBorderHot : kBorder));
    DrawText2(dc, g.fBold, primary ? kOnEq : kText, r, text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

std::wstring GainText(int db) { return db > 0 ? L"+" + std::to_wstring(db) : std::to_wstring(db); }
std::wstring FreqText(int hz) { return hz >= 1000 ? std::to_wstring(hz / 1000) + L"k" : std::to_wstring(hz); }

int GainToY(int db) { return TrackTop() + (TrackBottom() - TrackTop()) * (eq::kMaxGain - db) / (2 * eq::kMaxGain); }
int YToGain(int y) {
    const double f = static_cast<double>(y - TrackTop()) / std::max(1, TrackBottom() - TrackTop());
    return eq::ClampGain(static_cast<int>(std::lround(eq::kMaxGain - f * 2 * eq::kMaxGain)));
}

// Kachel fuer die Schnell-Schalter: Titel, kurze Beschreibung, unten Schalter mit "an"/"aus" (nichts wird abgeschnitten)
void DrawTile(HDC dc, const RECT& card, const wchar_t* title, const wchar_t* desc, bool on, bool hot) {
    FillRound(dc, card, S(14), hot ? kCardHover : kCard, on ? Blend(kBorder, kEq, 55) : (hot ? kBorderHot : kBorder));
    const int pad = S(16);
    DrawText2(dc, g.fBold, kText, { card.left + pad, card.top + S(12), card.right - pad, card.top + S(34) }, title, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawText2(dc, g.fSmall, kTextDim, { card.left + pad, card.top + S(34), card.right - pad, card.top + S(54) }, desc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawText2(dc, g.fSmall, on ? kEq : kTextDim, { card.left + pad, card.bottom - S(40), card.left + pad + S(60), card.bottom - S(12) }, on ? L"an" : L"aus", DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawToggle(dc, { card.right - pad - S(52), card.bottom - S(40), card.right - pad, card.bottom - S(12) }, on, hot);
}

// Karte "Klang-Veredelung": je Zeile ein Effekt mit vier Stufen zum direkten Anklicken; unten die Erklaerung zur Zeile unter der Maus
void DrawFx(HDC dc) {
    static const wchar_t* const names[kFxRows] = { L"Kompressor", L"Höhen-Glanz", L"Stereo-Breite" };
    static const wchar_t* const levels[4] = { L"aus", L"leicht", L"normal", L"stark" };
    static const wchar_t* const widths[4] = { L"aus", L"breiter", L"sehr breit", L"enger" };
    static const wchar_t* const hints[kFxRows] = {
        L"Kompressor: gleicht laute und leise Stellen an, gut für Filme und die Nacht. Laute Stellen werden nie lauter als ohne.",
        L"Höhen-Glanz: frischt dumpfe Aufnahmen mit zarten Obertönen in den Höhen auf. Zu stark kann es zischen.",
        L"Stereo-Breite: macht das Stereobild breiter oder enger (bei Mono und im Raumklang ohne Wirkung)." };
    FillRound(dc, g.fxCard, S(16), kCard, kBorder);
    DrawText2(dc, g.fHead, kText, { g.fxCard.left + S(20), g.fxCard.top + S(12), g.fxCard.right - S(20), g.fxCard.top + S(38) }, L"Klang-Veredelung");
    const int hotRow = g.hover >= H_FX && g.hover < H_FX + kFxRows * 4 ? (g.hover - H_FX) / 4 : -1;
    for (int r = 0; r < kFxRows; ++r) {
        const int v = std::clamp(FxValue(r), 0, 3);
        DrawText2(dc, g.fBold, v > 0 ? kText : kTextDim, { g.fxCard.left + S(20), g.fxSeg[r][0].top, g.fxSeg[r][0].left - S(8), g.fxSeg[r][0].bottom }, names[r], DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        for (int k = 0; k < 4; ++k) {
            const bool act = k == v && v > 0, hot = g.hover == H_FX + r * 4 + k, sel = k == v;
            FillRound(dc, g.fxSeg[r][k], S(11), act ? kEq : (hot ? kCardHover : Blend(kCard, kBackground, 25)), act ? kEq : (hot ? kBorderHot : (sel ? Blend(kBorder, kEq, 40) : kBorder)));
            DrawText2(dc, g.fSmall, act ? kOnEq : (sel ? kText : kTextDim), g.fxSeg[r][k], r == kFxRows - 1 ? widths[k] : levels[k], DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
    const int ty = g.fxSeg[kFxRows - 1][0].bottom + S(8);
    DrawText2(dc, g.fSmall, hotRow >= 0 ? kText : kTextDim, { g.fxCard.left + S(20), ty, g.fxCard.right - S(20), g.fxCard.bottom - S(8) },
              hotRow >= 0 ? std::wstring(hints[hotRow]) : std::wstring(L"Klick auf eine Stufe wählt sie, Maus über eine Zeile zeigt eine Erklärung."), DT_LEFT | DT_TOP | DT_WORDBREAK);
}

void DrawSwitchCard(HDC dc, const RECT& card, const wchar_t* title, const wchar_t* desc, bool on, bool hot) {
    FillRound(dc, card, S(14), hot ? kCardHover : kCard, on ? Blend(kBorder, kEq, 55) : (hot ? kBorderHot : kBorder));
    const int pad = S(18);
    DrawText2(dc, g.fBold, kText, { card.left + pad, card.top + S(9), card.right - S(86), card.top + S(9) + S(24) }, title);
    DrawText2(dc, g.fSmall, kTextDim, { card.left + pad, card.top + S(9) + S(24), card.right - S(86), card.bottom - S(4) }, desc,
              card.bottom - card.top >= S(66) ? (DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS) : (DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS));   // hohe Karten brechen um
    DrawToggle(dc, { card.right - pad - S(52), card.top + (card.bottom - card.top - S(28)) / 2, card.right - pad, card.top + (card.bottom - card.top - S(28)) / 2 + S(28) }, on, hot);
}

void PaintStage(HDC dc);
void DrawTabs(HDC dc);
void Paint(HDC dc, const RECT& cr) {
    HBRUSH bg = CreateSolidBrush(kBackground);
    FillRect(dc, &cr, bg);
    DeleteObject(bg);

    DrawText2(dc, g.fTitle, kText, { S(28), S(18), cr.right - S(28), S(56) }, kTitle);
    if (!(g.diagBar.right > g.diagBar.left)) DrawText2(dc, g.fBody, kTextDim, { S(28), S(54), cr.right - S(28), S(78) }, L"Klang für den ganzen PC – Regler, Voreinstellungen, Bass und Stimmen");   // bei einem Hinweis in der Kopfzeile entfaellt der Untertitel

    if (g.diagBar.right > g.diagBar.left) {         // Hinweis in der Kopfzeile: Equalizer APO laeuft auf dem Standardgeraet nicht
        const bool off = g.diag.state == eq::ApoState::EnhancementsOff, example = ShowExample();
        FillRound(dc, g.diagBar, S(14), Blend(kCard, kOrange, 10), Blend(kBorder, kOrange, 70));
        const std::wstring msg = example ? std::wstring(L"Equalizer APO macht den Ton etwa 6 dB leiser: Seine Beispiel-Einstellung ist noch an.") : off ? L"Windows-Audioverbesserungen sind für „" + g.diag.name + L"“ aus: Du hörst keinen Unterschied."
                                     : L"Equalizer APO läuft auf „" + g.diag.name + L"“ nicht: Du hörst keinen Unterschied.";
        DrawText2(dc, g.fSmall, kText, { g.diagBar.left + S(14), g.diagBar.top + S(3), g.diagBtn.left - S(10), g.diagBar.bottom - S(3) }, msg, DT_LEFT | DT_VCENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
        DrawButton(dc, g.diagBtn, example ? L"Ausschalten" : off ? L"Einstellungen" : L"Einrichten", true, g.hover == H_DIAG, g.press == H_DIAG && g.hover == H_DIAG);
        DrawButton(dc, g.diagIgnoreBtn, L"Ignorieren", false, g.hover == H_DIAGIGNORE, g.press == H_DIAGIGNORE && g.hover == H_DIAGIGNORE);
    }

    // Hero-Karte mit grossem Schalter
    const bool on = g.cfg.enabled;
    const bool heroHot = g.hover == H_HERO;
    if (g.page == 0 || g.installDir.empty()) {
    FillRound(dc, g.hero, S(16), heroHot ? kCardHover : kCard, on ? Blend(kBorder, kEq, 70) : (heroHot ? kBorderHot : kBorder));
    DrawText2(dc, g.fHead, kText, { g.hero.left + S(22), g.hero.top + S(18), g.heroToggle.left - S(30), g.hero.top + S(46) },
              on ? L"Equalizer ist an" : L"Equalizer ist aus");
    const wchar_t* sub = g.installDir.empty() ? L"Equalizer APO fehlt noch – siehe unten."
                       : on ? L"Der Klang wird für alle Programme angepasst."
                            : L"Stelle die Regler ein und schalte den Equalizer dann an.";
    DrawText2(dc, g.fSmall, kTextDim, { g.hero.left + S(22), g.hero.top + S(48), g.heroToggle.left - S(30), g.hero.bottom - S(10) }, sub, DT_LEFT | DT_TOP | DT_WORDBREAK);
    DrawToggle(dc, g.heroToggle, on, heroHot);
    }

    if (g.installDir.empty()) {
        FillRound(dc, g.setup, S(16), kCard, kBorder);
        DrawText2(dc, g.fHead, kText, { g.setup.left + S(22), g.setup.top + S(18), g.setup.right - S(22), g.setup.top + S(46) }, L"Einmalig: Equalizer APO installieren");
        DrawText2(dc, g.fBody, kTextDim, { g.setup.left + S(22), g.setup.top + S(54), g.setup.right - S(22), g.dlBtn.top - S(8) },
                  L"Der Equalizer greift direkt in den Windows-Ton ein. Dafür nutzt dieses Programm das kostenlose Equalizer APO.\n\n"
                  L"1.  Herunterladen und installieren; im Installer die Lautsprecher oder Kopfhörer anhaken, die du benutzt.\n"
                  L"2.  Windows neu starten.\n"
                  L"3.  Hier auf „Erneut prüfen“ klicken.",
                  DT_LEFT | DT_TOP | DT_WORDBREAK);
        DrawButton(dc, g.dlBtn, L"Equalizer APO herunterladen", true, g.hover == H_DOWNLOAD, g.press == H_DOWNLOAD && g.hover == H_DOWNLOAD);
        DrawButton(dc, g.recheckBtn, L"Erneut prüfen", false, g.hover == H_RECHECK, g.press == H_RECHECK && g.hover == H_RECHECK);
    } else {
        if (g.needAdmin) {
            FillRound(dc, g.adminBar, S(14), Blend(kCard, kOrange, 10), Blend(kBorder, kOrange, 70));
            DrawText2(dc, g.fSmall, kText, { g.adminBar.left + S(16), g.adminBar.top, g.adminBtn.left - S(10), g.adminBar.bottom },
                      L"Windows schützt den Ordner von Equalizer APO. Einmal mit Administratorrechten übernehmen:", DT_LEFT | DT_VCENTER | DT_WORDBREAK);
            DrawButton(dc, g.adminBtn, L"Mit Administratorrechten übernehmen", true, g.hover == H_ADMIN, g.press == H_ADMIN && g.hover == H_ADMIN);
        }
        if (g.page == 1) PaintStage(dc);
        else {
        const int match = eq::MatchPreset(g.cfg);
        for (int i = 0; i < eq::PresetCount() && i < 8; ++i) {
            const bool active = i == match, hot = g.hover == H_PRESET + i;
            FillRound(dc, g.presetRect[i], S(12), active ? kEq : (hot ? kCardHover : kCard), active ? kEq : (hot ? kBorderHot : kBorder));
            DrawText2(dc, g.fBold, active ? kOnEq : kText, g.presetRect[i], eq::PresetAt(i).name, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        if (g.autoCard.right > g.autoCard.left) {   // Auto-Lautstaerke: Schalter mit Beschreibung und Live-Anzeige
            std::wstring desc;
            if (!g.cfg.autoGain) desc = L"Gleicht aus, wenn der Equalizer leiser macht (Beta)";
            else if (!g.cfg.enabled) desc = L"An – wartet auf den Equalizer";
            else if (g.autoExtra > 0) desc = L"Passt sich dem Lied an: +" + std::to_wstring(g.autoExtra) + L" dB lauter, gesamt " + std::to_wstring(eq::TotalPreampDb(Effective())) + L" dB";
            else desc = L"An – misst die Musik, noch keine Anhebung";
            DrawSwitchCard(dc, g.autoCard, L"Auto-Lautstärke", desc.c_str(), g.cfg.autoGain, g.hover == H_AUTOGAIN);
        }

        if (g.mix.right > g.mix.left) {   // Programme: Lautstaerke je Programm (Windows-Lautstaerkemixer)
            FillRound(dc, g.mix, S(16), kCard, kBorder);
            DrawText2(dc, g.fHead, kText, { g.mix.left + S(22), g.mix.top + S(14), g.mix.left + S(240), g.mix.top + S(40) }, L"Programme");
            const int total = static_cast<int>(g.mixEntries.size());
            if (total == 0) {
                DrawText2(dc, g.fSmall, kTextDim, { g.mix.left + S(20), g.mix.top + S(56), g.mix.right - S(20), g.mix.bottom - S(44) },
                          L"Gerade gibt kein Programm Ton aus.\nSobald eines spielt, erscheint es hier mit eigenem Regler.", DT_CENTER | DT_VCENTER | DT_WORDBREAK);
            }
            Gdiplus::Graphics gr(dc);
            gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            for (int i = 0; i < std::min(total, g.mixVisible); ++i) {
                const mixer::Entry& e = g.mixEntries[static_cast<size_t>(i)];
                const bool hotS = g.hover == H_MIXSLIDER + i || g.mixDrag == i, hotM = g.hover == H_MIXMUTE + i;
                const COLORREF ac = e.muted ? Blend(kEq, kCard, 40) : kEq;
                DrawText2(dc, g.fSmall, e.muted ? kTextDim : kText, g.mixName[i], e.name, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                const RECT& sl = g.mixSlider[i];
                const int cy = (sl.top + sl.bottom) / 2, th = S(4);
                RECT track{ sl.left, cy - th / 2, sl.right, cy + th / 2 + (th & 1) };
                FillRound(dc, track, th / 2, Blend(kCard, kBackground, 55), Blend(kCard, kBackground, 55));
                const int hx = sl.left + static_cast<int>(std::lround(e.volume * (sl.right - sl.left)));
                if (hx > sl.left) { RECT fill{ sl.left, track.top, hx, track.bottom }; FillRound(dc, fill, th / 2, ac, ac); }
                const float rad = static_cast<float>(S(hotS ? 8 : 7));
                const COLORREF hc = hotS ? Blend(ac, RGB(255, 255, 255), 25) : ac;
                Gdiplus::SolidBrush hb(Gdiplus::Color(255, GetRValue(hc), GetGValue(hc), GetBValue(hc)));
                gr.FillEllipse(&hb, hx - rad, static_cast<float>(cy) - rad, rad * 2, rad * 2);
                DrawText2(dc, g.fSmall, e.muted ? kTextDim : kText, g.mixPct[i], std::to_wstring(static_cast<int>(std::lround(e.volume * 100))) + L" %", DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
                const RECT& mb = g.mixMute[i];
                FillRound(dc, mb, S(10), e.muted ? Blend(kCard, kOrange, 22) : (hotM ? kCardHover : Blend(kCard, kBackground, 25)), e.muted ? Blend(kBorder, kOrange, 70) : (hotM ? kBorderHot : kBorder));
                DrawText2(dc, g.fSmall, e.muted ? kOrange : kText, mb, L"Stumm", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            if (total > g.mixVisible)
                DrawText2(dc, g.fSmall, kTextDim, { g.mix.right - S(160), g.mix.top + S(14), g.mix.right - S(20), g.mix.top + S(36) }, L"+ " + std::to_wstring(total - g.mixVisible) + L" weitere", DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            DrawText2(dc, g.fSmall, kTextDim, { g.mix.left + S(20), g.mix.bottom - S(30), g.mix.right - S(20), g.mix.bottom - S(8) },
                      L"Über 100 % geht nicht – stelle die anderen leiser.", DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }

        {   // A/B-Vergleich: Knopf gedrueckt halten = Original hoeren (ungefaehr gleich laut)
            const bool hot = g.hover == H_AB, act = g.abBypass;
            FillRound(dc, g.btnAB, S(12), act ? Blend(kCard, kOrange, 25) : (hot ? kCardHover : kCard), act ? kOrange : (hot ? kBorderHot : kBorder));
            DrawText2(dc, g.fBold, act ? kOrange : (on ? kText : kTextDim), g.btnAB, act ? L"Original" : L"A/B halten", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        // Regler
        FillRound(dc, g.panel, S(16), kCard, kBorder);
        const int tw = S(4);
        {   // dezente Trennlinie zwischen Preamp und den Frequenzbaendern
            RECT sep{ g.band[eq::kBands].right - 1, TrackTop(), g.band[eq::kBands].right, TrackBottom() + S(48) };
            FillRound(dc, sep, 1, Blend(kCard, RGB(255, 255, 255), 10), Blend(kCard, RGB(255, 255, 255), 10));
        }
        for (int slot = 0; slot <= eq::kBands; ++slot) {
            const int b = slot == 0 ? eq::kBands : slot - 1;           // kBands = Preamp
            const bool pre = b == eq::kBands;
            const RECT& c = g.band[b];
            const int cx = (c.left + c.right) / 2;
            const int gain = pre ? g.cfg.preamp : g.cfg.gains[b];
            const bool hot = g.hover == H_BAND + b || g.drag == b;
            const COLORREF accent = on ? (pre ? kOrange : kEq) : Blend(pre ? kOrange : kEq, kCard, 62);
            DrawText2(dc, g.fSmall, gain ? kText : kTextDim, { c.left, g.panel.top + S(12), c.right, g.panel.top + S(34) }, GainText(gain), DT_CENTER | DT_SINGLELINE);
            RECT track{ cx - tw / 2, TrackTop(), cx + tw / 2 + (tw & 1), TrackBottom() };
            FillRound(dc, track, tw / 2, Blend(kCard, kBackground, 55), Blend(kCard, kBackground, 55));
            const int zeroY = GainToY(0), hy = GainToY(gain);
            if (gain != 0) {
                RECT fill{ cx - tw / 2, std::min(zeroY, hy), cx + tw / 2 + (tw & 1), std::max(zeroY, hy) };
                FillRound(dc, fill, tw / 2, accent, accent);
            }
            RECT zero{ cx - S(9), zeroY - 1, cx + S(9), zeroY + 1 };
            FillRound(dc, zero, 1, Blend(kCard, RGB(255, 255, 255), 25), Blend(kCard, RGB(255, 255, 255), 25));
            Gdiplus::Graphics gr(dc);
            gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            const float rad = static_cast<float>(S(hot ? 10 : 9));
            const COLORREF hc = hot ? Blend(accent, RGB(255, 255, 255), 25) : accent;
            Gdiplus::SolidBrush hb(Gdiplus::Color(255, GetRValue(hc), GetGValue(hc), GetBValue(hc)));
            gr.FillEllipse(&hb, cx - rad, hy - rad, rad * 2, rad * 2);
            DrawText2(dc, g.fSmall, hot ? kText : kTextDim, { c.left, TrackBottom() + S(12), c.right, TrackBottom() + S(32) }, pre ? std::wstring(L"Preamp") : FreqText(eq::kFreqs[b]), DT_CENTER | DT_SINGLELINE);
            DrawText2(dc, g.fSmall, (pre && g.autoExtra > 0) ? kEq : (hot ? (pre ? kOrange : kEq) : Blend(kTextDim, kCard, 25)), { c.left - S(4), TrackBottom() + S(32), c.right + S(4), TrackBottom() + S(52) },
                      pre ? L"auto " + std::to_wstring(eq::PreampDb(g.cfg)) + (g.autoExtra > 0 ? L"+" + std::to_wstring(g.autoExtra) : std::wstring()) : std::wstring(eq::BandName(b)), DT_CENTER | DT_SINGLELINE);
        }

        {   // Frequenzkurve: Gesamtwirkung von Reglern, Bass, Sprache und Filtern (ohne Vorverstaerkung) ueber den Reglerspalten
            const RECT& first = g.band[0];
            const RECT& last = g.band[eq::kBands - 1];
            const float cx0 = (first.left + first.right) / 2.f, cx9 = (last.left + last.right) / 2.f, colW = (cx9 - cx0) / (eq::kBands - 1);
            const float top = static_cast<float>(TrackTop()), bottom = static_cast<float>(TrackBottom());
            const std::vector<double> fr = eq::LogFreqs(140, 22.0, 22000.0);
            const std::vector<double> db = eq::ResponseDb(g.cfg, fr);
            std::vector<Gdiplus::PointF> pts;
            for (size_t i = 0; i < fr.size(); ++i) {
                const float pos = static_cast<float>(std::log2(fr[i] / 31.25));            // Baender liegen je eine Oktave auseinander
                const float d = static_cast<float>(std::clamp(db[i], -static_cast<double>(eq::kMaxGain), static_cast<double>(eq::kMaxGain)));
                pts.push_back({ cx0 + pos * colW, top + (bottom - top) * (eq::kMaxGain - d) / (2.f * eq::kMaxGain) });
            }
            Gdiplus::Graphics gr(dc);
            gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            const COLORREF lc = on ? kEq : Blend(kEq, kCard, 55);
            Gdiplus::Pen glow(Gdiplus::Color(on ? 55 : 30, GetRValue(lc), GetGValue(lc), GetBValue(lc)), static_cast<float>(S(7)));
            Gdiplus::Pen line(Gdiplus::Color(on ? 230 : 140, GetRValue(lc), GetGValue(lc), GetBValue(lc)), static_cast<float>(S(2)));
            glow.SetLineJoin(Gdiplus::LineJoinRound);
            line.SetLineJoin(Gdiplus::LineJoinRound);
            gr.DrawLines(&glow, pts.data(), static_cast<INT>(pts.size()));
            gr.DrawLines(&line, pts.data(), static_cast<INT>(pts.size()));
        }

        {
            const int shown = g.drag >= 0 ? g.drag : (g.hover >= H_BAND && g.hover <= H_BAND + eq::kBands ? g.hover - H_BAND : -1);
            const std::wstring preHint = L"Preamp: Gesamtlautstärke des Equalizers. Senke sie, wenn es verzerrt. Automatisch abgesenkt wird um " +
                                         std::to_wstring(-eq::PreampDb(g.cfg)) + L" dB, damit nichts übersteuert; dein Wert kommt dazu." +
                                         (g.autoExtra > 0 ? L" Die Auto-Lautstärke hebt gerade um " + std::to_wstring(g.autoExtra) + L" dB an." : std::wstring()) + L" Gesamt: " + std::to_wstring(eq::TotalPreampDb(Effective())) + L" dB.";
            RECT line{ g.panel.left + S(14), g.panel.bottom - S(48), g.panel.right - S(14), g.panel.bottom - S(47) };
            FillRound(dc, line, 1, Blend(kCard, RGB(255, 255, 255), 12), Blend(kCard, RGB(255, 255, 255), 12));
            DrawText2(dc, g.fSmall, shown >= 0 ? kText : kTextDim, { g.panel.left + S(18), g.panel.bottom - S(44), g.btnReset.left - S(12), g.panel.bottom - S(4) },
                      shown == eq::kBands ? preHint : shown >= 0 ? std::wstring(eq::BandHint(shown)) : std::wstring(L"Maus über einen Regler: Erklärung. Doppelklick setzt ihn auf 0. Die Linie zeigt die Gesamtkurve."),
                      DT_LEFT | DT_VCENTER | DT_WORDBREAK);
            const bool rh = g.hover == H_RESET;
            FillRound(dc, g.btnReset, S(12), rh ? kCardHover : Blend(kCard, kBackground, 25), rh ? kBorderHot : kBorder);
            DrawText2(dc, g.fBold, kText, g.btnReset, L"Alle auf 0", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        DrawTile(dc, g.cardBass, L"Bass verstärken", L"Mehr Druck im Bass", g.cfg.bass, g.hover == H_BASS);
        DrawTile(dc, g.cardVoice, L"Sprache klarer", L"Stimmen deutlicher", g.cfg.voice, g.hover == H_VOICE);
        DrawTile(dc, g.cardNight, L"Nachtmodus", L"Leiser für Nachbarn", g.cfg.night, g.hover == H_NIGHT);
        if (g.fxCard.right > g.fxCard.left) DrawFx(dc);

        // Profile
        FillRound(dc, g.profCard, S(16), kCard, kBorder);
        {
            const eq::Profile& ap = g.profiles[static_cast<size_t>(g.active)];
            std::wstring info;
            if (g.nameEdit) info = L"Name für das neue Profil eingeben – Enter speichert, Esc bricht ab";
            else {
                info = ap.device.empty() ? (g.lastDevice.empty() ? L"kein Gerät festgelegt" : L"kein Gerät festgelegt (aktuell: " + g.lastDevice + L")")
                                         : L"wird automatisch gewählt für: " + ap.device;
                if (!g.cfg.extra.empty()) info += L"  ·  Korrektur: " + std::to_wstring(g.cfg.extra.size()) + L" Zeilen";
                if (!ap.apps.empty()) {
                    info += L"  ·  Programme: ";
                    for (size_t i = 0; i < ap.apps.size(); ++i) info += (i ? L", " : L"") + AppDisplay(ap.apps[i]);
                }
            }
            DrawText2(dc, g.fBold, kText, { g.profCard.left + S(18), g.profCard.top + S(9), g.profCard.left + S(86), g.profCard.top + S(31) }, L"Profile");
            DrawText2(dc, g.fSmall, kTextDim, { g.profCard.left + S(84), g.profCard.top + S(10), g.profCard.right - S(18), g.profCard.top + S(32) }, info,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        if (g.nameEdit) {
            FillRound(dc, g.nameRect, S(12), Blend(kCard, kBackground, 40), kEq);
        } else {
            for (size_t i = 0; i < g.profiles.size() && i < static_cast<size_t>(eq::kMaxProfiles); ++i) {
                const bool act = static_cast<int>(i) == g.active, hot = g.hover == H_PROFILE + static_cast<int>(i);
                FillRound(dc, g.profChip[i], S(12), act ? kEq : (hot ? kCardHover : Blend(kCard, kBackground, 25)), act ? kEq : (hot ? kBorderHot : kBorder));
                DrawText2(dc, g.fBold, act ? kOnEq : kText, g.profChip[i], g.profiles[i].name, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            }
            if (g.profNew.right > g.profNew.left) {
                const bool hot = g.hover == H_PROFNEW;
                FillRound(dc, g.profNew, S(12), hot ? kCardHover : Blend(kCard, kBackground, 25), hot ? kBorderHot : kBorder);
                DrawText2(dc, g.fBold, kEq, g.profNew, L"+ Neu", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }
        {   // "Optionen": Binden, Klang, Teilen, AutoEq, Loeschen; mit Akzentrahmen, solange Balance, Mono oder eine Impulsantwort wirkt
            const bool hot = g.hover == H_OPTIONS, active = SoundActive();
            FillRound(dc, g.btnOptions, S(12), active ? Blend(kCard, kEq, 22) : (hot ? kCardHover : Blend(kCard, kBackground, 25)), active ? kEq : (hot ? kBorderHot : kBorder));
            DrawText2(dc, g.fBold, kText, g.btnOptions, L"Optionen ▾", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        }
        DrawTabs(dc);
    }

    const std::wstring base = L"© 2026 Duncan · v" APP_VERSION;
    DrawText2(dc, g.fSmall, kTextDim, { g.footer.left, g.footer.top, g.footer.left + S(200), g.footer.bottom }, base, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawText2(dc, g.fSmall, g.statusColor, { g.footer.left + S(210), g.footer.top, g.footer.right, g.footer.bottom }, g.status, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

// ---------- Raumklang ----------
void DrawTabs(HDC dc) {
    const wchar_t* names[2] = { L"Equalizer", L"Raumklang" };
    for (int i = 0; i < 2; ++i) {
        const bool act = g.page == i, hot = g.hover == H_TAB + i;
        FillRound(dc, g.tabRect[i], S(17), act ? kEq : (hot ? kCardHover : kCard), act ? kEq : (hot ? kBorderHot : kBorder));
        DrawText2(dc, g.fBold, act ? kOnEq : kText, g.tabRect[i], names[i], DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

// Kleine Bühnenansicht: Kopfhörer in der Mitte, Klangbögen je nach Breite und Raumtiefe, Linien für das Crossfeed
void DrawStageView(HDC dc, const RECT& r, const eq::StageSettings& st, bool live) {
    FillRound(dc, r, S(16), kCard, kBorder);
    DrawText2(dc, g.fHead, kText, { r.left + S(20), r.top + S(12), r.right - S(20), r.top + S(38) }, L"So wirkt die Bühne");
    Gdiplus::Graphics gr(dc);
    gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const float cx = (r.left + r.right) / 2.0f, cy = r.top + (r.bottom - r.top) * 0.62f;
    const float halfW = (r.right - r.left) / 2.0f - S(26), halfH = (cy - r.top) - S(46);
    const float wf = static_cast<float>(st.width) / eq::kStageWidthMax;                  // 0,31 ... 1
    const float df = static_cast<float>(st.depth) / 100.0f;
    const int a = live ? 255 : 90;
    auto col = [&](int alpha) { return Gdiplus::Color(static_cast<BYTE>(alpha * a / 255), GetRValue(kEq), GetGValue(kEq), GetBValue(kEq)); };
    // Klangbögen: je tiefer der Raum, desto mehr und höhere Bögen; je breiter die Bühne, desto weiter außen
    const int rings = 2 + static_cast<int>(std::lround(df * 2));
    for (int k = 0; k < rings; ++k) {
        const float f = (k + 1.0f) / rings;
        const float rx = halfW * wf * (0.45f + 0.55f * f), ry = halfH * (0.35f + 0.65f * f * (0.35f + 0.65f * df));
        Gdiplus::Pen pen(col(static_cast<int>(220 - 120 * f)), 2.0f * g.dpi / 96.0f);
        gr.DrawArc(&pen, cx - rx, cy - ry, 2 * rx, 2 * ry, 180.0f, 180.0f);
    }
    // Kopf und Kopfhörer
    const float hr = static_cast<float>(S(22));
    Gdiplus::SolidBrush head(Gdiplus::Color(static_cast<BYTE>(a), 64, 68, 92));
    gr.FillEllipse(&head, cx - hr, cy - hr, 2 * hr, 2 * hr);
    Gdiplus::Pen band(Gdiplus::Color(static_cast<BYTE>(a), 232, 234, 240), 3.0f * g.dpi / 96.0f);
    const float br = hr + S(5);
    gr.DrawArc(&band, cx - br, cy - br, 2 * br, 2 * br, 180.0f, 180.0f);
    Gdiplus::SolidBrush cup(Gdiplus::Color(static_cast<BYTE>(a), 232, 234, 240));
    gr.FillRectangle(&cup, cx - hr - S(9), cy - S(9), static_cast<float>(S(9)), static_cast<float>(S(18)));
    gr.FillRectangle(&cup, cx + hr, cy - S(9), static_cast<float>(S(9)), static_cast<float>(S(18)));
    // Crossfeed: gestrichelter Bogen von einem Ohr zum anderen, je stärker, desto deutlicher
    if (st.cross > 0) {
        Gdiplus::Pen x(col(40 + st.cross * 2), 1.5f * g.dpi / 96.0f);
        x.SetDashStyle(Gdiplus::DashStyleDash);
        gr.DrawArc(&x, cx - hr - S(4), cy - S(14), 2 * hr + S(8), static_cast<float>(S(28)), 0.0f, 180.0f);
    }
    // Lautsprecher-Punkte links und rechts
    Gdiplus::SolidBrush dot(col(255));
    const float ex = halfW * wf * 0.95f;
    gr.FillEllipse(&dot, cx - ex - S(5), cy - S(5), static_cast<float>(S(10)), static_cast<float>(S(10)));
    gr.FillEllipse(&dot, cx + ex - S(5), cy - S(5), static_cast<float>(S(10)), static_cast<float>(S(10)));
    DrawText2(dc, g.fSmall, kTextDim, { r.left + S(20), r.bottom - S(30), r.right - S(20), r.bottom - S(8) },
              live ? L"Breite: " + std::to_wstring(st.width) + L" %   ·   Crossfeed: " + std::to_wstring(st.cross) + L" %   ·   Tiefe: " + std::to_wstring(st.depth) + L" %"
                   : std::wstring(L"Raumklang ist aus"), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

void PaintStage(HDC dc) {
    const eq::StageSettings& st = g.cfg.stage;
    FillRound(dc, g.stageCard, S(16), kCard, st.on ? Blend(kBorder, kEq, 70) : kBorder);
    DrawText2(dc, g.fHead, kText, { g.stageCard.left + S(20), g.stageCard.top + S(12), g.stageSurr.left - S(14), g.stageCard.top + S(36) }, L"Raumklang");
    DrawText2(dc, g.fSmall, kTextDim, { g.stageCard.left + S(20), g.stageCard.top + S(36), g.stageSurr.left - S(14), g.stageCard.top + S(58) },
              st.on && !g.cfg.enabled ? L"Equalizer ist aus" : st.on ? L"Ist an" : L"Ist aus", DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawToggle(dc, g.stageOn, st.on, g.hover == H_STAGEON);
    {
        const bool hot = g.hover == H_STAGESURR, act = st.surround;
        FillRound(dc, g.stageSurr, S(12), act ? kEq : (hot ? kCardHover : Blend(kCard, kBackground, 25)), act ? kEq : (hot ? kBorderHot : kBorder));
        DrawText2(dc, g.fBold, act ? kOnEq : kText, g.stageSurr, act ? L"Surround: an" : L"Surround: aus", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    {
        const bool hot = g.hover == H_STAGEHEAD, act = st.head;
        FillRound(dc, g.stageHead, S(12), act ? kEq : (hot ? kCardHover : Blend(kCard, kBackground, 25)), act ? kEq : (hot ? kBorderHot : kBorder));
        DrawText2(dc, g.fBold, act ? kOnEq : kText, g.stageHead, act ? L"Kopfmodell: an" : L"Kopfmodell: aus", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    {
        const bool hot = g.hover == H_STAGETEST;
        FillRound(dc, g.stageTest, S(12), hot ? kCardHover : Blend(kCard, kBackground, 25), hot ? kBorderHot : kBorder);
        DrawText2(dc, g.fBold, kText, g.stageTest, L"Hörprobe", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    for (int i = 0; i < eq::kRoomCount; ++i) {
        const bool act = st.room == i, hot = g.hover == H_ROOM + i;
        FillRound(dc, g.roomChip[i], S(12), act ? kEq : (hot ? kCardHover : Blend(kCard, kBackground, 25)), act ? kEq : (hot ? kBorderHot : kBorder));
        DrawText2(dc, g.fBold, act ? kOnEq : kText, g.roomChip[i], eq::RoomName(i), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    DrawText2(dc, g.fSmall, kTextDim, { g.stageCard.left + S(20), g.roomChip[eq::kRoomCount - 1].bottom + S(10), g.stageCard.right - S(20), g.stageCard.bottom - S(8) },
              (st.surround ? std::wstring(L"Surround: virtuelles 7.1 mit Kopfmodell. Windows muss dafür auf 7.1 stehen (Sound-Einstellungen, Lautsprecher einrichten); Spiele und Filme liefern dann alle Kanäle. Raum und Bühnenbreite wirken zusätzlich, der Crossfeed-Regler gilt hier nicht.") : std::wstring(eq::RoomHint(st.room))) + L"\nAm besten mit Kopfhörern. Mit „Hörprobe“ vergleichst du An und Aus: Rauschimpulse wandern von links nach rechts.", DT_LEFT | DT_TOP | DT_WORDBREAK);

    FillRound(dc, g.sliderCard, S(16), kCard, kBorder);
    const wchar_t* labels[kStageSliders] = { L"Bühnenbreite", st.head ? L"Kopfmodell-Stärke (Ortung)" : L"Kopfhörer-Crossfeed (Natürlichkeit)", L"Raumtiefe (Ambience)", L"Lautstärke-Ausgleich",
                                             L"Lautsprecher-Winkel (Kopfmodell, Surround)", L"Bass", L"Dialog (Stimmen)", L"Hochmischen (Stereo auf 7.1, nur Surround)" };
    for (int i = 0; i < kStageSliders; ++i) {
        int lo = 0, hi = 100, neutral = -1;
        const wchar_t* unit = L" %";
        int& val = StageSliderInfo(i, lo, hi, neutral, unit);
        const RECT& tr = g.sliderRect[i];
        const bool hot = g.hover == H_SLIDER + i || g.stageDrag == i;
        DrawText2(dc, g.fBody, kText, { tr.left, tr.top - S(26), tr.right - S(70), tr.top }, labels[i], DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawText2(dc, g.fBold, kEq, { tr.right - S(70), tr.top - S(26), tr.right, tr.top }, ((i == 5 || i == 6) && val > 0 ? L"+" : L"") + std::to_wstring(val) + unit, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        const float f = static_cast<float>(val - lo) / (hi - lo);
        const float ty = (tr.top + tr.bottom) / 2.0f, x0 = static_cast<float>(tr.left), x1 = static_cast<float>(tr.right), kx = x0 + f * (x1 - x0);
        Gdiplus::Graphics gr(dc);
        gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::Pen back(Gdiplus::Color(255, GetRValue(kBorder), GetGValue(kBorder), GetBValue(kBorder)), 5.0f * g.dpi / 96.0f);
        back.SetStartCap(Gdiplus::LineCapRound); back.SetEndCap(Gdiplus::LineCapRound);
        gr.DrawLine(&back, x0, ty, x1, ty);
        Gdiplus::Pen fill(Gdiplus::Color(255, GetRValue(kEq), GetGValue(kEq), GetBValue(kEq)), 5.0f * g.dpi / 96.0f);
        fill.SetStartCap(Gdiplus::LineCapRound); fill.SetEndCap(Gdiplus::LineCapRound);
        gr.DrawLine(&fill, x0, ty, kx, ty);
        if (neutral >= 0 || i == 5 || i == 6) {   // Marke beim Ausgangswert (Original)
            const float m100 = x0 + (static_cast<float>(i == 5 || i == 6 ? 0 : neutral) - lo) / (hi - lo) * (x1 - x0);
            Gdiplus::Pen mk(Gdiplus::Color(160, 200, 205, 220), 1.5f);
            gr.DrawLine(&mk, m100, ty - S(9), m100, ty + S(9));
        }
        const float kr = (hot ? 9.0f : 8.0f) * g.dpi / 96.0f;
        Gdiplus::SolidBrush kb(Gdiplus::Color(255, 240, 242, 248));
        gr.FillEllipse(&kb, kx - kr, ty - kr, 2 * kr, 2 * kr);
    }
    if (g.stagePrev.right > g.stagePrev.left) DrawStageView(dc, g.stagePrev, st, st.on);
    if (g.cardCross.right > g.cardCross.left) {
        std::wstring d = g.cfg.cross > 0 ? std::wstring(L"Stufe ") + eq::CrossName(g.cfg.cross) + L" – Klick wechselt" + (eq::StageActive(st) ? L" (pausiert, solange der Raumklang an ist)" : L"")
                                         : std::wstring(L"Einfacher Kopfhörer-Crossfeed ohne Raumklang: natürlicher, weniger ermüdend");
        DrawSwitchCard(dc, g.cardCross, L"Crossfeed", d.c_str(), g.cfg.cross > 0, g.hover == H_CROSS);
    }
    if (st.on) {
        const bool hot = g.hover == H_ABSTAGE, act = g.abStage;
        FillRound(dc, g.stageAB, S(12), act ? Blend(kCard, kOrange, 22) : (hot ? kCardHover : Blend(kCard, kBackground, 25)), act ? kOrange : (hot ? kBorderHot : kBorder));
        DrawText2(dc, g.fBold, act ? kOrange : kText, g.stageAB, L"Ohne Raumklang", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

// ---------- Eingabe ----------
bool st_on_visible() { return g.cfg.stage.on; }

int HitTest(POINT p) {
    if (g.page == 0 || g.installDir.empty()) if (PtInRect(&g.hero, p)) return H_HERO;
    if (g.installDir.empty()) {
        if (PtInRect(&g.dlBtn, p)) return H_DOWNLOAD;
        if (PtInRect(&g.recheckBtn, p)) return H_RECHECK;
        return H_NONE;
    }
    if (g.needAdmin && PtInRect(&g.adminBtn, p)) return H_ADMIN;
    if (g.diagBar.right > g.diagBar.left) {
        if (PtInRect(&g.diagBtn, p)) return H_DIAG;
        if (PtInRect(&g.diagIgnoreBtn, p)) return H_DIAGIGNORE;
    }
    for (int i = 0; i < 2; ++i) if (PtInRect(&g.tabRect[i], p)) return H_TAB + i;
    if (g.page == 1) {
        if (PtInRect(&g.stageOn, p)) return H_STAGEON;
        if (st_on_visible() && PtInRect(&g.stageAB, p)) return H_ABSTAGE;
        if (PtInRect(&g.stageTest, p)) return H_STAGETEST;
        if (PtInRect(&g.stageHead, p)) return H_STAGEHEAD;
        if (PtInRect(&g.stageSurr, p)) return H_STAGESURR;
        if (PtInRect(&g.cardCross, p)) return H_CROSS;
        for (int i = 0; i < eq::kRoomCount; ++i) if (PtInRect(&g.roomChip[i], p)) return H_ROOM + i;
        for (int i = 0; i < kStageSliders; ++i) if (PtInRect(&g.sliderRect[i], p)) return H_SLIDER + i;
        return H_NONE;
    }
    for (int i = 0; i < eq::PresetCount() && i < 8; ++i) if (PtInRect(&g.presetRect[i], p)) return H_PRESET + i;
    if (PtInRect(&g.btnReset, p)) return H_RESET;
    if (PtInRect(&g.btnAB, p)) return H_AB;
    if (PtInRect(&g.autoCard, p)) return H_AUTOGAIN;
    if (PtInRect(&g.btnAutoEq, p)) return H_AUTOEQ;
    for (int i = 0; i < kMixRows; ++i) {
        if (PtInRect(&g.mixMute[i], p)) return H_MIXMUTE + i;
        if (PtInRect(&g.mixSlider[i], p)) return H_MIXSLIDER + i;
    }
    for (int b = 0; b <= eq::kBands; ++b) if (PtInRect(&g.band[b], p)) return H_BAND + b;
    if (PtInRect(&g.cardBass, p)) return H_BASS;
    if (PtInRect(&g.cardVoice, p)) return H_VOICE;
    if (PtInRect(&g.cardNight, p)) return H_NIGHT;
    for (int r = 0; r < kFxRows; ++r) for (int k = 0; k < 4; ++k) if (PtInRect(&g.fxSeg[r][k], p)) return H_FX + r * 4 + k;
    if (PtInRect(&g.confBtn, p)) return H_CONFIGURATOR;
    if (PtInRect(&g.btnAuto, p)) return H_AUTOSTART;
    if (PtInRect(&g.btnKeep, p)) return H_KEEP;
    if (!g.nameEdit) {
        for (int i = 0; i < static_cast<int>(g.profiles.size()) && i < eq::kMaxProfiles; ++i) if (PtInRect(&g.profChip[i], p)) return H_PROFILE + i;
        if (g.profNew.right > g.profNew.left && PtInRect(&g.profNew, p)) return H_PROFNEW;
    }
    if (PtInRect(&g.btnOptions, p)) return H_OPTIONS;
    return H_NONE;
}

int& StageSliderInfo(int i, int& lo, int& hi, int& neutral, const wchar_t*& unit) {   // Bereich, Ausgangswert und Einheit je Regler
    eq::StageSettings& st = g.cfg.stage;
    switch (i) {
    case 0: lo = eq::kStageWidthMin; hi = eq::kStageWidthMax; neutral = 100; unit = L" %"; return st.width;
    case 1: lo = 0; hi = 100; neutral = -1; unit = L" %"; return st.cross;
    case 2: lo = 0; hi = 100; neutral = -1; unit = L" %"; return st.depth;
    case 3: lo = 0; hi = eq::kStageLevelMax; neutral = -1; unit = L" dB"; return st.level;
    case 4: lo = eq::kStageAngleMin; hi = eq::kStageAngleMax; neutral = 30; unit = L"°"; return st.angle;
    case 5: lo = -eq::kStageToneMax; hi = eq::kStageToneMax; neutral = 0; unit = L" dB"; return st.bass;
    case 6: lo = -eq::kStageToneMax; hi = eq::kStageToneMax; neutral = 0; unit = L" dB"; return st.voice;
    default: lo = 0; hi = 100; neutral = -1; unit = L" %"; return st.upmix;
    }
}

void SetStageSlider(int i, int x) {                 // Regler per Mausposition setzen (ganze Prozent)
    const RECT& r = g.sliderRect[i];
    const double f = std::clamp(static_cast<double>(x - r.left) / std::max<LONG>(1, r.right - r.left), 0.0, 1.0);
    int lo = 0, hi = 100, neutral = -1;
    const wchar_t* unit = L"";
    int& v = StageSliderInfo(i, lo, hi, neutral, unit);
    const int nv = lo + static_cast<int>(std::lround(f * (hi - lo)));
    if (nv == v) return;
    v = nv;
    Changed();
}

void SetBand(int b, int db) {                       // b == kBands: der Preamp-Regler
    db = eq::ClampGain(db);
    int& target = b == eq::kBands ? g.cfg.preamp : g.cfg.gains[b];
    if (target == db) return;
    target = db;
    Changed();
}

void Activate(int id) {
    if (id >= H_MIXMUTE && id < H_MIXMUTE + kMixRows) {
        const size_t i = static_cast<size_t>(id - H_MIXMUTE);
        if (i < g.mixEntries.size()) { g.mixEntries[i].muted = !g.mixEntries[i].muted; mixer::SetMuted(g.mixEntries[i].key, g.mixEntries[i].muted); InvalidateRect(g.hwnd, &g.mix, FALSE); }
        return;
    }
    if (id == H_HERO) { g.cfg.enabled = !g.cfg.enabled; Changed(); }
    else if (id == H_TAB || id == H_TAB + 1) { g.page = id - H_TAB; g.stageDrag = -1; Layout(); }
    else if (id == H_STAGESURR) {
        g.cfg.stage.surround = !g.cfg.stage.surround;
        Changed();
    }
    else if (id == H_STAGEHEAD) {
        g.cfg.stage.head = !g.cfg.stage.head;
        if (g.cfg.stage.head && g.cfg.stage.cross == 0) g.cfg.stage.cross = 60;       // sonst wuerde das Kopfmodell nichts aendern
        Changed();
    }
    else if (id == H_STAGETEST) {
        static std::string wav;                              // muss waehrend der Wiedergabe im Speicher bleiben
        if (wav.empty()) wav = eq::StageTestWav();
        PlaySoundW(reinterpret_cast<LPCWSTR>(wav.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    }
    else if (id == H_STAGEON) { g.cfg.stage.on = !g.cfg.stage.on; if (g.cfg.stage.on && !g.cfg.enabled) g.cfg.enabled = true; Changed(); }
    else if (id >= H_ROOM && id < H_ROOM + eq::kRoomCount) {
        const eq::StageSettings keep = g.cfg.stage;
        g.cfg.stage = eq::RoomDefaults(id - H_ROOM);        // Raum wählen setzt die empfohlenen Regler; danach lässt sich alles feinstellen
        g.cfg.stage.on = keep.on; g.cfg.stage.head = keep.head; g.cfg.stage.level = keep.level; g.cfg.stage.surround = keep.surround; g.cfg.stage.upmix = keep.upmix;   // Kopfmodell, Ausgleich, Winkel, Bass und Dialog bleiben
        g.cfg.stage.angle = keep.angle; g.cfg.stage.bass = keep.bass; g.cfg.stage.voice = keep.voice;
        Changed();
    }
    else if (id == H_AUTOEQ) ImportAutoEq();
    else if (id == H_AUTOGAIN) {
        g.cfg.autoGain = !g.cfg.autoGain;
        if (!g.cfg.autoGain) { g.autoExtra = 0; g.autoCtl.Reset(); }
        Changed();
    }
    else if (id == H_BASS) { g.cfg.bass = !g.cfg.bass; Changed(); }
    else if (id == H_VOICE) { g.cfg.voice = !g.cfg.voice; Changed(); }
    else if (id == H_NIGHT) { g.cfg.night = !g.cfg.night; Changed(); }
    else if (id == H_CROSS) { g.cfg.cross = (eq::ClampCross(g.cfg.cross) + 1) % 4; Changed(); }
    else if (id >= H_FX && id < H_FX + kFxRows * 4) { FxValue((id - H_FX) / 4) = (id - H_FX) % 4; Changed(); }
    else if (id == H_RESET) { for (int b = 0; b < eq::kBands; ++b) g.cfg.gains[b] = 0; g.cfg.preamp = 0; Changed(); SetStatus(L"Alle Regler auf 0 gesetzt", kTextDim); }
    else if (id >= H_PRESET && id < H_PRESET + eq::PresetCount()) {
        for (int b = 0; b < eq::kBands; ++b) g.cfg.gains[b] = eq::PresetAt(id - H_PRESET).gains[b];
        Changed();
    }
    else if (id >= H_PROFILE && id < H_PROFILE + eq::kMaxProfiles) SwitchProfile(id - H_PROFILE);
    else if (id == H_AUTOSTART) {
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if (eq::SetAutostart(!g.autostartOn, exe)) g.autostartOn = !g.autostartOn;
        else SetStatus(L"Der Autostart konnte nicht geändert werden", kRed);
        if (g.autostartOn) SetStatus(L"Startet mit Windows im Hintergrund (Infobereich)", kGreen);
        else SetStatus(L"Startet nicht mehr mit Windows", kTextDim);
        Layout();
    }
    else if (id == H_KEEP) {
        g.cfg.keepRunning = !g.cfg.keepRunning;
        SaveCfg();
        SetStatus(g.cfg.keepRunning ? L"Schließen des Fensters lässt den Equalizer im Infobereich weiterlaufen" : L"Schließen des Fensters beendet den Equalizer", kTextDim);
        Layout();
    }
    else if (id == H_PROFNEW) NewProfileMenu();
    else if (id == H_OPTIONS) OptionsMenu();
    else if (id == H_BIND) BindMenu();
    else if (id == H_IMPORT) SoundMenu();
    else if (id == H_SHARE) ShareMenu();
    else if (id == H_PROFDEL) { DeleteProfile(); Layout(); }
    else if (id == H_DOWNLOAD) ShellExecuteW(g.hwnd, L"open", L"https://sourceforge.net/projects/equalizerapo/", nullptr, nullptr, SW_SHOWNORMAL);
    else if (id == H_RECHECK) { Recheck(); Layout(); }
    else if (id == H_ADMIN) { ApplyAsAdmin(); Layout(); }
    else if (id == H_DIAG) {
        if (ShowExample()) DisableExample();
        else if (g.diag.state == eq::ApoState::EnhancementsOff) ShellExecuteW(g.hwnd, L"open", L"control.exe", L"mmsys.cpl", nullptr, SW_SHOWNORMAL);     // Sound-Einstellungen: Gerät, Eigenschaften, Erweitert
        else Activate(H_CONFIGURATOR);                                                                                                           // Geräteauswahl von Equalizer APO
    }
    else if (id == H_DIAGIGNORE) {
        if (ShowExample()) { g.cfg.apoHint = false; SaveCfg(); }
        else g.diagIgnored = g.diag.id;
        Layout();
    }
    else if (id == H_CONFIGURATOR) {
        // Das Programm zur Geraeteauswahl heisst je nach Version DeviceSelector.exe (ab 1.3) oder Configurator.exe (aelter)
        std::wstring exe;
        for (const wchar_t* name : { L"DeviceSelector.exe", L"Configurator.exe" }) {
            const std::wstring cand = g.installDir + L"\\" + name;
            if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) { exe = cand; break; }
        }
        if (exe.empty()) SetStatus(L"Die Geräteauswahl von Equalizer APO wurde nicht gefunden (DeviceSelector.exe)", kRed);
        else {
            const HINSTANCE r = ShellExecuteW(g.hwnd, L"open", exe.c_str(), nullptr, g.installDir.c_str(), SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(r) <= 32) SetStatus(L"Die Geräteauswahl konnte nicht gestartet werden (Administrator-Abfrage abgebrochen?)", kOrange);
            else SetStatus(L"Geräteauswahl geöffnet – dort die Geräte anhaken, auf denen der Equalizer wirken soll", kTextDim);
        }
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT cr; GetClientRect(hwnd, &cr);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, cr.right, cr.bottom);
        HGDIOBJ old = SelectObject(mem, bmp);
        Paint(mem, cr);
        BitBlt(dc, 0, 0, cr.right, cr.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE: if (g.hwnd) { Layout(); InvalidateRect(hwnd, nullptr, FALSE); } return 0;
    case WM_DPICHANGED: {
        g.dpi = HIWORD(wp);
        MakeFonts();
        const RECT* r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_ACTIVATE:                                  // beim Zurueckkehren (z. B. nach der Installation) neu pruefen
        if (LOWORD(wp) != WA_INACTIVE && g.hwnd && !g.installDir.empty()) { RefreshDiag(); CheckExample(); }      // zurueck im Fenster (zum Beispiel nach der Geraeteauswahl): neu pruefen
        if (LOWORD(wp) != WA_INACTIVE && g.hwnd && g.installDir.empty()) { g.installDir = Detect(); if (!g.installDir.empty()) ApplyNow(); Layout(); InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_MOUSEMOVE: {
        if (!g.tracking) { TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, hwnd, 0 }; TrackMouseEvent(&t); g.tracking = true; }
        const POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (g.stageDrag >= 0) { SetStageSlider(g.stageDrag, p.x); return 0; }
        if (g.mixDrag >= 0) { SetMixVolume(g.mixDrag, MixFromX(g.mixDrag, p.x)); return 0; }
        if (g.drag >= 0) { SetBand(g.drag, YToGain(p.y)); return 0; }
        const int h = HitTest(p);
        if (h != g.hover) { g.hover = h; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (!g.roomMeasuring && (g.abBypass || g.abStage) && reinterpret_cast<HWND>(lp) != hwnd) { g.abBypass = false; g.abStage = false; ApplyNow(); }   // Fokus weg beim Halten: sicher zurueck
        return 0;
    case WM_MOUSELEAVE: g.tracking = false; g.hover = H_NONE; g.mx = g.my = -1; InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, g.hover == H_NONE ? IDC_ARROW : IDC_HAND)); return TRUE; }
        break;
    case WM_LBUTTONDBLCLK: {
        const int h = HitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
        if (h >= H_BAND && h <= H_BAND + eq::kBands) SetBand(h - H_BAND, 0);      // Doppelklick auf einen Regler: zurueck auf 0
        return 0;
    }
    case WM_LBUTTONDOWN: {
        const POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        g.press = HitTest(p);
        if (g.press >= H_BAND && g.press <= H_BAND + eq::kBands) { g.drag = g.press - H_BAND; SetBand(g.drag, YToGain(p.y)); }
        if (g.press == H_AB && g.cfg.enabled && !g.installDir.empty()) { g.abBypass = true; ApplyNow(); }
        if (g.press == H_ABSTAGE && g.cfg.enabled && !g.installDir.empty()) { g.abStage = true; ApplyNow(); }
        if (g.press >= H_SLIDER && g.press < H_SLIDER + kStageSliders) { g.stageDrag = g.press - H_SLIDER; SetStageSlider(g.stageDrag, p.x); }
        if (g.press >= H_MIXSLIDER && g.press < H_MIXSLIDER + kMixRows) { g.mixDrag = g.press - H_MIXSLIDER; SetMixVolume(g.mixDrag, MixFromX(g.mixDrag, p.x)); }
        SetCapture(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (GetCapture() == hwnd) ReleaseCapture();
        if (g.abBypass) { g.abBypass = false; ApplyNow(); }                       // A/B: losgelassen = wieder der Equalizer
        if (g.abStage) { g.abStage = false; ApplyNow(); }
        const int h = HitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
        const int pressed = g.press;
        const bool wasDrag = g.drag >= 0 || g.mixDrag >= 0 || g.stageDrag >= 0;
        g.press = H_NONE; g.drag = -1; g.mixDrag = -1; g.stageDrag = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
        if (!wasDrag && pressed != H_NONE && pressed == h) Activate(h);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &p);
        const int h = HitTest(p);
        if (h >= H_BAND && h <= H_BAND + eq::kBands) { const int b = h - H_BAND; SetBand(b, (b == eq::kBands ? g.cfg.preamp : g.cfg.gains[b]) + (GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1)); }
        else if (h >= H_MIXSLIDER && h < H_MIXSLIDER + kMixRows && static_cast<size_t>(h - H_MIXSLIDER) < g.mixEntries.size()) {
            const int i = h - H_MIXSLIDER;
            SetMixVolume(i, g.mixEntries[static_cast<size_t>(i)].volume + (GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 0.05f : -0.05f));
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == kTimerApply) ApplyNow();
        else if (wp == kTimerDevice) { PollDevice(); PollRates(); RefreshDiag(); }
        else if (wp == kTimerSpectrum) {   // Mitschnitt nur, solange das Fenster mit Diagramm sichtbar ist; sonst Geraet freigeben
            const bool wantView = false;   // das Diagramm mit Spektrum gibt es nicht mehr; der Mitschnitt laeuft nur noch fuer die Auto-Lautstaerke
            const bool wantAuto = g.cfg.autoGain && g.cfg.enabled && !g.installDir.empty();
            if (wantView || wantAuto) spectrum::Start(); else if (spectrum::Running()) spectrum::Stop();
            if (wantAuto) {
                const spectrum::Snapshot s = spectrum::Get();
                if (s.running && !g.abBypass) {
                    const double peak = std::max(s.peakL, s.peakR);
                    const int maxExtra = std::max(0, -eq::TotalPreampDb(g.cfg));            // nie ueber den Pegel des Originals
                    if (g.autoCtl.Update(peak, 0.06, maxExtra)) {
                        g.autoExtra = g.autoCtl.extra;
                        ApplyNow();
                        SetStatus(L"Auto-Lautstärke: +" + std::to_wstring(g.autoExtra) + L" dB", kTextDim);
                    }
                }
            } else if (g.autoExtra != 0) {
                g.autoExtra = 0;
                g.autoCtl.Reset();
                ApplyNow();
            }
        }
        else if (wp == kTimerApps) PollApps();
        else if (wp == kTimerMixer) { if (IsWindowVisible(hwnd) && !IsIconic(hwnd)) RefreshMixer(); }
        else if (wp == kTimerDisarm) { KillTimer(hwnd, kTimerDisarm); g.delArmed = false; Layout(); InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_NAME_DONE: FinishNewProfile(wp == 1); return 0;
    case WM_HOTKEY: HandleHotkey(static_cast<int>(wp)); return 0;
    case WM_TRAY:
        if (LOWORD(lp) == WM_LBUTTONUP || LOWORD(lp) == NIN_SELECT) ShowMain();
        else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) TrayMenu();
        return 0;
    case WM_SHOWMAIN: ShowMain(); return 0;
    case WM_CLOSE:
        if (g.quitting || !g.cfg.keepRunning) { DestroyWindow(hwnd); return 0; }
        ShowWindow(hwnd, SW_HIDE);                          // im Infobereich weiterlaufen
        if (!g.balloonShown) {
            g.balloonShown = true;
            g.nid.uFlags = NIF_INFO;
            wcscpy_s(g.nid.szInfoTitle, L"Duncan's Equalizer");
            wcscpy_s(g.nid.szInfo, L"Läuft im Infobereich weiter. Rechtsklick auf das Symbol zum Beenden.");
            g.nid.dwInfoFlags = NIIF_INFO;
            Shell_NotifyIconW(NIM_MODIFY, &g.nid);
        }
        return 0;
    case WM_DESTROY:
        spectrum::Stop();
        UnregisterHotkeys();
        if (!g.installDir.empty()) ApplyNow();
        Shell_NotifyIconW(NIM_DELETE, &g.nid);
        PostQuitMessage(0);
        return 0;
    default:
        if (msg == g_taskbarCreated && g_taskbarCreated) { Shell_NotifyIconW(NIM_ADD, &g.nid); UpdateTray(); return 0; }
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Mit Administratorrechten gestartet (--apply "<Einstellungsdatei>"): schreibt nur die Konfiguration und beendet sich
int RunApplyMode(const std::wstring& path) {
    eq::Settings s;
    if (!eq::LoadSettings(s, path)) return static_cast<int>(eq::ApplyResult::Failed);
    return static_cast<int>(eq::ApplyToDir(eq::FindInstallDir(), s, eq::OutputSampleRates()));
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int show) {
    darkmenus::Enable();
    if (HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(1001), RT_RCDATA)) {     // eingebauter Kompressor (DuncansComp.dll)
        if (HGLOBAL h = LoadResource(nullptr, res)) eq::SetCompDll(LockResource(h), SizeofResource(nullptr, res));
    }
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 3 && std::wstring(argv[1]) == L"--apply") {
        const int code = RunApplyMode(argv[2]);
        LocalFree(argv);
        return code;
    }
    const bool background = argv && argc >= 2 && std::wstring(argv[1]) == L"--background";
    if (argv) LocalFree(argv);

    wchar_t testDir[8] = {};
    const bool testRun = GetEnvironmentVariableW(L"DUNCANS_EQ_TESTDIR", testDir, 8) > 0;   // Testlauf: darf neben einer echten Instanz laufen
    HANDLE single = CreateMutexW(nullptr, TRUE, testRun ? L"DuncansEqualizer.Single.Test" : L"DuncansEqualizer.Single");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(L"DuncansEqualizer", nullptr)) if (!background) PostMessageW(other, WM_SHOWMAIN, 0, 0);
        return 0;
    }
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    IconsInit();
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"DuncansEqualizer";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = wc.hIconSm = LoadIconW(inst, MAKEINTRESOURCEW(1));
    RegisterClassExW(&wc);

    g.dpi = GetDpiForSystem();
    MakeFonts();
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;     // feste Groesse: alles passt immer
    auto windowSize = [&](UINT dpi, int& w, int& h) {
        RECT wa{};
        const bool room = SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0) && (wa.right - wa.left) >= MulDiv(1120, dpi, 96);   // sonst nur die schmale Fassung ohne Diagramm
        RECT r{ 0, 0, MulDiv(room ? 1080 : 640, dpi, 96), MulDiv(864, dpi, 96) };
        AdjustWindowRectExForDpi(&r, style, FALSE, 0, dpi);
        w = r.right - r.left; h = r.bottom - r.top;
    };
    int ww = 0, wh = 0;
    windowSize(g.dpi, ww, wh);
    g.hwnd = CreateWindowExW(0, wc.lpszClassName, kTitle, style, CW_USEDEFAULT, CW_USEDEFAULT, ww, wh, nullptr, nullptr, inst, nullptr);
    if (!g.hwnd) return 1;
    g.dpi = GetDpiForWindow(g.hwnd);
    MakeFonts();
    windowSize(g.dpi, ww, wh);
    SetWindowPos(g.hwnd, nullptr, 0, 0, ww, wh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    gfx::EnableDarkTitleBar(g.hwnd);

    g.settingsPath = eq::SettingsPath();
    g.profilesPath = eq::ProfilesPath();
    eq::LoadSettings(g.cfg, g.settingsPath);          // Ein/Aus und (aus aelteren Versionen) die Regler
    if (!eq::LoadProfiles(g.profiles, g.active, g.profilesPath)) {
        g.profiles.assign(1, eq::Profile{});
        g.profiles[0].name = L"Standard";
        g.active = 0;
        SyncActive();                                  // Regler der Vorversion werden zum Profil "Standard"
    } else LoadActive();
    g.lastDevice = eq::DefaultOutputName();
    {
        const int dev = eq::ProfileForDevice(g.profiles, g.lastDevice);
        if (dev >= 0 && dev != g.active) { g.active = dev; LoadActive(); }
    }
    g.installDir = Detect();
    g.rates = eq::OutputSampleRates();
    g.apoExample = eq::ApoExampleActive(g.installDir);
    Layout();
    RefreshDiag();
    SetTimer(g.hwnd, kTimerDevice, 2500, nullptr);
    SetTimer(g.hwnd, kTimerMixer, 1200, nullptr);
    SetTimer(g.hwnd, kTimerApps, 2000, nullptr);
    SetTimer(g.hwnd, kTimerSpectrum, 60, nullptr);
    RefreshMixer();
    if (!g.installDir.empty()) ApplyNow();      // beim Start die gespeicherten Einstellungen (neu) eintragen
    g.autostartOn = eq::GetAutostart();
    AddTray(inst);
    {
        const std::wstring busy = RegisterHotkeys();
        if (!busy.empty()) SetStatus(L"Tastenkürzel schon von einem anderen Programm belegt: " + busy + L" (im Infobereich-Menü abschaltbar)", kOrange);
    }
    ShowWindow(g.hwnd, background ? SW_HIDE : show);
    UpdateWindow(g.hwnd);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    IconsShutdown();
    return static_cast<int>(m.wParam);
}
