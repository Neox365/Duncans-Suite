// grundlagen.inc - Kategorien, Auto-Clean, Einstellungen (Registry), Schutzliste (Teil von Download-Cleaner.cpp, wird dort eingebunden).
// ---- Kategorien ----
enum { CAT_DL, CAT_TEMP, CAT_SYS, CAT_BROWSER, CAT_N };
static const wchar_t* kCatName[CAT_N] = {L"Downloads", L"Temp-Dateien", L"Systemdateien", L"Browser-Cache"};
static const wchar_t* kCatNote[CAT_N] = {L"landet im Papierkorb", L"wird endgültig gelöscht",
                                         L"Vorschau-Cache, Berichte",
                                         L"Zwischenspeicher"};
static const wchar_t* kCatGlyph0[3] = {L"", L"", L""};  // Segoe MDL2 Assets
// Symbol und Farbe pro Kachel der Uebersicht: 0..3 = Kategorien, 4 = Laufwerke, 5 = Autostart
static const wchar_t* kCatGlyph[8] = {kCatGlyph0[0], kCatGlyph0[1], kCatGlyph0[2], L"\xE774", L"\xEDA2", L"\xE7E8", L"\xE71D", L"\xE964"};  // E774 Globus, EDA2 Festplatte, E7E8 Ein/Aus
static const COLORREF kCatColor[8] = {RGB(59, 130, 246), RGB(249, 115, 22), RGB(168, 85, 247), RGB(20, 184, 166), RGB(234, 179, 8), RGB(236, 72, 153), RGB(99, 102, 241), RGB(14, 165, 233)};

static fs::path KnownFolder(const KNOWNFOLDERID& id) {
    PWSTR raw = nullptr;
    fs::path result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw))) result = raw;
    CoTaskMemFree(raw);
    return result;
}

// Inhalt eines Ordners, ohne Ausnahme bei einem Lesefehler. (Eine Range-for-Schleife ueber fs::directory_iterator wirft beim Weitergehen,
// wenn der Ordner waehrenddessen verschwindet; der error_code gilt dort nur fuer das Oeffnen.)
static std::vector<fs::directory_entry> DirEntries(const fs::path& dir) {
    std::vector<fs::directory_entry> v;
    std::error_code ec;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) v.push_back(*it);
    return v;
}

// Programme aus dem Systemordner immer mit vollem Pfad starten: Ein blosser Name wuerde zuerst im Ordner des Programms
// (z. B. Downloads) gesucht, und dort koennte jemand eine eigene powershell.exe oder notepad.exe ablegen.
static std::wstring SystemFile(const wchar_t* rel) {
    wchar_t dir[MAX_PATH];
    const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    return (n && n < MAX_PATH) ? std::wstring(dir) + L"\\" + rel : std::wstring(rel);
}

static fs::path StateFile() {
    fs::path dir = KnownFolder(FOLDERID_LocalAppData) / L"DownloadsCleaner";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return dir / L"last_run.txt";
}

// ---- Auto-Clean (alle 30 Tage) ein- oder ausschalten: eine Marker-Datei bedeutet "aus" ----
static fs::path AutoOffFlag() { return StateFile().parent_path() / L"auto_off.flag"; }
static bool AutoCleanOn() { std::error_code ec; return !fs::exists(AutoOffFlag(), ec); }
static void SetAutoClean(bool on) {
    std::error_code ec;
    if (on) fs::remove(AutoOffFlag(), ec);
    else std::ofstream{AutoOffFlag()} << 1;
}

// ---- Einstellungen: kleine Ein/Aus-Schalter in der Registry (HKCU\Software\DuncansTidy) ----
static const wchar_t* kSettingsKey = L"Software\\DuncansTidy";

// Zahlen-Einstellungen (REG_DWORD): Auto-Clean-Intervall in Tagen (Standard 30) und Groessengrenze in MB (0 = alles loeschen)
static int GetInt(const wchar_t* name, int def) {
    DWORD v = 0, n = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, name, RRF_RT_REG_DWORD, nullptr, &v, &n) != ERROR_SUCCESS) return def;
    return (int)v;
}
static void SetInt(const wchar_t* name, int value) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    DWORD v = (DWORD)value;
    RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&v, sizeof v);
    RegCloseKey(k);
}
static bool GetFlag(const wchar_t* name, bool def) { return GetInt(name, def ? 1 : 0) != 0; }
static void SetFlag(const wchar_t* name, bool on) { SetInt(name, on ? 1 : 0); }
static int AutoDays() { return std::clamp(GetInt(L"AutoDays", 30), 1, 365); }
static int KeepBelowMB() { return std::clamp(GetInt(L"KeepBelowMB", 0), 0, 100000); }
static int KeepNewDays() { return std::clamp(GetInt(L"KeepNewDays", 7), 0, 365); }  // so lange bleiben neue Downloads liegen (0 = kein Schutz)

// Mit Windows starten: Run-Eintrag des Benutzers; --tray startet unsichtbar im Hintergrund
static const wchar_t* kRunKeyPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kRunValueName = L"DuncansTidy";
static fs::path InstalledExe();
static std::vector<int> ExeVersion(const fs::path& p);
static bool StartWithWindowsOn() {
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKeyPath, kRunValueName, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) != ERROR_SUCCESS) return false;
    // Im Task-Manager oder in den Windows-Einstellungen deaktiviert? Dann startet Windows den Eintrag trotz Run-Wert nicht
    BYTE b[12];
    DWORD n = sizeof b;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run", kRunValueName, RRF_RT_REG_BINARY, nullptr, b, &n) == ERROR_SUCCESS && n >= 1 && (b[0] & 1))
        return false;
    return true;
}
static void SetStartWithWindows(bool on) {
    HKEY k;
    if (on) {
        wchar_t self[MAX_PATH];
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        std::error_code ec;
        fs::path exe = InstalledExe();
        // nicht installiert oder die installierte Kopie ist aelter (kennt --tray nicht): die laufende Datei verwenden
        if (!fs::exists(exe, ec) || ExeVersion(exe) < ExeVersion(self)) exe = self;
        const std::wstring cmd = L"\"" + exe.wstring() + L"\" --tray";
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
        RegSetValueExW(k, kRunValueName, 0, REG_SZ, (const BYTE*)cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
        // Wurde der Eintrag frueher im Task-Manager oder in den Windows-Einstellungen deaktiviert, ignoriert Windows ihn trotz Run-Eintrag.
        // Ein fehlender Wert unter StartupApproved heisst "aktiviert".
        HKEY ka;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run", 0, KEY_SET_VALUE, &ka) == ERROR_SUCCESS) {
            RegDeleteValueW(ka, kRunValueName);
            RegCloseKey(ka);
        }
    } else {
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
        RegDeleteValueW(k, kRunValueName);
    }
    RegCloseKey(k);
}

// ---- Texte ----
#include "texte.inc"  // kInfoTexts (lange Seitentexte)

// ---- Schutzliste: Eintraege, die nie geloescht werden ----
static fs::path WhitelistFile() { return StateFile().parent_path() / L"schutzliste.txt"; }

static void EnsureWhitelistFile() {
    std::error_code ec;
    if (fs::exists(WhitelistFile(), ec)) return;
    std::ofstream f(WhitelistFile());
    f << "# Schutzliste: Diese Eintraege werden NIE geloescht.\n"
         "# Pro Zeile ein Dateiname, * als Platzhalter ist erlaubt (z.B. *.pdf oder Rechnung*).\n"
         "# Zeilen mit # am Anfang werden ignoriert.\n";
}

static std::vector<std::wstring> LoadWhitelist() {
    std::vector<std::wstring> out;
    std::ifstream f(WhitelistFile(), std::ios::binary);
    std::string line;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        size_t s = line.find_first_not_of(" \t");
        if (s != std::string::npos && line.compare(s, 3, "\xEF\xBB\xBF") == 0) s += 3;  // BOM
        if (s == std::string::npos || s >= line.size() || line[s] == '#') continue;
        line = line.substr(s);
        int n = MultiByteToWideChar(CP_UTF8, 0, line.data(), (int)line.size(), nullptr, 0);
        std::wstring w(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, line.data(), (int)line.size(), w.data(), n);
        out.push_back(w);
    }
    return out;
}

// Geschuetzt: Eintraege der Schutzliste; in Downloads zusaetzlich Systemdateien (desktop.ini usw.);
// ausserdem immer das Programm selbst.
static bool IsProtected(const fs::path& p, int cat, const std::vector<std::wstring>& wl) {
    std::wstring name = p.filename().wstring();
    for (const auto& pat : wl)
        if (PathMatchSpecW(name.c_str(), pat.c_str())) return true;
    if (cat == CAT_DL) {
        if (_wcsicmp(name.c_str(), L"desktop.ini") == 0 || _wcsicmp(name.c_str(), L"thumbs.db") == 0) return true;
        DWORD a = GetFileAttributesW(p.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_SYSTEM)) return true;
    }
    static const std::wstring self = [] {  // Pfad des Programms nur einmal ermitteln, nicht bei jeder Datei
        wchar_t buf[MAX_PATH];
        GetModuleFileNameW(nullptr, buf, MAX_PATH);
        return std::wstring(buf);
    }();
    return _wcsicmp(p.c_str(), self.c_str()) == 0;
}

// Neuer Download: vor weniger als "days" Tagen angelegt oder geaendert (das juengere von beidem, denn manche Programme setzen beim Speichern
// das alte Datum vom Server). Halbfertige Downloads gelten mindestens 7 Tage lang als neu, auch wenn der Schutz ausgeschaltet ist.
constexpr int kUnfinishedDays = 7;
static bool IsFreshDownload(const fs::path& p, int days) {
    const std::wstring ext = p.extension().wstring();
    for (const wchar_t* x : {L".crdownload", L".part", L".partial", L".opdownload", L".download", L".aria2", L".!ut", L".!qB"})
        if (_wcsicmp(ext.c_str(), x) == 0) { days = std::max(days, kUnfinishedDays); break; }
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (days <= 0 || !GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) return false;
    auto ticks = [](const FILETIME& f) { return (static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    constexpr unsigned long long kDay = 24ull * 3600 * 10000000;  // in 100-ns-Schritten
    FILETIME nowFt;
    GetSystemTimeAsFileTime(&nowFt);
    const unsigned long long now = ticks(nowFt);
    for (const unsigned long long t : {ticks(a.ftCreationTime), ticks(a.ftLastWriteTime)})
        if (t <= now + kDay && t + days * kDay > now) return true;  // ein Datum weit in der Zukunft ist falsch und zaehlt nicht
    return false;
}

static std::atomic<int> g_protCount[CAT_N];  // Anzahl geschuetzter Eintraege beim letzten Auflisten

// Eintraege einer Kategorie ohne die geschuetzten
static std::vector<fs::path> ListItemsRaw(int cat, bool deep = false);
// deep = Ultra-Tiefenreinigung (nur Systemdateien, nur auf ausdruecklichen Wunsch der Oberflaeche)
// withFresh: neue Downloads mitliefern (Seite "Downloads", dort als eigene, ausgeschaltete Kachel); alle anderen Wege lassen sie liegen
static std::vector<fs::path> ListItems(int cat, bool deep = false, bool withFresh = false) {
    auto v = ListItemsRaw(cat, deep);
    auto wl = LoadWhitelist();
    size_t before = v.size();
    v.erase(std::remove_if(v.begin(), v.end(), [&](const fs::path& p) { return IsProtected(p, cat, wl); }), v.end());
    g_protCount[cat] = (int)(before - v.size());
    if (cat == CAT_DL && !withFresh) {
        const int days = KeepNewDays();
        v.erase(std::remove_if(v.begin(), v.end(), [&](const fs::path& p) { return IsFreshDownload(p, days); }), v.end());
    }
    return v;
}
