// autostart_laufwerke.inc - Autostart-Manager, Laufwerke, Speicherfresser-Finder (Teil von Download-Cleaner.cpp, wird dort eingebunden).
// ---- Autostart-Manager: Programme, die mit Windows starten, ein- und ausschalten ----
// Wie im Task-Manager: Nichts wird geloescht, nur der Schalter unter StartupApproved (Benutzerbereich) umgelegt.
struct AutoEntry {
    std::wstring name, cmd, approvedSub, approvedValue;  // approvedSub: Run, Run32 oder StartupFolder
    std::wstring sub;                      // nur Browser-Eintraege: Untertitel (leer = Autostart-Eintrag)
    std::vector<fs::path> paths;           // nur Browser-Eintraege: die Cache-Ordner (bzw. bei Verlauf/Cookies die Dateien)
    int bidx = -1, bkind = 0;              // nur Browser-Eintraege: Browser (0 Chrome ... 4 Opera GX) und Art (0 Cache, 1 Verlauf, 2 Cookies)
    unsigned long long bytes = 0;          // nur Browser-Eintraege: Groesse des Caches
    bool drive = false;                    // nur Laufwerks-Karten:
    int level = 0;                         //   Gesundheit: 0 = unbekannt, 1 = gut, 2 = Warnung, 3 = schlecht
    unsigned long long freeB = 0, totalB = 0;
    std::wstring health, disk;             //   Gesundheitszeile, Name der physischen Platte
    bool avail = true, warn = false, missing = false;      // avail = gefunden/schaltbar, warn = Browser laeuft gerade
    bool allUsers = false, orig = true, want = true;  // orig = gespeicherter Zustand, want = gewuenschter (Schalter)
    HICON icon = nullptr;                  // nur Autostart: Symbol des Programms (liegt im Cache und wird nicht freigegeben)
    std::wstring exePath, publisher;       // Autostart und Programme: aufgeloeste Datei (bzw. Symbolquelle) und Herausgeber
    std::wstring uninst;                   // nur Programme: Deinstallationsbefehl aus der Registry
    int impact = 0;                        // nur Autostart: 0 = unbekannt, 1 = niedrig, 2 = mittel, 3 = hoch (Schaetzung nach Programmgroesse)
    bool open = false;                     // Autostart: Details aufgeklappt; Gruppen-Kacheln: Dateiliste aufgeklappt
    int first = 0, cnt = 0;                // nur Gruppen-Kacheln: Bereich der Gruppe in g_items
    const wchar_t* glyph = nullptr;        // nur Gruppen-Kacheln (Temp, Systemdateien): Symbol und Farbe links
    COLORREF col = 0;
};
static std::vector<AutoEntry> g_auto;
static std::vector<int> g_autoVis;  // Indizes in g_auto (bzw. g_brow), die der Filter durchlaesst
static std::vector<AutoEntry> g_brow, g_browTmp;  // Browser-Seite: eine Karte pro Browser (nutzt dieselbe Kartenliste wie Autostart)
static std::atomic<bool> g_browLoading{false};
static std::vector<AutoEntry> g_drv, g_drvTmp;  // Laufwerke-Seite: eine Karte pro Laufwerk
static std::vector<AutoEntry> g_grp;            // Temp- und Systemdateien-Seite: eine Karte pro Gruppe (level = Gruppennummer)
static std::vector<AutoEntry> g_unin, g_uninTmp;  // Programme-Seite: eine Karte pro installiertem Programm
static std::atomic<bool> g_uninLoading{false};
static unsigned long long g_uninStamp = 0;      // UninstStamp() beim letzten Einlesen: neu gelesen wird nur, wenn sich seitdem etwas geaendert hat
static bool g_unSortSize = true;                // true = nach Groesse, false = nach Name
static std::atomic<bool> g_drvLoading{false};
static std::vector<AutoEntry>& Cur() { return g_page == kBrowserPage ? g_brow : g_page == kDrivePage ? g_drv : g_page == kUninstPage ? g_unin : (g_page >= 1 && g_page <= 3) ? g_grp : g_auto; }

static const wchar_t* kBrowserName[kBrowsers] = {L"Google Chrome", L"Microsoft Edge", L"Brave", L"Mozilla Firefox", L"Opera GX"};
static const wchar_t* kBrowserExe[kBrowsers] = {L"chrome.exe", L"msedge.exe", L"brave.exe", L"firefox.exe", L"opera.exe"};

// Winzige Partitionen (unter 1 GB) und die "System-reserviert"-Partition verwirren nur und lassen sich nicht aufraeumen
static bool IsHiddenDrive(const wchar_t* root, unsigned long long total) {
    if (total < (1ull << 30)) return true;
    wchar_t label[64]{};
    GetVolumeInformationW(root, label, 64, nullptr, nullptr, nullptr, nullptr, 0);
    return _wcsicmp(label, L"System-reserviert") == 0 || _wcsicmp(label, L"System Reserved") == 0 || _wcsicmp(label, L"Systemreserviert") == 0;
}

static bool IsRunning(const wchar_t* exe) {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{sizeof pe};
    bool found = false;
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe))
        if (_wcsicmp(pe.szExeFile, exe) == 0) { found = true; break; }
    CloseHandle(s);
    return found;
}

// ---- Laufwerke: Belegung ueber die Windows-API, Gesundheit ueber die Windows-Speicherverwaltung (nur lesend) ----

// Skript als Base64 fuer powershell -EncodedCommand (so gibt es keine Anfuehrungszeichen-Probleme); leer bei Fehler
static std::wstring PsEncode(const std::wstring& script) {
    DWORD n = 0;
    CryptBinaryToStringW((const BYTE*)script.data(), (DWORD)(script.size() * 2), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &n);
    std::wstring b64(n, L'\0');
    if (!CryptBinaryToStringW((const BYTE*)script.data(), (DWORD)(script.size() * 2), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, b64.data(), &n)) return L"";
    b64.resize(wcslen(b64.c_str()));
    return b64;
}
static const wchar_t* kPsArgs = L" -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -EncodedCommand ";

// Fuehrt ein PowerShell-Skript unsichtbar aus und sammelt die Ausgabe (UTF-8); bricht nach 25 Sekunden ab
static bool RunPowerShellCapture(const std::wstring& script, std::string& out) {
    const std::wstring b64 = PsEncode(script);
    if (b64.empty()) return false;
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    std::wstring cmd = L"\"" + SystemFile(L"WindowsPowerShell\\v1.0\\powershell.exe") + L"\"" + kPsArgs + b64;
    STARTUPINFOW si{sizeof si};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi{};
    bool started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) != 0;
    CloseHandle(wr);
    if (!started) { CloseHandle(rd); return false; }
    auto drain = [&] {
        DWORD avail = 0;
        while (PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && avail) {
            char buf[4096];
            DWORD got = 0;
            if (!ReadFile(rd, buf, std::min<DWORD>(avail, sizeof buf), &got, nullptr) || !got) break;
            out.append(buf, got);
        }
    };
    const ULONGLONG t0 = GetTickCount64();
    bool done = false;
    for (;;) {
        drain();
        if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0) { drain(); done = true; break; }
        if (GetTickCount64() - t0 > 25000) { TerminateProcess(pi.hProcess, 1); break; }
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(rd);
    return done;
}

// ---- Speicherfresser-Finder: die 20 groessten Dateien eines Laufwerks (nur Anzeige, es wird nichts geloescht) ----
constexpr UINT WM_TOP_FILES = WM_APP + 12, WM_TOP_DONE = WM_APP + 13;  // WM_TOP_FILES: wParam = Laufwerksbuchstabe
constexpr UINT WM_ANALYZE_PATH = WM_APP + 20;   // Start mit --analyze <Ordner>: Ordner liegt in g_pendingAnalyze
constexpr ULONG_PTR kAnalyzeMagic = 0x7D7A0001;  // WM_COPYDATA eines zweiten Starts an die laufende Instanz
static std::wstring g_pendingAnalyze;
static std::atomic<bool> g_topBusy{false};
static std::wstring g_topLabel = L"C:";  // Anzeigename des gerade durchsuchten Laufwerks/Ordners
struct TopEntry { unsigned long long size = 0; std::wstring name, dir, full; FILETIME mt{}; };
static std::wstring g_topRoot;           // zuletzt durchsuchte Wurzel (fuer den Umschalter im Ergebnisfenster)
static bool g_topForgotten = false;      // true = nur grosse Dateien, die lange niemand angefasst hat
static std::vector<TopEntry> g_topList;
static std::wstring g_topTitle, g_topSub;  // Ergebnis, vom Thread vor WM_TOP_DONE gesetzt
static std::mutex g_topMx;

// root: "C:" (Laufwerk) oder voller Ordnerpfad ohne abschliessenden Backslash; label: Anzeigename fuer Titel und Statuszeile
// forgotten: nur Dateien ab 50 MB, die seit ueber einem Jahr weder geaendert noch benutzt wurden (Datei-Zugriffszeit, wenn Windows sie fuehrt);
// Programmordner, Windows, AppData und Spiele-Bibliotheken werden dabei uebersprungen (dort ist "alt" nicht "vergessen")
static void StartTopFilesAt(HWND h, std::wstring root, std::wstring label, bool forgotten = false) {
    if (g_topBusy.exchange(true)) return;
    g_topLabel = label;
    g_topRoot = root;
    g_topForgotten = forgotten;
    InvalidateRect(h, nullptr, FALSE);
    auto finished = std::make_shared<bool>(false);
    Bg([root, label, forgotten, finished] {
        struct F { unsigned long long size; std::wstring path; FILETIME mt; };
        ULARGE_INTEGER cutoff{};
        {
            FILETIME nowFt;
            GetSystemTimeAsFileTime(&nowFt);
            ULARGE_INTEGER n;
            n.LowPart = nowFt.dwLowDateTime; n.HighPart = nowFt.dwHighDateTime;
            cutoff.QuadPart = n.QuadPart - 365ull * 24 * 3600 * 10000000ull;
        }
        constexpr unsigned long long kForgotMin = 50ull * 1048576ull;
        static const wchar_t* const kSkipDirs[] = {L"Windows", L"Program Files", L"Program Files (x86)", L"ProgramData", L"$Recycle.Bin", L"System Volume Information", L"AppData",
                                                   L"steamapps", L"Epic Games", L"WindowsApps", L"GOG Galaxy", L"Ubisoft Game Launcher", L"Riot Games"};
        std::vector<F> top;  // absteigend nach Groesse, hoechstens 20
        unsigned long long sum = 0;
        // \\?\-Praefix: auch sehr lange Pfade; Netzwerkpfade werden zu \\?\UNC\...
        const std::wstring base = root.rfind(L"\\\\?\\", 0) == 0 ? root
                                : root.rfind(L"\\\\", 0) == 0 ? L"\\\\?\\UNC\\" + root.substr(2)
                                                              : L"\\\\?\\" + root;
        auto display = [](const std::wstring& full) {  // Praefix fuer die Anzeige wieder entfernen
            return full.rfind(L"\\\\?\\UNC\\", 0) == 0 ? L"\\\\" + full.substr(8) : full.substr(4);
        };
        std::vector<std::wstring> stack{base};
        while (!stack.empty()) {
            const std::wstring dir = std::move(stack.back());
            stack.pop_back();
            WIN32_FIND_DATAW fd;
            HANDLE f = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (f == INVALID_HANDLE_VALUE) continue;
            do {
                const std::wstring name = fd.cFileName;
                if (name == L"." || name == L"..") continue;
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;  // Verknuepfungen nie verfolgen
                const std::wstring full = dir + L"\\" + name;
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    if (dir == base && _wcsicmp(name.c_str(), L"Windows") == 0) continue;  // Windows selbst: nichts, was man loeschen sollte
                    if (forgotten) {
                        bool skip = false;
                        for (const wchar_t* sk : kSkipDirs) if (_wcsicmp(name.c_str(), sk) == 0) skip = true;
                        if (skip) continue;
                    }
                    stack.push_back(full);
                    continue;
                }
                if (_wcsicmp(name.c_str(), L"pagefile.sys") == 0 || _wcsicmp(name.c_str(), L"hiberfil.sys") == 0 || _wcsicmp(name.c_str(), L"swapfile.sys") == 0) continue;
                const unsigned long long sz = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                if (forgotten) {
                    if (sz < kForgotMin) continue;
                    ULARGE_INTEGER lw, la;
                    lw.LowPart = fd.ftLastWriteTime.dwLowDateTime; lw.HighPart = fd.ftLastWriteTime.dwHighDateTime;
                    la.LowPart = fd.ftLastAccessTime.dwLowDateTime; la.HighPart = fd.ftLastAccessTime.dwHighDateTime;
                    if (std::max(lw.QuadPart, la.QuadPart) >= cutoff.QuadPart) continue;   // vor kurzem geaendert oder benutzt
                }
                sum += sz;
                if (top.size() < 20 || sz > top.back().size) {
                    top.push_back({sz, display(full), fd.ftLastWriteTime});
                    std::sort(top.begin(), top.end(), [](const F& a, const F& b) { return a.size > b.size; });
                    if (top.size() > 20) top.resize(20);
                }
            } while (FindNextFileW(f, &fd));
            FindClose(f);
        }
        std::vector<TopEntry> list;
        for (const auto& e : top) {
            const fs::path p = e.path;
            list.push_back({e.size, p.filename().wstring(), p.parent_path().wstring(), e.path, e.mt});
        }
        {
            std::lock_guard<std::mutex> lk(g_topMx);
            g_topTitle = (forgotten ? std::wstring(L"Vergessene Dateien auf ") : std::wstring(L"Größte Dateien auf ")) + label;
            g_topSub = top.empty() ? std::wstring(forgotten ? L"Nichts gefunden: keine Datei über 50 MB, die über ein Jahr unberührt ist." : L"Keine Dateien gefunden.")
                                   : std::wstring(forgotten ? L"Größte, über 1 Jahr unberührt  ·  zusammen " : L"Die 20 größten  ·  zusammen ") + FormatSize(sum);
            g_topList = std::move(list);
        }
        *finished = true;
    }, [h, label, finished] {
        if (!*finished) {
            std::lock_guard<std::mutex> lk(g_topMx);
            g_topTitle = L"Größte Dateien auf " + label;
            g_topSub = L"Die Suche wurde durch einen Fehler unterbrochen.";
            g_topList.clear();
        }
        g_topBusy = false;
        PostMessageW(h, WM_TOP_DONE, 0, 0);
    });
}

static void StartTopFiles(HWND h, wchar_t letter) {
    const std::wstring drive = std::wstring(1, letter) + L":";
    StartTopFilesAt(h, drive, drive);
}

// Physische Platten samt Gesundheitswerten; eine Zeile pro Platte: Nr|Name|Typ|Bus|Status|Betrieb|Temp|Abnutzung|Std|Lesefehler|Schreibfehler|Laufwerksbuchstaben
static const wchar_t* kDiskScript =
    L"[Console]::OutputEncoding=[Text.Encoding]::UTF8; $ErrorActionPreference='SilentlyContinue';"
    L"foreach($d in Get-PhysicalDisk){ $r=$d | Get-StorageReliabilityCounter;"
    L"$l=(Get-Partition -DiskNumber ([int]$d.DeviceId) | Where-Object {$_.DriveLetter} | ForEach-Object {[string]$_.DriveLetter}) -join ',';"
    L"'{0}|{1}|{2}|{3}|{4}|{5}|{6}|{7}|{8}|{9}|{10}|{11}' -f $d.DeviceId,$d.FriendlyName,$d.MediaType,$d.BusType,$d.HealthStatus,($d.OperationalStatus -join ','),$r.Temperature,$r.Wear,$r.PowerOnHours,$r.ReadErrorsTotal,$r.WriteErrorsTotal,$l }";

// Viele Laufwerke (z. B. SATA-SSDs) melden ihre Werte nur mit Administrator-Rechten. Der Knopf "Details (Admin)" fragt deshalb einmal per UAC
// nach und liest die Werte nur lesend aus; das Ergebnis bleibt bis zum Beenden im Speicher.
constexpr UINT WM_ADMIN_DONE = WM_APP + 14;  // wParam 1 = Werte gelesen
static std::atomic<bool> g_adminBusy{false};
static std::string g_adminRaw;
static std::mutex g_adminMx;
static void StartDriveScan(HWND h);

static void StartAdminHealth(HWND h) {
    if (g_adminBusy.exchange(true)) return;
    auto ok = std::make_shared<bool>(false);
    Bg([ok] {
        const fs::path out = StateFile().parent_path() / (L"health_" + std::to_wstring(GetTickCount64()) + L".tmp");
        { std::ofstream f{out}; }  // die Datei gehoert uns; das erhoehte Skript fuellt sie nur
        std::wstring q;
        for (wchar_t c : out.wstring()) { q += c; if (c == L'\'') q += c; }
        const std::wstring script = L"$o=@(& { " + std::wstring(kDiskScript) + L" }); $o | Out-File -LiteralPath '" + q + L"' -Encoding utf8";
        const std::wstring b64 = PsEncode(script);
        if (!b64.empty()) {
            const std::wstring exe = SystemFile(L"WindowsPowerShell\\v1.0\\powershell.exe");
            const std::wstring args = std::wstring(kPsArgs + 1) + b64;
            SHELLEXECUTEINFOW sei{sizeof sei};
            sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
            sei.lpVerb = L"runas";
            sei.lpFile = exe.c_str();
            sei.lpParameters = args.c_str();
            sei.nShow = SW_HIDE;
            if (ShellExecuteExW(&sei) && sei.hProcess) {  // bei "Abbrechen" in der UAC-Abfrage schlaegt der Aufruf fehl
                WaitForSingleObject(sei.hProcess, 60000);
                CloseHandle(sei.hProcess);
                std::ifstream in(out, std::ios::binary);
                std::string raw(std::istreambuf_iterator<char>(in), {});
                if (!raw.empty()) {
                    std::lock_guard<std::mutex> lk(g_adminMx);
                    g_adminRaw = std::move(raw);
                    *ok = true;
                }
            }
        }
        std::error_code ec;
        fs::remove(out, ec);
    }, [h, ok] {
        g_adminBusy = false;
        PostMessageW(h, WM_ADMIN_DONE, *ok ? 1 : 0, 0);
    });
}

static void StartDriveScan(HWND h) {
    g_drv.clear();
    g_autoVis.clear();
    g_drvLoading = true;
    Bg([] {
        std::string raw;
        {
            std::lock_guard<std::mutex> lk(g_adminMx);
            raw = g_adminRaw;
        }
        const bool haveAdmin = !raw.empty();  // schon mit Administrator-Rechten gelesen
        if (!haveAdmin) RunPowerShellCapture(kDiskScript, raw);
        std::vector<std::vector<std::wstring>> disks;
        {
            const std::wstring all = Utf8ToW(raw);
            size_t pos = 0;
            while (pos < all.size()) {
                size_t e = all.find(L'\n', pos);
                if (e == std::wstring::npos) e = all.size();
                std::wstring line = all.substr(pos, e - pos);
                pos = e + 1;
                while (!line.empty() && (line.back() == L'\r' || line.back() == L' ')) line.pop_back();
                std::vector<std::wstring> f;
                size_t s = 0;
                for (;;) {
                    size_t b = line.find(L'|', s);
                    f.push_back(line.substr(s, b == std::wstring::npos ? std::wstring::npos : b - s));
                    if (b == std::wstring::npos) break;
                    s = b + 1;
                }
                if (f.size() >= 12) disks.push_back(std::move(f));
            }
        }
        std::vector<AutoEntry> v;
        const DWORD mask = GetLogicalDrives();
        for (int i = 2; i < 26; ++i) {  // A: und B: (Disketten) ueberspringen
            if (!(mask & (1u << i))) continue;
            wchar_t root[4] = {(wchar_t)(L'A' + i), L':', L'\\', 0};
            const UINT type = GetDriveTypeW(root);
            if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) continue;
            ULARGE_INTEGER fr{}, tot{}, fa{};
            if (!GetDiskFreeSpaceExW(root, &fr, &tot, &fa) || tot.QuadPart == 0 || IsHiddenDrive(root, tot.QuadPart)) continue;
            wchar_t label[64]{}, fsn[32]{};
            GetVolumeInformationW(root, label, 64, nullptr, nullptr, nullptr, fsn, 32);
            AutoEntry e;
            e.drive = true;
            e.name = std::wstring(1, root[0]) + L":  ·  " + (label[0] ? std::wstring(label) : type == DRIVE_REMOVABLE ? L"Wechseldatenträger" : L"Lokaler Datenträger");
            e.freeB = fr.QuadPart;
            e.totalB = tot.QuadPart;
            e.bytes = tot.QuadPart - fr.QuadPart;
            const std::wstring letter(1, root[0]);
            const std::vector<std::wstring>* d = nullptr;
            for (const auto& f : disks) {
                std::wstring ls = L"," + f[11] + L",";
                if (ls.find(L"," + letter + L",") != std::wstring::npos) { d = &f; break; }
            }
            if (!d) {
                e.sub = std::wstring(fsn);
                e.level = 0;
                e.health = L"Gesundheit nicht verfügbar (z. B. bei USB-Laufwerken)";
                e.cmd = e.name + L"\nWindows meldet für dieses Laufwerk keine Gesundheitswerte.";
            } else {
                const auto& f = *d;
                auto num = [&](size_t k) { return f[k].empty() ? -1.0 : _wtof(f[k].c_str()); };
                const double temp = num(6), wear = num(7), poh = num(8), rerr = num(9), werr = num(10);
                std::wstring base;
                if (_wcsicmp(f[4].c_str(), L"Healthy") == 0) { e.level = 1; base = L"Gesund"; }
                else if (_wcsicmp(f[4].c_str(), L"Warning") == 0) { e.level = 2; base = L"Warnung"; }
                else if (_wcsicmp(f[4].c_str(), L"Unhealthy") == 0) { e.level = 3; base = L"Fehlerhaft"; }
                else { e.level = 0; base = L"Gesundheit nicht verfügbar"; }
                std::vector<std::wstring> ex;
                wchar_t b[64];
                if (temp > 0) { swprintf_s(b, L"%.0f °C", temp); ex.push_back(b); }
                if (wear >= 0) { swprintf_s(b, L"Abnutzung %.0f %%", wear); ex.push_back(b); }
                if (poh >= 0) { swprintf_s(b, L"%.0f Std. in Betrieb", poh); ex.push_back(b); }
                if (rerr > 0) { swprintf_s(b, L"%.0f Lesefehler", rerr); ex.push_back(b); }
                if (werr > 0) { swprintf_s(b, L"%.0f Schreibfehler", werr); ex.push_back(b); }
                if (!f[5].empty() && _wcsicmp(f[5].c_str(), L"OK") != 0) ex.push_back(L"Betriebsstatus: " + f[5]);
                if (ex.empty()) ex.push_back(haveAdmin ? L"Windows meldet keine weiteren Werte" : L"mehr Werte mit „Details (Admin)“");
                if (e.level == 1 && (wear >= 80 || rerr > 0 || werr > 0 || temp >= 70)) { e.level = 2; base = L"Gesund, aber auffällig"; }
                e.health = base;
                for (const auto& x : ex) e.health += L"  ·  " + x;
                std::wstring typ = _wcsicmp(f[2].c_str(), L"SSD") == 0 || _wcsicmp(f[2].c_str(), L"HDD") == 0 ? f[2] : L"";
                if (!f[3].empty() && _wcsicmp(f[3].c_str(), L"Unknown") != 0) typ += (typ.empty() ? L"" : L" ") + f[3];
                e.disk = f[1];
                e.sub = f[1] + (typ.empty() ? L"" : L"  ·  " + typ);
                auto val = [&](double x, const wchar_t* unit) {
                    if (x < 0) return std::wstring(L"nicht verfügbar");
                    wchar_t t[48];
                    swprintf_s(t, L"%.0f%s", x, unit);
                    return std::wstring(t);
                };
                e.cmd = e.name + L"\nDatenträger " + f[0] + L": " + f[1] + L"\nTyp: " + (typ.empty() ? L"unbekannt" : typ) + L"\nDateisystem: " + fsn +
                        L"\nStatus: " + base + L"\nTemperatur: " + (temp > 0 ? val(temp, L" °C") : L"nicht verfügbar") + L"\nAbnutzung: " + val(wear, L" %") +
                        L"\nBetriebsstunden: " + val(poh, L"") + L"\nLesefehler: " + val(rerr, L"") + L"\nSchreibfehler: " + val(werr, L"");
            }
            if (e.sub.empty()) e.sub = type == DRIVE_REMOVABLE ? L"Wechseldatenträger" : L"Lokaler Datenträger";
            e.sub = e.sub.empty() ? std::wstring(fsn) : e.sub;
            v.push_back(std::move(e));
        }
        for (auto& e : v) e.sub = e.sub.empty() ? L"Laufwerk" : e.sub;
        {
            std::lock_guard<std::mutex> lk(g_statMx);
            g_drvTmp = std::move(v);
        }
    }, [h] {
        g_drvLoading = false;
        PostMessageW(h, WM_DRIVE_DONE, 0, 0);
    });
}

// Misst die Browser-Caches im Hintergrund (kann bei grossen Caches dauern) und meldet sich per WM_BROWSER_DONE
static void StartBrowserScan(HWND h) {
    g_brow.clear();
    g_autoVis.clear();
    g_browLoading = true;
    Bg([] {
        ScanBrowsersCached(30000);  // frische Messung der Uebersicht wiederverwenden
        std::vector<AutoEntry> v;
        for (int b = 0; b < kBrowsers; ++b) {
            AutoEntry e;
            e.bidx = b;
            e.name = kBrowserName[b];
            unsigned long long bytes = 0;
            {
                std::lock_guard<std::mutex> lk(g_browScanMx);
                e.paths = g_browScan[b].paths;
                bytes = g_browScan[b].bytes;
            }
            e.avail = !e.paths.empty();
            e.warn = e.avail && IsRunning(kBrowserExe[b]);
            e.orig = e.want = e.avail && bytes > 0;
            if (!e.avail) e.sub = L"Nicht installiert oder noch nie benutzt";
            else {
                e.sub = bytes ? FormatSize(bytes) + L" Cache  ·  " + std::to_wstring(e.paths.size()) + L" Ordner"
                              : std::wstring(L"Cache ist leer");
                if (e.warn) e.sub += L"  ·  läuft gerade, bitte schließen";
                size_t n = 0;
                for (const auto& p : e.paths) {
                    if (n++ == 8) { e.cmd += L"\n… und " + std::to_wstring(e.paths.size() - 8) + L" weitere"; break; }
                    e.cmd += (e.cmd.empty() ? L"" : L"\n") + p.wstring();
                }
            }
            e.bytes = bytes;
            v.push_back(std::move(e));
        }
        for (int kind = 1; kind <= 2; ++kind)   // danach je Browser Verlauf und Cookies, standardmaessig aus (Cookies loeschen meldet dich bei Webseiten ab)
            for (int b : {0, 1, 2, 4, 3}) {
                if (b == 3 && kind == 1) continue;   // Firefox-Verlauf nicht (liegt zusammen mit den Lesezeichen)
                AutoEntry e;
                e.bidx = b;
                e.bkind = kind;
                e.name = std::wstring(kBrowserName[b]) + L" · " + (kind == 1 ? L"Verlauf" : L"Cookies");
                AddBrowserData(e.paths, b, kind);
                unsigned long long bytes = 0;
                std::error_code ec;
                for (const auto& f : e.paths) { const auto sz = fs::file_size(f, ec); if (!ec) bytes += sz; ec.clear(); }
                e.bytes = bytes;
                e.avail = !e.paths.empty();
                e.orig = e.want = false;
                e.warn = e.avail && IsRunning(kBrowserExe[b]);
                e.sub = !e.avail ? std::wstring(L"Nichts gefunden")
                                 : FormatSize(bytes) + L"  ·  " + (kind == 1 ? L"Besuchte Seiten, Favoriten-Symbole und Top-Sites; Lesezeichen bleiben" : L"Du wirst bei Webseiten abgemeldet");
                if (e.warn) e.sub += L"  ·  läuft gerade, bitte schließen";
                for (const auto& f : e.paths) e.cmd += (e.cmd.empty() ? L"" : L"\n") + f.wstring();
                v.push_back(std::move(e));
            }
        {
            std::lock_guard<std::mutex> lk(g_statMx);
            g_browTmp = std::move(v);
        }
    }, [h] {
        g_browLoading = false;
        PostMessageW(h, WM_BROWSER_DONE, 0, 0);
    });
}
static HWND g_alist, g_search, g_ttList;
static int g_aScroll = 0, g_aHover = -1;  // Scrollposition (Pixel) und Zeile unter der Maus
static bool g_aHotToggle = false;
static int g_aItem = -1;  // aufgeklappte Gruppen-Kachel: Index in g_items unter der Maus
static RECT g_infoRect{}, g_searchCard{};  // logische Koordinaten; Info-Icon im Seitenkopf und Rahmen des Suchfelds
static bool g_infoHot = false;
static RECT g_modeRect{};   // Umschalter Standard | Ultra-Tiefenreinigung in der Kopfzeile (logische Koordinaten, leer = nicht sichtbar)
static int g_modeHot = 0;   // 1 = Maus ueber "Standard", 2 = ueber "Ultra"
constexpr int ID_SEARCH = 109, kARowBase = 60, kAGap = 8;
static int RowH() { return g_page == kDrivePage ? 104 : (g_page >= 1 && g_page <= 3) ? 72 : g_page == kUninstPage ? 68 : kARowBase; }  // Laufwerks-Karten sind hoeher (Balken + Gesundheitszeile)
// Autostart: eine angeklickte Karte klappt Pfad und Herausgeber auf und ist dann um kDetailH hoeher; alle anderen Seiten haben gleich hohe Karten
constexpr int kDetailH = 48;
constexpr int kFileH = 30, kFileTop = 4, kFileEnd = 10;  // aufgeklappte Gruppen-Kachel: Hoehe einer Datei-Zeile, Abstand darueber und darunter
static int RowHOf(int vis) {
    int h = RowH();
    if (g_page == kAutoPage && vis >= 0 && vis < (int)g_autoVis.size() && g_auto[g_autoVis[vis]].open) h += kDetailH;
    if (IsFilePage(g_page) && vis >= 0 && vis < (int)g_autoVis.size())
        if (const AutoEntry& e = g_grp[g_autoVis[vis]]; e.open) h += kFileTop + e.cnt * kFileH + kFileEnd;
    return h;
}
static int RowTopL(int vis) {  // Oberkante der Karte vis in logischen Einheiten (ohne Scrollen)
    int y = 0;
    for (int i = 0; i < vis; ++i) y += RowHOf(i) + kAGap;
    return y;
}
static const wchar_t* kRunPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kApprovedPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\";

static bool ReadApproved(const std::wstring& sub, const std::wstring& value) {
    bool enabled = true;
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, (kApprovedPath + sub).c_str(), 0, KEY_READ, &k) == ERROR_SUCCESS) {
        BYTE b[12];
        DWORD n = sizeof b, type = 0;
        if (RegQueryValueExW(k, value.c_str(), nullptr, &type, b, &n) == ERROR_SUCCESS && type == REG_BINARY && n >= 1)
            enabled = !(b[0] & 1);  // 02/06 = an, 03/07 = aus
        RegCloseKey(k);
    }
    return enabled;
}

static bool WriteApproved(const std::wstring& sub, const std::wstring& value, bool enable) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, (kApprovedPath + sub).c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return false;
    BYTE b[12]{};
    b[0] = enable ? 2 : 3;
    if (!enable) {
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        memcpy(b + 4, &ft, sizeof ft);
    }
    bool ok = RegSetValueExW(k, value.c_str(), 0, REG_BINARY, b, sizeof b) == ERROR_SUCCESS;
    RegCloseKey(k);
    return ok;
}

static bool IsOwnEntry(const std::wstring& s) {
    std::wstring l = s;
    std::transform(l.begin(), l.end(), l.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    return l.find(L"duncanstidy") != std::wstring::npos || l.find(L"duncan's tidy") != std::wstring::npos;
}

// Zeigt der Autostart-Befehl auf eine Datei, die es nicht mehr gibt (Rest einer deinstallierten Software)?
// Nur eindeutige Faelle mit absolutem Pfad zaehlen; alles andere gilt als vorhanden, damit nichts falsch markiert wird.
static std::wstring LowerW(std::wstring s);
static std::wstring ParseCommandPath(const std::wstring& cmd) {  // Programmdatei aus einem Autostart-Befehl (Umgebungsvariablen aufgeloest)
    wchar_t buf[2048];
    DWORD n = ExpandEnvironmentStringsW(cmd.c_str(), buf, 2048);
    std::wstring ex = (n && n <= 2048) ? std::wstring(buf) : cmd;
    const size_t s = ex.find_first_not_of(L" \t");
    if (s == std::wstring::npos) return L"";
    ex = ex.substr(s);
    if (ex[0] == L'"') {
        const size_t e = ex.find(L'"', 1);
        return ex.substr(1, e == std::wstring::npos ? std::wstring::npos : e - 1);
    }
    const size_t x = LowerW(ex).find(L".exe");
    return x != std::wstring::npos ? ex.substr(0, x + 4) : ex.substr(0, ex.find(L' '));
}
static bool IsAbsolutePath(const std::wstring& p) {
    return (p.size() > 3 && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/')) || p.rfind(L"\\\\", 0) == 0;
}
// Nur feste lokale Laufwerke (C:\ ...) werden abgefragt; Netzlaufwerke und getrennte Freigaben koennten einen Zugriff lange blockieren
static bool IsFixedLocalPath(const std::wstring& p) {
    if (p.size() < 3 || p[1] != L':') return false;
    wchar_t root[4] = {p[0], L':', L'\\', 0};
    return GetDriveTypeW(root) == DRIVE_FIXED;
}
static bool CommandTargetMissing(const std::wstring& cmd) {
    const std::wstring p = ParseCommandPath(cmd);
    if (p.empty() || !IsAbsolutePath(p) || !IsFixedLocalPath(p)) return false;
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
    const DWORD err = GetLastError();
    return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

// Vollstaendiger Pfad der Datei, die ein Autostart-Befehl startet (leer, wenn es sie nicht gibt)
static std::wstring ResolveCommandPath(const std::wstring& cmd) {
    const std::wstring p = ParseCommandPath(cmd);
    if (p.empty()) return L"";
    if (!IsAbsolutePath(p)) {
        wchar_t full[MAX_PATH];
        return SearchPathW(nullptr, p.c_str(), L".exe", MAX_PATH, full, nullptr) ? std::wstring(full) : L"";
    }
    return (IsFixedLocalPath(p) && GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) ? p : L"";
}

// Ziel einer Verknuepfung im Autostart-Ordner; andere Dateien zeigen auf sich selbst
static std::wstring StartupTarget(const fs::path& file) {
    std::wstring ext = file.extension().wstring();
    for (auto& c : ext) c = (wchar_t)towlower(c);
    if (ext != L".lnk") return file.wstring();
    static std::unordered_map<std::wstring, std::wstring> cache;
    auto it = cache.find(file.wstring());
    if (it != cache.end()) return it->second;
    static const bool com = (CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED), true);
    (void)com;
    std::wstring out;
    IShellLinkW* sl = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) {
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) {
            wchar_t t[MAX_PATH]{}, x[MAX_PATH]{};
            if (SUCCEEDED(pf->Load(file.c_str(), STGM_READ)) && SUCCEEDED(sl->GetPath(t, MAX_PATH, nullptr, SLGP_RAWPATH)) && t[0] &&
                ExpandEnvironmentStringsW(t, x, MAX_PATH))
                out = x;
            pf->Release();
        }
        sl->Release();
    }
    if (out.empty() || !IsFixedLocalPath(out) || GetFileAttributesW(out.c_str()) == INVALID_FILE_ATTRIBUTES) out = file.wstring();  // Ziel unbekannt: die Verknuepfung selbst zeigen
    cache[file.wstring()] = out;
    return out;
}

// Symbol, Herausgeber (CompanyName aus den Versionsinfos) und Dateigroesse eines Programms; wird pro Datei einmal ermittelt
struct ExeInfo {
    HICON icon = nullptr;
    std::wstring publisher;
    unsigned long long size = 0;
};
static ExeInfo GetExeInfo(const std::wstring& path) {
    static std::unordered_map<std::wstring, ExeInfo> cache;
    static std::mutex mx;  // wird vom UI-Thread (Autostart) und vom Programme-Scan benutzt
    {
        std::lock_guard<std::mutex> lk(mx);
        auto it = cache.find(path);
        if (it != cache.end()) return it->second;
    }
    ExeInfo e;
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof sfi, SHGFI_ICON | SHGFI_LARGEICON)) e.icon = sfi.hIcon;
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) e.size = ((unsigned long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    DWORD ignored;
    const DWORD n = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (n) {
        std::vector<char> buf(n);
        struct Lang { WORD lang, page; }* lt = nullptr;
        UINT len = 0;
        if (GetFileVersionInfoW(path.c_str(), 0, n, buf.data()) && VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", (LPVOID*)&lt, &len) && len >= sizeof(Lang)) {
            wchar_t q[64];
            swprintf_s(q, L"\\StringFileInfo\\%04x%04x\\CompanyName", lt->lang, lt->page);
            LPWSTR v = nullptr;
            UINT vl = 0;
            if (VerQueryValueW(buf.data(), q, (LPVOID*)&v, &vl) && v) e.publisher = v;
        }
    }
    {
        std::lock_guard<std::mutex> lk(mx);
        cache[path] = e;
    }
    return e;
}

// Trägt Symbol, Herausgeber und die Startauswirkung ein. Die Auswirkung ist eine grobe Schaetzung nach Dateigroesse (keine Messung).
static void FillExeInfo(AutoEntry& e, const std::wstring& path) {
    if (path.empty()) return;
    e.exePath = path;
    const ExeInfo ei = GetExeInfo(path);
    e.icon = ei.icon;
    e.publisher = ei.publisher;
    e.impact = ei.size == 0 ? 0 : ei.size < (4ull << 20) ? 1 : ei.size < (40ull << 20) ? 2 : 3;
}
