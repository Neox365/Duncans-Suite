#include "EqLogic.h"
#include "EqCurve.h"

#include <initguid.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <functiondiscoverykeys_devpkey.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace eq {

const int kFreqs[kBands] = { 31, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000 };
const wchar_t* const kConfigFile = L"duncans-equalizer.txt";

namespace {

const Preset kPresets[] = {
    { L"Flach",   { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { L"Bass",    { 6, 5, 4, 2, 0, 0, 0, 0, 0, 0 } },
    { L"Musik",   { 4, 3, 1, 0, -1, -1, 0, 2, 3, 4 } },
    { L"Spiele",  { 2, 1, 0, -1, 0, 2, 4, 4, 2, 0 } },
    { L"Film",    { 4, 3, 2, 0, 0, 0, 1, 2, 3, 2 } },
    { L"Stimmen", { -4, -3, -1, 0, 2, 4, 4, 2, 0, -1 } },
};

std::string Num(int v) { return std::to_string(v); }

bool ReadFileBytes(const std::wstring& path, std::string& out)
{
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    char buf[8192];
    DWORD n = 0;
    while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n)
        out.append(buf, n);
    CloseHandle(h);
    return true;
}

// 0 = ok, sonst GetLastError()
DWORD WriteFileBytes(const std::wstring& path, const std::string& data)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return GetLastError();
    DWORD written = 0;
    const BOOL ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    const DWORD err = ok && written == data.size() ? 0 : (GetLastError() ? GetLastError() : ERROR_WRITE_FAULT);
    CloseHandle(h);
    return err;
}

// Eigene Einstellungen und Profile: erst vollstaendig in eine zweite Datei schreiben, dann austauschen. Bricht der PC mittendrin ab
// oder klappt etwas nicht, bleibt die bisherige Datei, wie sie war. Nicht fuer den Ordner von Equalizer APO: dort sind neue Dateien nicht immer erlaubt.
bool ReplaceFileBytes(const std::wstring& path, const std::string& data)
{
    const std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;
    bool ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) && written == data.size();
    ok = ok && FlushFileBuffers(h);                 // sonst koennte nach einem Stromausfall der neue Name auf leeren Inhalt zeigen
    ok = CloseHandle(h) && ok;
    bool moved = false;
    for (int i = 0; ok && !moved && i < 4; ++i)     // Virenscanner oder Suche halten die Datei manchmal ganz kurz fest
    {
        if (i) Sleep(15);
        moved = MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    }
    if (!moved)
        DeleteFileW(tmp.c_str());
    return moved;
}

bool DirExists(const std::wstring& p)
{
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

std::string Trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

// Eine Graphic-EQ-Zeile aus einer Datei (z. B. AutoEq "GraphicEQ.txt"): "GraphicEQ: 20 -1.5; 25 -1.2; ..." mit hoechstens 400 Punkten
bool IsSafeGraphicLine(const std::string& l)
{
    if (l.size() < 14 || l.size() > 8000 || l.compare(0, 11, "GraphicEQ: ") != 0)
        return false;
    size_t points = 0;
    for (size_t i = 11; i < l.size(); ++i)
    {
        const unsigned char ch = static_cast<unsigned char>(l[i]);
        if (ch == ';')
            ++points;
        else if (!(std::isdigit(ch) || ch == ' ' || ch == '.' || ch == '-'))
            return false;
    }
    return points < 400;
}

bool IsSafeFilterLine(const std::string& l)
{
    if (l.compare(0, 11, "GraphicEQ: ") == 0)
        return IsSafeGraphicLine(l);
    if (l.empty() || l.size() > 160)
        return false;
    if (l.compare(0, 7, "Preamp:") != 0 && l.compare(0, 7, "Filter:") != 0)
        return false;
    for (unsigned char ch : l)
        if (!(std::isalnum(ch) || ch == ' ' || ch == '.' || ch == ',' || ch == '+' || ch == '-' || ch == '_' || ch == ':'))
            return false;
    return true;
}

std::wstring ToWide(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

std::string ToUtf8(const std::wstring& w)
{
    if (w.empty())
        return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring LowerW(std::wstring s)
{
    if (!s.empty())
        CharLowerBuffW(&s[0], static_cast<DWORD>(s.size()));
    return s;
}

}  // namespace

namespace {
const wchar_t* const kBandNames[kBands] = { L"Tiefbass", L"Bass", L"Druck", L"Wärme", L"Körper", L"Mitten", L"Stimme", L"Klarheit", L"Zischen", L"Glanz" };
const wchar_t* const kBandHints[kBands] = {
    L"31 Hz, Tiefbass: das Grollen unter dem Bass (Explosionen, Kickdrum). Zu viel dröhnt.",
    L"63 Hz, Bass: der Wumms bei Beats und Bassgitarre. Zu viel wummert.",
    L"125 Hz, Druck: gibt dem Bass Fülle und Druck. Zu viel klingt dröhnend.",
    L"250 Hz, Wärme: macht den Klang warm. Zu viel klingt dumpf, zu wenig dünn.",
    L"500 Hz, Körper: Grundton vieler Instrumente. Zu viel klingt aufgebläht.",
    L"1 kHz, Mitten: Kern von Stimmen und Instrumenten. Zu viel klingt nasal.",
    L"2 kHz, Stimme: Präsenz von Stimmen und Gitarren. Zu viel klingt hart.",
    L"4 kHz, Klarheit: macht Sprache und Details deutlich. Zu viel klingt scharf.",
    L"8 kHz, Zischen: S-Laute und Becken. Zu viel klingt spitz.",
    L"16 kHz, Glanz: Luft und Brillanz ganz oben. Zu viel klingt rauschig.",
};
}  // namespace

const wchar_t* BandName(int band) { return kBandNames[std::clamp(band, 0, kBands - 1)]; }
const wchar_t* BandHint(int band) { return kBandHints[std::clamp(band, 0, kBands - 1)]; }

int PresetCount() { return static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0])); }
const Preset& PresetAt(int index) { return kPresets[std::clamp(index, 0, PresetCount() - 1)]; }
int ClampGain(int db) { return std::clamp(db, -kMaxGain, kMaxGain); }

int MatchPreset(const Settings& s)
{
    for (int i = 0; i < PresetCount(); ++i)
    {
        bool same = true;
        for (int b = 0; b < kBands; ++b)
            if (kPresets[i].gains[b] != s.gains[b])
                same = false;
        if (same)
            return i;
    }
    return -1;
}

bool HasHearing(const Settings& s)
{
    for (int e = 0; e < 2; ++e)
        for (int i = 0; i < ::hear::kFreqCount; ++i)
            if (s.hear[e][i] != 0)
                return true;
    return false;
}

static std::string HearText(const Settings& s)
{
    std::string t;
    for (int e = 0; e < 2; ++e)
        for (int i = 0; i < ::hear::kFreqCount; ++i)
            t += (t.empty() ? "" : ",") + std::to_string(std::clamp(s.hear[e][i], ::hear::kMinGain, ::hear::kMaxGain));
    return t;
}

static void ParseHear(const std::string& val, Settings& s)
{
    size_t p = 0;
    for (int k = 0; k < 2 * ::hear::kFreqCount; ++k)
    {
        const int v = p < val.size() ? std::atoi(val.c_str() + p) : 0;
        s.hear[k / ::hear::kFreqCount][k % ::hear::kFreqCount] = std::clamp(v, ::hear::kMinGain, ::hear::kMaxGain);
        const size_t c = val.find(',', p);
        p = c == std::string::npos ? val.size() : c + 1;
    }
}

static std::string ToneText(const Settings& s);

static double ExtraPreampDb(const Settings& s)      // Summe der "Preamp:"-Zeilen aus eingelesenen Dateien
{
    double sum = 0;
    for (const std::string& l : s.extra)
        if (l.compare(0, 7, "Preamp:") == 0)
            sum += std::strtod(l.c_str() + 7, nullptr);
    return sum;
}

int PreampDb(const Settings& s)
{
    // Lauteste Stelle der wirklichen Gesamtkurve: Anhebungen in verschiedenen Bereichen (Bass und Sprache) zaehlen nicht doppelt,
    // eigene Filter und AutoEq-Zeilen (samt deren eigenem Preamp) zaehlen mit. 0,1 dB Spielraum gegen Rundung.
    // Ein Preamp ueber 0 dB ist gewollt lauter (wie der eigene Regler) und wird nicht zurueckgenommen.
    const std::string tone = ToneText(s);
    int peak = tone.empty() ? 0 : std::max(0, static_cast<int>(std::ceil(PeakDbFromConfig(tone) - std::max(0.0, ExtraPreampDb(s)) - 0.1)));
    // Dazu Luft fuer das, was nicht in der Kurve steht: Dialog und Breite (Mitte/Seite) und Obertoene der Bass-Fuelle
    static const int dialogP[4] = { 0, 1, 2, 3 }, widthP[4] = { 0, 1, 2, 0 };
    peak += dialogP[ClampLevel(s.dialog)] + widthP[ClampLevel(s.width)] + ClampHarm(s.harm);
    return -std::min(peak, 30);
}

int TotalPreampDb(const Settings& s)
{
    return std::clamp(PreampDb(s) + std::clamp(s.preamp, -kMaxGain, kMaxGain), -30, 12);
}

const wchar_t* const kIrCopyName = L"duncans-ir.wav";
const wchar_t* const kCompDllName = L"DuncansComp.dll";
const wchar_t* const kCompIniName = L"duncans-comp.ini";
const wchar_t* const kMicDllName = L"DuncansMic.dll";
const wchar_t* const kMicIniName = L"duncans-mic.ini";
static std::string g_compDll;
void SetCompDll(const void* data, size_t size) { g_compDll.assign(static_cast<const char*>(data), data ? size : 0); }
int ClampComp(int level) { return level < 0 || level > 3 ? 0 : level; }
const wchar_t* CompName(int level)
{
    static const wchar_t* const n[4] = { L"aus", L"sanft", L"normal", L"stark" };
    return n[ClampComp(level)];
}
std::string MicIniText(int level)
{
    // Kompressor: Schwelle, Verhaeltnis, Attack, Release, Ausgleich, Decke; Rauschfilter: Schwelle (dB), Absenkung (dB); De-Esser: Menge
    static const double v[4][9] = { { -24, 1, 10, 250, 0, 0, -90, 0, 0 }, { -24, 2.0, 8, 150, 2, -1, -55, 12, 0.3 }, { -26, 3.0, 5, 120, 4, -1, -50, 20, 0.5 }, { -30, 4.0, 4, 100, 7, -1, -45, 30, 0.8 } };
    const int l = ClampLevel(level);
    const double* p = v[l];
    char b[400];
    snprintf(b, sizeof b, "threshold=%g\r\nratio=%g\r\nattack=%g\r\nrelease=%g\r\nmakeup=%g\r\nceiling=%g\r\nbypass=%d\r\nharm=0\r\nair=0\r\ngate=%g\r\ngaterange=%g\r\ndeess=%g\r\n", p[0], p[1], p[2], p[3], p[4], p[5], l <= 0 ? 1 : 0, p[6], p[7], p[8]);
    return b;
}
int ClampLevel(int level) { return level < 0 || level > 3 ? 0 : level; }
int ClampHarm(int level) { return level < 0 || level > 3 ? 0 : level; }
const wchar_t* HarmName(int level)
{
    static const wchar_t* const n[4] = { L"aus", L"leicht", L"normal", L"stark" };
    return n[ClampHarm(level)];
}
std::string CompIniText(int level, int harm, int air)
{
    // Schwelle (dB), Verhaeltnis, Attack (ms), Release (ms), Ausgleich (dB), Decke (dB)
    static const double v[4][6] = { { -24, 1, 10, 250, 0, 0 }, { -26, 2.0, 20, 400, 3, -2 }, { -30, 3.0, 10, 300, 7, -2 }, { -34, 4.0, 5, 250, 11, -2 } };   // Ausgleich so gewaehlt, dass laute Stellen nie lauter werden als ohne Kompressor, nur leise kommen hoch
    static const double hv[4] = { 0.0, 0.4, 0.7, 1.0 };                     // Menge der Bass-Fuelle je Stufe
    static const double neutral[6] = { 0, 1, 10, 250, 0, -1 };              // nur Bass-Fuelle: Kompressor ohne Wirkung, der Begrenzer bleibt als Schutz
    static const double av[4] = { 0.0, 0.3, 0.55, 0.85 };                   // Menge des Hoehen-Glanzes je Stufe
    const bool compOn = ClampComp(level) > 0, harmOn = ClampHarm(harm) > 0, airOn = ClampLevel(air) > 0;
    const double* p = compOn ? v[ClampComp(level)] : (harmOn || airOn ? neutral : v[0]);
    char b[320];
    snprintf(b, sizeof b, "threshold=%g\r\nratio=%g\r\nattack=%g\r\nrelease=%g\r\nmakeup=%g\r\nceiling=%g\r\nbypass=%d\r\nharm=%g\r\nair=%g\r\n", p[0], p[1], p[2], p[3], p[4], p[5], compOn || harmOn || airOn ? 0 : 1, hv[ClampHarm(harm)], av[ClampLevel(air)]);
    return b;
}
int ClampCross(int level) { return level < 0 || level > 3 ? 0 : level; }
const wchar_t* CrossName(int level)
{
    static const wchar_t* const n[4] = { L"aus", L"leicht", L"normal", L"stark" };
    return n[ClampCross(level)];
}
const wchar_t* const kStageIrName = L"duncans-room.wav";
const wchar_t* const kStageFxName = L"duncans-room-fx.wav";

// Absoluter Pfad mit Laufwerk und nur harmlosen Zeichen (kein Zeilenumbruch, kein Semikolon usw.), damit nichts in die Konfiguration gelangt
static bool IsSafeConfigPath(const std::string& p)
{
    if (p.size() < 4 || p.size() > 240 || !std::isalpha(static_cast<unsigned char>(p[0])) || p[1] != ':' || (p[2] != '\\' && p[2] != '/'))
        return false;
    for (unsigned char c : p)
        if (!(std::isalnum(c) || c == ' ' || c == ':' || c == '\\' || c == '/' || c == '.' || c == '_' || c == '-' || c == '(' || c == ')' || c == '~'))
            return false;
    return p.find("..") == std::string::npos;
}

bool CheckImpulseFile(const std::wstring& path, std::wstring& err)
{
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (path.empty() || !GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
    {
        err = L"Die Datei wurde nicht gefunden.";
        return false;
    }
    const unsigned long long size = (static_cast<unsigned long long>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
    if (size > kMaxIrBytes)
    {
        err = L"Die Datei ist größer als 24 MB. Bitte eine kürzere Impulsantwort wählen.";
        return false;
    }
    char head[12] = {};
    DWORD got = 0;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        err = L"Die Datei konnte nicht gelesen werden.";
        return false;
    }
    const bool read = ReadFile(h, head, sizeof head, &got, nullptr) != FALSE;
    CloseHandle(h);
    if (!read || got < sizeof head || std::memcmp(head, "RIFF", 4) != 0 || std::memcmp(head + 8, "WAVE", 4) != 0 || size < 44)
    {
        err = L"Das ist keine WAV-Datei. Erwartet wird eine Impulsantwort als .wav.";
        return false;
    }
    return true;
}

std::string MicDeviceKey(const std::wstring& name)
{
    std::string best, cur;
    auto flush = [&]() {
        while (!cur.empty() && cur.back() == ' ') cur.pop_back();
        size_t k = 0;
        while (k < cur.size() && cur[k] == ' ') ++k;
        cur = cur.substr(k);
        if (cur.size() > best.size()) best = cur;
        cur.clear();
    };
    for (wchar_t c : name)
    {
        const bool ok = (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L' ' || c == L'.' || c == L'_' || c == L'-';
        if (ok) cur += static_cast<char>(c);
        else flush();
    }
    flush();
    return best.size() >= 3 && best.size() <= 64 ? best : std::string();
}

static std::string BuildMain(const Settings& s, const std::string& irFile, const std::string& stageFile, const std::string& fxFile, const std::string& compFile, const std::vector<int>& stageRates);

// "C:\...\duncans-room.wav" -> "C:\...\duncans-room-44100.wav"
static std::string RateFile(const std::string& file, int rate)
{
    const size_t dot = file.rfind('.');
    return dot == std::string::npos ? file : file.substr(0, dot) + "-" + Num(rate) + file.substr(dot);
}

// "an,raum,breite,crossfeed,tiefe" als Text speichern und wieder lesen (falsche Werte werden begrenzt)
static std::string StageText(const StageSettings& in)
{
    StageSettings s = in;
    ClampStage(s);
    return std::string(s.on ? "1" : "0") + "," + Num(s.room) + "," + Num(s.width) + "," + Num(s.cross) + "," + Num(s.depth) + "," + Num(s.level) + "," + (s.head ? "1" : "0") + "," + Num(s.angle) + "," + Num(s.bass) + "," + Num(s.voice) + "," + (s.surround ? "1" : "0") + "," + Num(s.upmix);
}

static void ParseStage(const std::string& val, StageSettings& out)
{
    int v[12] = { 0, 0, 100, 0, 0, 0, 0, 30, 0, 0, 0, 0 };
    size_t p = 0;
    for (int i = 0; i < 12 && p <= val.size(); ++i)
    {
        size_t c = val.find(',', p);
        if (c == std::string::npos)
            c = val.size();
        v[i] = std::atoi(val.substr(p, c - p).c_str());
        p = c + 1;
    }
    out.on = v[0] == 1; out.room = v[1]; out.width = v[2]; out.cross = v[3]; out.depth = v[4]; out.level = v[5]; out.head = v[6] == 1; out.angle = v[7]; out.bass = v[8]; out.voice = v[9]; out.surround = v[10] == 1; out.upmix = v[11];
    ClampStage(out);
}

std::string BuildConfig(const Settings& s, const std::string& irFile, const std::string& stageFile, const std::string& fxFile, const std::string& compFile, const std::string& micFile, const std::vector<int>& stageRates)
{
    std::string t = BuildMain(s, irFile, stageFile, fxFile, compFile, stageRates);
    const std::string key = MicDeviceKey(s.micDevice);
    const bool micPlugin = ClampLevel(s.micFx) > 0 && !micFile.empty() && IsSafeConfigPath(micFile);
    if (((s.micMode >= 1 && s.micMode <= 3) || micPlugin) && !key.empty())          // eigener Abschnitt nur fuer das Mikrofon; "Device: all" beendet ihn
    {
        // Nur die Aufnahme: der Name passt oft auch auf den Kopfhoererausgang desselben Geraets. Die Bedingung steht unter "Device:", weil Equalizer APO
        // "Device:" vor "If:" auswertet.
        t += "Device: " + key + "\r\nIf: stage == \"capture\"\r\n";
        if (s.micMode & 2) t += "Filter: ON HP Fc 90 Hz\r\n";
        if (s.micMode & 1)
        {
            t += "Filter: ON PK Fc 250 Hz Gain -2 dB Q 1.0\r\n";
            t += "Filter: ON PK Fc 3500 Hz Gain 3 dB Q 1.0\r\n";
        }
        if (micPlugin)
            t += "VSTPlugin: Library \"" + micFile + "\"\r\n";               // Rauschfilter, Kompressor und De-Esser (Kopie des Plugins mit eigener Einstellungsdatei)
        t += "EndIf:\r\nDevice: all\r\n";
    }
    return t;
}

std::vector<int> OutputSampleRates()
{
    std::vector<int> out;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) && en)
    {
        IMMDeviceCollection* col = nullptr;
        UINT n = 0;
        if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col && SUCCEEDED(col->GetCount(&n)))
            for (UINT i = 0; i < n; ++i)
            {
                IMMDevice* dev = nullptr;
                if (FAILED(col->Item(i, &dev)) || !dev) continue;
                IPropertyStore* store = nullptr;
                if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &store)) && store)
                {
                    PROPVARIANT v;
                    PropVariantInit(&v);
                    if (SUCCEEDED(store->GetValue(PKEY_AudioEngine_DeviceFormat, &v)) && v.vt == VT_BLOB && v.blob.pBlobData && v.blob.cbSize >= sizeof(WAVEFORMATEX))
                        out.push_back(static_cast<int>(reinterpret_cast<const WAVEFORMATEX*>(v.blob.pBlobData)->nSamplesPerSec));
                    PropVariantClear(&v);
                    store->Release();
                }
                dev->Release();
            }
        if (col) col->Release();
        en->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<std::wstring> CaptureDeviceNames()
{
    std::vector<std::wstring> out;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) && en)
    {
        IMMDeviceCollection* col = nullptr;
        UINT n = 0;
        if (SUCCEEDED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col)) && col && SUCCEEDED(col->GetCount(&n)))
            for (UINT i = 0; i < n && out.size() < 12; ++i)
            {
                IMMDevice* dev = nullptr;
                if (FAILED(col->Item(i, &dev)) || !dev) continue;
                IPropertyStore* store = nullptr;
                if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &store)) && store)
                {
                    PROPVARIANT v;
                    PropVariantInit(&v);
                    if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
                        out.push_back(v.pwszVal);
                    PropVariantClear(&v);
                    store->Release();
                }
                dev->Release();
            }
        if (col) col->Release();
        en->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return out;
}

// Alles, was den Frequenzgang formt (ohne Vorverstaerkung): Regler, Schalter, eigene und eingelesene Filterzeilen, Hoertest
static std::string ToneText(const Settings& s)
{
    std::string t;
    bool anyBand = false;
    for (int b = 0; b < kBands; ++b)
        if (s.gains[b] != 0)
            anyBand = true;
    if (anyBand)
    {
        t += "GraphicEQ: ";
        for (int b = 0; b < kBands; ++b)
        {
            if (b)
                t += "; ";
            t += Num(kFreqs[b]) + " " + Num(ClampGain(s.gains[b]));
        }
        t += "\r\n";
    }
    if (s.bass)
        t += "Filter: ON LSC Fc 110 Hz Gain 4 dB\r\n";
    if (s.voice)
    {
        t += "Filter: ON PK Fc 250 Hz Gain -2 dB Q 1.0\r\n";
        t += "Filter: ON PK Fc 3000 Hz Gain 3 dB Q 1.0\r\n";
    }
    if (s.night)
    {
        t += "Filter: ON LSC Fc 150 Hz Gain -6 dB\r\n";            // Tiefen runter: Bass dringt durch Waende
        t += "Filter: ON PK Fc 2800 Hz Gain 2 dB Q 1.0\r\n";       // Sprache etwas hoch
        t += "Filter: ON HSC Fc 7000 Hz Gain -3 dB\r\n";           // harte Hoehen (Knall, Zischen) daempfen
    }
    const int ld = ClampLevel(s.loud);
    if (ld > 0)
    {
        static const int lo[4] = { 0, 2, 3, 5 }, hi[4] = { 0, 1, 2, 3 };
        t += "Filter: ON LSC Fc 100 Hz Gain " + Num(lo[ld]) + " dB\r\n";      // Lautheits-Ausgleich: Tiefen und Hoehen hoch, die Mitten bleiben
        t += "Filter: ON HSC Fc 8000 Hz Gain " + Num(hi[ld]) + " dB\r\n";
    }
    if (s.steps)
    {
        t += "Filter: ON LSC Fc 120 Hz Gain -8 dB\r\n";          // Explosionen und Motoren
        t += "Filter: ON PK Fc 300 Hz Gain -3 dB Q 1.0\r\n";
        t += "Filter: ON PK Fc 2500 Hz Gain 4 dB Q 1.0\r\n";     // Schritte, Nachladen, Tueren
        t += "Filter: ON PK Fc 4500 Hz Gain 5 dB Q 1.2\r\n";
    }
    if (s.subsonic)
        t += "Filter: ON HP Fc 30 Hz\r\n";                                   // Tiefen-Schutz: nichts unter 30 Hz
    size_t n = 0;
    for (const std::string& line : s.extra)      // nur Zeilen, die wie eingelesene Filterzeilen aussehen (Schutz vor "Include:", "VSTPlugin:" usw.)
    {
        if (n++ >= kMaxExtraLines || !IsSafeFilterLine(line))
            continue;
        t += line + "\r\n";
    }
    if (HasHearing(s))
    {
        for (int e = 0; e < 2; ++e)                                          // Hoertest-Kurve: je Ohr eigene Filter
        {
            t += e ? "Channel: R\r\n" : "Channel: L\r\n";
            for (int i = 0; i < ::hear::kFreqCount; ++i)
                if (s.hear[e][i] != 0)
                    t += "Filter: ON PK Fc " + Num(::hear::kFreqs[i]) + " Hz Gain " + Num(std::clamp(s.hear[e][i], ::hear::kMinGain, ::hear::kMaxGain)) + " dB Q 1.4\r\n";
        }
        t += "Channel: all\r\n";
    }
    return t;
}

static std::string BuildMain(const Settings& s, const std::string& irFile, const std::string& stageFile, const std::string& fxFile, const std::string& compFile, const std::vector<int>& stageRates)
{
    std::string t = "# Duncan's Equalizer - wird automatisch erzeugt, bitte nicht von Hand aendern\r\n";
    if (!s.enabled)
        return t + "# Equalizer ist ausgeschaltet\r\n";
    const std::string tone = ToneText(s);
    const int balance = std::clamp(s.balance, -kMaxBalance, kMaxBalance);
    const int delay = std::clamp(s.delay, -kMaxDelay, kMaxDelay);
    const bool useIr = !irFile.empty() && IsSafeConfigPath(irFile);
    const bool useComp = (ClampComp(s.comp) > 0 || ClampHarm(s.harm) > 0 || ClampLevel(s.air) > 0) && !compFile.empty() && IsSafeConfigPath(compFile);
    const bool useStage = !stageFile.empty() && IsSafeConfigPath(stageFile) && StageActive(s.stage);
    const int cross = ClampCross(s.cross);
    const bool useCross = cross > 0 && !s.mono && !useStage;                 // bei Mono und im Raumklang ueberfluessig
    const int wd = ClampLevel(s.width), dg = ClampLevel(s.dialog);
    const bool useWidth = wd > 0 && !s.mono && !useStage;                    // Breite: bei Mono und im Raumklang ueberfluessig
    const bool useDialog = dg > 0;
    const bool useMs = useCross || useWidth || useDialog;
    if (tone.empty() && s.preamp == 0 && balance == 0 && delay == 0 && !s.mono && !useIr && !useStage && !useComp && !useMs)
        return t + "# Alle Regler stehen auf 0\r\n";
    // Faltung mit der Raumklang-Datei in der Abtastrate des Geraets
    auto convolve = [&](const std::string& file) {
        if (stageRates.empty())
            return "Convolution: " + file + "\r\n";
        std::string c = "If: sampleRate == " + Num(kStageSampleRate) + "\r\nConvolution: " + file + "\r\nEndIf:\r\n";
        for (int rate : stageRates)
            c += "If: sampleRate == " + Num(rate) + "\r\nConvolution: " + RateFile(file, rate) + "\r\nEndIf:\r\n";
        return c;
    };
    t += "If: stage != \"capture\"\r\n";                                     // nur die Wiedergabe; ohne das wirkt alles auch auf Mikrofone mit Equalizer APO
    if (TotalPreampDb(s) != 0)
        t += "Preamp: " + Num(TotalPreampDb(s)) + " dB\r\n";
    t += tone;
    if (useIr)
        t += "Convolution: " + irFile + "\r\n";                              // Raum-/Kopfhoerer-Korrektur aus der Impulsantwort
    if (s.mono)
        t += "Copy: L=0.5*L+0.5*R R=0.5*L+0.5*R\r\n";                       // beide Seiten gleich
    if (useStage && s.stage.surround)
    {
        // Virtuelles 7.1: nur wenn Windows 8 Kanaele liefert. Paare (L/R, RL/RR, SL/SR) werden zu Mitte/Seite, mit je einem Mono-Kanal der Impulsantwort gefaltet
        // und danach als Ohrsignale auf L und R gemischt. LFE dient als Zwischenspeicher. Jede Zeile liest nur Kanaele, die in derselben Zeile nicht geschrieben werden.
        t += "If: inputChannelCount == 8\r\n";
        t += "Copy: C=C+LFE\r\n";
        if (s.stage.upmix > 0)
        {
            // Stereo hochmischen: der Unterschied zwischen L und R (Raumanteil) geht auf die Seiten- und Hinterkanaele
            auto f = [](double v) { char b[32]; snprintf(b, sizeof b, "%.3f", v); return std::string(b); };
            const double u = std::clamp(s.stage.upmix, 0, 100) / 100.0;
            t += "Copy: SL=SL+" + f(0.5 * u) + "*L+-" + f(0.5 * u) + "*R SR=SR+" + f(0.5 * u) + "*R+-" + f(0.5 * u) + "*L\r\n";
            t += "Copy: RL=RL+" + f(0.35 * u) + "*L+-" + f(0.35 * u) + "*R RR=RR+" + f(0.35 * u) + "*R+-" + f(0.35 * u) + "*L\r\n";
        }
        const char* pairs[3][2] = { { "L", "R" }, { "RL", "RR" }, { "SL", "SR" } };
        for (const auto& p : pairs)
        {
            const std::string x = p[0], y = p[1];
            t += "Copy: LFE=0.5*" + x + "+-0.5*" + y + "\r\n";
            t += "Copy: " + x + "=0.5*" + x + "+0.5*" + y + "\r\n";
            t += "Copy: " + y + "=LFE\r\n";
        }
        t += convolve(stageFile);                                            // 8 Kanaele: Mitte vorn, Seite vorn, Center, leer, Mitte hinten, Seite hinten, Mitte seitlich, Seite seitlich
        t += "Copy: LFE=L+-1.0*R+RL+-1.0*RR+SL+-1.0*SR+C\r\n";
        t += "Copy: L=L+R+RL+RR+SL+SR+C\r\n";
        t += "Copy: R=LFE\r\n";
        t += "Copy: C=0.0 LFE=0.0 RL=0.0 RR=0.0 SL=0.0 SR=0.0\r\n";
        if (!fxFile.empty() && IsSafeConfigPath(fxFile) && SurroundFxActive(s.stage))
        {
            // Raum und Buehnenbreite: L/R (jetzt die Ohrsignale) zu Mitte/Seite, mit den zwei Mono-Kanaelen gefaltet, zurueck zu L/R
            t += "Copy: LFE=0.5*L+-0.5*R\r\nCopy: L=0.5*L+0.5*R\r\nCopy: R=LFE\r\n";
            t += "Channel: L R\r\n" + convolve(fxFile) + "Channel: all\r\n";
            t += "Copy: LFE=L+-1.0*R\r\nCopy: L=L+R\r\nCopy: R=LFE\r\nCopy: LFE=0.0\r\n";
        }
        t += "EndIf:\r\n";
    }
    else if (useStage && !fxFile.empty() && IsSafeConfigPath(fxFile))
    {
        // Raumklang als Mitte/Seite-Paar nur auf L und R: M=(L+R)/2, S=(L-R)/2, je ein Mono-Kanal gefaltet, danach L=M+S, R=M-S.
        // Das gilt fuer jede Kanalzahl (Stereo, 7.1) und kommt ohne Zwischenkanal aus. Jede Zeile schreibt nur einen Kanal, die Reihenfolge ist also egal.
        t += "Copy: L=L+R\r\nCopy: R=0.5*L+-1.0*R\r\nCopy: L=0.5*L\r\n";
        t += "Channel: L R\r\n" + convolve(fxFile) + "Channel: all\r\n";
        t += "Copy: L=L+R\r\nCopy: R=L+-2.0*R\r\n";
    }
    else if (useStage)
        t += convolve(stageFile);                                            // Raumklang: 4-Kanal-Impulsantwort (L->L, L->R, R->L, R->R)
    if (useStage && s.stage.level > 0)
        t += "Preamp: " + Num(std::clamp(s.stage.level, 0, kStageLevelMax)) + " dB\r\n";   // Ausgleich fuer den Pegelverlust des Raums
    if (useStage && s.stage.bass != 0)
        t += "Filter: ON LSC Fc 100 Hz Gain " + Num(std::clamp(s.stage.bass, -kStageToneMax, kStageToneMax)) + " dB\r\n";            // Bass im Raumklang
    if (useStage && s.stage.voice != 0)
        t += "Filter: ON PK Fc 2500 Hz Gain " + Num(std::clamp(s.stage.voice, -kStageToneMax, kStageToneMax)) + " dB Q 0.8\r\n";   // Dialog im Raumklang
    static const int dialogDb[4] = { 0, 2, 3, 5 };
    if (useMs)
    {
        // Mitte/Seite bilden (L = Mitte, R = Seite), dort Dialog, Breite und Crossfeed anwenden, zurueck zu L/R. Arbeitet nur auf L und R, gilt also fuer jede Kanalzahl.
        // Dialog: Mitte anheben (dort liegen die Stimmen). Breite: Seite lauter oder leiser. Crossfeed: Seite bei Tiefen leiser (ein Teil der Tiefen geht auf das andere Ohr).
        static const double widthG[4] = { 1.0, 1.25, 1.5, 0.6 };
        static const int crossDb[4] = { 0, -3, -6, -9 };
        t += "Copy: L=L+R\r\nCopy: R=0.5*L+-1.0*R\r\nCopy: L=0.5*L\r\n";
        if (useDialog)
            t += "Channel: L\r\nFilter: ON PK Fc 1800 Hz Gain " + Num(dialogDb[dg]) + " dB Q 0.8\r\nChannel: all\r\n";
        if (useWidth)
        {
            char b[48];
            snprintf(b, sizeof b, "Copy: R=%.2f*R\r\n", widthG[wd]);
            t += b;
        }
        if (useCross)
            t += "Channel: R\r\nFilter: ON LSC Fc 700 Hz Gain " + Num(crossDb[cross]) + " dB\r\nChannel: all\r\n";
        t += "Copy: L=L+R\r\nCopy: R=L+-2.0*R\r\n";
    }
    if (useDialog)                                                           // 5.1 und 7.1: die Sprache liegt im Center-Kanal
        for (int cc : { 6, 8 })
            t += "If: inputChannelCount == " + Num(cc) + "\r\nChannel: C\r\nFilter: ON PK Fc 1800 Hz Gain " + Num(dialogDb[dg]) + " dB Q 0.8\r\nChannel: all\r\nEndIf:\r\n";
    if (balance != 0)                                                        // die lautere Seite bleibt, die andere wird leiser
        t += std::string("Channel: ") + (balance < 0 ? "R" : "L") + "\r\nPreamp: -" + Num(std::abs(balance)) + " dB\r\nChannel: all\r\n";
    if (delay != 0)                                                          // die Seite, die spaeter kommen soll, wird verzoegert
        t += std::string("Channel: ") + (delay < 0 ? "L" : "R") + "\r\nDelay: " + Num(std::abs(delay)) + " ms\r\nChannel: all\r\n";
    if (useComp)                                                             // Kompressor zuletzt: gleicht den fertigen Klang an
        t += "Channel: L R\r\nVSTPlugin: Library \"" + compFile + "\"\r\nChannel: all\r\n";
    return t + "EndIf:\r\n";
}

std::wstring SettingsPath()
{
    wchar_t base[MAX_PATH] = {};
    wchar_t testDir[MAX_PATH] = {};
    const bool testRun = GetEnvironmentVariableW(L"DUNCANS_EQ_TESTDIR", testDir, MAX_PATH) > 0;   // Testlauf: eigene Einstellungen, nie die echten
    if (testRun)
        lstrcpynW(base, (std::wstring(testDir) + L"\\Local").c_str(), MAX_PATH);
    else if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, base)))
        return L"";
    const std::wstring dir = std::wstring(base) + L"\\DuncansEqualizer";
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    return dir + L"\\settings.txt";
}

bool SaveSettings(const Settings& s, const std::wstring& path)
{
    std::string t = std::string("enabled=") + (s.enabled ? "1" : "0") + "\r\nkeeprunning=" + (s.keepRunning ? "1" : "0") + "\r\nhotkeys=" + (s.hotkeys ? "1" : "0") + "\r\nspectrum=" + (s.spectrum ? "1" : "0") + "\r\nautogain=" + (s.autoGain ? "1" : "0") + "\r\nbass=" + (s.bass ? "1" : "0") +
                    "\r\nvoice=" + (s.voice ? "1" : "0") + "\r\nnight=" + (s.night ? "1" : "0") + "\r\ncomp=" + Num(ClampComp(s.comp)) + "\r\nharm=" + Num(ClampHarm(s.harm)) + "\r\nair=" + Num(ClampLevel(s.air)) + "\r\nloud=" + Num(ClampLevel(s.loud)) + "\r\ndialog=" + Num(ClampLevel(s.dialog)) + "\r\nwidth=" + Num(ClampLevel(s.width)) + "\r\nsubsonic=" + (s.subsonic ? "1" : "0") + "\r\ncross=" + Num(ClampCross(s.cross)) + "\r\nbalance=" + Num(std::clamp(s.balance, -kMaxBalance, kMaxBalance)) + "\r\nmono=" + (s.mono ? "1" : "0") + "\r\ndelay=" + Num(std::clamp(s.delay, -kMaxDelay, kMaxDelay)) + "\r\nmicfx=" + Num(ClampLevel(s.micFx)) + "\r\nmic=" + Num(s.micMode) + "\r\nmicdevice=" + ToUtf8(s.micDevice) + "\r\nir=" + ToUtf8(s.irPath) + "\r\nsteps=" + (s.steps ? "1" : "0") + "\r\nhear=" + HearText(s) + "\r\nstage=" + StageText(s.stage) + "\r\ngains=";
    for (int b = 0; b < kBands; ++b)
        t += (b ? "," : "") + Num(ClampGain(s.gains[b]));
    t += "\r\npreamp=" + Num(std::clamp(s.preamp, -kMaxGain, kMaxGain)) + "\r\napohint=" + (s.apoHint ? "1" : "0") + "\r\n";
    size_t n = 0;
    for (const std::string& l : s.extra)
        if (n < kMaxExtraLines && IsSafeFilterLine(l))
        {
            t += "extra=" + l + "\r\n";
            ++n;
        }
    return ReplaceFileBytes(path, t);
}

bool LoadSettings(Settings& s, const std::wstring& path)
{
    s = Settings{};
    std::string data;
    if (!ReadFileBytes(path, data))
        return false;
    size_t pos = 0;
    while (pos < data.size())
    {
        size_t e = data.find('\n', pos);
        if (e == std::string::npos)
            e = data.size();
        const std::string line = Trim(data.substr(pos, e - pos));
        pos = e + 1;
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = line.substr(0, eq), val = line.substr(eq + 1);
        if (key == "enabled") s.enabled = val == "1";
        else if (key == "keeprunning") s.keepRunning = val != "0";
        else if (key == "hotkeys") s.hotkeys = val != "0";
        else if (key == "spectrum") s.spectrum = val != "0";
        else if (key == "autogain") s.autoGain = val == "1";
        else if (key == "apohint") s.apoHint = val != "0";
        else if (key == "preamp") s.preamp = ClampGain(std::atoi(val.c_str()));
        else if (key == "extra") { if (s.extra.size() < kMaxExtraLines && IsSafeFilterLine(val)) s.extra.push_back(val); }
        else if (key == "bass") s.bass = val == "1";
        else if (key == "voice") s.voice = val == "1";
        else if (key == "night") s.night = val == "1";
        else if (key == "comp") s.comp = ClampComp(std::atoi(val.c_str()));
        else if (key == "air") s.air = ClampLevel(std::atoi(val.c_str()));
        else if (key == "width") s.width = ClampLevel(std::atoi(val.c_str()));
        else if (key == "steps") s.steps = val == "1";
        else if (key == "hear") ParseHear(val, s);
        else if (key == "subsonic") s.subsonic = val == "1";
        else if (key == "cross") s.cross = ClampCross(std::atoi(val.c_str()));
        else if (key == "balance") s.balance = std::clamp(std::atoi(val.c_str()), -kMaxBalance, kMaxBalance);
        else if (key == "mono") s.mono = val == "1";
        else if (key == "delay") s.delay = std::clamp(std::atoi(val.c_str()), -kMaxDelay, kMaxDelay);
        else if (key == "mic") s.micMode = std::clamp(std::atoi(val.c_str()), 0, 3);
        else if (key == "micfx") s.micFx = ClampLevel(std::atoi(val.c_str()));
        else if (key == "micdevice") s.micDevice = ToWide(val);
        else if (key == "ir") s.irPath = ToWide(val);
        else if (key == "stage") ParseStage(val, s.stage);
        else if (key == "gains")
        {
            size_t p = 0;
            for (int b = 0; b < kBands && p <= val.size(); ++b)
            {
                size_t c = val.find(',', p);
                if (c == std::string::npos)
                    c = val.size();
                s.gains[b] = ClampGain(std::atoi(val.substr(p, c - p).c_str()));
                p = c + 1;
            }
        }
    }
    return true;
}

std::wstring FindInstallDir()
{
    wchar_t buf[MAX_PATH] = {};
    DWORD size = sizeof(buf);
    HKEY key = nullptr;
    std::wstring found;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO", 0, KEY_READ | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS)
    {
        DWORD type = 0;
        if (RegQueryValueExW(key, L"InstallPath", nullptr, &type, reinterpret_cast<BYTE*>(buf), &size) == ERROR_SUCCESS && type == REG_SZ)
            found = buf;
        RegCloseKey(key);
    }
    if (found.empty())
    {
        wchar_t pf[MAX_PATH] = {};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROGRAM_FILES, nullptr, 0, pf)))
            found = std::wstring(pf) + L"\\EqualizerAPO";
    }
    while (!found.empty() && (found.back() == L'\\' || found.back() == L'/'))
        found.pop_back();
    return !found.empty() && DirExists(found + L"\\config") ? found : std::wstring();
}

// Raumklang-Datei schreiben (nur, wenn sie sich geaendert hat); 0 = ok, sonst GetLastError()
static DWORD WriteStageFile(const std::wstring& dest, const StageIr& ir, int rate)
{
    const std::string wav = rate == kStageSampleRate ? StageIrWav(ir) : StageIrWav(ResampleIr(ir, rate), rate);
    std::string have;
    return ReadFileBytes(dest, have) && have == wav ? 0 : WriteFileBytes(dest, wav);
}

// Plugin nach VSTPlugins kopieren, wenn es fehlt oder anders ist. false = Fehler. denied: Windows verweigert den Zugriff; use: es liegt ein (evtl. aelteres) Plugin dort
static bool InstallPlugin(const std::wstring& dll, bool& denied, bool& use)
{
    std::string have;
    use = true;
    if (ReadFileBytes(dll, have) && have == g_compDll)
        return true;
    const bool old = !have.empty();
    const DWORD e = WriteFileBytes(dll, g_compDll);
    if (e == ERROR_ACCESS_DENIED)
    {
        denied = true;
        use = old;
        return true;
    }
    return !e || e == ERROR_SHARING_VIOLATION;       // laeuft das alte Plugin noch im Audiodienst, bleibt es bis zum naechsten Mal
}

ApplyResult ApplyToDir(const std::wstring& installDir, const Settings& s, const std::vector<int>& outputRates)
{
    if (installDir.empty() || !DirExists(installDir + L"\\config"))
        return ApplyResult::NotInstalled;
    const std::wstring cfgDir = installDir + L"\\config";
    std::vector<int> rates;                          // Abtastraten ausser 48 kHz, fuer die eigene Raumklang-Dateien gebraucht werden
    if (s.enabled && StageActive(s.stage))
        for (int r : outputRates)
            if (r != kStageSampleRate && r >= kMinIrRate && r <= kMaxIrRate && std::find(rates.begin(), rates.end(), r) == rates.end())
                rates.push_back(r);
    bool pluginDenied = false;

    // 0. Impulsantwort: Kopie mit festem ASCII-Namen in den config-Ordner (APO liest sie von dort; Pfade mit Umlauten gehen so auch)
    std::string irAbs;
    if (s.enabled && !s.irPath.empty())
    {
        std::wstring why;
        const std::wstring dest = cfgDir + L"\\" + kIrCopyName;
        if (CheckImpulseFile(s.irPath, why))
        {
            WIN32_FILE_ATTRIBUTE_DATA a{}, b{};
            const bool same = GetFileAttributesExW(s.irPath.c_str(), GetFileExInfoStandard, &a) && GetFileAttributesExW(dest.c_str(), GetFileExInfoStandard, &b) &&
                              a.nFileSizeHigh == b.nFileSizeHigh && a.nFileSizeLow == b.nFileSizeLow && CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime) == 0;
            if (!same && !CopyFileW(s.irPath.c_str(), dest.c_str(), FALSE))
            {
                const DWORD e = GetLastError();
                return e == ERROR_ACCESS_DENIED ? ApplyResult::AccessDenied : ApplyResult::Failed;
            }
            bool ascii = true;
            for (wchar_t c : dest)
                if (c > 126 || c < 32)
                    ascii = false;
            if (ascii)
                irAbs = ToUtf8(dest);
        }
    }

    // 0b. Raumklang: Impulsantwort berechnen und in den config-Ordner schreiben (nur, wenn sie sich geaendert hat)
    std::string stageAbs;
    {
        const std::wstring dest = cfgDir + L"\\" + kStageIrName;
        if (s.enabled && StageActive(s.stage))
        {
            const StageIr ir = BuildStageIr(s.stage);
            DWORD e = WriteStageFile(dest, ir, kStageSampleRate);
            if (s.stage.surround)                    // Stereo nutzt nur die Mitte/Seite-Datei weiter unten
                for (size_t i = 0; i < rates.size() && !e; ++i)
                    e = WriteStageFile(ToWide(RateFile(ToUtf8(dest), rates[i])), ir, rates[i]);
            if (e)
                return e == ERROR_ACCESS_DENIED ? ApplyResult::AccessDenied : ApplyResult::Failed;
            bool ascii = true;
            for (wchar_t c : dest)
                if (c > 126 || c < 32)
                    ascii = false;
            if (ascii)
                stageAbs = ToUtf8(dest);
        }
        else
            DeleteFileW(dest.c_str());          // nicht mehr gebraucht (ohne Rechte bleibt sie, wird aber nicht benutzt)
    }

    // 0c. Surround: Raum/Buehnenbreite als zweite Datei
    std::string fxAbs;
    {
        const std::wstring dest = cfgDir + L"\\" + kStageFxName;
        const bool fxSurround = s.enabled && SurroundFxActive(s.stage), fxStereo = s.enabled && !s.stage.surround && StageActive(s.stage);
        if (fxSurround || fxStereo)
        {
            const StageIr ir = fxSurround ? BuildSurroundFxIr(s.stage) : BuildStereoFxIr(s.stage);
            DWORD e = WriteStageFile(dest, ir, kStageSampleRate);
            for (size_t i = 0; i < rates.size() && !e; ++i)
                e = WriteStageFile(ToWide(RateFile(ToUtf8(dest), rates[i])), ir, rates[i]);
            if (e)
                return e == ERROR_ACCESS_DENIED ? ApplyResult::AccessDenied : ApplyResult::Failed;
            bool ascii = true;
            for (wchar_t c : dest)
                if (c > 126 || c < 32)
                    ascii = false;
            if (ascii)
                fxAbs = ToUtf8(dest);
        }
        else
            DeleteFileW(dest.c_str());
    }

    // 0d. Kompressor: Plugin in den VST-Ordner von APO legen (nur wenn es fehlt oder anders ist) und die Stufe als Einstellungsdatei schreiben
    std::string compAbs;
    if (s.enabled && (ClampComp(s.comp) > 0 || ClampHarm(s.harm) > 0 || ClampLevel(s.air) > 0) && !g_compDll.empty())
    {
        const std::wstring vstDir = installDir + L"\\VSTPlugins";
        CreateDirectoryW(vstDir.c_str(), nullptr);
        const std::wstring dll = vstDir + L"\\" + kCompDllName;
        bool use = false;
        if (!InstallPlugin(dll, pluginDenied, use))
            return ApplyResult::Failed;
        const std::string ini = CompIniText(s.comp, s.harm, s.air);
        std::string haveIni;
        if (!ReadFileBytes(cfgDir + L"\\" + kCompIniName, haveIni) || haveIni != ini)
        {
            const DWORD e = WriteFileBytes(cfgDir + L"\\" + kCompIniName, ini);
            if (e)
                return e == ERROR_ACCESS_DENIED ? ApplyResult::AccessDenied : ApplyResult::Failed;
        }
        bool ascii = true;
        for (wchar_t c : dll)
            if (c > 126 || c < 32)
                ascii = false;
        if (ascii && use)
            compAbs = ToUtf8(dll);
    }

    // 0e. Mikrofon-Veredelung: eine Kopie des Plugins unter eigenem Namen (liest duncans-mic.ini) und die Stufe als Einstellungsdatei
    std::string micAbs;
    if (ClampLevel(s.micFx) > 0 && !MicDeviceKey(s.micDevice).empty() && !g_compDll.empty())
    {
        const std::wstring vstDir = installDir + L"\\VSTPlugins";
        CreateDirectoryW(vstDir.c_str(), nullptr);
        const std::wstring dll = vstDir + L"\\" + kMicDllName;
        bool use = false;
        if (!InstallPlugin(dll, pluginDenied, use))
            return ApplyResult::Failed;
        const std::string ini = MicIniText(s.micFx);
        std::string haveIni;
        if (!ReadFileBytes(cfgDir + L"\\" + kMicIniName, haveIni) || haveIni != ini)
        {
            const DWORD e = WriteFileBytes(cfgDir + L"\\" + kMicIniName, ini);
            if (e)
                return e == ERROR_ACCESS_DENIED ? ApplyResult::AccessDenied : ApplyResult::Failed;
        }
        bool ascii = true;
        for (wchar_t c : dll)
            if (c > 126 || c < 32)
                ascii = false;
        if (ascii && use)
            micAbs = ToUtf8(dll);
    }

    // 1. unsere Datei
    DWORD err = WriteFileBytes(cfgDir + L"\\" + kConfigFile, BuildConfig(s, irAbs, stageAbs, fxAbs, compAbs, micAbs, rates));
    if (err == ERROR_ACCESS_DENIED || err == ERROR_SHARING_VIOLATION)
        return err == ERROR_ACCESS_DENIED ? ApplyResult::AccessDenied : ApplyResult::Failed;
    if (err)
        return ApplyResult::Failed;
    {   // Raumklang-Dateien fuer Abtastraten, die gerade nicht gebraucht werden, aufraeumen (erst jetzt: vorher zeigte die alte Konfiguration noch darauf)
        std::vector<std::wstring> keep = { LowerW(kStageFxName) };
        for (int r : rates)
        {
            keep.push_back(LowerW(ToWide(RateFile(ToUtf8(kStageFxName), r))));
            if (s.stage.surround)
                keep.push_back(LowerW(ToWide(RateFile(ToUtf8(kStageIrName), r))));
        }
        WIN32_FIND_DATAW fd{};
        const HANDLE f = FindFirstFileW((cfgDir + L"\\duncans-room-*.wav").c_str(), &fd);
        if (f != INVALID_HANDLE_VALUE)
        {
            do
                if (std::find(keep.begin(), keep.end(), LowerW(fd.cFileName)) == keep.end())
                    DeleteFileW((cfgDir + L"\\" + fd.cFileName).c_str());
            while (FindNextFileW(f, &fd));
            FindClose(f);
        }
    }

    // 2. Include-Zeile in config.txt (nur anhaengen, vorhandenen Inhalt nie veraendern)
    const std::wstring mainPath = cfgDir + L"\\config.txt";
    std::string main;
    ReadFileBytes(mainPath, main);
    if (main.size() >= 2 && static_cast<unsigned char>(main[0]) == 0xFF && static_cast<unsigned char>(main[1]) == 0xFE)
        return ApplyResult::Failed;     // UTF-16: nicht anfassen
    const std::string includeLine = "Include: duncans-equalizer.txt";
    size_t pos = 0;
    bool has = false;
    while (pos < main.size())
    {
        size_t e = main.find('\n', pos);
        if (e == std::string::npos)
            e = main.size();
        if (Trim(main.substr(pos, e - pos)) == includeLine)
            has = true;
        pos = e + 1;
    }
    if (!has)
    {
        if (!main.empty() && main.back() != '\n')
            main += "\r\n";
        main += includeLine + "\r\n";
        err = WriteFileBytes(mainPath, main);
        if (err == ERROR_ACCESS_DENIED)
            return ApplyResult::AccessDenied;
        if (err)
            return ApplyResult::Failed;
    }
    return pluginDenied ? ApplyResult::PluginDenied : ApplyResult::Applied;
}

// Die zwei Zeilen der Beispiel-Einstellung: 1 = Vorverstaerkung, 2 = Beispiel-Filter, 0 = etwas anderes
static int ApoExampleLine(const std::string& raw)
{
    const std::string l = Trim(raw);
    return l == "Preamp: -6 dB" ? 1 : l == "Include: example.txt" ? 2 : 0;
}

bool HasApoExample(const std::string& text)
{
    int found = 0;
    for (size_t pos = 0; pos < text.size();)
    {
        const size_t e = std::min(text.find('\n', pos), text.size());
        found |= ApoExampleLine(text.substr(pos, e - pos));
        pos = e + 1;
    }
    return found == 3;                               // nur beide zusammen sind die Beispiel-Einstellung; eine einzelne Zeile kann vom Nutzer stammen
}

std::string DisableApoExample(const std::string& text)
{
    if (!HasApoExample(text))
        return text;
    std::string out;
    for (size_t pos = 0; pos < text.size();)
    {
        const size_t e = std::min(text.find('\n', pos), text.size() - 1) + 1;      // mit Zeilenende
        const std::string line = text.substr(pos, e - pos);
        out += (ApoExampleLine(line) ? "# " : "") + line;
        pos = e;
    }
    return out;
}

bool ApoExampleActive(const std::wstring& installDir)
{
    std::string text;
    return !installDir.empty() && ReadFileBytes(installDir + L"\\config\\config.txt", text) && HasApoExample(text);
}

ApplyResult RemoveApoExample(const std::wstring& installDir)
{
    const std::wstring path = installDir + L"\\config\\config.txt";
    std::string text;
    if (installDir.empty() || !ReadFileBytes(path, text))
        return ApplyResult::NotInstalled;
    if (!HasApoExample(text))
        return ApplyResult::Applied;
    const DWORD e = WriteFileBytes(path, DisableApoExample(text));
    return !e ? ApplyResult::Applied : e == ERROR_ACCESS_DENIED ? ApplyResult::AccessDenied : ApplyResult::Failed;
}

std::wstring CleanName(std::wstring name)
{
    std::wstring out;
    for (wchar_t c : name)
    {
        if (c < 32 || c == L'=' || c == L'[' || c == L']' || c == L'\t')
            continue;
        out += c;
    }
    while (!out.empty() && out.front() == L' ') out.erase(out.begin());
    while (!out.empty() && out.back() == L' ') out.pop_back();
    if (out.size() > kMaxNameLen)
        out.resize(kMaxNameLen);
    while (!out.empty() && out.back() == L' ') out.pop_back();
    return out;
}

int FindProfile(const std::vector<Profile>& list, const std::wstring& name)
{
    const std::wstring key = LowerW(name);
    for (size_t i = 0; i < list.size(); ++i)
        if (LowerW(list[i].name) == key)
            return static_cast<int>(i);
    return -1;
}

int TemplateCount() { return 4; }
const wchar_t* TemplateName(int i)
{
    static const wchar_t* const n[4] = { L"Film", L"Musik", L"Spiele", L"Nacht" };
    return n[i < 0 || i > 3 ? 0 : i];
}
const wchar_t* TemplateHint(int i)
{
    static const wchar_t* const h[4] = { L"Dialoge klar, laute Stellen leiser", L"Voller Bass, ausgewogener Klang", L"Klare Ortung, breite Bühne", L"Leise für Nachbarn, Dialoge verständlich" };
    return h[i < 0 || i > 3 ? 0 : i];
}
void ApplyTemplate(Settings& s, int i)
{
    for (int b = 0; b < kBands; ++b) s.gains[b] = 0;
    s.preamp = 0; s.bass = false; s.voice = false; s.night = false; s.subsonic = false; s.steps = false;
    s.comp = s.harm = s.air = s.loud = s.dialog = s.width = s.cross = 0;
    auto preset = [&](const wchar_t* name) {
        for (int k = 0; k < PresetCount(); ++k)
            if (std::wstring(PresetAt(k).name) == name)
                for (int b = 0; b < kBands; ++b) s.gains[b] = PresetAt(k).gains[b];
    };
    switch (i)
    {
    case 0: preset(L"Film"); s.comp = 1; break;
    case 1: preset(L"Musik"); break;
    case 2: preset(L"Spiele"); s.width = 1; break;
    default: s.night = true; s.comp = 2; s.subsonic = true; break;
    }
}
std::vector<std::wstring> TemplateApps(int i)
{
    switch (i)
    {
    case 0: return { L"vlc", L"mpc-hc64", L"mpc-hc", L"mpc-be64", L"mpc-be", L"potplayermini64", L"potplayermini", L"kodi" };
    case 1: return { L"spotify", L"itunes", L"foobar2000", L"musicbee", L"aimp", L"tidal", L"deezer", L"winamp" };
    default: return {};
    }
}

int ProfileForDevice(const std::vector<Profile>& list, const std::wstring& device)
{
    if (device.empty())
        return -1;
    const std::wstring key = LowerW(device);
    for (size_t i = 0; i < list.size(); ++i)
        if (!list[i].device.empty() && LowerW(list[i].device) == key)
            return static_cast<int>(i);
    return -1;
}

std::wstring ProfilesPath()
{
    const std::wstring p = SettingsPath();
    const size_t s = p.find_last_of(L'\\');
    return s == std::wstring::npos ? L"" : p.substr(0, s) + L"\\profiles.txt";
}

static std::string AppsLine(const Profile& p)
{
    std::string out;
    size_t n = 0;
    for (const std::wstring& a : p.apps)
    {
        std::string u = ToUtf8(a);
        if (u.empty() || u.find(',') != std::string::npos || u.find('\r') != std::string::npos || u.find('\n') != std::string::npos || n >= kMaxProfileApps)
            continue;
        out += (n ? "," : "") + u;
        ++n;
    }
    return out;
}

int ProfileForApps(const std::vector<Profile>& list, const std::vector<std::wstring>& activeKeys, int preferred)
{
    auto matches = [&](const Profile& p) {
        for (const std::wstring& a : p.apps)
            for (const std::wstring& k : activeKeys)
                if (!a.empty() && LowerW(a) == LowerW(k))
                    return true;
        return false;
    };
    if (preferred >= 0 && preferred < static_cast<int>(list.size()) && matches(list[static_cast<size_t>(preferred)]))
        return preferred;
    for (size_t i = 0; i < list.size(); ++i)
        if (matches(list[i]))
            return static_cast<int>(i);
    return -1;
}

static std::string ProfileBlock(const Profile& p, bool withDevice)
{
    std::string t = "[profile]\r\nname=" + ToUtf8(p.name) + "\r\ndevice=" + (withDevice ? ToUtf8(p.device) : std::string()) + "\r\napps=" + (withDevice ? AppsLine(p) : std::string()) + "\r\nbass=" + (p.s.bass ? "1" : "0") +
                    "\r\nvoice=" + (p.s.voice ? "1" : "0") + "\r\nnight=" + (p.s.night ? "1" : "0") + "\r\ncomp=" + Num(ClampComp(p.s.comp)) + "\r\nharm=" + Num(ClampHarm(p.s.harm)) + "\r\nair=" + Num(ClampLevel(p.s.air)) + "\r\nloud=" + Num(ClampLevel(p.s.loud)) + "\r\ndialog=" + Num(ClampLevel(p.s.dialog)) + "\r\nwidth=" + Num(ClampLevel(p.s.width)) + "\r\nsubsonic=" + (p.s.subsonic ? "1" : "0") + "\r\ncross=" + Num(ClampCross(p.s.cross)) + "\r\nbalance=" + Num(std::clamp(p.s.balance, -kMaxBalance, kMaxBalance)) + "\r\nmono=" + (p.s.mono ? "1" : "0") + "\r\ndelay=" + Num(std::clamp(p.s.delay, -kMaxDelay, kMaxDelay)) +
                    (withDevice && !p.s.irPath.empty() ? "\r\nir=" + ToUtf8(p.s.irPath) : std::string()) + "\r\nsteps=" + (p.s.steps ? "1" : "0") + "\r\nhear=" + HearText(p.s) + "\r\nstage=" + StageText(p.s.stage) + "\r\npreamp=" + Num(std::clamp(p.s.preamp, -kMaxGain, kMaxGain)) + "\r\ngains=";
    for (int b = 0; b < kBands; ++b)
        t += (b ? "," : "") + Num(ClampGain(p.s.gains[b]));
    t += "\r\n";
    size_t n = 0;
    for (const std::string& l : p.s.extra)
        if (n < kMaxExtraLines && IsSafeFilterLine(l))
        {
            t += "extra=" + l + "\r\n";
            ++n;
        }
    return t;
}

bool SaveProfiles(const std::vector<Profile>& list, int active, const std::wstring& path)
{
    std::string t;
    if (active >= 0 && active < static_cast<int>(list.size()))
        t += "active=" + ToUtf8(list[static_cast<size_t>(active)].name) + "\r\n";
    for (const Profile& p : list)
        t += ProfileBlock(p, true);
    return ReplaceFileBytes(path, t);
}

std::string ProfileToText(const Profile& p)
{
    return "# Duncan's Equalizer - Profil (Textdatei, kann in Duncan's Equalizer unter \"Teilen\" geladen werden)\r\n" + ProfileBlock(p, false);
}

std::wstring UniqueProfileName(const std::vector<Profile>& list, const std::wstring& wanted)
{
    const std::wstring base = CleanName(wanted);
    if (base.empty())
        return base;
    if (FindProfile(list, base) < 0)
        return base;
    for (int n = 2; n < 100; ++n)
    {
        const std::wstring suffix = L" (" + std::to_wstring(n) + L")";
        std::wstring cand = (base.size() + suffix.size() > kMaxNameLen ? base.substr(0, kMaxNameLen - suffix.size()) : base) + suffix;
        if (FindProfile(list, cand) < 0)
            return cand;
    }
    return std::wstring();
}

bool ProfileFromText(const std::string& text, Profile& out)
{
    if (text.size() > 64 * 1024)
        return false;
    std::vector<Profile> list;
    int active = 0;
    if (!ParseProfiles(text, list, active) || list.empty())
        return false;
    out = list[0];
    out.device.clear();
    out.apps.clear();
    out.s.irPath.clear();           // Dateipfade gehoeren zu diesem PC und werden nie weitergegeben
    return true;
}

bool LoadProfiles(std::vector<Profile>& list, int& active, const std::wstring& path)
{
    list.clear();
    active = 0;
    std::string data;
    if (!ReadFileBytes(path, data))
        return false;
    return ParseProfiles(data, list, active);
}

bool ParseProfiles(const std::string& data, std::vector<Profile>& list, int& active)
{
    list.clear();
    active = 0;
    std::wstring activeName;
    size_t pos = 0;
    while (pos < data.size())
    {
        size_t e = data.find('\n', pos);
        if (e == std::string::npos)
            e = data.size();
        const std::string line = Trim(data.substr(pos, e - pos));
        pos = e + 1;
        if (line == "[profile]")
        {
            if (list.size() < static_cast<size_t>(kMaxProfiles))
                list.emplace_back();
            else
                break;
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = line.substr(0, eq), val = line.substr(eq + 1);
        if (list.empty())
        {
            if (key == "active")
                activeName = ToWide(val);
            continue;
        }
        Profile& p = list.back();
        if (key == "name") p.name = CleanName(ToWide(val));
        else if (key == "device") p.device = ToWide(val);
        else if (key == "apps")
        {
            p.apps.clear();
            size_t q = 0;
            while (q <= val.size() && p.apps.size() < kMaxProfileApps)
            {
                size_t c = val.find(',', q);
                if (c == std::string::npos)
                    c = val.size();
                const std::wstring a = LowerW(ToWide(Trim(val.substr(q, c - q))));
                if (!a.empty() && a.size() <= 64)
                    p.apps.push_back(a);
                q = c + 1;
            }
        }
        else if (key == "bass") p.s.bass = val == "1";
        else if (key == "voice") p.s.voice = val == "1";
        else if (key == "night") p.s.night = val == "1";
        else if (key == "comp") p.s.comp = ClampComp(std::atoi(val.c_str()));
        else if (key == "air") p.s.air = ClampLevel(std::atoi(val.c_str()));
        else if (key == "width") p.s.width = ClampLevel(std::atoi(val.c_str()));
        else if (key == "steps") p.s.steps = val == "1";
        else if (key == "hear") ParseHear(val, p.s);
        else if (key == "subsonic") p.s.subsonic = val == "1";
        else if (key == "cross") p.s.cross = ClampCross(std::atoi(val.c_str()));
        else if (key == "balance") p.s.balance = std::clamp(std::atoi(val.c_str()), -kMaxBalance, kMaxBalance);
        else if (key == "mono") p.s.mono = val == "1";
        else if (key == "delay") p.s.delay = std::clamp(std::atoi(val.c_str()), -kMaxDelay, kMaxDelay);
        else if (key == "ir") p.s.irPath = ToWide(val);
        else if (key == "stage") ParseStage(val, p.s.stage);
        else if (key == "preamp") p.s.preamp = std::clamp(std::atoi(val.c_str()), -kMaxGain, kMaxGain);
        else if (key == "extra") { if (p.s.extra.size() < kMaxExtraLines && IsSafeFilterLine(val)) p.s.extra.push_back(val); }
        else if (key == "gains")
        {
            size_t q = 0;
            for (int b = 0; b < kBands && q <= val.size(); ++b)
            {
                size_t c = val.find(',', q);
                if (c == std::string::npos)
                    c = val.size();
                p.s.gains[b] = ClampGain(std::atoi(val.substr(q, c - q).c_str()));
                q = c + 1;
            }
        }
    }
    // Profile ohne Namen oder mit doppeltem Namen entfernen
    std::vector<Profile> clean;
    for (const Profile& p : list)
        if (!p.name.empty() && FindProfile(clean, p.name) < 0)
            clean.push_back(p);
    list.swap(clean);
    if (list.empty())
        return false;
    const int idx = FindProfile(list, activeName);
    active = idx >= 0 ? idx : 0;
    return true;
}

std::vector<std::string> ParseFilterFile(const std::string& text, int& ignored)
{
    std::vector<std::string> out;
    ignored = 0;
    size_t pos = 0;
    while (pos < text.size())
    {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos)
            e = text.size();
        std::string line = Trim(text.substr(pos, e - pos));
        pos = e + 1;
        if (line.empty() || line[0] == '#')
            continue;
        std::string norm;
        if (line.compare(0, 7, "Preamp:") == 0)
            norm = line;
        else if (line.compare(0, 11, "GraphicEQ: ") == 0)
        {
            bool haveGraphic = false;
            for (const std::string& o : out)
                if (o.compare(0, 11, "GraphicEQ: ") == 0)
                    haveGraphic = true;
            if (!haveGraphic)
                norm = line;
        }
        else if (line.compare(0, 6, "Filter") == 0)
        {
            const size_t colon = line.find(':');
            bool ok = colon != std::string::npos;
            for (size_t i = 6; ok && i < colon; ++i)
                if (!(line[i] == ' ' || (line[i] >= '0' && line[i] <= '9')))
                    ok = false;
            if (ok)
                norm = "Filter:" + line.substr(colon + 1);
        }
        if (!norm.empty() && IsSafeFilterLine(norm) && out.size() < kMaxExtraLines)
            out.push_back(norm);
        else
            ++ignored;
    }
    return out;
}

Settings BypassSettings(const Settings& s)
{
    // Original hoeren, aber ungefaehr gleich laut: nur die Vorverstaerkung bleibt (automatische, eigene und die aus Dateien)
    const double total = std::clamp(TotalPreampDb(s) + ExtraPreampDb(s), -30.0, 12.0);
    Settings b;
    b.enabled = true;
    if (std::fabs(total) >= 0.05)
        b.extra.push_back("Preamp: " + Num(static_cast<int>(std::lround(total))) + " dB");
    return b;
}

std::wstring DefaultOutputName()
{
    std::wstring name;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) && en)
    {
        IMMDevice* dev = nullptr;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)) && dev)
        {
            IPropertyStore* store = nullptr;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &store)) && store)
            {
                PROPVARIANT v;
                PropVariantInit(&v);
                if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
                    name = v.pwszVal;
                PropVariantClear(&v);
                store->Release();
            }
            dev->Release();
        }
        en->Release();
    }
    if (SUCCEEDED(init))
        CoUninitialize();
    return name;
}

ApoState ClassifyApo(const std::vector<std::wstring>& fxValues, int disableSysFx)
{
    static const std::wstring clsid = L"{EACD2258-FCAC-4FF4-B36D-419E924A6D79}";      // Equalizer APO
    bool has = false;
    for (const std::wstring& v : fxValues)
    {
        std::wstring u = v;
        for (wchar_t& c : u) c = static_cast<wchar_t>(std::towupper(c));
        if (u.find(clsid) != std::wstring::npos)
            has = true;
    }
    if (!has)
        return ApoState::NotInstalled;
    return disableSysFx == 1 ? ApoState::EnhancementsOff : ApoState::Active;
}

std::wstring EndpointGuid(const std::wstring& id)
{
    const size_t dot = id.rfind(L'.');
    if (dot == std::wstring::npos)
        return std::wstring();
    const std::wstring g = id.substr(dot + 1);
    return g.size() == 38 && g.front() == L'{' && g.back() == L'}' ? g : std::wstring();
}

DeviceDiag DiagnoseDefaultDevice()
{
    DeviceDiag d;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) && en)
    {
        IMMDevice* dev = nullptr;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)) && dev)
        {
            LPWSTR id = nullptr;
            if (SUCCEEDED(dev->GetId(&id)) && id)
            {
                d.id = id;
                CoTaskMemFree(id);
            }
            IPropertyStore* store = nullptr;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &store)) && store)
            {
                PROPVARIANT v;
                PropVariantInit(&v);
                if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
                    d.name = v.pwszVal;
                PropVariantClear(&v);
                store->Release();
            }
            dev->Release();
        }
        en->Release();
    }
    if (SUCCEEDED(init))
        CoUninitialize();
    const std::wstring guid = EndpointGuid(d.id);
    if (guid.empty())
        return d;
    const std::wstring base = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render\\" + guid;
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, (base + L"\\FxProperties").c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS)
        return d;                                                       // Geraet nicht lesbar: unbekannt
    std::vector<std::wstring> values;
    for (DWORD i = 0; i < 200; ++i)
    {
        wchar_t name[256];
        BYTE data[1024];
        DWORD nl = 256, dl = sizeof(data), type = 0;
        const LONG r = RegEnumValueW(k, i, name, &nl, nullptr, &type, data, &dl);
        if (r == ERROR_NO_MORE_ITEMS)
            break;
        if (r == ERROR_SUCCESS && type == REG_SZ && dl >= 2)
            values.push_back(std::wstring(reinterpret_cast<wchar_t*>(data), dl / 2));
    }
    RegCloseKey(k);
    int disable = -1;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, (base + L"\\Properties").c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &k) == ERROR_SUCCESS)
    {
        DWORD v = 0, sz = sizeof(v), type = 0;
        if (RegQueryValueExW(k, L"{e4870e26-3cc5-4cd2-ba46-ca0a9a70ed04},5", nullptr, &type, reinterpret_cast<BYTE*>(&v), &sz) == ERROR_SUCCESS && type == REG_DWORD)
            disable = static_cast<int>(v);
        else
            disable = 0;
        RegCloseKey(k);
    }
    d.state = ClassifyApo(values, disable);
    return d;
}

bool GetAutostart(const wchar_t* valueName)
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS)
        return false;
    const bool exists = RegQueryValueExW(k, valueName, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    RegCloseKey(k);
    return exists;
}

bool SetAutostart(bool on, const std::wstring& exePath, const wchar_t* valueName)
{
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return false;
    LONG r;
    if (on)
    {
        const std::wstring cmd = L"\"" + exePath + L"\" --background";
        r = RegSetValueExW(k, valueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()), static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    }
    else
    {
        r = RegDeleteValueW(k, valueName);
        if (r == ERROR_FILE_NOT_FOUND)
            r = ERROR_SUCCESS;
    }
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

}  // namespace eq
