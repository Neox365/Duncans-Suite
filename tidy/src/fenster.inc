// fenster.inc - Ultra-Aktionen, Ueber-, Update-, Dateien- und Schutzlisten-Fenster, UI-Start (Teil von Download-Cleaner.cpp, wird dort eingebunden).
// ---- Ultra-Aktionen: von Windows selbst ausgefuehrt, mit Administratorrechten (eine UAC-Abfrage) ----
// Das Skript laeuft ueber -EncodedCommand (keine Datei, die vor dem Start veraendert werden koennte) und nutzt nur Programme aus dem Systemordner.
enum { ULTRA_DISM = 1, ULTRA_VSS = 2, ULTRA_EVT = 4, ULTRA_WINOLD = 8 };
static fs::path WinOldPath() {  // Ordner der vorherigen Windows-Installation (nur wenn er ein echter Ordner und keine Verknuepfung ist)
    const fs::path p = KnownFolder(FOLDERID_Windows).parent_path() / L"Windows.old";
    std::error_code ec;
    if (!fs::is_directory(p, ec) || fs::is_symlink(p, ec)) return {};
    return p;
}
static std::atomic<int> g_ultraMask{0}, g_ultraDone{0}, g_ultraResult{0};

// Rueckgabe: -1 = Administrator-Abfrage abgelehnt oder Start fehlgeschlagen, sonst Maske der Aktionen, die NICHT gelungen sind
static int RunUltraActions(int mask, HWND owner) {
    std::wstring s = L"$ErrorActionPreference='Continue'; $f=0\n";
    if (mask & ULTRA_DISM)  // ersetzte Komponentenversionen entfernen; installierte Updates lassen sich danach nicht mehr deinstallieren
        s += L"& (Join-Path $env:windir 'System32\\dism.exe') /Online /Cleanup-Image /StartComponentCleanup /ResetBase | Out-Null; if ($LASTEXITCODE -ne 0) { $f+=1 }\n";
    if (mask & ULTRA_VSS)  // je Laufwerk alle Schattenkopien ausser der neuesten
        s += L"try { Get-CimInstance Win32_ShadowCopy | Group-Object VolumeName | ForEach-Object { $_.Group | Sort-Object InstallDate | Select-Object -SkipLast 1 | ForEach-Object { Remove-CimInstance -InputObject $_ -ErrorAction Stop } } } catch { $f+=2 }\n";
    if (mask & ULTRA_EVT)  // alle Ereignisprotokolle ausser Sicherheit; manche Kanaele lassen sich nicht leeren, das ist normal
        s += L"$w=Join-Path $env:windir 'System32\\wevtutil.exe'; $t=0; $bad=0; & $w el | Where-Object { $_ -and $_ -ne 'Security' } | ForEach-Object { $t++; & $w cl $_ 2>$null; if ($LASTEXITCODE -ne 0) { $bad++ } }; if ($t -gt 0 -and $bad -eq $t) { $f+=4 }\n";
    if (mask & ULTRA_WINOLD) {  // Windows.old: Besitz uebernehmen (takeown fragt je nach Sprache nach J oder Y), Rechte setzen, dann loeschen
        const fs::path wo = WinOldPath();
        if (wo.empty()) s += L"$f+=8\n";
        else {
            std::wstring q = wo.wstring();
            for (size_t i = 0; (i = q.find(L'\'', i)) != std::wstring::npos; i += 2) q.insert(i, L"'");
            s += L"$p='" + q + L"'; $sys=Join-Path $env:windir 'System32'; & (Join-Path $sys 'takeown.exe') /F $p /R /A /D Y 2>$null | Out-Null; & (Join-Path $sys 'takeown.exe') /F $p /R /A /D J 2>$null | Out-Null; "
                 L"& (Join-Path $sys 'icacls.exe') $p /grant '*S-1-5-32-544:(OI)(CI)F' /T /C /Q 2>$null | Out-Null; Remove-Item -LiteralPath $p -Recurse -Force -ErrorAction SilentlyContinue; if (Test-Path -LiteralPath $p) { $f+=8 }\n";
        }
    }
    s += L"exit $f";
    const std::wstring b64 = PsEncode(s);
    if (b64.empty()) return -1;
    const std::wstring exe = SystemFile(L"WindowsPowerShell\\v1.0\\powershell.exe");
    const std::wstring args = std::wstring(kPsArgs + 1) + b64;
    SHELLEXECUTEINFOW sei{sizeof sei};
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.hwnd = owner;   // die UAC-Abfrage soll vor dem Tidy-Fenster erscheinen und nicht dahinter
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) return -1;  // bei "Nein" in der UAC-Abfrage schlaegt der Aufruf fehl
    DWORD code = 0xFFFF;
    if (WaitForSingleObject(sei.hProcess, 60 * 60 * 1000) == WAIT_OBJECT_0) GetExitCodeProcess(sei.hProcess, &code);
    CloseHandle(sei.hProcess);
    return code == 0xFFFF ? (ULTRA_DISM | ULTRA_VSS | ULTRA_EVT | ULTRA_WINOLD) & mask : (int)(code & 15);
}

static void StartClean(HWND h, std::vector<fs::path> items, bool permanent, bool all, int cat, std::vector<fs::path> recycle = {}) {
    g_busy = true;
    g_progDone = 0;
    g_progTotal = std::max<int>(1, (int)(items.size() + recycle.size()));
    g_resOk = 0;
    g_resFail = 0;
    g_resFreed = 0;
    { std::lock_guard<std::mutex> lk(g_jobMx); g_skipped.clear(); }
    g_doneText.clear();
    g_doneSub.clear();
    ShowWindow(GetDlgItem(h, ID_CLEAN), SW_HIDE);  // an dieser Stelle zeichnet das Fenster den Balken
    InvalidateRect(h, nullptr, FALSE);
    StartAnim(h, false);
    std::vector<std::pair<fs::path, bool>> work;  // Eintrag + endgueltig (true) oder in den Papierkorb (false)
    for (auto& p : items) work.push_back({std::move(p), permanent});
    for (auto& p : recycle) work.push_back({std::move(p), false});
    Bg([=] {
        const bool restartExplorer = g_restartExplorer.exchange(false);
        if (restartExplorer) { KillExplorer(); Sleep(900); }
        auto last = std::chrono::steady_clock::now();
        for (const auto& [p, perm] : work) {
            std::wstring name = ItemLabel(cat, p);
            { std::lock_guard<std::mutex> lk(g_jobMx); g_curName = name; }
            unsigned long long sz = PathSize(p);
            bool ok = DeleteEntry(p, perm);
            if (ok) { ++g_resOk; g_resFreed += sz; } else ++g_resFail;
            {
                std::lock_guard<std::mutex> lk(g_jobMx);
                if (!ok && g_skipped.size() < 5) g_skipped.push_back(name);
            }
            ++g_progDone;
            auto now = std::chrono::steady_clock::now();
            if (now - last > std::chrono::milliseconds(40)) {
                last = now;
                PostMessageW(h, WM_CLEAN_TICK, 0, 0);
            }
        }
        if (restartExplorer) EnsureExplorer();
        if (const int um = g_ultraMask.exchange(0)) {  // Ultra-Aktionen laufen nach dem Loeschen; DISM braucht mehrere Minuten
            { std::lock_guard<std::mutex> lk(g_jobMx); g_curName = L"Windows-Komponentenspeicher, Schattenkopien und Ereignisprotokolle – das kann bis zu einer halben Stunde dauern, Tidy bitte offen lassen …"; }
            PostMessageW(h, WM_CLEAN_TICK, 0, 0);
            g_ultraStart = GetTickCount64();
            g_ultraResult = RunUltraActions(um, h);
            g_ultraStart = 0;
            g_ultraDone = um;
        }
        PostMessageW(h, WM_CLEAN_DONE, all ? 1 : 0, (LPARAM)cat);
    });
}

// Ultra-Tiefenreinigung, Vorschau (Dry Run): pro Gruppe Anzahl und Groesse der Eintraege, die geloescht wuerden
static std::wstring DeepPreview(const std::vector<fs::path>& sys) {
    int cnt[kMaxGroups]{};
    unsigned long long bytes[kMaxGroups]{};
    std::vector<std::pair<int, fs::path>> misses;
    {
        std::lock_guard<std::mutex> lk(g_statMx);
        for (const auto& p : sys) {
            const int g = GroupOf(CAT_SYS, p);
            if (g < 0 || g >= kMaxGroups) continue;
            ++cnt[g];
            auto it = g_sizeCache.find(p.wstring());
            if (it != g_sizeCache.end()) bytes[g] += it->second;
            else misses.push_back({g, p});
        }
    }
    for (const auto& m : misses) bytes[m.first] += PathSize(m.second);  // nicht vermessene Eintraege nachmessen
    std::wstring out;
    for (int g = 0; g < kMaxGroups; ++g)
        if (cnt[g]) out += L"\n   · " + std::wstring(GroupName(CAT_SYS, g)) + L": " + std::to_wstring(cnt[g]) + L" (" + FormatSize(bytes[g]) + L")";
    return out;
}

// Vorschau fuer die Rueckfrage: die groessten Eintraege einer Liste (Name und Groesse), der Rest als Anzahl. Bisher nicht vermessene Eintraege
// werden (hoechstens 60) nachgemessen und im Cache abgelegt, damit die Reihenfolge stimmt.
static std::wstring TopPreview(const std::vector<fs::path>& items, int cat, size_t n = 3) {
    if (items.empty()) return L"";
    std::vector<std::pair<unsigned long long, size_t>> sz;
    std::vector<size_t> misses;
    {
        std::lock_guard<std::mutex> lk(g_statMx);
        for (size_t i = 0; i < items.size(); ++i) {
            auto it = g_sizeCache.find(items[i].wstring());
            sz.push_back({it != g_sizeCache.end() ? it->second : 0, i});
            if (it == g_sizeCache.end() && misses.size() < 60) misses.push_back(i);
        }
    }
    for (size_t i : misses) {
        const unsigned long long b = PathSize(items[i]);
        sz[i].first = b;
        std::lock_guard<std::mutex> lk(g_statMx);
        g_sizeCache[items[i].wstring()] = b;
    }
    std::sort(sz.begin(), sz.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::wstring out;
    for (size_t k = 0; k < sz.size() && k < n; ++k) {
        out += L"\n      – " + ItemLabel(cat, items[sz[k].second]);
        if (sz[k].first) out += L" (" + FormatSize(sz[k].first) + L")";
    }
    if (sz.size() > n) out += std::wstring(L"\n      … ") + L"und " + std::to_wstring(sz.size() - n) + L" weitere";
    return out;
}

// Symbol- und Vorschau-Cache liegen im Explorer in Benutzung: nur mit kurzem Explorer-Neustart loeschbar. Ja = neu starten, Nein = diese Caches auslassen.
static void AskExplorerReset(HWND h, std::vector<fs::path>& items) {
    g_restartExplorer = false;
    if (!std::any_of(items.begin(), items.end(), [](const fs::path& p) { return IsExplorerCacheFile(p); })) return;
    if (AppBox(h, L"Symbol- und Vorschau-Cache des Explorers lassen sich nur löschen, wenn der Windows-Explorer dabei kurz beendet wird (Ordnerfenster und Taskleiste verschwinden für einen Moment und kommen von selbst zurück).\n\nExplorer dafür kurz neu starten?\n\nNein = diese Caches diesmal auslassen.",
               L"Ultra-Tiefenreinigung", MB_YESNO | MB_ICONQUESTION) == IDYES) {
        g_restartExplorer = true;
        return;
    }
    items.erase(std::remove_if(items.begin(), items.end(), [](const fs::path& p) { return IsExplorerCacheFile(p); }), items.end());
}

// Ultra-Aktionen: jede wird einzeln erklaert und bestaetigt (Ja = ausfuehren, Nein/Esc = auslassen). Rueckgabe: Maske der bestaetigten Aktionen
static int AskUltraActions(HWND h) {
    struct Q { int bit; const wchar_t* text; };
    static const Q kQ[] = {
        {ULTRA_DISM, L"Windows-Komponentenspeicher (WinSxS) bereinigen?\n\nStartet DISM mit /StartComponentCleanup /ResetBase und entfernt ersetzte Komponentenversionen. Das kann von einigen Minuten bis zu einer halben Stunde dauern; Tidy bitte so lange geöffnet lassen. Danach lassen sich bereits installierte Windows-Updates NICHT mehr deinstallieren. Nicht rückgängig zu machen.\n\nWindows fragt dafür einmal nach Administratorrechten."},
        {ULTRA_VSS, L"Alte Schattenkopien löschen?\n\nLöscht auf jedem Laufwerk alle Schattenkopien (Wiederherstellungspunkte, „Vorgängerversionen“) außer der neuesten. Ältere Wiederherstellungspunkte sind danach weg. Nicht rückgängig zu machen.\n\nBenötigt Administratorrechte."},
        {ULTRA_EVT, L"Windows-Ereignisprotokolle leeren?\n\nLeert alle Ereignisprotokolle (Anwendung, System, Setup …); das Sicherheitsprotokoll bleibt unberührt. Die Einträge helfen bei der Fehlersuche und sind danach weg. Nicht rückgängig zu machen.\n\nBenötigt Administratorrechte."},
        {ULTRA_WINOLD, L"Vorherige Windows-Installation (Windows.old) löschen?\n\nLöscht den Ordner Windows.old. Er enthält die Dateien der alten Windows-Version und braucht oft 10 bis 30 GB. Danach ist ein Zurückgehen auf die vorherige Windows-Version NICHT mehr möglich. Windows löscht den Ordner nach einigen Tagen auch selbst. Nicht rückgängig zu machen.\n\nBenötigt Administratorrechte."}};
    int mask = 0;
    for (const Q& q : kQ) {
        if (q.bit == ULTRA_WINOLD && WinOldPath().empty()) continue;  // nur anbieten, wenn der Ordner existiert
        if (AppBox(h, q.text, L"Ultra-Tiefenreinigung", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES) mask |= q.bit;   // Nein, Esc oder X = auslassen
    }
    return mask;
}

// Schliesst einen Browser freundlich (WM_CLOSE an seine Fenster, wie ein Klick auf das X) und wartet bis zu 8 Sekunden, bis er beendet ist.
// Nichts wird erzwungen: Laeuft ein Hintergrundprozess weiter, bleibt er bestehen.
static void CloseBrowserGracefully(const wchar_t* exe) {
    std::vector<DWORD> pids;
    if (HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); s != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{sizeof pe};
        for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe))
            if (_wcsicmp(pe.szExeFile, exe) == 0) pids.push_back(pe.th32ProcessID);
        CloseHandle(s);
    }
    struct Ctx { const std::vector<DWORD>* pids; } ctx{&pids};
    EnumWindows([](HWND w, LPARAM l) -> BOOL {
        auto* c = (Ctx*)l;
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (IsWindowVisible(w) && std::find(c->pids->begin(), c->pids->end(), pid) != c->pids->end()) PostMessageW(w, WM_CLOSE, 0, 0);
        return TRUE;
    }, (LPARAM)&ctx);
    for (int i = 0; i < 32 && IsRunning(exe); ++i) Sleep(250);
}
static int g_mbExtraH = 0;  // zusaetzliche Hoehe (px) fuer das naechste AppBox-Fenster, z. B. wenn die letzte Zeile sonst abgeschnitten wird
static int ShowBrowserPrompt(HWND owner, const std::wstring& names);
static void DoClean(HWND h) {
    if (g_page == 0) {  // Optimieren: Temp und Systemdateien
        if (!g_scanned) {
            AppBox(h, L"Die Analyse läuft noch. Bitte einen Moment warten.", kApp, MB_OK | MB_ICONINFORMATION);
            return;
        }
        CatStat t = Stat(CAT_TEMP), s = Stat(CAT_SYS), d = Stat(CAT_DL);
        if (t.count + s.count + d.count == 0) {
            AppBox(h, L"Es gibt nichts zu bereinigen.", kApp, MB_OK | MB_ICONINFORMATION);
            return;
        }
        auto items = ListItems(CAT_TEMP);
        auto sys = ListItems(CAT_SYS, DeepOn());
        auto dl = ListItems(CAT_DL);
        std::wstring q = L"Folgendes wird bereinigt:\n\n • Downloads: " + std::to_wstring(d.count) + L" (" + FormatSize(d.bytes) +
                         L") – landen im Papierkorb" + TopPreview(dl, CAT_DL) + L"\n • Temp-Dateien: " + std::to_wstring(t.count) + L" (" + FormatSize(t.bytes) +
                         L") – endgültig" + TopPreview(items, CAT_TEMP) + L"\n • Systemdateien: " + std::to_wstring(s.count) + L" (" + FormatSize(s.bytes) +
                         L") – endgültig" + (DeepOn() ? std::wstring() : TopPreview(sys, CAT_SYS)) +
                         L"\n\nGeschützte Dateien (Schutzliste) bleiben erhalten. Temp- und Systemdateien lassen sich nicht wiederherstellen.";
        if (DeepOn()) q += L"\n\nUltra-Tiefenreinigung – Systemdateien im Detail:" + DeepPreview(ListItems(CAT_SYS, true));
        g_mbExtraH = 40;   // die Rueckfrage ist lang: etwas Luft, damit die letzte Zeile bei anderer Schrift/Sprache nicht abgeschnitten wird
        if (AppBox(h, q.c_str(), L"Optimieren", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        if (DeepOn()) AskExplorerReset(h, sys);
        items.insert(items.end(), sys.begin(), sys.end());
        g_optDl = !dl.empty();
        StartClean(h, std::move(items), true, false, -1, std::move(dl));
        return;
    }
    if (g_page == kAutoPage) {
        int failed = 0, changed = ApplyAutostart(failed);
        std::wstring msg = changed ? std::to_wstring(changed) + L" Änderung(en) gespeichert. Sie gelten ab dem nächsten Start von Windows."
                                   : std::wstring(L"Es gab keine Änderungen.");
        if (failed) msg += L"\n\n" + std::to_wstring(failed) + L" Eintrag/Einträge konnten nicht geändert werden.";
        InvalidateRect(g_alist, nullptr, FALSE);
        InvalidateRect(h, nullptr, FALSE);
        AppBox(h, msg.c_str(), kApp, MB_OK | (failed ? MB_ICONWARNING : MB_ICONINFORMATION));
        return;
    }
    if (g_page == kBrowserPage) {
        if (g_browLoading) {
            AppBox(h, L"Die Analyse läuft noch. Bitte einen Moment warten.", kApp, MB_OK | MB_ICONINFORMATION);
            return;
        }
        std::vector<fs::path> picked;
        std::wstring names, running;
        std::vector<int> runIdx;  // gewaehlte Browser, die gerade laufen (live geprueft, nicht vom letzten Scan)
        bool anyHistory = false, anyCookies = false;
        for (int b = 0; b < (int)g_brow.size(); ++b) {
            const auto& e = g_brow[b];
            if (!e.avail || !e.want) continue;
            picked.insert(picked.end(), e.paths.begin(), e.paths.end());
            names += L"\n • " + e.name + L" (" + FormatSize(e.bytes) + L")";
            anyHistory = anyHistory || e.bkind == 1;
            anyCookies = anyCookies || e.bkind == 2;
            const int bi = e.bidx;
            if (bi >= 0 && bi < kBrowsers && IsRunning(kBrowserExe[bi]) && std::find(runIdx.begin(), runIdx.end(), bi) == runIdx.end()) {
                running += (running.empty() ? L"" : L", ") + std::wstring(kBrowserName[bi]);
                runIdx.push_back(bi);
            }
        }
        if (picked.empty()) {
            AppBox(h, L"Es ist kein Browser ausgewählt.", kApp, MB_OK | MB_ICONINFORMATION);
            return;
        }
        if (!runIdx.empty()) {  // Laufende Browser sperren ihre Cache-Dateien: vorher anbieten, sie zu schliessen
            const int a = ShowBrowserPrompt(h, running);
            if (a == IDCANCEL) return;
            if (a == IDYES) {
                SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32514)));
                for (int b : runIdx) CloseBrowserGracefully(kBrowserExe[b]);
                SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
                running.clear();  // nur die, die sich nicht schliessen liessen (z. B. Hintergrundprozess)
                for (int b : runIdx)
                    if (IsRunning(kBrowserExe[b])) running += (running.empty() ? L"" : L", ") + std::wstring(kBrowserName[b]);
            }
        }
        std::wstring q = (anyHistory || anyCookies) ? std::wstring(L"Diese Browser-Daten werden ENDGÜLTIG gelöscht:\n") + names
                               : std::wstring(L"Der Cache folgender Browser wird ENDGÜLTIG gelöscht:\n") + names;
        if (anyCookies) q += L"\n\nCookies: Du wirst bei Webseiten abgemeldet und musst dich neu anmelden.";
        if (anyHistory) q += L"\n\nVerlauf: Besuchte Seiten, Favoriten-Symbole und Top-Sites verschwinden.";
        q += (anyHistory || anyCookies) ? std::wstring(L"\n\nPasswörter und Lesezeichen bleiben erhalten.") : std::wstring(L"\n\nCookies, Passwörter, Verlauf und Lesezeichen bleiben erhalten.");
        if (!running.empty()) q += L"\n\nHinweis: " + running + L" läuft noch. Benutzte Dateien bleiben dann erhalten; am besten vorher schließen.";
        if (AppBox(h, q.c_str(), kApp, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        StartClean(h, std::move(picked), true, false, CAT_BROWSER);
        return;
    }
    if (g_listLoading) {
        AppBox(h, L"Die Analyse l\u00E4uft noch. Bitte einen Moment warten.", kApp, MB_OK | MB_ICONINFORMATION);
        return;
    }
    int cat = PageCat(g_page);
    std::vector<fs::path> chosen;
    for (int i = 0; i < (int)g_items.size(); ++i) {
        bool on = false;  // Kacheln: der Schalter der Gruppe gilt fuer alle ihre Eintraege
        for (const auto& e : g_grp) if (e.level == g_itemGroup[i]) on = e.want;
        if (on) chosen.push_back(g_items[i]);
    }
    const bool ultra = cat == CAT_SYS && UltraOn();  // Ultra: zusaetzlich DISM, Schattenkopien, Ereignisprotokolle (auch ohne Dateien)
    if (chosen.empty() && !ultra) {
        AppBox(h, L"Es ist nichts ausgewählt.", kApp, MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (cat == CAT_SYS && DeepOn()) {  // Ultra-Tiefenreinigung: erst die Vorschau je Gruppe, dann loeschen
        if (!chosen.empty()) {
            const std::wstring prev = L"Ultra-Tiefenreinigung – diese Systemdateien werden ENDGÜLTIG gelöscht:" + DeepPreview(chosen) +
                                      L"\n\nGeschützte Dateien (Schutzliste) und Systemordner bleiben erhalten; benutzte Dateien werden übersprungen. Nicht wiederherstellbar.";
            if (AppBox(h, prev.c_str(), L"Ultra-Tiefenreinigung", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
            AskExplorerReset(h, chosen);
        }
        const int um = ultra ? AskUltraActions(h) : 0;
        if (chosen.empty() && um == 0) {
            AppBox(h, L"Es ist nichts ausgewählt.", kApp, MB_OK | MB_ICONINFORMATION);
            return;
        }
        g_ultraMask = um;
        StartClean(h, std::move(chosen), true, false, cat);
        return;
    }
    wchar_t q[256];  // Satzbau ist je Sprache verschieden: ganzer Satz als Format
    swprintf_s(q, cat == CAT_DL ? L"%d von %d Einträgen in den Papierkorb verschieben?" : L"%d von %d Einträgen ENDGÜLTIG löschen? (nicht wiederherstellbar)",
               (int)chosen.size(), (int)g_items.size());

    if (AppBox(h, q, kApp, MB_YESNO | (cat == CAT_DL ? MB_ICONQUESTION : MB_ICONWARNING)) != IDYES) return;
    bool all = chosen.size() >= g_items.size();
    StartClean(h, std::move(chosen), cat != CAT_DL, all, cat);  // Ergebnis kommt per WM_CLEAN_DONE
}

// Info-Text des Symbols neben dem Seitentitel (Tooltip und Klick)

// Ausfuehrlicher Text (Klick aufs Info-Symbol)
static const wchar_t* PageInfo() {
    const int idx = g_page == 1 ? 0 : g_page == 2 ? 1 : g_page == 3 ? 2 : g_page == kBrowserPage ? 3 : g_page == kDrivePage ? 4 : g_page == kUninstPage ? 6 : 5;
    return kInfoTexts[idx];
}
// Kurzer Text (Mouseover)
static const wchar_t* PageTip() {
    switch (g_page) {
    case 1: return L"Dateien in deinem Downloads-Ordner. Beim Löschen landen sie im Papierkorb.\nKlick für die genaue Übersicht.";
    case 2: return L"Temporäre Dateien von Programmen. Werden endgültig gelöscht.\nKlick für die genaue Übersicht.";
    case 3: return L"Vorschaubild-Cache und Absturzberichte von Windows.\nKlick für die genaue Übersicht.";
    case kBrowserPage: return L"Zwischenspeicher (Cache) deiner Browser. Keine Passwörter oder Cookies.\nKlick für die genaue Übersicht.";
    case kDrivePage: return L"Belegung und Zustand deiner Laufwerke. Nur Anzeige.\nKlick für die genaue Übersicht.";
    case kUninstPage: return L"Installierte Programme. Deinstallieren startet den Uninstaller des Programms.\nKlick für die genaue Übersicht.";
    default: return L"Programme, die mit Windows starten. Hier ein- und ausschaltbar.\nKlick für die genaue Übersicht.";
    }
}

// Kopf der Dialoge: Farbverlauf und Logo (iconX < 0 = mittig); danach ist der DC wieder logisch skaliert
// App-Symbol in einer Pixelgroesse; pro Groesse nur einmal geladen, nicht bei jedem Neuzeichnen (auch der Splash zeichnet ~60x pro Sekunde)
static HICON AppIcon(int px) {
    static std::unordered_map<int, HICON> cache;
    auto it = cache.find(px);
    if (it != cache.end()) return it->second;
    HICON ic = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, px, px, 0);
    cache[px] = ic;
    return ic;
}

static void DrawDlgHeader(HDC dc, int W, int iconX = 28) {
    {
        int saved = SaveDC(dc);
        ResetLogical(dc);
        Gdiplus::Graphics g(dc);
        g.ScaleTransform((Gdiplus::REAL)g_ui, (Gdiplus::REAL)g_ui);
        Gdiplus::LinearGradientBrush gb(Gdiplus::RectF(0, 0, (Gdiplus::REAL)W, 120), Gdiplus::Color(255, 112, 72, 240),
                                        Gdiplus::Color(255, 24, 168, 232), Gdiplus::LinearGradientModeHorizontal);
        g.FillRectangle(&gb, 0.f, 0.f, (Gdiplus::REAL)W, 120.f);
        RestoreDC(dc, saved);
    }
    SetLogical(dc);
    if (HICON ic = AppIcon(D(64))) {
        ResetLogical(dc);
        DrawIconEx(dc, D(iconX < 0 ? (W - 64) / 2 : iconX), D(28), ic, D(64), D(64), 0, nullptr, DI_NORMAL);
        SetLogical(dc);
    }
}

// Zeigt ein Fenster modal mittig ueber owner und laeuft, bis es sich schliesst (open wird dabei vom Fenster selbst zurueckgesetzt).
// Die Fensterklasse wird beim ersten Aufruf registriert; ein erneutes Registrieren schlaegt harmlos fehl.
static bool ShowModal(HWND owner, const wchar_t* cls, WNDPROC proc, const wchar_t* title, int lw, int lh, bool& open) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = cls;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hIcon = g_logo;
    RegisterClassW(&wc);
    RECT r{0, 0, D(lw), D(lh)};
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRect(&r, style, FALSE);
    const bool free = !owner || !IsWindowVisible(owner);  // kein sichtbares Hauptfenster (Start, Tray, Kommandozeile): mittig auf dem Bildschirm, immer oben
    RECT o;
    if (free) SystemParametersInfoW(SPI_GETWORKAREA, 0, &o, 0);
    else GetWindowRect(owner, &o);
    const int w = r.right - r.left, hgt = r.bottom - r.top;
    open = true;
    HWND d = CreateWindowExW(WS_EX_DLGMODALFRAME | (free ? WS_EX_TOPMOST : 0), cls, title, style, o.left + ((o.right - o.left) - w) / 2,
                             o.top + ((o.bottom - o.top) - hgt) / 2, w, hgt, free ? nullptr : owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!d) { open = false; return false; }
    if (!free) EnableWindow(owner, FALSE);
    ShowWindow(d, SW_SHOW);
    if (free) SetForegroundWindow(d);
    MSG msg{};
    BOOL got = 0;
    while (open && (got = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && GetAncestor(msg.hwnd, GA_ROOT) == d) { DestroyWindow(d); continue; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (got == 0) {  // WM_QUIT: Fenster schliessen und die Beenden-Meldung weitergeben, sonst bliebe das Programm offen
        if (open) DestroyWindow(d);
        PostQuitMessage((int)msg.wParam);
    }
    if (!free) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }
    return true;
}

// ---- Ueber-Fenster ----

// ---- Update- und Neuigkeiten-Fenster (statt eines schlichten Meldungsfensters) ----
constexpr int ID_UD_OK = 240, ID_UD_NO = 241;
struct UpdDlg {
    std::wstring title, sub, notes, hint, heading;
    const wchar_t *okText = L"", *noText = nullptr;
    bool result = false, open = false;
};
static UpdDlg g_ud;

// "- Punkt" je Zeile wird zu "•  Punkt" mit Leerzeile dazwischen
static std::wstring NotesToBullets(const std::wstring& notes) {
    std::wstring out, line;
    auto flush = [&] {
        while (!line.empty() && (line.back() == L'\r' || line.back() == L' ')) line.pop_back();
        size_t s = line.find_first_not_of(L" \t");
        line = s == std::wstring::npos ? L"" : line.substr(s);
        if (!line.empty() && (line[0] == L'-' || line[0] == L'*')) {
            size_t t = line.find_first_not_of(L"-* \t");
            line = t == std::wstring::npos ? L"" : line.substr(t);
        }
        if (!line.empty()) {
            if (!out.empty()) out += L"\r\n";
            out += L"•  " + line;
        }
        line.clear();
    };
    for (wchar_t c : notes) {
        if (c == L'\n') flush();
        else line.push_back(c);
    }
    flush();
    return out;
}

static LRESULT CALLBACK UpdDlgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    constexpr int kW = 500, kH = 520;
    switch (m) {
    case WM_CREATE: {
        BOOL dark = g_dark;
        DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
        const int by = kH - 74;
        auto btn = [&](int id, const wchar_t* text, int x, int bw) {
            HWND b = CreateWindowW(L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, D(x), D(by), D(bw), D(46), h, (HMENU)(INT_PTR)id, nullptr, nullptr);
            SetWindowSubclass(b, ButtonProc, (UINT_PTR)id, 0);
        };
        if (g_ud.noText) {
            btn(ID_UD_NO, g_ud.noText, 28, 150);
            btn(ID_UD_OK, g_ud.okText, kW - 28 - 270, 270);
        } else {
            btn(ID_UD_OK, g_ud.okText, (kW - 270) / 2, 270);
        }
        HWND ed = CreateWindowW(L"EDIT", NotesToBullets(g_ud.notes).c_str(), WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                D(44), D(188), D(kW - 88), D(kH - 188 - 168), h, nullptr, nullptr, nullptr);
        SendMessageW(ed, WM_SETFONT, (WPARAM)g_fList, TRUE);
        SendMessageW(ed, EM_SETSEL, 0, 0);
        SetWindowTheme(ed, ThemeName(), nullptr);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC screen = BeginPaint(h, &ps);
        RECT cr;
        GetClientRect(h, &cr);
        HDC dc = CreateCompatibleDC(screen);
        HBITMAP bmp = CreateCompatibleBitmap(screen, cr.right, cr.bottom);
        HGDIOBJ old = SelectObject(dc, bmp);
        FillRect(dc, &cr, g_bgBrush);
        SetBkMode(dc, TRANSPARENT);
        const int W = (int)std::ceil(cr.right / g_ui);
        DrawDlgHeader(dc, W);
        DrawFit(dc, g_fBig, RGB(255, 255, 255), 112, 26, W - 24, g_ud.title);
        DrawFit(dc, g_fMed, kHdrSub, 112, 72, W - 24, g_ud.sub);
        DrawTxt(dc, g_fMed, kText, 28, 140, g_ud.heading);
        RECT card{28, 174, W - 28, kH - 150};
        FillRound(dc, card, kCard, 16);
        RECT hr{30, kH - 138, W - 30, kH - 84};  // Hinweis darf auf zwei Zeilen umbrechen
        SelectObject(dc, g_fSm);
        SetTextColor(dc, kMuted);
        DrawTextW(dc, g_ud.hint.c_str(), -1, &hr, DT_WORDBREAK | DT_NOPREFIX);
        ResetLogical(dc);
        BitBlt(screen, 0, 0, cr.right, cr.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
        DeleteObject(bmp);
        DeleteDC(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC:  // das schreibgeschuetzte Textfeld meldet sich so
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)w;
        SetTextColor(dc, kText);
        SetBkColor(dc, kCard);
        return (LRESULT)g_cardBrush;
    }
    case WM_DRAWITEM:
        DrawButton((const DRAWITEMSTRUCT*)l);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(w) == ID_UD_OK) { g_ud.result = true; DestroyWindow(h); }
        else if (LOWORD(w) == ID_UD_NO) DestroyWindow(h);
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        g_ud.open = false;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// Zeigt das Fenster modal. Rueckgabe: true, wenn der "OK"-Knopf gedrueckt wurde.
static bool ShowUpdateDialog(HWND owner, const std::wstring& title, const std::wstring& sub, const std::wstring& notes,
                             const std::wstring& hint, const wchar_t* okText, const wchar_t* noText, const wchar_t* heading = nullptr) {
    if (g_ud.open) return false;
    g_ud.title = title;
    g_ud.sub = sub;
    g_ud.notes = notes;
    g_ud.hint = hint;
    g_ud.okText = okText;
    g_ud.noText = noText;
    g_ud.heading = heading ? heading : L"Das ist neu";
    g_ud.result = false;
    ShowModal(owner, L"DuncansTidyUpdDlg", UpdDlgProc, title.c_str(), 500, 520, g_ud.open);
    return g_ud.result;
}

// ---- Fenster "Groesste Dateien": zweizeilige Karten (Name gross, Pfad klein), Klick zeigt die Datei im Explorer ----
constexpr int ID_TOP_OK = 242, ID_TOP_MODE = 243, kTopRow = 62, kTopGap = 10;
static bool g_topOpen = false;
static HWND g_topListWnd;
static int g_topScroll = 0, g_topHover = -1;

static void UpdateTopScroll() {
    if (g_topListWnd) SyncScroll(g_topListWnd, (int)g_topList.size() * D(kTopRow + kTopGap), g_topScroll);
}

static int TopRowAt(int y) {
    const int step = D(kTopRow + kTopGap);
    const int row = (y + g_topScroll) / step;
    if (y < 0 || (y + g_topScroll) % step >= D(kTopRow) || row < 0 || row >= (int)g_topList.size()) return -1;
    return row;
}

// Zeigt die Datei markiert im Windows-Explorer (explorer.exe liegt im Windows-Ordner, nicht in System32)
static void ShowInExplorer(const std::wstring& full) {
    wchar_t wd[MAX_PATH];
    const UINT n = GetWindowsDirectoryW(wd, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    const std::wstring exe = std::wstring(wd) + L"\\explorer.exe";
    const std::wstring args = L"/select,\"" + full + L"\"";
    ShellExecuteW(nullptr, L"open", exe.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL);
}

static LRESULT CALLBACK TopListProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    const int step = D(kTopRow + kTopGap);
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        UpdateTopScroll();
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
        const double scrollL = g_topScroll / g_ui;
        const int n = (int)g_topList.size();
        for (int i = std::max(0, (int)(scrollL / (kTopRow + kTopGap))); i < n; ++i) {
            const int top = (int)std::lround(i * (kTopRow + kTopGap) - scrollL);
            if (top * g_ui > cr.bottom) break;
            const TopEntry& e = g_topList[i];
            RECT card{0, top, W - 2, top + kTopRow};
            FillRound(dc, card, g_topHover == i ? kCardHot : kCard, 16);
            SelectObject(dc, g_fMed);
            SetTextColor(dc, kSub);
            RECT sr{W - 2 - 130, top + 10, W - 2 - 18, top + 36};
            DrawTextW(dc, FormatSize(e.size).c_str(), -1, &sr, DT_RIGHT | DT_SINGLELINE | DT_NOPREFIX);
            DrawFit(dc, g_fMed, kStrong, 20, top + 10, W - 2 - 140, e.name);
            std::wstring dirLine = e.dir;
            if (g_topForgotten && (e.mt.dwLowDateTime || e.mt.dwHighDateTime)) {   // wann zuletzt geaendert
                SYSTEMTIME st{};
                FILETIME lf;
                FileTimeToLocalFileTime(&e.mt, &lf);
                if (FileTimeToSystemTime(&lf, &st)) {
                    wchar_t d[48];
                    swprintf_s(d, L"%02d.%02d.%04d", (int)st.wDay, (int)st.wMonth, (int)st.wYear);
                    dirLine = std::wstring(L"zuletzt geändert ") + d + L"  ·  " + e.dir;
                }
            }
            DrawFit(dc, g_fSm, kMuted, 20, top + 36, W - 2 - 20, dirLine);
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
        g_topScroll = ScrollPosFrom(h, w, step);
        UpdateTopScroll();
        return 0;
    case WM_MOUSEWHEEL:
        g_topScroll -= GET_WHEEL_DELTA_WPARAM(w) * step / 120;
        UpdateTopScroll();
        return 0;
    case WM_MOUSEMOVE: {
        const int row = TopRowAt((short)HIWORD(l));
        if (row != g_topHover) {
            g_topHover = row;
            InvalidateRect(h, nullptr, FALSE);
        }
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        g_topHover = -1;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_SETCURSOR:
        if (g_topHover >= 0 && LOWORD(l) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649))); return TRUE; }
        break;
    case WM_LBUTTONDOWN:
        if (g_topHover >= 0 && g_topHover < (int)g_topList.size()) ShowInExplorer(g_topList[g_topHover].full);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static LRESULT CALLBACK TopDlgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    constexpr int kW = 640, kH = 640;
    switch (m) {
    case WM_CREATE: {
        BOOL dark = g_dark;
        DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
        g_topScroll = 0;
        g_topHover = -1;
        g_topListWnd = CreateWindowW(L"TidyTopList", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL, D(28), D(140), D(kW - 56), D(kH - 140 - 100), h, nullptr,
                                     GetModuleHandleW(nullptr), nullptr);
        SetWindowTheme(g_topListWnd, ThemeName(), nullptr);
        HWND b = CreateWindowW(L"BUTTON", L"Schließen", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, D(kW / 2 + 8), D(kH - 62), D(180), D(46), h,
                               (HMENU)(INT_PTR)ID_TOP_OK, nullptr, nullptr);
        SetWindowSubclass(b, ButtonProc, (UINT_PTR)ID_TOP_OK, 0);
        HWND bm = CreateWindowW(L"BUTTON", g_topForgotten ? L"Alle größten zeigen" : L"Vergessene suchen (über 1 Jahr)", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                D(kW / 2 - 8 - 300), D(kH - 62), D(300), D(46), h, (HMENU)(INT_PTR)ID_TOP_MODE, nullptr, nullptr);
        SetWindowSubclass(bm, ButtonProc, (UINT_PTR)ID_TOP_MODE, 0);
        UpdateTopScroll();
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC screen = BeginPaint(h, &ps);
        RECT cr;
        GetClientRect(h, &cr);
        HDC dc = CreateCompatibleDC(screen);
        HBITMAP bmp = CreateCompatibleBitmap(screen, cr.right, cr.bottom);
        HGDIOBJ old = SelectObject(dc, bmp);
        FillRect(dc, &cr, g_bgBrush);
        SetBkMode(dc, TRANSPARENT);
        const int W = (int)std::ceil(cr.right / g_ui);
        DrawDlgHeader(dc, W);
        std::wstring title, sub;
        { std::lock_guard<std::mutex> lk(g_topMx); title = g_topTitle; sub = g_topSub; }
        DrawFit(dc, g_fBig, RGB(255, 255, 255), 112, 26, W - 24, title);
        DrawFit(dc, g_fMed, kHdrSub, 112, 72, W - 24, sub);
        DrawFit(dc, g_fSm, kMuted, 30, kH - 98, W - 30, L"Klick auf einen Eintrag zeigt die Datei im Explorer. Es wird nichts gelöscht.");
        ResetLogical(dc);
        BitBlt(screen, 0, 0, cr.right, cr.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
        DeleteObject(bmp);
        DeleteDC(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_DRAWITEM:
        DrawButton((const DRAWITEMSTRUCT*)l);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(w) == ID_TOP_OK) DestroyWindow(h);
        else if (LOWORD(w) == ID_TOP_MODE && !g_topBusy) {   // zwischen "groesste Dateien" und "gross und lange unberuehrt" wechseln: Fenster zu, neue Suche, Ergebnis kommt wieder per WM_TOP_DONE
            const std::wstring root = g_topRoot, label = g_topLabel;
            const bool next = !g_topForgotten;
            DestroyWindow(h);
            StartTopFilesAt(g_main, root, label, next);
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        g_topOpen = false;
        g_topListWnd = nullptr;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void ShowTopDialog(HWND owner) {
    if (g_topOpen) return;
    WNDCLASSW lc{};
    lc.lpfnWndProc = TopListProc;
    lc.hInstance = GetModuleHandleW(nullptr);
    lc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    lc.lpszClassName = L"TidyTopList";
    RegisterClassW(&lc);
    std::wstring title;
    { std::lock_guard<std::mutex> lk(g_topMx); title = g_topTitle; }
    ShowModal(owner, L"DuncansTidyTopDlg", TopDlgProc, title.c_str(), 640, 640, g_topOpen);
}

// ---- Schutzliste bearbeiten: Fenster mit Eingabefeld und Liste statt Texteditor ----
// Die Datei schutzliste.txt bleibt das Speicherformat (eine Zeile pro Eintrag); das Fenster liest und schreibt sie.
constexpr int ID_WL_ADD = 250, ID_WL_PICK = 251, ID_WL_OK = 252, kWlRow = 48, kWlGap = 8;
static std::wstring ShowPickDialog(HWND owner);
static std::vector<std::wstring> g_wlItems;
static HWND g_wlListWnd, g_wlEdit;
static int g_wlScroll = 0, g_wlHover = -1;
static bool g_wlOpen = false, g_wlHoverDel = false;

static void SaveWhitelist(const std::vector<std::wstring>& v) {
    std::ofstream f(WhitelistFile(), std::ios::binary | std::ios::trunc);
    f << "# Schutzliste: Diese Eintraege werden NIE geloescht.\n"
         "# Pro Zeile ein Dateiname, * als Platzhalter ist erlaubt (z.B. *.pdf oder Rechnung*).\n"
         "# Die Liste wird in Duncan's Tidy unter \"Schutzliste\" bearbeitet.\n";
    for (const auto& w : v) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
        std::string u(n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), u.data(), n, nullptr, nullptr);
        f << u << "\n";
    }
}

static void UpdateWlScroll() {
    if (g_wlListWnd) SyncScroll(g_wlListWnd, (int)g_wlItems.size() * D(kWlRow + kWlGap), g_wlScroll);
}

static int WlRowAt(int y) {
    const int step = D(kWlRow + kWlGap);
    const int row = (y + g_wlScroll) / step;
    if (y < 0 || (y + g_wlScroll) % step >= D(kWlRow) || row < 0 || row >= (int)g_wlItems.size()) return -1;
    return row;
}

// Neuen Eintrag pruefen und aufnehmen. Es zaehlt nur der Dateiname, deshalb keine Pfade.
static void AddWhitelistEntry(HWND dlg, std::wstring s) {
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t')) s.pop_back();
    const size_t st = s.find_first_not_of(L" \t");
    s = st == std::wstring::npos ? L"" : s.substr(st);
    if (s.empty()) return;
    if (s.find_first_of(L"\\/") != std::wstring::npos) {
        AppBox(dlg, L"Bitte nur einen Dateinamen oder ein Muster eintragen, keinen Pfad (z. B. Rechnung.pdf oder *.pdf).", kApp, MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (s[0] == L'#') s = L"?" + s.substr(1);  // Zeilen mit # am Anfang waeren in der Datei Kommentare
    for (const auto& e : g_wlItems)
        if (_wcsicmp(e.c_str(), s.c_str()) == 0) { SetWindowTextW(g_wlEdit, L""); return; }  // schon vorhanden
    g_wlItems.push_back(s);
    SaveWhitelist(g_wlItems);
    SetWindowTextW(g_wlEdit, L"");
    g_wlScroll = 1 << 20;  // ans Ende, damit der neue Eintrag sichtbar ist
    UpdateWlScroll();
    InvalidateRect(dlg, nullptr, FALSE);
}

static LRESULT CALLBACK WlListProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    const int step = D(kWlRow + kWlGap);
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        UpdateWlScroll();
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
        const double scrollL = g_wlScroll / g_ui;
        const int n = (int)g_wlItems.size();
        if (n == 0) {
            SetTextAlign(dc, TA_CENTER);
            DrawTxt(dc, g_fMed, kMuted, W / 2, 30, L"Noch nichts geschützt");
            DrawTxt(dc, g_fSm, kMuted, W / 2, 62, L"Trage oben einen Dateinamen oder ein Muster ein.");
            SetTextAlign(dc, TA_LEFT);
        }
        for (int i = std::max(0, (int)(scrollL / (kWlRow + kWlGap))); i < n; ++i) {
            const int top = (int)std::lround(i * (kWlRow + kWlGap) - scrollL);
            if (top * g_ui > cr.bottom) break;
            RECT card{0, top, W - 2, top + kWlRow};
            FillRound(dc, card, g_wlHover == i ? kCardHot : kCard, 14);
            DrawFit(dc, g_fMed, kStrong, 20, top + 12, W - 2 - 70, g_wlItems[i]);
            RECT xr{W - 2 - 52, top, W - 2 - 12, top + kWlRow};
            SelectObject(dc, g_fIcon);
            SetTextColor(dc, (g_wlHover == i && g_wlHoverDel) ? kBad : kMuted);
            DrawTextW(dc, L"\xE711", -1, &xr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);  // X zum Entfernen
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
        g_wlScroll = ScrollPosFrom(h, w, step);
        UpdateWlScroll();
        return 0;
    case WM_MOUSEWHEEL:
        g_wlScroll -= GET_WHEEL_DELTA_WPARAM(w) * step / 120;
        UpdateWlScroll();
        return 0;
    case WM_MOUSEMOVE: {
        RECT cr;
        GetClientRect(h, &cr);
        const int row = WlRowAt((short)HIWORD(l));
        const bool del = row >= 0 && (short)LOWORD(l) >= cr.right - D(64);
        if (row != g_wlHover || del != g_wlHoverDel) {
            g_wlHover = row;
            g_wlHoverDel = del;
            InvalidateRect(h, nullptr, FALSE);
        }
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        g_wlHover = -1;
        g_wlHoverDel = false;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_SETCURSOR:
        if (g_wlHoverDel && LOWORD(l) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649))); return TRUE; }
        break;
    case WM_LBUTTONDOWN:
        if (g_wlHoverDel && g_wlHover >= 0 && g_wlHover < (int)g_wlItems.size()) {
            g_wlItems.erase(g_wlItems.begin() + g_wlHover);
            SaveWhitelist(g_wlItems);
            g_wlHover = -1;
            g_wlHoverDel = false;
            UpdateWlScroll();
            InvalidateRect(GetParent(h), nullptr, FALSE);
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// Eingabefeld: Enter fuegt hinzu
static LRESULT CALLBACK WlEditProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_CHAR && w == VK_RETURN) {
        PostMessageW(GetParent(h), WM_COMMAND, ID_WL_ADD, 0);
        return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

static LRESULT CALLBACK WlDlgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    constexpr int kW = 640, kH = 700;
    switch (m) {
    case WM_CREATE: {
        BOOL dark = g_dark;
        DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
        g_wlScroll = 0;
        g_wlHover = -1;
        g_wlHoverDel = false;
        g_wlItems = LoadWhitelist();
        g_wlEdit = CreateWindowW(L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, D(28 + 16), D(140 + 10), D(290 - 32), D(22), h,
                                 (HMENU)(INT_PTR)253, nullptr, nullptr);
        SendMessageW(g_wlEdit, WM_SETFONT, (WPARAM)g_fList, TRUE);
        SendMessageW(g_wlEdit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Dateiname oder Muster, z. B. *.pdf");
        SendMessageW(g_wlEdit, EM_SETLIMITTEXT, 200, 0);
        SetWindowSubclass(g_wlEdit, WlEditProc, 1, 0);
        auto btn = [&](int id, const wchar_t* text, int x, int y, int bw, int bh) {
            HWND b = CreateWindowW(L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, D(x), D(y), D(bw), D(bh), h, (HMENU)(INT_PTR)id, nullptr, nullptr);
            SetWindowSubclass(b, ButtonProc, (UINT_PTR)id, 0);
        };
        btn(ID_WL_ADD, L"Hinzufügen", 330, 140, 116, 42);
        btn(ID_WL_PICK, L"Aus Downloads …", 456, 140, 156, 42);
        btn(ID_WL_OK, L"Schließen", (kW - 220) / 2, kH - 62, 220, 46);
        g_wlListWnd = CreateWindowW(L"TidyWlList", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL, D(28), D(224), D(kW - 56), D(kH - 224 - 118), h, nullptr,
                                    GetModuleHandleW(nullptr), nullptr);
        SetWindowTheme(g_wlListWnd, ThemeName(), nullptr);
        UpdateWlScroll();
        SetFocus(g_wlEdit);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC screen = BeginPaint(h, &ps);
        RECT cr;
        GetClientRect(h, &cr);
        HDC dc = CreateCompatibleDC(screen);
        HBITMAP bmp = CreateCompatibleBitmap(screen, cr.right, cr.bottom);
        HGDIOBJ old = SelectObject(dc, bmp);
        FillRect(dc, &cr, g_bgBrush);
        SetBkMode(dc, TRANSPARENT);
        const int W = (int)std::ceil(cr.right / g_ui);
        DrawDlgHeader(dc, W);
        DrawFit(dc, g_fBig, RGB(255, 255, 255), 112, 26, W - 24, L"Schutzliste");
        DrawFit(dc, g_fMed, kHdrSub, 112, 72, W - 24,
                std::to_wstring(g_wlItems.size()) + (g_wlItems.size() == 1 ? L" Eintrag" : L" Einträge") + L"  ·  werden nie gelöscht");
        RECT card{28, 140, 28 + 290, 140 + 42};  // Rahmen des Eingabefelds
        FillRound(dc, card, kPanel, 14);
        DrawFit(dc, g_fSm, kMuted, 30, 192, W - 30, L"Gilt in allen Bereichen. Platzhalter: * (z. B. *.pdf oder Rechnung*)");
        DrawFit(dc, g_fSm, kMuted, 30, kH - 106, W - 30, L"Immer geschützt: desktop.ini, Thumbs.db, Systemdateien und das Programm selbst.");
        ResetLogical(dc);
        BitBlt(screen, 0, 0, cr.right, cr.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
        DeleteObject(bmp);
        DeleteDC(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)w;
        SetTextColor(dc, kText);
        SetBkColor(dc, kPanel);
        return (LRESULT)g_panelBrush;
    }
    case WM_DRAWITEM:
        DrawButton((const DRAWITEMSTRUCT*)l);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(w) == ID_WL_ADD) {
            wchar_t buf[256]{};
            GetWindowTextW(g_wlEdit, buf, 256);
            AddWhitelistEntry(h, buf);
            SetFocus(g_wlEdit);
        } else if (LOWORD(w) == ID_WL_PICK) {  // Datei im Downloads-Ordner waehlen: nur ihr Name wird uebernommen
            const std::wstring name = ShowPickDialog(h);
            if (!name.empty()) AddWhitelistEntry(h, name);
        } else if (LOWORD(w) == ID_WL_OK) {
            DestroyWindow(h);
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        g_wlOpen = false;
        g_wlListWnd = nullptr;
        g_wlEdit = nullptr;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void ShowProtectDialog(HWND owner) {
    if (g_wlOpen) return;
    WNDCLASSW lc{};
    lc.lpfnWndProc = WlListProc;
    lc.hInstance = GetModuleHandleW(nullptr);
    lc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    lc.lpszClassName = L"TidyWlList";
    RegisterClassW(&lc);
    ShowModal(owner, L"DuncansTidyWlDlg", WlDlgProc, L"Schutzliste", 640, 700, g_wlOpen);
}

// ---- Gemeinsamer UI-Start: Theme, Skalierung, Schriften, GDI+ und dunkle Menues. Wird von allen Fenstern angefordert,
// auch von Dialogen, die vor dem Hauptfenster oder in der Kommandozeile erscheinen (Installationsfrage, Auto-Lauf). ----
static ULONG_PTR g_gdiToken = 0;

// Popup-Menues (Tray, Auswahlfelder) im Theme der App; nutzt die Windows-Funktion SetPreferredAppMode (uxtheme, Ordinal 135/136). Fehlt sie, bleibt das Menue wie es ist.
static void ApplyMenuTheme() {
    HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    auto setMode = ux ? (int(WINAPI*)(int))GetProcAddress(ux, MAKEINTRESOURCEA(135)) : nullptr;
    auto flush = ux ? (void(WINAPI*)())GetProcAddress(ux, MAKEINTRESOURCEA(136)) : nullptr;
    if (setMode) setMode(g_dark ? 2 : 3);  // 2 = dunkel erzwingen, 3 = hell erzwingen
    if (flush) flush();
}

static void EnsureUi() {
    static bool done = false;
    if (done) return;
    done = true;
    SetPalette(!GetFlag(L"LightTheme", false));
    // Scharf auf skalierten Bildschirmen: DPI-bewusst starten statt von Windows strecken zu lassen
    SetProcessDPIAware();
    HDC sdc = GetDC(nullptr);
    g_ui = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);
    Gdiplus::GdiplusStartupInput gsi;
    Gdiplus::GdiplusStartup(&g_gdiToken, &gsi, nullptr);
    auto font = [](double px, int weight, const wchar_t* face, DWORD pitch = 0) {
        return CreateFontW(-(int)std::lround(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, pitch, face);
    };
    // Gezeichneter Text: logische Groesse (die DC-Skalierung rechnet auf die Bildschirm-DPI um)
    g_fSm = font(15, FW_NORMAL, L"Segoe UI");
    g_fNav = font(17, FW_NORMAL, L"Segoe UI");
    g_fMed = font(17, FW_SEMIBOLD, L"Segoe UI");
    g_fBig = font(28, FW_SEMIBOLD, L"Segoe UI");
    g_fTitle = font(32, FW_SEMIBOLD, L"Segoe UI");
    g_fIcon = font(20, FW_NORMAL, L"Segoe MDL2 Assets");
    // Steuerelemente (Liste, Log) brauchen echte Pixelgroessen
    g_fList = font(17 * g_ui, FW_NORMAL, L"Segoe UI");
    g_fIconBig = font(34, FW_NORMAL, L"Segoe MDL2 Assets");
    g_logo = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, D(40), D(40), 0);
    ApplyMenuTheme();
}

