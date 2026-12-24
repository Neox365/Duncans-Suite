// programme.inc - Programme (Deinstallieren) (Teil von Download-Cleaner.cpp, wird dort eingebunden).
// ---- Programme (Deinstallieren): klassische Windows-Programme aus der Registry; der Knopf startet das eigene Deinstallationsprogramm.
// Gelesen wird nur; es werden weder Registry-Eintraege noch Reste-Ordner angefasst. ----
struct InstalledApp {
    std::wstring name, publisher, version, date, loc, iconSrc, uninst;
    unsigned long long size = 0;
};

static std::vector<InstalledApp> ReadInstalled(bool withSizes) {
    std::vector<InstalledApp> out;
    std::unordered_map<std::wstring, bool> seen;
    auto readRoot = [&](HKEY root, REGSAM wow) {
        HKEY k;
        if (RegOpenKeyExW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0, KEY_READ | wow, &k) != ERROR_SUCCESS) return;
        for (DWORD i = 0;; ++i) {
            wchar_t sub[256];
            DWORD sl = 256;
            const LONG r = RegEnumKeyExW(k, i, sub, &sl, nullptr, nullptr, nullptr, nullptr);
            if (r == ERROR_NO_MORE_ITEMS) break;
            if (r != ERROR_SUCCESS) continue;
            HKEY a;
            if (RegOpenKeyExW(k, sub, 0, KEY_READ | wow, &a) != ERROR_SUCCESS) continue;
            auto str = [&](const wchar_t* n) {
                wchar_t b[1024]{};
                DWORD sz = sizeof b;
                return RegGetValueW(a, nullptr, n, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, b, &sz) == ERROR_SUCCESS ? std::wstring(b) : std::wstring();
            };
            auto num = [&](const wchar_t* n) {
                DWORD v = 0, sz = sizeof v;
                return RegGetValueW(a, nullptr, n, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS ? v : 0u;
            };
            InstalledApp e;
            e.name = str(L"DisplayName");
            e.uninst = str(L"UninstallString");
            const std::wstring rel = str(L"ReleaseType");
            // Updates, Systemkomponenten und Eintraege ohne Deinstallation gehoeren nicht in die Liste
            const bool skip = e.name.empty() || e.uninst.empty() || num(L"SystemComponent") == 1 || num(L"NoRemove") == 1 || !str(L"ParentKeyName").empty() ||
                              rel == L"Update" || rel == L"Hotfix" || rel == L"Security Update" || rel == L"Service Pack" || IsOwnEntry(e.name);
            if (!skip) {
                e.publisher = str(L"Publisher");
                e.version = str(L"DisplayVersion");
                const std::wstring d = str(L"InstallDate");
                if (d.size() == 8 && std::all_of(d.begin(), d.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
                    e.date = d.substr(0, 4) + L"-" + d.substr(4, 2) + L"-" + d.substr(6, 2);
                e.loc = str(L"InstallLocation");
                e.iconSrc = str(L"DisplayIcon");
                e.size = (unsigned long long)num(L"EstimatedSize") * 1024ull;
                if (seen.emplace(LowerW(e.name) + L"|" + e.version, true).second) out.push_back(std::move(e));
            }
            RegCloseKey(a);
        }
        RegCloseKey(k);
    };
    readRoot(HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY);
    readRoot(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY);
    readRoot(HKEY_CURRENT_USER, 0);
    if (withSizes)  // fehlt die Groessenangabe, den Programmordner messen (aber nie "C:\" oder "C:\Program Files" selbst)
        for (auto& e : out) {
            if (e.size || e.loc.empty() || !IsFixedLocalPath(e.loc)) continue;
            const fs::path rp = fs::path(e.loc).relative_path();
            if (std::distance(rp.begin(), rp.end()) >= 2) e.size = PathSize(e.loc);
        }
    return out;
}

// Datei, aus der das Symbol des Programms stammt: DisplayIcon, sonst das Deinstallationsprogramm
static std::wstring IconPathOf(const InstalledApp& a) {
    std::wstring s = a.iconSrc;
    if (!s.empty()) {
        if (s[0] == L'"') {
            const size_t e = s.find(L'"', 1);
            s = s.substr(1, e == std::wstring::npos ? std::wstring::npos : e - 1);
        } else if (const size_t c = s.rfind(L','); c != std::wstring::npos) {
            s = s.substr(0, c);
        }
        if (IsFixedLocalPath(s) && GetFileAttributesW(s.c_str()) != INVALID_FILE_ATTRIBUTES) return s;
    }
    return ResolveCommandPath(a.uninst);
}

constexpr UINT WM_UNINST_DONE = WM_APP + 16, WM_UNINSTALL = WM_APP + 17;  // WM_UNINSTALL: wParam = Index in g_unin

// Kennzahl der installierten Programme (Anzahl und letzte Aenderung der drei Registry-Schluessel): aendert sich, sobald ein Programm dazukommt oder verschwindet
static unsigned long long UninstStamp() {
    unsigned long long s = 1;
    const std::pair<HKEY, REGSAM> roots[] = {{HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY}, {HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY}, {HKEY_CURRENT_USER, 0}};
    for (const auto& [root, wow] : roots) {
        DWORD n = 0;
        FILETIME ft{};
        HKEY k;
        if (RegOpenKeyExW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0, KEY_READ | wow, &k) == ERROR_SUCCESS) {
            RegQueryInfoKeyW(k, nullptr, nullptr, nullptr, &n, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &ft);
            RegCloseKey(k);
        }
        s = s * 1099511628211ull + (((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime) + n;
    }
    return s;
}

static void StartUninstScan(HWND h) {
    if (g_uninLoading.exchange(true)) return;
    g_uninStamp = UninstStamp();
    g_unin.clear();
    g_autoVis.clear();
    Bg([] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // fuer die Symbol-Ermittlung (SHGetFileInfo) in diesem Thread
        std::vector<AutoEntry> v;
        for (const auto& a : ReadInstalled(true)) {
            AutoEntry e;
            e.name = a.name;
            e.publisher = a.publisher;
            e.uninst = a.uninst;
            e.bytes = a.size;
            e.exePath = IconPathOf(a);
            e.cmd = a.loc.empty() ? a.uninst : a.loc;  // Tooltip: Installationsordner
            std::wstring sub;
            for (const std::wstring& part : {a.publisher, a.version.empty() ? std::wstring() : L"v" + a.version, a.date})
                if (!part.empty()) sub += (sub.empty() ? L"" : L"  ·  ") + part;
            e.sub = sub.empty() ? std::wstring(L"Unbekannt") : sub;
            if (!e.exePath.empty()) e.icon = GetExeInfo(e.exePath).icon;  // im Hintergrund, nicht beim Anzeigen
            v.push_back(std::move(e));
        }
        {
            std::lock_guard<std::mutex> lk(g_statMx);
            g_uninTmp = std::move(v);
        }
        CoUninitialize();
    }, [h] {
        g_uninLoading = false;
        PostMessageW(h, WM_UNINST_DONE, 0, 0);
    });
}

static void SortUninst() {
    std::sort(g_unin.begin(), g_unin.end(), [](const AutoEntry& a, const AutoEntry& b) {
        if (g_unSortSize && a.bytes != b.bytes) return a.bytes > b.bytes;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
}

// Startet das Deinstallationsprogramm eines Eintrags (mit Windows' eigener Rechteabfrage, falls es Administratorrechte braucht)
static bool RunUninstall(const std::wstring& cmd) {
    wchar_t buf[2048];
    const DWORD n = ExpandEnvironmentStringsW(cmd.c_str(), buf, 2048);
    std::wstring ex = (n && n <= 2048) ? std::wstring(buf) : cmd;
    const size_t s0 = ex.find_first_not_of(L" \t");
    if (s0 == std::wstring::npos) return false;
    ex = ex.substr(s0);
    std::wstring exe, args;
    if (ex[0] == L'"') {
        const size_t e = ex.find(L'"', 1);
        exe = ex.substr(1, e == std::wstring::npos ? std::wstring::npos : e - 1);
        args = e == std::wstring::npos ? L"" : ex.substr(e + 1);
    } else if (const size_t x = LowerW(ex).find(L".exe"); x != std::wstring::npos) {
        exe = ex.substr(0, x + 4);
        args = ex.substr(x + 4);
    } else {
        const size_t sp = ex.find(L' ');
        exe = ex.substr(0, sp);
        args = sp == std::wstring::npos ? L"" : ex.substr(sp);
    }
    if (_wcsicmp(exe.c_str(), L"msiexec.exe") == 0 || _wcsicmp(exe.c_str(), L"msiexec") == 0) {
        exe = SystemFile(L"msiexec.exe");  // immer das echte aus dem Systemordner
    } else if (!IsAbsolutePath(exe)) {
        wchar_t full[MAX_PATH];
        if (!SearchPathW(nullptr, exe.c_str(), L".exe", MAX_PATH, full, nullptr)) return false;
        exe = full;
    }
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    const std::wstring dir = fs::path(exe).parent_path().wstring();
    SHELLEXECUTEINFOW sei{sizeof sei};
    sei.fMask = SEE_MASK_NOASYNC;
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.empty() ? nullptr : args.c_str();
    sei.lpDirectory = dir.empty() ? nullptr : dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}

static void LoadAutostart() {
    g_auto.clear();
    auto addRun = [&](HKEY root, REGSAM wow, const wchar_t* sub, bool all) {
        HKEY k;
        if (RegOpenKeyExW(root, kRunPath, 0, KEY_READ | wow, &k) != ERROR_SUCCESS) return;
        for (DWORD i = 0;; ++i) {
            wchar_t name[512];
            DWORD nl = 512, type = 0, dl = 0;
            LONG r = RegEnumValueW(k, i, name, &nl, nullptr, &type, nullptr, &dl);
            if (r == ERROR_NO_MORE_ITEMS) break;
            if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) continue;
            std::vector<wchar_t> buf(dl / 2 + 2, 0);
            DWORD sz = dl;
            if (RegQueryValueExW(k, name, nullptr, &type, (BYTE*)buf.data(), &sz) != ERROR_SUCCESS) continue;
            AutoEntry e;
            e.name = name;
            e.cmd = buf.data();
            if (IsOwnEntry(e.name) || IsOwnEntry(e.cmd)) continue;  // die eigene automatische Bereinigung nicht anbieten
            e.approvedSub = sub;
            e.approvedValue = name;
            e.allUsers = all;
            e.missing = CommandTargetMissing(e.cmd);
            FillExeInfo(e, ResolveCommandPath(e.cmd));
            e.orig = e.want = ReadApproved(e.approvedSub, e.approvedValue);
            g_auto.push_back(std::move(e));
        }
        RegCloseKey(k);
    };
    addRun(HKEY_CURRENT_USER, 0, L"Run", false);
    addRun(HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, L"Run", true);
    addRun(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, L"Run32", true);
    for (bool all : {false, true}) {
        fs::path dir = KnownFolder(all ? FOLDERID_CommonStartup : FOLDERID_Startup);
        std::error_code ec;
        for (const auto& f : DirEntries(dir)) {
            std::wstring fn = f.path().filename().wstring();
            if (!f.is_regular_file(ec) || _wcsicmp(fn.c_str(), L"desktop.ini") == 0 || IsOwnEntry(fn)) continue;
            AutoEntry e;
            e.name = f.path().stem().wstring();
            e.cmd = fn;
            e.approvedSub = L"StartupFolder";
            e.approvedValue = fn;
            FillExeInfo(e, StartupTarget(f.path()));
            e.allUsers = all;
            e.orig = e.want = ReadApproved(e.approvedSub, e.approvedValue);
            g_auto.push_back(std::move(e));
        }
    }
    // Aktive zuerst (die startet Windows wirklich), innerhalb davon alphabetisch
    std::sort(g_auto.begin(), g_auto.end(), [](const AutoEntry& a, const AutoEntry& b) {
        if (a.orig != b.orig) return a.orig;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
}

static std::wstring LowerW(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    return s;
}

// Gemeinsam fuer die Kartenlisten (Autostart/Browser/Laufwerke, Groesste Dateien, Schutzliste):
// neue Scrollposition aus einer WM_VSCROLL-Meldung, und Bildlaufleiste samt Position an die Zeilenzahl anpassen
static int ScrollPosFrom(HWND h, WPARAM w, int step) {
    SCROLLINFO si{sizeof si, SIF_ALL};
    GetScrollInfo(h, SB_VERT, &si);
    int pos = si.nPos;
    switch (LOWORD(w)) {
    case SB_LINEUP: pos -= step / 2; break;
    case SB_LINEDOWN: pos += step / 2; break;
    case SB_PAGEUP: pos -= (int)si.nPage; break;
    case SB_PAGEDOWN: pos += (int)si.nPage; break;
    case SB_TOP: pos = 0; break;
    case SB_BOTTOM: pos = si.nMax; break;
    case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = si.nTrackPos; break;
    }
    return pos;
}
static void SyncScroll(HWND wnd, int total, int& scroll) {
    RECT cr;
    GetClientRect(wnd, &cr);
    scroll = std::clamp(scroll, 0, std::max(0, total - (int)cr.bottom));
    SCROLLINFO si{sizeof si, SIF_RANGE | SIF_PAGE | SIF_POS, 0, std::max(0, total - 1), (UINT)cr.bottom, scroll};
    SetScrollInfo(wnd, SB_VERT, &si, TRUE);
    InvalidateRect(wnd, nullptr, FALSE);
}

static void UpdateAutoScroll() {
    static bool busy = false;  // SetScrollInfo kann die Breite aendern und damit WM_SIZE ausloesen
    if (busy || !g_alist) return;
    busy = true;
    RECT cr;
    GetClientRect(g_alist, &cr);
    const int total = D(RowTopL((int)g_autoVis.size()));
    g_aScroll = std::clamp(g_aScroll, 0, std::max(0, total - (int)cr.bottom));
    SCROLLINFO si{sizeof si, SIF_RANGE | SIF_PAGE | SIF_POS, 0, std::max(0, total - 1), (UINT)cr.bottom, g_aScroll};
    SetScrollInfo(g_alist, SB_VERT, &si, TRUE);
    if (g_ttList) {
        GetClientRect(g_alist, &cr);
        TOOLINFOW ti{sizeof ti};
        ti.hwnd = g_alist;
        ti.uId = 1;
        ti.rect = cr;
        SendMessageW(g_ttList, TTM_NEWTOOLRECTW, 0, (LPARAM)&ti);
    }
    InvalidateRect(g_alist, nullptr, FALSE);
    busy = false;
}

static void FilterAutostart() {
    wchar_t q[128]{};
    if (g_search) GetWindowTextW(g_search, q, 128);
    const std::wstring ql = LowerW(q);
    g_autoVis.clear();
    for (int i = 0; i < (int)Cur().size(); ++i)
        if (ql.empty() || LowerW(Cur()[i].name).find(ql) != std::wstring::npos) g_autoVis.push_back(i);
    g_aHover = -1;
    g_aItem = -1;
}

static void PopulateAutostart() {
    LoadAutostart();
    g_aScroll = 0;
    FilterAutostart();
    UpdateAutoScroll();
}

// Eigene Liste: pro Programm eine Karte mit grossem Namen links und einem Schalter (An/Aus) rechts
static int AutoRowAt(int y) {
    if (y < 0) return -1;
    const double yl = (y + g_aScroll) / g_ui;
    int top = 0;
    for (int i = 0; i < (int)g_autoVis.size(); ++i) {
        const int h = RowHOf(i);
        if (yl < top + h) return i;
        top += h + kAGap;
        if (yl < top) return -1;  // Luecke zwischen den Karten
    }
    return -1;
}
// Freien Speicher eines Laufwerks mit Windows' eigenem Programm cipher /w ueberschreiben (drei Durchgaenge: 0x00, 0xFF, Zufall).
// Es laeuft in einem eigenen Konsolenfenster mit Fortschritt; das Fenster zu schliessen bricht ab. Dateien auf dem Laufwerk bleiben unberuehrt.
static bool StartFreeSpaceWipe(HWND owner, wchar_t letter) {
    wchar_t up = (wchar_t)towupper(letter);
    std::wstring q = std::wstring(L"Der freie Speicher von Laufwerk ") + up + L": wird dreimal überschrieben (0x00, 0xFF, Zufall), damit gelöschte Dateien nicht wiederherstellbar sind. Deine Dateien bleiben unberührt.\n\nDas kann je nach Größe Stunden dauern, belastet das Laufwerk und füllt es während des Laufs vorübergehend. Ein Konsolenfenster zeigt den Fortschritt; schließt du es, bricht der Vorgang ab.\n\nBei SSDs bringt das wenig (der Speicher verschiebt Daten intern) und verbraucht Schreibzyklen; dort hilft Verschlüsselung (BitLocker) mehr.\n\nStarten?";
    if (AppBox(owner, q.c_str(), L"Freien Speicher überschreiben", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return false;
    wchar_t sys[MAX_PATH]{};
    GetSystemDirectoryW(sys, MAX_PATH);
    const std::wstring cmd = L"cmd.exe /c title Tidy - Freien Speicher ueberschreiben & \"" + std::wstring(sys) + L"\\cipher.exe\" /w:" + up + L":\\ & echo. & echo Fertig. & pause";
    std::wstring line = cmd;
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, nullptr, &si, &pi)) {
        AppBox(owner, L"Windows konnte das Überschreiben nicht starten.", kApp, MB_OK | MB_ICONWARNING);
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

static void BuildGroupCards(int cat);  // seiten.inc

// Aufgeklappte Gruppen-Kachel: Index der Datei in g_items an der Fensterposition y, sonst -1
static int FileAt(int vis, int y) {
    if (!IsFilePage(g_page) || vis < 0 || vis >= (int)g_autoVis.size()) return -1;
    const AutoEntry& e = g_grp[g_autoVis[vis]];
    const double yl = (y + g_aScroll) / g_ui - RowTopL(vis) - RowH() - kFileTop;
    if (!e.open || yl < 0) return -1;
    const int k = (int)(yl / kFileH);
    return k < e.cnt && e.first + k < (int)g_items.size() ? e.first + k : -1;
}

static LRESULT CALLBACK AutoListProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    const int step = D(RowH() + kAGap);
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        UpdateAutoScroll();
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC wdc = BeginPaint(h, &ps);
        RECT cr;
        GetClientRect(h, &cr);
        HDC dc = CreateCompatibleDC(wdc);
        HBITMAP bm = CreateCompatibleBitmap(wdc, cr.right, cr.bottom);
        HGDIOBJ ob = SelectObject(dc, bm);
        FillRect(dc, &cr, g_bgBrush);
        SetBkMode(dc, TRANSPARENT);
        SetLogical(dc);
        const int W = (int)std::ceil(cr.right / g_ui);
        const double scrollL = g_aScroll / g_ui;
        const int n = (int)g_autoVis.size();
        if (n == 0) {
            SetTextAlign(dc, TA_CENTER);
            DrawTxt(dc, g_fMed, kMuted, W / 2, 40, g_page == kDrivePage ? (g_drvLoading ? L"Analysiere Laufwerke …" : L"Keine Laufwerke gefunden") : g_page == kBrowserPage ? L"Analysiere Browser …" : g_page == kUninstPage ? (g_uninLoading ? L"Analysiere Programme …" : g_unin.empty() ? L"Keine Programme gefunden" : L"Keine Treffer") : g_auto.empty() ? L"Keine Autostart-Programme gefunden" : L"Keine Treffer");
            SetTextAlign(dc, TA_LEFT);
        }
        int yAcc = 0;  // Oberkante der Karte i in logischen Einheiten, fortlaufend summiert
        for (int i = 0; i < n; ++i) {
            const int rowH = RowHOf(i);
            const int top = (int)std::lround(yAcc - scrollL);
            yAcc += rowH + kAGap;
            if (top + rowH < 0) continue;
            if (top * g_ui > cr.bottom) break;
            const AutoEntry& e = Cur()[g_autoVis[i]];
            const bool hot = g_aHover == i;
            RECT card{0, top, W - 2, top + rowH};
            const int viewH = (int)std::ceil(cr.bottom / g_ui);
            if (IsFilePage(g_page) && e.open) {  // kann bei tausenden Dateien sehr hoch werden: nur den sichtbaren Teil zeichnen
                card.top = std::max<LONG>(card.top, -40);
                card.bottom = std::min<LONG>(card.bottom, viewH + 40);
            }
            FillRound(dc, card, hot ? kCardHot : kCard, 18);
            if (e.drive) {  // Laufwerks-Karte: Name, Belegung als Balken, Gesundheitszeile
                const int lx = 22, rx = card.right - 22;
                const double used = e.totalB ? (double)e.bytes / (double)e.totalB : 0.0;
                wchar_t pc[32];
                swprintf_s(pc, L"%d %% belegt", (int)std::lround(used * 100));
                RECT pr{rx - 200, top + 12, rx, top + 34};
                SelectObject(dc, g_fSm);
                SetTextColor(dc, kSub);
                DrawTextW(dc, pc, -1, &pr, DT_RIGHT | DT_SINGLELINE);
                DrawFit(dc, g_fMed, kStrong, lx, top + 10, rx - 210, e.name);
                RECT track{lx, top + 42, rx, top + 50};
                FillRound(dc, track, kTrack, 8);
                RECT fill{track.left, track.top, track.left + std::max(8, (int)((track.right - track.left) * used)), track.bottom};
                FillRound(dc, fill, used > 0.9 ? RGB(248, 113, 113) : used > 0.75 ? RGB(251, 191, 36) : RGB(79, 140, 255), 8);
                DrawFit(dc, g_fSm, kSub, lx, top + 56, rx, FormatSize(e.freeB) + L" frei von " + FormatSize(e.totalB) + L"  ·  " + e.sub);
                const COLORREF hc = e.level == 1 ? kGood : e.level == 2 ? kWarn : e.level == 3 ? kBad : kMuted;
                DrawFit(dc, g_fSm, hc, lx, top + 78, rx - 440, L"●  " + e.health);
                RECT hr2{rx - 430, top + 78, rx - 215, top + 100};
                SelectObject(dc, g_fSm);
                SetTextColor(dc, hot ? kText : kMuted);
                DrawTextW(dc, L"Klick: größte Dateien", -1, &hr2, DT_RIGHT | DT_SINGLELINE | DT_NOPREFIX);
                RECT wp{rx - 205, top + 72, rx, top + 98};   // Knopf: freien Speicher ueberschreiben (Klick siehe WM_LBUTTONDOWN)
                FillRound(dc, wp, hot ? kSwitchOffHot : kSwitchOff, 26);
                SetTextColor(dc, kText);
                DrawTextW(dc, L"Leerraum überschreiben", -1, &wp, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                continue;
            }
            if (g_page == kUninstPage) {  // Programm: Symbol, Name, Herausgeber/Version/Datum, Groesse und Deinstallieren-Knopf
                const int ur = card.right - 20;
                RECT ub{ur - 150, top + (RowH() - 34) / 2, ur, top + (RowH() - 34) / 2 + 34};
                FillRound(dc, ub, Tint(kBad, kCard, (hot && g_aHotToggle) ? 1.0 : 0.78), 34);
                SelectObject(dc, g_fSm);
                SetTextColor(dc, RGB(255, 255, 255));
                DrawTextW(dc, L"Deinstallieren", -1, &ub, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                RECT zr{ub.left - 12 - 100, top, ub.left - 12, top + RowH()};
                SelectObject(dc, g_fMed);
                SetTextColor(dc, kSub);
                DrawTextW(dc, e.bytes ? FormatSize(e.bytes).c_str() : L"–", -1, &zr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                ResetLogical(dc);
                if (e.icon) DrawIconEx(dc, D(22), D(top + (RowH() - 32) / 2), e.icon, D(32), D(32), 0, nullptr, DI_NORMAL);
                SetLogical(dc);
                if (!e.icon) {
                    RECT gr{22, top + (RowH() - 32) / 2, 54, top + (RowH() - 32) / 2 + 32};
                    SelectObject(dc, g_fIcon);
                    SetTextColor(dc, kMuted);
                    DrawTextW(dc, L"\xE71D", -1, &gr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }
                DrawFit(dc, g_fMed, kStrong, 66, top + 12, zr.left - 8, e.name);
                DrawFit(dc, g_fSm, kMuted, 66, top + 38, zr.left - 8, e.sub);
                continue;
            }
            const int right = card.right - 20;
            RECT pill{right - 48, top + (RowH() - 28) / 2, right, top + (RowH() - 28) / 2 + 28};
            const bool toggleHot = hot && g_aHotToggle;
            FillRound(dc, pill, e.want ? (toggleHot ? RGB(52, 211, 110) : RGB(34, 197, 94)) : (toggleHot ? kSwitchOffHot : kSwitchOff), 28);
            RECT knob{e.want ? pill.right - 4 - 20 : pill.left + 4, pill.top + 4, e.want ? pill.right - 4 : pill.left + 4 + 20, pill.top + 24};
            FillRound(dc, knob, RGB(255, 255, 255), 20);
            RECT lab{pill.left - 72, top, pill.left - 14, top + RowH()};
            SelectObject(dc, g_fSm);
            SetTextColor(dc, e.want ? kGood : kMuted);
            DrawTextW(dc, e.want ? (e.sub.empty() ? L"An" : L"Leeren") : L"Aus", -1, &lab, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            const bool autoPage = g_page == kAutoPage;
            int textRight = lab.left - 8;
            if (IsFilePage(g_page)) {  // Pfeil: Klick auf die Kachel zeigt die einzelnen Dateien
                RECT ar{lab.left - 26, top, lab.left - 2, top + RowH()};
                SelectObject(dc, g_fIcon);
                SetTextColor(dc, hot ? kText : kMuted);
                DrawTextW(dc, e.open ? L"\xE70E" : L"\xE70D", -1, &ar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                textRight = ar.left - 8;
            }
            if (autoPage && e.want && !e.missing && e.impact) {  // Startauswirkung als kleines Etikett links vom Schalter
                static const wchar_t* kImp[] = {L"", L"Niedrig", L"Mittel", L"Hoch"};
                const COLORREF ic = e.impact == 1 ? kGood : e.impact == 2 ? kWarn : kBad;
                RECT chip{lab.left - 12 - 78, top + (RowH() - 24) / 2, lab.left - 12, top + (RowH() - 24) / 2 + 24};
                FillRound(dc, chip, Tint(ic, kCard, 0.18), 24);
                SelectObject(dc, g_fSm);
                SetTextColor(dc, ic);
                DrawTextW(dc, kImp[e.impact], -1, &chip, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                textRight = chip.left - 8;
            }
            const int tx = (e.glyph || autoPage) ? (e.glyph ? 78 : 66) : 22, dy = (RowH() - kARowBase) / 2;  // Gruppen-Kacheln: Symbol links; Autostart: Programm-Icon links
            if (autoPage) {
                ResetLogical(dc);
                if (e.icon) DrawIconEx(dc, D(22), D(top + (RowH() - 32) / 2), e.icon, D(32), D(32), 0, nullptr, DI_NORMAL);
                SetLogical(dc);
                if (!e.icon) {  // kein Symbol gefunden: neutrales Platzhalter-Zeichen
                    RECT gr{22, top + (RowH() - 32) / 2, 54, top + (RowH() - 32) / 2 + 32};
                    SelectObject(dc, g_fIcon);
                    SetTextColor(dc, kMuted);
                    DrawTextW(dc, L"\xE7B8", -1, &gr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }
            }
            if (e.glyph) {
                RECT bd{18, top + (RowH() - 44) / 2, 18 + 44, top + (RowH() - 44) / 2 + 44};
                FillRound(dc, bd, e.want ? e.col : Tint(e.col, kCard, 0.3), 44);
                SelectObject(dc, g_fIcon);
                SetTextColor(dc, RGB(255, 255, 255));
                DrawTextW(dc, e.glyph, -1, &bd, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            DrawFit(dc, g_fMed, e.want ? kStrong : kMuted, tx, top + 10 + dy, textRight, e.name);
            std::wstring sub = !e.sub.empty() ? e.sub : e.approvedSub == L"StartupFolder" ? L"Autostart-Ordner" : e.allUsers ? L"Für alle Benutzer" : L"Nur für dich";
            const bool changed = e.sub.empty() && e.want != e.orig;
            if (changed) sub += L"  ·  nicht gespeichert";
            if (e.missing) sub = L"Programm nicht gefunden  ·  " + sub;  // Eintrag zeigt auf eine Datei, die es nicht mehr gibt
            DrawFit(dc, g_fSm, e.missing ? kBad : (changed || e.warn) ? kWarn : kMuted, tx, top + 34 + dy, textRight, sub);
            if (autoPage && e.open) {  // Details: Pfad, Herausgeber und die Einschaetzung der Startauswirkung
                RECT sep{tx, top + RowH() - 2, card.right - 20, top + RowH() - 1};
                FillRound(dc, sep, kTrack, 1);
                static const wchar_t* kImpName[] = {L"", L"Niedrig", L"Mittel", L"Hoch"};
                std::wstring l2 = L"Herausgeber:  " + (e.publisher.empty() ? std::wstring(L"Unbekannt") : e.publisher);
                if (e.impact) l2 += L"   ·   " + std::wstring(L"Startauswirkung: ") + kImpName[e.impact] + L" (Schätzung nach Programmgröße)";
                DrawFit(dc, g_fSm, kSub, tx, top + RowH() + 2, card.right - 20, L"Pfad:  " + (e.exePath.empty() ? e.cmd : e.exePath));
                DrawFit(dc, g_fSm, kMuted, tx, top + RowH() + 24, card.right - 20, l2);
            }
            if (IsFilePage(g_page) && e.open) {  // einzelne Dateien mit Haken, Name und Groesse
                RECT sep{tx, top + RowH() - 2, right, top + RowH() - 1};
                FillRound(dc, sep, kTrack, 1);
                const int y0 = top + RowH() + kFileTop;
                for (int k = std::max(0, -y0 / kFileH); k < e.cnt && e.first + k < (int)g_items.size(); ++k) {
                    const int idx = e.first + k, y = y0 + k * kFileH;
                    if (y > viewH) break;
                    const bool on = g_itemOn[idx] != 0;
                    if (idx == g_aItem) FillRound(dc, RECT{tx - 8, y, right + 6, y + kFileH}, kTrack, 10);
                    RECT cb{tx, y + 6, tx + 18, y + 24};
                    FillRound(dc, cb, on ? RGB(34, 197, 94) : kSwitchOff, 6);
                    if (on) {
                        POINT tick[3] = {{tx + 4, y + 15}, {tx + 8, y + 19}, {tx + 14, y + 11}};
                        HPEN pen = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
                        HGDIOBJ op = SelectObject(dc, pen);
                        Polyline(dc, tick, 3);
                        SelectObject(dc, op);
                        DeleteObject(pen);
                    }
                    std::wstring size;
                    {
                        std::lock_guard<std::mutex> lk(g_statMx);
                        if (auto it = g_sizeCache.find(g_items[idx].wstring()); it != g_sizeCache.end()) size = FormatSize(it->second);
                    }
                    RECT zr{right - 100, y, right, y + kFileH};
                    SelectObject(dc, g_fSm);
                    SetTextColor(dc, kMuted);
                    DrawTextW(dc, size.c_str(), -1, &zr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                    RECT nr{tx + 28, y, zr.left - 8, y + kFileH};
                    SetTextColor(dc, on ? kText : kMuted);
                    DrawTextW(dc, ItemLabel(PageCat(g_page), g_items[idx]).c_str(), -1, &nr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
                }
            }
        }
        ResetLogical(dc);
        BitBlt(wdc, 0, 0, cr.right, cr.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, ob);
        DeleteObject(bm);
        DeleteDC(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_VSCROLL:
        g_aScroll = ScrollPosFrom(h, w, step);
        UpdateAutoScroll();
        return 0;
    case WM_MOUSEWHEEL:
        g_aScroll -= GET_WHEEL_DELTA_WPARAM(w) * step / 120;
        UpdateAutoScroll();
        {   // unter der ruhenden Maus liegt jetzt eine andere Zeile: neu bestimmen, sonst traefe der naechste Klick die alte
            POINT p{(short)LOWORD(l), (short)HIWORD(l)};
            RECT cr;
            GetClientRect(h, &cr);
            ScreenToClient(h, &p);
            if (PtInRect(&cr, p)) SendMessageW(h, WM_MOUSEMOVE, 0, MAKELPARAM(p.x, p.y));
        }
        return 0;
    case WM_MOUSEMOVE: {
        RECT cr;
        GetClientRect(h, &cr);
        const int x = (short)LOWORD(l), y = (short)HIWORD(l);
        const int row = AutoRowAt(y);
        const bool tg = row >= 0 && g_page != kDrivePage && x >= cr.right - D(g_page == kUninstPage ? 176 : 140) && (y + g_aScroll - D(RowTopL(row))) < D(RowH());  // nicht im aufgeklappten Detailbereich
        const int item = FileAt(row, y);
        if (row != g_aHover || tg != g_aHotToggle || item != g_aItem) {
            if ((row != g_aHover || item != g_aItem) && g_ttList) SendMessageW(g_ttList, TTM_POP, 0, 0);  // Tooltip fuer die neue Zeile neu aufbauen
            g_aHover = row;
            g_aItem = item;
            g_aHotToggle = tg;
            InvalidateRect(h, nullptr, FALSE);
        }
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        g_aHover = -1;
        g_aItem = -1;
        g_aHotToggle = false;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_SETCURSOR:
        if ((g_aHotToggle || ((g_page == kDrivePage || g_page == kAutoPage || IsFilePage(g_page)) && g_aHover >= 0)) && LOWORD(l) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649))); return TRUE; }
        break;
    case WM_LBUTTONDOWN:
        if (g_page == kDrivePage && g_aHover >= 0 && g_aHover < (int)g_autoVis.size()) {   // Knopf "Leerraum ueberschreiben" rechts unten auf der Karte
            RECT cr2;
            GetClientRect(h, &cr2);
            const int px = (short)LOWORD(l), py = (short)HIWORD(l) + g_aScroll - D(RowTopL(g_aHover));
            if (px >= cr2.right - D(24 + 205) && px <= cr2.right - D(24) && py >= D(72) && py <= D(98)) {
                const AutoEntry& we = Cur()[g_autoVis[g_aHover]];
                if (!we.name.empty()) StartFreeSpaceWipe(GetParent(h), we.name[0]);
                return 0;
            }
        }
        if (g_page == kDrivePage && g_aHover >= 0 && g_aHover < (int)g_autoVis.size() && !g_topBusy) {  // Laufwerks-Karte: groesste Dateien suchen
            const AutoEntry& de = Cur()[g_autoVis[g_aHover]];
            if (!de.name.empty()) PostMessageW(GetParent(h), WM_TOP_FILES, (WPARAM)de.name[0], 0);
            return 0;
        }
        if (g_page == kUninstPage) {  // Programme: nur der Deinstallieren-Knopf reagiert
            if (g_aHover >= 0 && g_aHotToggle && g_aHover < (int)g_autoVis.size()) PostMessageW(GetParent(h), WM_UNINSTALL, (WPARAM)g_autoVis[g_aHover], 0);
            return 0;
        }
        if (IsFilePage(g_page)) {  // Gruppen-Kachel: Haken einer Datei, Schalter der ganzen Gruppe oder auf- und zuklappen
            if (g_aHover < 0 || g_aHover >= (int)g_autoVis.size()) return 0;
            AutoEntry& e = g_grp[g_autoVis[g_aHover]];
            const int item = FileAt(g_aHover, (short)HIWORD(l));
            if (item >= 0) g_itemOn[item] = !g_itemOn[item];
            else if (g_aHotToggle) std::fill_n(g_itemOn.begin() + e.first, e.cnt, (char)!e.want);
            else if (((short)HIWORD(l) + g_aScroll) / g_ui - RowTopL(g_aHover) < RowH()) e.open = !e.open;
            else return 0;
            BuildGroupCards(PageCat(g_page));
            UpdateAutoScroll();
            return 0;
        }
        if (g_aHover >= 0 && g_aHotToggle && g_aHover < (int)g_autoVis.size()) {
            AutoEntry& e = Cur()[g_autoVis[g_aHover]];
            if (e.avail) e.want = !e.want;
            InvalidateRect(h, nullptr, FALSE);
            InvalidateRect(GetParent(h), nullptr, FALSE);
        } else if (g_page == kAutoPage && g_aHover >= 0 && g_aHover < (int)g_autoVis.size()) {  // Klick auf die Karte: Details ein- oder ausblenden
            AutoEntry& e = Cur()[g_autoVis[g_aHover]];
            e.open = !e.open;
            UpdateAutoScroll();
        }
        return 0;
    case WM_NOTIFY: {
        auto* hdr = (NMHDR*)l;
        if (hdr->code == TTN_GETDISPINFOW) {
            static std::wstring tip;
            auto* di = (NMTTDISPINFOW*)l;
            tip.clear();
            if (g_aItem >= 0 && g_aItem < (int)g_items.size()) tip = g_items[g_aItem].wstring();
            else if (g_aHover >= 0 && g_aHover < (int)g_autoVis.size()) tip = Cur()[g_autoVis[g_aHover]].cmd;
            di->lpszText = tip.data();
            return 0;
        }
        break;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

// Legt die Haken der Liste als Schalter ab; Rueckgabe: Anzahl geaenderter Eintraege (failed = nicht gelungen)
static int ApplyAutostart(int& failed) {
    int changed = 0;
    failed = 0;
    for (int i = 0; i < (int)g_auto.size(); ++i) {
        bool now = g_auto[i].want;
        if (now == g_auto[i].orig) continue;
        if (WriteApproved(g_auto[i].approvedSub, g_auto[i].approvedValue, now)) { g_auto[i].orig = now; ++changed; }
        else ++failed;
    }
    return changed;
}

// Fuellt die Liste mit dem aktuellen Inhalt der gewaehlten Kategorie (alles angehakt)
