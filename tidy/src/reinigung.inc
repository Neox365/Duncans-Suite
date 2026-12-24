// reinigung.inc - Browser-Cache und Ultra-Tiefenreinigung (Teil von Download-Cleaner.cpp, wird dort eingebunden).
// ---- Browser-Cache: nur Zwischenspeicher-Ordner von Chrome, Edge, Brave, Opera GX und Firefox ----
// Cookies, Passwoerter, Verlauf und Lesezeichen bleiben unberuehrt.
// only: 0 = Chrome, 1 = Edge, 2 = Brave, 3 = Firefox, 4 = Opera GX, -1 = alle
static void AddBrowserCaches(std::vector<fs::path>& v, int only = -1) {
    std::error_code ec;
    const fs::path lad = KnownFolder(FOLDERID_LocalAppData);
    const fs::path chromium[] = {lad / L"Google" / L"Chrome" / L"User Data", lad / L"Microsoft" / L"Edge" / L"User Data",
                                 lad / L"BraveSoftware" / L"Brave-Browser" / L"User Data"};
    static const wchar_t* kSubs[] = {L"Cache", L"Code Cache", L"GPUCache"};
    for (int bi = 0; bi < 3; ++bi) {
        if (only >= 0 && only != bi) continue;
        const fs::path& root = chromium[bi];
        for (const auto& prof : DirEntries(root)) {
            std::wstring pn = prof.path().filename().wstring();
            if (_wcsicmp(pn.c_str(), L"Default") != 0 && _wcsnicmp(pn.c_str(), L"Profile ", 8) != 0) continue;
            for (const wchar_t* sub : kSubs) {
                fs::path c = prof.path() / sub;
                if (fs::is_directory(c, ec)) v.push_back(c);
            }
        }
        ec.clear();
    }
    if (only < 0 || only == 4) {  // Opera GX: Chromium mit eigener Ordnerstruktur. Cache und "System Cache" liegen direkt im Opera-Ordner und unter "Default"; Code Cache/GPUCache je nach Version auch im Roaming-Ordner.
        static const wchar_t* kOperaSubs[] = {L"Cache", L"Code Cache", L"GPUCache", L"System Cache"};
        const fs::path og = lad / L"Opera Software" / L"Opera GX Stable", ogRoam = KnownFolder(FOLDERID_RoamingAppData) / L"Opera Software" / L"Opera GX Stable";
        for (const fs::path& base : {og, og / L"Default", ogRoam, ogRoam / L"Default"})
            for (const wchar_t* sub : kOperaSubs) {
                fs::path c = base / sub;
                if (fs::is_directory(c, ec)) v.push_back(c);
            }
        ec.clear();
    }
    if (only < 0 || only == 3) for (const auto& prof : DirEntries(lad / L"Mozilla" / L"Firefox" / L"Profiles")) {
        fs::path c = prof.path() / L"cache2";
        if (fs::is_directory(c, ec)) v.push_back(c);
    }
    ec.clear();
}

// Verlauf (kind 1) und Cookies (kind 2) je Browser: einzelne Dateien in den Profilordnern. Passwoerter und Lesezeichen liegen woanders und bleiben erhalten.
// Firefox: nur Cookies (der Verlauf steckt dort in places.sqlite, zusammen mit den Lesezeichen, und wird nicht angefasst).
static void AddBrowserData(std::vector<fs::path>& v, int only, int kind) {
    std::error_code ec;
    const fs::path lad = KnownFolder(FOLDERID_LocalAppData), roam = KnownFolder(FOLDERID_RoamingAppData);
    auto addFiles = [&](const fs::path& dir, std::initializer_list<const wchar_t*> names) {
        for (const wchar_t* n : names) {
            const fs::path f = dir / n;
            if (fs::is_regular_file(f, ec)) v.push_back(f);
            ec.clear();
        }
    };
    auto profileFiles = [&](const fs::path& profile) {
        if (kind == 1) addFiles(profile, {L"History", L"History-journal", L"Visited Links", L"Top Sites", L"Top Sites-journal", L"Favicons", L"Favicons-journal", L"Shortcuts", L"Shortcuts-journal"});
        else addFiles(profile, {L"Cookies", L"Cookies-journal"});
        if (kind == 2) addFiles(profile / L"Network", {L"Cookies", L"Cookies-journal"});
    };
    const fs::path chromium[] = {lad / L"Google" / L"Chrome" / L"User Data", lad / L"Microsoft" / L"Edge" / L"User Data", lad / L"BraveSoftware" / L"Brave-Browser" / L"User Data"};
    for (int bi = 0; bi < 3; ++bi) {
        if (only != bi) continue;
        for (const auto& prof : DirEntries(chromium[bi])) {
            const std::wstring pn = prof.path().filename().wstring();
            if (_wcsicmp(pn.c_str(), L"Default") != 0 && _wcsnicmp(pn.c_str(), L"Profile ", 8) != 0) continue;
            profileFiles(prof.path());
        }
        ec.clear();
    }
    if (only == 4) {
        const fs::path og = lad / L"Opera Software" / L"Opera GX Stable", ogRoam = roam / L"Opera Software" / L"Opera GX Stable";
        for (const fs::path& base : {og, og / L"Default", ogRoam, ogRoam / L"Default"}) profileFiles(base);
    }
    if (only == 3 && kind == 2) {
        for (const auto& prof : DirEntries(roam / L"Mozilla" / L"Firefox" / L"Profiles"))
            addFiles(prof.path(), {L"cookies.sqlite", L"cookies.sqlite-wal", L"cookies.sqlite-shm"});
        ec.clear();
    }
}

static std::wstring AppCacheLabel(const fs::path& p);   // leer, wenn p kein App-Cache der Ultra-Tiefenreinigung ist
// Anzeigename eines Eintrags: normalerweise der Dateiname, bei Browser-Caches "Browser · Profil · Ordner"
static std::wstring ItemLabel(int cat, const fs::path& p) {
    if (cat == CAT_SYS) {
        std::wstring l = AppCacheLabel(p);
        if (!l.empty()) return l;
    }
    if (cat != CAT_BROWSER) return p.filename().wstring();
    const std::wstring full = p.wstring();
    const wchar_t* br = StrStrIW(full.c_str(), L"\\Chrome\\") ? L"Chrome" : StrStrIW(full.c_str(), L"\\Edge\\") ? L"Edge"
                      : StrStrIW(full.c_str(), L"\\Brave-Browser\\") ? L"Brave" : StrStrIW(full.c_str(), L"\\Opera GX Stable") ? L"Opera GX" : L"Firefox";
    return std::wstring(br) + L"  ·  " + p.parent_path().filename().wstring() + L"  ·  " + p.filename().wstring();
}

// ---- Ultra-Tiefenreinigung (Deep Clean) ----
// Schalter in der Kopfzeile (Uebersicht, Systemdateien) und in den Einstellungen. Im Tiefen-Modus nehmen die Systemdateien zusaetzlich
// auf: Shader-Caches der Grafiktreiber, System-Fehlerberichte, Windows-Update-/Delivery-Optimization-Reste, Treiber-Installer-Reste
// (C:\NVIDIA, C:\AMD) und Windows\Temp. Es werden immer nur Inhalte fester Ordner aufgelistet (nie ganze Systemordner), und DeleteEntry
// verweigert alles ausserhalb dieser Bereiche (IsCriticalPath). Auto-Clean und die Schnell-Reinigung aus dem Tray bleiben beim Standard.
constexpr int kMaxGroups = 13;
enum { GRP_SHADER = 5, GRP_WUPDATE = 6, GRP_DRIVER = 7, GRP_SETUP = 8, GRP_APPCACHE = 9, GRP_STORE = 10, GRP_ETL = 11, GRP_DEVCACHE = 12 };
static bool DeepOn() { return GetFlag(L"DeepClean", false); }
// Ultra-Tiefenreinigung (Tidy 1.2.1): baut auf der Ultra-Tiefenreinigung auf. Dateigruppen: App-Caches (Discord, Slack, Steam, VS Code …), Store-Reste,
// ETL-Protokolle. Dazu drei Aktionen, die Windows selbst ausfuehrt (DISM, Schattenkopien, Ereignisprotokolle) und die immer einzeln bestaetigt werden.
static bool UltraOn() { return DeepOn(); }   // seit 1.2.3 gibt es nur noch Standard und Ultra: Ultra enthaelt alle Tiefen-Gruppen und die Windows-Aktionen

static fs::path SystemDriveRoot() {
    wchar_t b[16]{};
    const DWORD n = GetEnvironmentVariableW(L"SystemDrive", b, 16);
    return fs::path((n >= 2 && n < 16) ? std::wstring(b) + L"\\" : std::wstring(L"C:\\"));
}
static std::wstring LowerPath(const fs::path& p) {
    std::wstring s = p.wstring();
    for (auto& c : s) { if (c == L'/') c = L'\\'; c = (wchar_t)towlower(c); }
    while (s.size() > 3 && s.back() == L'\\') s.pop_back();
    return s;
}
// true, wenn low (kleingeschrieben) echt unterhalb von dir liegt (nicht gleich)
static bool UnderLow(const std::wstring& low, const std::wstring& d) {   // d schon kleingeschrieben und ohne Schraegstrich am Ende
    return !d.empty() && low.size() > d.size() + 1 && low.compare(0, d.size(), d) == 0 && low[d.size()] == L'\\';
}
static bool UnderDir(const std::wstring& low, const fs::path& dir) { return UnderLow(low, LowerPath(dir)); }
static void AddChildren(std::vector<fs::path>& v, const fs::path& dir) {
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return;
    for (const auto& e : DirEntries(dir)) v.push_back(e.path());
}
static void AddDeepItems(std::vector<fs::path>& v) {
    const fs::path lad = KnownFolder(FOLDERID_LocalAppData), low = KnownFolder(FOLDERID_LocalAppDataLow), pd = KnownFolder(FOLDERID_ProgramData);
    const fs::path win = KnownFolder(FOLDERID_Windows), root = SystemDriveRoot();
    if (!lad.empty()) {  // DirectX- und GPU-Shader-Caches (werden beim naechsten Start neu aufgebaut)
        for (const fs::path& d : {lad / L"D3DSCache", lad / L"NVIDIA" / L"DXCache", lad / L"NVIDIA" / L"GLCache", lad / L"NVIDIA" / L"ComputeCache",
                                  lad / L"AMD" / L"DxCache", lad / L"AMD" / L"DxcCache", lad / L"AMD" / L"GLCache", lad / L"AMD" / L"VkCache"})
            AddChildren(v, d);
        std::error_code ec;
        if (fs::exists(lad / L"IconCache.db", ec)) v.push_back(lad / L"IconCache.db");  // alter Symbol-Cache (Explorer baut ihn neu)
    }
    if (!low.empty()) {
        AddChildren(v, low / L"NVIDIA" / L"PerDriverVersion" / L"DXCache");
        AddChildren(v, low / L"NVIDIA" / L"PerDriverVersion" / L"GLCache");
    }
    if (!pd.empty()) {
        AddChildren(v, pd / L"NVIDIA Corporation" / L"NV_Cache");
        for (const wchar_t* sub : {L"ReportArchive", L"ReportQueue", L"Temp"}) AddChildren(v, pd / L"Microsoft" / L"Windows" / L"WER" / sub);  // System-Fehlerberichte
        AddChildren(v, pd / L"Microsoft" / L"Windows" / L"DeliveryOptimization" / L"Cache");
    }
    if (!win.empty()) {
        AddChildren(v, win / L"SoftwareDistribution" / L"Download");  // heruntergeladene Update-Pakete
        AddChildren(v, win / L"Logs" / L"WindowsUpdate");             // Update-Protokolle
        AddChildren(v, win / L"Temp");                                // System-Temp (Setup-Reste)
    }
    AddChildren(v, root / L"NVIDIA" / L"DisplayDriver");  // entpackte Treiber-Installer
    AddChildren(v, root / L"AMD" / L"Packages");
}
// Ultra-Tiefenreinigung: Cache-Ordner der Electron-/CEF-Apps. Nur diese Unterordner, nie Cookies, Anmeldung, Einstellungen oder Offline-Medien.
static const wchar_t* const kAppCacheSubs[] = {L"Cache", L"Code Cache", L"GPUCache", L"DawnGraphiteCache", L"DawnWebGPUCache", L"GrShaderCache", L"ShaderCache"};
struct AppBase { fs::path path; const wchar_t* label; bool whole = false; };  // whole: der Ordner selbst ist der Cache (statt Cache-Unterordner)
static std::vector<AppBase> AppCacheBases() {
    std::vector<AppBase> b;
    const fs::path ra = KnownFolder(FOLDERID_RoamingAppData), lad = KnownFolder(FOLDERID_LocalAppData);
    if (!ra.empty()) {
        struct R { const wchar_t* dir; const wchar_t* label; };
        static const R kRoaming[] = {{L"discord", L"Discord"}, {L"discordcanary", L"Discord Canary"}, {L"discordptb", L"Discord PTB"},
                                     {L"Code", L"VS Code"}, {L"Code - Insiders", L"VS Code Insiders"}, {L"Cursor", L"Cursor"},
                                     {L"Slack", L"Slack"}, {L"Signal", L"Signal"}, {L"Notion", L"Notion"}, {L"obsidian", L"Obsidian"},
                                     {L"GitHub Desktop", L"GitHub Desktop"}, {L"Claude", L"Claude"},
                                     {L"CurseForge", L"CurseForge"}, {L"r2modman", L"r2modman"}};
        for (const R& r : kRoaming) b.push_back({ra / r.dir, r.label});
        b.push_back({ra / L"Adobe" / L"Common" / L"Media Cache Files", L"Adobe Media Cache", true});
        b.push_back({ra / L"Adobe" / L"Common" / L"Media Cache", L"Adobe Media Cache", true});
        b.push_back({ra / L"Microsoft" / L"Teams", L"Teams"});
    }
    if (!lad.empty()) {
        b.push_back({lad / L"Spotify" / L"Browser", L"Spotify"});
        b.push_back({lad / L"Ubisoft Game Launcher" / L"cache", L"Ubisoft Connect", true});
        b.push_back({lad / L"GOG.com" / L"Galaxy" / L"webcache", L"GOG Galaxy", true});
        b.push_back({lad / L"Overwolf" / L"BrowserCache", L"Overwolf", true});
        b.push_back({lad / L"UnrealEngine" / L"Common" / L"DerivedDataCache", L"Unreal Engine (Derived Data Cache)", true});
        b.push_back({lad / L"Unity" / L"cache", L"Unity (Cache)", true});
        b.push_back({lad / L"Microsoft" / L"Office" / L"16.0" / L"OfficeFileCache", L"Microsoft Office", true});
        b.push_back({lad / L"Battle.net", L"Battle.net"});   // nur die Cache-Unterordner (Cache, GPUCache ...), nie Anmeldung oder Spiele
        b.push_back({lad / L"Steam" / L"htmlcache", L"Steam"});
        b.push_back({lad / L"Steam" / L"htmlcache" / L"Default", L"Steam"});
        b.push_back({lad / L"Packages" / L"MSTeams_8wekyb3d8bbwe" / L"LocalCache" / L"Microsoft" / L"MSTeams" / L"EBWebView" / L"Default", L"Teams"});
        // Epic Games Launcher: Web-Caches heissen webcache, webcache_4430 usw.
        for (const auto& e : DirEntries(lad / L"EpicGamesLauncher" / L"Saved")) {
            std::error_code e2;
            if (e.is_directory(e2) && LowerPath(e.path().filename()).rfind(L"webcache", 0) == 0) b.push_back({e.path(), L"Epic Games"});
        }
    }
    return b;
}
static std::vector<fs::path> DevCacheDirs();
// Dieselben Ordner, kleingeschrieben zum Vergleichen. Sie fuer jeden der oft ueber tausend Eintraege neu zusammenzustellen (mit Suche auf der Platte)
// kostete 0,5 s; deshalb merkt sich jeder Thread die Liste fuer 5 Sekunden.
struct UltraDirs {
    ULONGLONG at = 0;
    std::vector<std::pair<std::wstring, const wchar_t*>> app;
    std::vector<std::wstring> dev;
};
static const UltraDirs& KnownUltraDirs() {
    thread_local UltraDirs d;
    const ULONGLONG now = GetTickCount64();
    if (d.at && now - d.at < 5000) return d;
    d = {};
    for (const AppBase& ab : AppCacheBases()) d.app.push_back({LowerPath(ab.path), ab.label});
    for (const fs::path& p : DevCacheDirs()) d.dev.push_back(LowerPath(p));
    d.at = now;
    return d;
}
static std::wstring AppCacheLabel(const fs::path& p) {
    if (!UltraOn()) return L"";
    const std::wstring lp = LowerPath(p);
    for (const auto& [dir, label] : KnownUltraDirs().app)
        if (UnderLow(lp, dir)) return std::wstring(label) + L"  ·  " + p.filename().wstring();
    return L"";
}
// Zwischenspeicher von Entwickler-Werkzeugen (alles wird bei Bedarf neu geladen, das naechste Installieren/Bauen dauert dann nur laenger).
// Bewusst nicht dabei: die NuGet-Paketablage (.nuget\\packages), Gradle, Maven (.m2) und der Cargo-Registry-Ordner, weil Offline-Builds sonst brechen koennten.
static std::vector<fs::path> DevCacheDirs() {
    std::vector<fs::path> d;
    const fs::path lad = KnownFolder(FOLDERID_LocalAppData);
    if (lad.empty()) return d;
    d.push_back(lad / L"npm-cache");
    d.push_back(lad / L"pip" / L"Cache");
    d.push_back(lad / L"NuGet" / L"v3-cache");
    d.push_back(lad / L"NuGet" / L"plugins-cache");
    d.push_back(lad / L"Yarn" / L"Cache");
    d.push_back(lad / L"go-build");                        // Go: reiner Build-Cache
    d.push_back(lad / L"Composer" / L"cache");             // PHP Composer
    d.push_back(lad / L"pypoetry" / L"Cache");             // Python Poetry
    d.push_back(lad / L"uv" / L"cache");                   // Python uv
    // JetBrains-IDEs: je Produkt und Version der Ordner "caches" (wird beim naechsten Start neu aufgebaut)
    for (const auto& e : DirEntries(lad / L"JetBrains")) {
        std::error_code e2;
        const fs::path c = e.path() / L"caches";
        if (e.is_directory(e2) && fs::is_directory(c, e2)) d.push_back(c);
    }
    return d;
}
static void AddUltraItems(std::vector<fs::path>& v) {
    std::error_code ec;
    for (const AppBase& ab : AppCacheBases()) {
        if (ab.whole) { if (fs::is_directory(ab.path, ec)) v.push_back(ab.path); ec.clear(); continue; }
        for (const wchar_t* sub : kAppCacheSubs) {
            const fs::path c = ab.path / sub;
            if (fs::is_directory(c, ec)) v.push_back(c);
            ec.clear();
        }
    }
    const fs::path lad = KnownFolder(FOLDERID_LocalAppData), pd = KnownFolder(FOLDERID_ProgramData), win = KnownFolder(FOLDERID_Windows);
    if (!lad.empty()) {  // Microsoft Store: zwischengespeicherte und voruebergehende Downloads
        const fs::path st = lad / L"Packages" / L"Microsoft.WindowsStore_8wekyb3d8bbwe";
        AddChildren(v, st / L"LocalCache");
        AddChildren(v, st / L"TempState");
        AddChildren(v, st / L"AC" / L"Temp");
    }
    auto addEtl = [&](const fs::path& d) {  // nur .etl-Dateien (Ablaufverfolgungs-Protokolle), keine Unterordner
        if (d.empty()) return;
        for (const auto& e : DirEntries(d)) {
            std::error_code e2;
            if (!e.is_regular_file(e2)) continue;
            std::wstring x = e.path().extension().wstring();
            for (auto& c : x) c = (wchar_t)towlower(c);
            if (x == L".etl") v.push_back(e.path());
        }
    };
    if (!pd.empty()) {
        const fs::path d = pd / L"Microsoft" / L"Diagnosis" / L"ETLLogs";
        addEtl(d);
        addEtl(d / L"AutoLogger");
        addEtl(d / L"ShutdownLogger");
    }
    for (const fs::path& d : DevCacheDirs()) AddChildren(v, d);
    if (!win.empty()) {  // Absturzabbilder und Wartungsprotokolle von Windows (ohne Administratorrechte bleibt Gesperrtes stehen)
        AddChildren(v, win / L"Minidump");
        AddChildren(v, win / L"LiveKernelReports");
        if (fs::is_regular_file(win / L"MEMORY.DMP", ec)) v.push_back(win / L"MEMORY.DMP");
        ec.clear();
        AddChildren(v, win / L"Logs" / L"CBS");
        AddChildren(v, win / L"Logs" / L"DISM");
    }
    if (!win.empty()) {
        addEtl(win / L"System32" / L"LogFiles" / L"WMI");
        AddChildren(v, win / L"System32" / L"LogFiles" / L"WMI" / L"RtBackup");
    }
}
// Zuordnung eines Eintrags zu den Tiefen-Gruppen; -1 = keine Tiefen-Gruppe
static int DeepGroupOf(const fs::path& p) {
    const std::wstring lp = LowerPath(p);
    const fs::path win = KnownFolder(FOLDERID_Windows), root = SystemDriveRoot();
    if (UnderDir(lp, root / L"NVIDIA") || UnderDir(lp, root / L"AMD")) return GRP_DRIVER;
    if (lp.find(L"\\microsoft.windowsstore_") != std::wstring::npos) return GRP_STORE;
    if (UnderDir(lp, win / L"System32" / L"LogFiles" / L"WMI") || lp.find(L"\\diagnosis\\etllogs\\") != std::wstring::npos) return GRP_ETL;
    const UltraDirs& known = KnownUltraDirs();
    for (const auto& a : known.app)
        if (UnderLow(lp, a.first)) return GRP_APPCACHE;
    if (UnderDir(lp, win / L"Minidump") || UnderDir(lp, win / L"LiveKernelReports") || lp == LowerPath(win / L"MEMORY.DMP")) return 2;   // Absturzabbilder
    if (UnderDir(lp, win / L"Logs" / L"CBS") || UnderDir(lp, win / L"Logs" / L"DISM")) return GRP_ETL;                                        // Windows-Wartungsprotokolle
    for (const std::wstring& d : known.dev)
        if (UnderLow(lp, d)) return GRP_DEVCACHE;
    if (UnderDir(lp, win / L"SoftwareDistribution") || UnderDir(lp, win / L"Logs") || lp.find(L"\\deliveryoptimization\\") != std::wstring::npos) return GRP_WUPDATE;
    if (UnderDir(lp, win / L"Temp")) return GRP_SETUP;
    static const wchar_t* kShader[] = {L"\\d3dscache\\", L"\\dxcache\\", L"\\glcache\\", L"\\vkcache\\", L"\\dxccache\\", L"\\computecache\\", L"\\nv_cache\\"};
    for (const wchar_t* m : kShader)
        if (lp.find(m) != std::wstring::npos) return GRP_SHADER;
    return -1;
}

// Harte Sperre gegen Systemdateien: nur diese Bereiche duerfen unterhalb von Windows, Programme und ProgramData ueberhaupt geloescht werden,
// und auch dort nur Inhalte (nie der Ordner selbst). Laufwerkswurzeln und direkte Unterordner (C:\Foo), das Benutzerprofil und
// Programmordner sind immer gesperrt.
static bool IsCriticalPath(const fs::path& p) {
    const std::wstring lp = LowerPath(p);
    if (std::count(lp.begin(), lp.end(), L'\\') < 2) return true;  // "c:\" oder "c:\ordner"
    const fs::path win = KnownFolder(FOLDERID_Windows), pd = KnownFolder(FOLDERID_ProgramData), prof = KnownFolder(FOLDERID_Profile);
    if (!prof.empty() && lp == LowerPath(prof)) return true;
    if (!win.empty() && (lp == LowerPath(win) || UnderDir(lp, win))) {
        for (const fs::path& ok : {win / L"Temp", win / L"SoftwareDistribution" / L"Download", win / L"Logs" / L"WindowsUpdate", win / L"System32" / L"LogFiles" / L"WMI",
                                   win / L"Minidump", win / L"LiveKernelReports", win / L"Logs" / L"CBS", win / L"Logs" / L"DISM"})
            if (UnderDir(lp, ok)) return false;
        if (lp == LowerPath(win / L"MEMORY.DMP")) return false;   // das Speicherabbild nach einem Absturz (eine einzelne Datei)
        return true;
    }
    for (const KNOWNFOLDERID* id : {&FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86, &FOLDERID_ProgramFilesCommon})
        if (const fs::path pf = KnownFolder(*id); !pf.empty() && (lp == LowerPath(pf) || UnderDir(lp, pf))) return true;
    if (!pd.empty() && (lp == LowerPath(pd) || UnderDir(lp, pd))) {
        for (const fs::path& ok : {pd / L"Microsoft" / L"Windows" / L"WER" / L"ReportArchive", pd / L"Microsoft" / L"Windows" / L"WER" / L"ReportQueue",
                                   pd / L"Microsoft" / L"Windows" / L"WER" / L"Temp", pd / L"Microsoft" / L"Windows" / L"DeliveryOptimization" / L"Cache",
                                   pd / L"NVIDIA Corporation" / L"NV_Cache", pd / L"Microsoft" / L"Diagnosis" / L"ETLLogs"})
            if (UnderDir(lp, ok)) return false;
        return true;
    }
    return false;
}

// Symbol- und Vorschau-Cache des Explorers (liegen im Explorer in Benutzung)
static bool IsExplorerCacheFile(const fs::path& p) {
    const std::wstring n = p.filename().wstring();
    return _wcsnicmp(n.c_str(), L"thumbcache_", 11) == 0 || _wcsnicmp(n.c_str(), L"iconcache_", 10) == 0 || _wcsicmp(n.c_str(), L"IconCache.db") == 0;
}
static std::atomic<bool> g_restartExplorer{false};

static std::vector<fs::path> ListItemsRaw(int cat, bool deep) {
    std::vector<fs::path> v;
    auto addDir = [&](const fs::path& d) {
        for (const auto& e : DirEntries(d)) v.push_back(e.path());
    };
    fs::path lad = KnownFolder(FOLDERID_LocalAppData);
    if (cat == CAT_DL) {
        addDir(KnownFolder(FOLDERID_Downloads));
    } else if (cat == CAT_TEMP) {
        addDir(lad / L"Temp");
    } else if (cat == CAT_SYS) {
        for (const auto& e : DirEntries(lad / L"Microsoft" / L"Windows" / L"Explorer")) {
            std::wstring n = e.path().filename().wstring();
            if (_wcsnicmp(n.c_str(), L"thumbcache_", 11) == 0 || _wcsnicmp(n.c_str(), L"iconcache_", 10) == 0) v.push_back(e.path());
        }
        addDir(lad / L"CrashDumps");
        addDir(lad / L"Microsoft" / L"Windows" / L"WER" / L"ReportArchive");
        addDir(lad / L"Microsoft" / L"Windows" / L"WER" / L"ReportQueue");
        if (deep) {
            AddDeepItems(v);
            if (UltraOn()) AddUltraItems(v);
        }
    }
    return v;
}

static bool IsReparsePoint(const fs::path& p);
static unsigned long long PathSize(const fs::path& p) {
    std::error_code ec;
    if (IsReparsePoint(p)) return 0;   // Verknuepfung (auch Junction): geloescht wird nur sie selbst, nicht ihr Ziel
    if (fs::is_regular_file(p, ec)) {
        auto s = fs::file_size(p, ec);
        return ec ? 0 : s;
    }
    unsigned long long total = 0;
    if (fs::is_directory(p, ec)) {
        fs::recursive_directory_iterator it(p, fs::directory_options::skip_permission_denied, ec), end;
        while (!ec && it != end) {
            std::error_code e2;
            if (it->is_regular_file(e2) && !e2) {
                auto s = it->file_size(e2);
                if (!e2) total += s;
            }
            it.increment(ec);
        }
    }
    return total;
}

struct CatStat {
    long long count = 0;
    unsigned long long bytes = 0;
};
static CatStat g_stat[CAT_N];
static std::mutex g_statMx;
static std::unordered_map<std::wstring, unsigned long long> g_sizeCache;  // Groesse pro Eintrag aus dem letzten Scan (fuer die Gruppen-Ueberschriften)
static std::atomic<bool> g_scanning{false};
static std::atomic<bool> g_scanned{false};  // vom Scan-Thread gesetzt, von der Oberflaeche gelesen

// Browser-Caches pro Browser (0 Chrome, 1 Edge, 2 Brave, 3 Firefox, 4 Opera GX) vermessen. Das Ergebnis wird zwischengespeichert,
// damit die Uebersicht und die Browser-Seite dieselbe Messung nutzen koennen und nicht doppelt rechnen.
struct BrowserScan {
    std::vector<fs::path> paths;
    unsigned long long bytes = 0;
};
constexpr int kBrowsers = 5;  // Chrome, Edge, Brave, Firefox, Opera GX
static BrowserScan g_browScan[kBrowsers];
static ULONGLONG g_browScanTick = 0;  // GetTickCount64 der letzten Messung, 0 = keine gueltige
static std::mutex g_browScanMx;

static void ScanBrowsersFresh() {
    BrowserScan tmp[kBrowsers];
    for (int b = 0; b < kBrowsers; ++b) {
        AddBrowserCaches(tmp[b].paths, b);
        for (const auto& p : tmp[b].paths) tmp[b].bytes += PathSize(p);
    }
    std::lock_guard<std::mutex> lk(g_browScanMx);
    for (int b = 0; b < kBrowsers; ++b) g_browScan[b] = std::move(tmp[b]);
    g_browScanTick = GetTickCount64();
}

static void ScanBrowsersCached(ULONGLONG maxAgeMs) {
    {
        std::lock_guard<std::mutex> lk(g_browScanMx);
        if (g_browScanTick && GetTickCount64() - g_browScanTick < maxAgeMs) return;
    }
    ScanBrowsersFresh();
}

static void InvalidateBrowserScan() {
    std::lock_guard<std::mutex> lk(g_browScanMx);
    g_browScanTick = 0;
}

static CatStat ScanCategory(int cat, std::unordered_map<std::wstring, unsigned long long>* sizes = nullptr) {
    CatStat s;
    if (cat == CAT_BROWSER) {
        ScanBrowsersFresh();
        std::lock_guard<std::mutex> lk(g_browScanMx);
        for (const auto& b : g_browScan) {
            s.count += (long long)b.paths.size();
            s.bytes += b.bytes;
        }
        return s;
    }
    const int newDays = KeepNewDays();
    for (const auto& p : ListItems(cat, cat == CAT_SYS && DeepOn(), true)) {
        const unsigned long long sz = PathSize(p);
        if (sizes) (*sizes)[p.wstring()] = sz;
        if (cat == CAT_DL && IsFreshDownload(p, newDays)) continue;  // nur vermessen: neue Downloads zaehlen nicht zum Aufraeumbaren
        ++s.count;
        s.bytes += sz;
    }
    return s;
}

static std::wstring FormatSize(unsigned long long b) {
    wchar_t buf[40];
    if (b >= (1ull << 40)) swprintf_s(buf, L"%.2f TB", b / 1099511627776.0);
    else if (b >= (1ull << 30)) swprintf_s(buf, L"%.1f GB", b / 1073741824.0);
    else if (b >= (1ull << 20)) swprintf_s(buf, L"%.0f MB", b / 1048576.0);
    else swprintf_s(buf, L"%.0f KB", b / 1024.0);
    return buf;
}

// Verzeichnis-Verknuepfungen (Junctions/Symlinks) nie verfolgen: sonst koennte ein Eintrag auf fremde Daten zeigen
static bool IsReparsePoint(const fs::path& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
}

// Entfernt nur die Verknuepfung selbst, nie das Ziel
static bool RemoveLinkOnly(const fs::path& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return (a & FILE_ATTRIBUTE_DIRECTORY) ? RemoveDirectoryW(p.c_str()) != 0 : DeleteFileW(p.c_str()) != 0;
}

// Endgueltiges Loeschen direkt ueber die Win32-Funktionen. SHFileOperation kostet pro Aufruf rund 25 ms Shell-Overhead:
// bei einigen tausend Temp-Eintraegen waere "Optimieren" minutenlang scheinbar eingefroren (gemessen: 1500 Dateien einzeln
// 38 s, direkt unter 1 s). Verknuepfungen werden nur selbst entfernt, nie das Ziel. false = etwas blieb (z. B. in Benutzung).
static std::wstring LongPath(const fs::path& p) {
    std::wstring s = p.wstring();
    if (s.size() >= 240 && s.rfind(L"\\\\?\\", 0) != 0 && s.size() > 2 && s[1] == L':') s = L"\\\\?\\" + s;   // Pfade ueber MAX_PATH
    return s;
}
// Sicheres Loeschen (Einstellung): der Inhalt einer Datei wird vor dem endgueltigen Loeschen einmal mit Zufallsdaten ueberschrieben.
// Auf SSDs und bei Dateisystemen, die Daten verschieben (Schattenkopien, Cloud-Ordner), schuetzt das nur begrenzt.
static std::atomic<int> g_secureDel{-1};
static bool SecureOn() {
    int v = g_secureDel.load();
    if (v < 0) { v = GetFlag(L"SecureDelete", false) ? 1 : 0; g_secureDel = v; }
    return v != 0;
}
static void ShredContents(const std::wstring& lp, DWORD attrs) {
    if (attrs & FILE_ATTRIBUTE_SPARSE_FILE) return;   // wuerde Gigabyte an Platz belegen
    HANDLE f = CreateFileW(lp.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;           // in Benutzung: das Loeschen scheitert danach ohnehin
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(f, &info) || info.nNumberOfLinks > 1) {   // Hardlink: derselbe Inhalt gehoert auch zu einer Datei an anderer Stelle (z. B. uv-Cache und Projekt)
        CloseHandle(f);
        return;
    }
    LARGE_INTEGER sz{};
    if (GetFileSizeEx(f, &sz) && sz.QuadPart > 0) {
        std::vector<BYTE> buf(1 << 16);
        long long left = sz.QuadPart;
        while (left > 0) {
            const DWORD n = (DWORD)std::min<long long>(left, (long long)buf.size());
            if (BCryptGenRandom(nullptr, buf.data(), n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) break;
            DWORD w = 0;
            if (!WriteFile(f, buf.data(), n, &w, nullptr) || w != n) break;
            left -= n;
        }
        FlushFileBuffers(f);
    }
    CloseHandle(f);
}
static std::atomic<bool> g_stopClean{false};   // "Beenden" waehrend einer Bereinigung: die aktuelle Datei noch fertig, dann anhalten
static bool DeleteTree(const fs::path& p, int depth = 0) {
    const std::wstring lp = LongPath(p);
    const DWORD a = GetFileAttributesW(lp.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND;   // schon weg
    if (a & FILE_ATTRIBUTE_REPARSE_POINT) return (a & FILE_ATTRIBUTE_DIRECTORY) ? RemoveDirectoryW(lp.c_str()) != 0 : DeleteFileW(lp.c_str()) != 0;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
        if (a & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(lp.c_str(), a & ~FILE_ATTRIBUTE_READONLY);
        if (SecureOn()) ShredContents(lp, a);
        return DeleteFileW(lp.c_str()) != 0;
    }
    if (depth > 200) return false;   // Schutz vor extrem tiefen Baeumen
    bool ok = true;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW((lp + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            if (g_stopClean) { ok = false; break; }
            if (!DeleteTree(p / fd.cFileName, depth + 1)) ok = false;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return ok && RemoveDirectoryW(lp.c_str()) != 0;
}

static HWND MainWnd();   // Hauptfenster, nullptr im Auto-Lauf
static bool DeleteEntry(const fs::path& p, bool permanent) {
    if (IsCriticalPath(p)) return false;  // Systemordner, Programme, Laufwerkswurzeln: nie
    if (IsReparsePoint(p)) return RemoveLinkOnly(p);
    if (permanent) return DeleteTree(p);
    // Papierkorb: SHFileOperation braucht einen doppelt nullterminierten String
    std::wstring from = p.wstring();
    from.push_back(L'\0');

    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    op.fFlags |= FOF_ALLOWUNDO | FOF_WANTNUKEWARNING;   // passt etwas nicht in den Papierkorb, fragt Windows, statt es still endgueltig zu loeschen
    op.hwnd = MainWnd();                                // Besitzer dieser Rueckfrage, damit sie nicht hinter dem Fenster liegt
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

static void MarkCleaned() { std::ofstream{StateFile()} << std::time(nullptr); }

// Verlauf der freigeraeumten Menge: eine Zeile "Zeitpunkt<Tab>Bytes" je Bereinigung in freigeraeumt.tsv (neben last_run.txt).
// Die Uebersicht zeigt daraus "Bisher freigeraeumt" und die letzten 30 Tage.
static fs::path FreedFile() { return StateFile().parent_path() / L"freigeraeumt.tsv"; }
static std::atomic<unsigned long long> g_freedTotal{0}, g_freed30{0};
static void LoadFreed() {
    std::ifstream f(FreedFile());
    unsigned long long total = 0, d30 = 0;
    const long long now = (long long)std::time(nullptr);
    long long t;
    unsigned long long b;
    while (f >> t >> b) {
        total += b;
        if (now - t <= 30ll * 86400) d30 += b;
    }
    g_freedTotal = total;
    g_freed30 = d30;
}
static void RecordFreed(unsigned long long bytes) {
    if (!bytes) return;
    { std::ofstream f(FreedFile(), std::ios::app); f << (long long)std::time(nullptr) << '\t' << bytes << '\n'; }
    LoadFreed();
}
static unsigned long long FreedTotal() {   // beim ersten Zugriff aus der Datei laden
    static bool loaded = false;
    if (!loaded) { loaded = true; LoadFreed(); }
    return g_freedTotal;
}

// Loescht die Eintraege; "failed" sind bei Temp meist von Programmen benutzte Dateien.
static void CleanPaths(const std::vector<fs::path>& items, bool permanent, int& ok, int& failed) {
    unsigned long long freed = 0;
    for (const auto& path : items) {
        const unsigned long long sz = PathSize(path);   // vor dem Loeschen messen (Auto-Clean ohne Fenster)
        if (DeleteEntry(path, permanent)) { ++ok; freed += sz; }
        else ++failed;
    }
    RecordFreed(freed);
}

// Kommandozeile/Auto: was im Downloads-Ordner dran ist (ohne Eintraege unter der Groessengrenze)
static std::vector<fs::path> AutoDownloads() {
    auto items = ListItems(CAT_DL);
    if (const unsigned long long keep = (unsigned long long)KeepBelowMB() * 1048576ull)
        items.erase(std::remove_if(items.begin(), items.end(), [&](const fs::path& p) { return PathSize(p) < keep; }), items.end());
    return items;
}

// Auto-Clean, falls in den Einstellungen gewaehlt: zusaetzlich Temp und Systemdateien (immer endgueltig; Schutzliste gilt)
static std::vector<fs::path> AutoExtras() {
    if (!GetFlag(L"AutoExtra", false)) return {};
    auto items = ListItems(CAT_TEMP);
    auto sys = ListItems(CAT_SYS);
    items.insert(items.end(), sys.begin(), sys.end());
    return items;
}

// Rueckfrage vor dem Auto-Clean; geloescht werden danach genau diese Eintraege
static bool AskAutoClean(const std::vector<fs::path>& downloads, const std::vector<fs::path>& extras, bool permanent) {
    auto line = [](const wchar_t* what, const std::vector<fs::path>& v, bool perm) {
        unsigned long long b = 0;
        for (const auto& p : v) b += PathSize(p);
        return std::wstring(L"\n • ") + what + L": " + std::to_wstring(v.size()) + (v.size() == 1 ? L" Eintrag (" : L" Einträge (") + FormatSize(b) + L") – " +
               (perm ? L"endgültig" : L"landen im Papierkorb");
    };
    std::wstring q = L"Das automatische Aufräumen ist wieder dran:\n";
    if (!downloads.empty()) q += line(L"Downloads", downloads, permanent);
    if (!extras.empty()) q += line(L"Temp- und Systemdateien", extras, true);
    const int days = AutoDays();
    q += L"\n\nJetzt aufräumen?\n\n„Nein“ löscht nichts und fragt " + (days == 1 ? std::wstring(L"morgen") : L"in " + std::to_wstring(days) + L" Tagen") + L" wieder.";
    return AppBox(nullptr, q.c_str(), L"Duncan's Tidy", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
}

// Prueft die 30 Tage. Rueckgabe: true, wenn jetzt aufgeraeumt werden soll.
static bool Due(bool force) {
    fs::path stateFile = StateFile();
    std::time_t now = std::time(nullptr), last = 0;
    if (std::ifstream in{stateFile}) in >> last;
    if (last == 0) {
        // Erster Start: nur Startdatum merken, noch nichts loeschen
        std::ofstream{stateFile} << now;
        std::cout << "Erster Start - Zaehler gestartet. Naechste Bereinigung in " << AutoDays() << " Tagen.\n";
        return force;
    }
    if (!force && std::difftime(now, last) < AutoDays() * 24.0 * 3600) {
        double left = AutoDays() - std::difftime(now, last) / (24 * 3600);
        std::cout << "Noch nicht faellig (ca. " << left << " Tage).\n";
        return false;
    }
    return true;
}

static std::wstring DaysLeftText() {
    if (!AutoCleanOn()) return L"Auto-Clean ist aus";
    std::time_t last = 0;
    if (std::ifstream in{StateFile()}) in >> last;
    if (last == 0) return L"Auto-Clean startet bald";
    double left = AutoDays() - std::difftime(std::time(nullptr), last) / (24 * 3600);
    return left > 0 ? L"Auto-Clean in " + std::to_wstring((int)std::ceil(left)) + L" Tagen"
                    : L"Auto-Clean bald fällig";
}

// Fragt nach, ob der Papierkorb endgueltig geleert werden soll (betrifft den ganzen Papierkorb).
static void AskEmptyRecycleBin(HWND owner) {
    if (AppBox(owner,
            (std::wstring(L"Soll der Papierkorb jetzt endgültig geleert werden?\n") +
             L"(Das betrifft den ganzen Papierkorb und kann nicht rückgängig gemacht werden.)").c_str(),
            L"Duncan's Tidy", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
        return;
    HRESULT hr = SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
    AppBox(owner, SUCCEEDED(hr) ? L"Papierkorb geleert." : L"Papierkorb konnte nicht geleert werden.",
                L"Duncan's Tidy", MB_OK | MB_ICONINFORMATION);
}
