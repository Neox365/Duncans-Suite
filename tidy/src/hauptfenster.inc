// hauptfenster.inc - Hauptfenster (Nachrichten, Tray) und Selbst-Installation (Teil von Download-Cleaner.cpp, wird dort eingebunden).
// ---- System-Tray: Symbol neben der Uhr, solange das Fenster versteckt ----
constexpr UINT WM_TRAY = WM_APP + 11, WM_SHOW_FROM_OTHER = WM_APP + 10;
constexpr UINT kTrayId = 1, kTrayOpen = 300, kTrayExit = 301, kTrayQuick = 302;
constexpr UINT WM_QUICK_DONE = WM_APP + 15;  // wParam = Anzahl geloeschter Eintraege

static std::atomic<unsigned long long> g_quickFreed{0};

static NOTIFYICONDATAW TrayData(HWND h) {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof nid;
    nid.hWnd = h;
    nid.uID = kTrayId;
    return nid;
}

static void TrayAdd(HWND h, bool hint) {
    static HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                          GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    NOTIFYICONDATAW nid = TrayData(h);
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = icon;
    wcscpy_s(nid.szTip, L"Duncan's Tidy");
    g_trayWanted = true;
    g_trayShown = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
    // Beim Start mit Windows ist die Taskleiste oft noch nicht bereit und das Hinzufuegen scheitert: alle 2 Sekunden erneut versuchen
    if (g_trayShown) KillTimer(h, ID_TRAYRETRY);
    else SetTimer(h, ID_TRAYRETRY, 2000, nullptr);
    if (g_trayShown && hint && !GetFlag(L"TrayHintShown", false)) {  // beim ersten Mal erklaeren, wohin das Fenster verschwunden ist
        SetFlag(L"TrayHintShown", true);
        nid.uFlags = NIF_INFO;
        wcscpy_s(nid.szInfoTitle, L"Duncan's Tidy läuft weiter");
        wcscpy_s(nid.szInfo, L"Das Programm läuft im Hintergrund. Ein Klick auf das Symbol öffnet es wieder.");
        nid.dwInfoFlags = NIIF_INFO;
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
}

static void TrayRemove(HWND h) {
    g_trayWanted = false;
    KillTimer(h, ID_TRAYRETRY);
    if (!g_trayShown) return;
    NOTIFYICONDATAW nid = TrayData(h);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_trayShown = false;
}

static void RestoreFromTray(HWND h) {
    g_exitWhenDone = false;   // wer das Fenster wieder holt, will nicht mehr beenden
    TrayRemove(h);
    ShowWindow(h, IsIconic(h) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(h);
    if (!g_busy) ScanAllAsync(h);  // nach langer Zeit im Hintergrund sind die Zahlen veraltet
}

// Explorer-Kontextmenue "Mit Duncan's Tidy analysieren": die 20 groessten Dateien eines Ordners oder Laufwerks (nur Anzeige).
// path: voller Ordnerpfad oder Laufwerk ("C:"); es wird nur gelesen, nichts geloescht.
static void AnalyzePath(HWND h, std::wstring path) {
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();   // "C:\Ordner\" -> "C:\Ordner"
    if (path.size() == 3 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/')) path.pop_back();   // "C:\" -> "C:"
    const bool drive = path.size() == 2 && path[1] == L':';
    const DWORD attr = GetFileAttributesW(drive ? (path + L"\\").c_str() : path.c_str());
    if (path.empty() || path.size() >= 32000 || attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        AppBox(h, L"Dieser Ordner wurde nicht gefunden oder ist nicht lesbar.", kApp, MB_OK | MB_ICONWARNING);
        return;
    }
    if (g_busy) {
        AppBox(h, L"Die Bereinigung läuft noch. Bitte einen Moment warten.", kApp, MB_OK | MB_ICONINFORMATION);
        return;
    }
    SetPage(h, kDrivePage);  // dort steht waehrend der Suche "Suche groesste Dateien auf ..."
    StartTopFilesAt(h, path, path);
}

// Schnell-Reinigung aus dem Tray: Temp und Systemdateien (endgueltig, Schutzliste gilt, benutzte Dateien bleiben); das Ergebnis meldet eine Sprechblase
static void QuickCleanAsync(HWND h) {
    if (g_busy || g_quickBusy.exchange(true)) return;
    g_stopClean = false;
    g_quickFreed = 0;
    auto ok = std::make_shared<int>(0);
    Bg([ok] {
        auto items = ListItems(CAT_TEMP);
        auto sys = ListItems(CAT_SYS);
        items.insert(items.end(), sys.begin(), sys.end());
        for (const auto& p : items) {
            if (g_stopClean) break;
            const unsigned long long sz = PathSize(p);
            if (DeleteEntry(p, true)) { ++*ok; g_quickFreed += sz; }
        }
    }, [h, ok] {
        g_quickBusy = false;
        PostMessageW(h, WM_QUICK_DONE, (WPARAM)*ok, 0);
    });
}

// Beenden (Knopf, Tray-Menue, X). Laeuft gerade eine Bereinigung, wird sie sauber angehalten: die aktuelle Datei noch fertig, ein beendeter Explorer
// wieder gestartet; das Fenster schliesst sich mit WM_CLEAN_DONE bzw. WM_QUICK_DONE von selbst.
static void RequestExit(HWND h) {
    if (g_busy && g_ultraStart.load()) {  // Windows-Aktionen (DISM ...) laufen in einem eigenen Prozess und lassen sich nicht anhalten
        if (AppBox(h, L"Windows räumt gerade noch selbst auf (Komponentenspeicher, Schattenkopien, Ereignisprotokolle).\n\nWenn du Tidy jetzt beendest, läuft das im Hintergrund zu Ende. Du siehst dann nur das Ergebnis nicht mehr.\n\nTidy trotzdem beenden?",
                   kApp, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) DestroyWindow(h);
        return;
    }
    if (!g_busy && !g_quickBusy) { DestroyWindow(h); return; }
    g_exitWhenDone = true;
    g_stopClean = true;
    if (!g_busy) ShowWindow(h, SW_HIDE);   // die Schnell-Reinigung hat keine Anzeige im Fenster
    InvalidateRect(h, nullptr, FALSE);
}

static void ShowTrayMenu(HWND h) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kTrayOpen, L"Duncan's Tidy öffnen");
    AppendMenuW(menu, MF_STRING, kTrayQuick, L"Jetzt schnell reinigen");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayExit, L"Beenden");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(h);  // sonst schliesst sich das Menue nicht beim Klick daneben
    const int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, nullptr);
    DestroyMenu(menu);
    if (cmd == (int)kTrayOpen) RestoreFromTray(h);
    else if (cmd == (int)kTrayQuick) QuickCleanAsync(h);
    else if (cmd == (int)kTrayExit) RequestExit(h);
}

// Design wechseln: Titelleiste, Listen und alle Steuerelemente auf die neue Palette umstellen
static void ApplyThemeToWindow(HWND h) {
    ApplyMenuTheme();
    BOOL dark = g_dark;
    DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
    SetWindowTheme(g_alist, ThemeName(), nullptr);
    RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW | RDW_FRAME);
}

// Schalter auf der Einstellungen-Seite umlegen; danach den echten Zustand neu lesen
static void ToggleSetting(HWND h, int i) {
    if (i == 0) {
        SetStartWithWindows(!StartWithWindowsOn());
    } else if (i == 1) {
        g_trayOnClose = !g_trayOnClose;
        SetFlag(L"TrayOnClose", g_trayOnClose);
    } else if (i == 2) {
        SetAutoClean(!AutoCleanOn());
    } else if (i == 5) {
        SetFlag(L"DupeScan", !GetFlag(L"DupeScan", true));
    } else if (i == 6) {
        const bool on = !SecureOn();
        if (on && AppBox(h, L"Beim endgültigen Löschen werden Dateien vorher einmal mit Zufallsdaten überschrieben.\n\nDas dauert bei großen Mengen deutlich länger. Auf SSDs schützt es nur begrenzt, weil der Speicher Daten intern verschiebt; dort hilft Verschlüsselung (BitLocker) mehr. Der Papierkorb ist nicht betroffen.\n\nEinschalten?",
                         kApp, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        SetFlag(L"SecureDelete", on);
        g_secureDel = on ? 1 : 0;
    } else if (i == kSetDiagRow) {
        g_diagCopied = diag::CopyToClipboard(h, diag::Text(kApp, kVersion, GetDpiForWindow(h)));
        InvalidateRect(h, nullptr, FALSE);
    } else if (i == 3) {
        SetFlag(L"LightTheme", g_dark);  // g_dark = aktuell dunkel -> jetzt hell speichern
        SetPalette(!g_dark);
        ApplyThemeToWindow(h);
    } else if (i == 4) {
        g_animOn = !g_animOn;
        SetFlag(L"AnimOff", !g_animOn);
        if (!g_animOn) {  // laufende Animation sofort anhalten und den Besen in Ruhe stellen
            KillTimer(h, ID_ANIM);
            if (g_fineTimer) { timeEndPeriod(1); g_fineTimer = false; }
            g_introOn = false;
            g_sceneP = 1.f;
            g_sceneSwing = 0.f;
            InvalidateRect(h, nullptr, FALSE);
        } else {
            StartAnim(h, !g_busy);  // zur Vorschau einmal fegen
        }
    }
    LoadSettings();
    RECT r{D(g_setRow[i].left), D(g_setRow[i].top), D(g_setRow[i].right) + 1, D(g_setRow[i].bottom) + 1};
    InvalidateRect(h, &r, FALSE);
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_msgTaskbarCreated && m == g_msgTaskbarCreated) {  // Explorer wurde neu gestartet: Symbol wieder anlegen
        if (g_trayWanted) { g_trayShown = false; TrayAdd(h, false); }
        return 0;
    }
    switch (m) {
    case WM_CLOSE:
        if (g_trayOnClose) {  // X minimiert in den Tray statt zu beenden
            ShowWindow(h, SW_HIDE);
            TrayAdd(h, true);
        } else {
            RequestExit(h);
        }
        return 0;
    case WM_TRAY:
        if (l == WM_LBUTTONUP || l == WM_LBUTTONDBLCLK) RestoreFromTray(h);
        else if (l == WM_RBUTTONUP) ShowTrayMenu(h);
        return 0;
    case WM_QUICK_DONE:
        RecordFreed(g_quickFreed);
        if (g_exitWhenDone) { DestroyWindow(h); return 0; }
        if (IsWindowVisible(h)) {  // Fenster inzwischen geoeffnet: Zahlen und Liste sind veraltet
            ScanAllAsync(h);
            if (IsCleanPage(g_page) && g_page != kBrowserPage) PopulateList();
        }
        if (g_trayShown) {
            NOTIFYICONDATAW nid = TrayData(h);
            nid.uFlags = NIF_INFO;
            wcscpy_s(nid.szInfoTitle, L"Schnell-Reinigung fertig");
            swprintf_s(nid.szInfo, L"%s freigegeben (%d Einträge)", FormatSize(g_quickFreed).c_str(), (int)w);
            nid.dwInfoFlags = NIIF_INFO;
            Shell_NotifyIconW(NIM_MODIFY, &nid);
        }
        return 0;
    case WM_SHOW_FROM_OTHER:  // ein zweiter Start hat uns gebeten, das Fenster zu zeigen
        RestoreFromTray(h);
        return 0;
    case WM_CREATE: {
        BOOL dark = g_dark;
        DwmSetWindowAttribute(h, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);

        auto btn = [&](const wchar_t* t, int id, bool visible = true) {
            HWND b = CreateWindowW(L"BUTTON", t, WS_CHILD | (visible ? WS_VISIBLE : 0) | BS_OWNERDRAW, 0, 0, 10, 10, h,
                                   (HMENU)(INT_PTR)id, nullptr, nullptr);
            SetWindowSubclass(b, ButtonProc, (UINT_PTR)id, 0);
        };
        for (int i = 0; i < kPages; ++i) btn(i == 1 ? L"Aufräumen" : kPageName[i], ID_NAV0 + i);
        btn(L"Mehr", ID_MORE);
        for (int i = 5; i <= 7; ++i) ShowWindow(GetDlgItem(h, ID_NAV0 + i), SW_HIDE);
        btn(L"Beenden", ID_EXIT);
        btn(L"Jetzt aufräumen", ID_CLEAN);
        btn(L"Alle / Keine", ID_TOGGLE, false);
        btn(L"Schutzliste", ID_PROTECT, false);

        btn(L"Details (Admin)", ID_ADMIN, false);

        g_main = h;
        INITCOMMONCONTROLSEX icc{sizeof icc, ICC_TAB_CLASSES};  // TAB_CLASSES schliesst die Tooltips ein
        InitCommonControlsEx(&icc);
        {   // Autostart-Seite: eigene Liste, Suchfeld und Tooltips
            WNDCLASSW ac{};
            ac.lpfnWndProc = AutoListProc;
            ac.hInstance = GetModuleHandleW(nullptr);
            ac.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
            ac.lpszClassName = L"TidyAutoList";
            RegisterClassW(&ac);
            g_alist = CreateWindowW(L"TidyAutoList", L"", WS_CHILD | WS_VSCROLL, 0, 0, 10, 10, h, nullptr, GetModuleHandleW(nullptr), nullptr);
            SetWindowTheme(g_alist, ThemeName(), nullptr);
            g_search = CreateWindowW(L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, h, (HMENU)(INT_PTR)ID_SEARCH, nullptr, nullptr);
            SendMessageW(g_search, WM_SETFONT, (WPARAM)g_fList, TRUE);
            SendMessageW(g_search, EM_SETCUEBANNER, TRUE, (LPARAM)L"Programm suchen …");
            g_ttList = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, g_alist, nullptr,
                                       GetModuleHandleW(nullptr), nullptr);
            SendMessageW(g_ttList, TTM_SETMAXTIPWIDTH, 0, D(640));
            TOOLINFOW ti{sizeof ti, TTF_SUBCLASS, g_alist, 1, {0, 0, 10, 10}, nullptr, (LPWSTR)LPSTR_TEXTCALLBACKW};
            SendMessageW(g_ttList, TTM_ADDTOOLW, 0, (LPARAM)&ti);
            for (HWND tt : {g_ttList}) {  // dunkle Tooltips im Stil der App, gut lesbar
                SetWindowTheme(tt, L"", L"");
                SendMessageW(tt, TTM_SETTIPBKCOLOR, (WPARAM)kCard, 0);
                SendMessageW(tt, TTM_SETTIPTEXTCOLOR, (WPARAM)RGB(255, 255, 255), 0);
                SendMessageW(tt, WM_SETFONT, (WPARAM)g_fList, TRUE);
            }
        }

        SetPage(h, 0);
        ScanAllAsync(h);
        // Keine eigene Update-Pruefung mehr beim Start: Duncan's Suite prueft zentral alle Module (Tidy liest dort seine Version aus der EXE).
        // Der Fege-Effekt startet erst, wenn das Fenster sichtbar ist (RunWindow); die Analyse laeuft schon
        return 0;
    }
    case WM_ACTIVATE: {  // Schutzliste im Editor geaendert? Dann Liste neu aufbauen
        static fs::file_time_type lastWl{};
        std::error_code ec;
        auto t = fs::last_write_time(WhitelistFile(), ec);
        if (LOWORD(w) != WA_INACTIVE && !ec && t != lastWl) {
            bool first = lastWl == fs::file_time_type{};
            lastWl = t;
            if (!first && g_page >= 1 && !g_busy) {
                PopulateList();
                ScanAllAsync(h);
            }
        }
        if (LOWORD(w) != WA_INACTIVE && g_page == kUninstPage && !g_uninLoading && UninstStamp() != g_uninStamp) StartUninstScan(h);  // nach einer Deinstallation wieder aktuell
        return 0;
    }
    case WM_LIST_DONE: {
        ListResult r;
        {
            std::lock_guard<std::mutex> lk(g_statMx);
            r = std::move(g_listTmp);
            g_listTmp.cat = -1;   // abgeholt: eine zweite Meldung darf die Liste nicht leer ueberschreiben
        }
        if (r.cat < 0 || r.gen != g_listGen || r.cat != PageCat(g_page)) return 0;  // veraltet: inzwischen andere Seite oder neuer Scan
        g_listLoading = false;
        g_listFailed = r.failed;
        g_items = std::move(r.items);
        g_itemGroup = std::move(r.groups);
        RestoreSelection(r.cat);
        BuildGroupCards(r.cat);
        g_aScroll = 0;
        FilterAutostart();
        UpdateAutoScroll();
        ShowWindow(g_alist, g_items.empty() ? SW_HIDE : SW_SHOW);  // leer: stattdessen die Leer-Ansicht (DrawEmpty)
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_UNINST_DONE: {
        {
            std::lock_guard<std::mutex> lk(g_statMx);
            g_unin = std::move(g_uninTmp);
        }
        SortUninst();
        if (g_page == kUninstPage) {
            g_aScroll = 0;
            FilterAutostart();
            UpdateAutoScroll();
        }
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_UNINSTALL: {
        const int idx = (int)w;
        if (idx < 0 || idx >= (int)g_unin.size() || g_busy) return 0;
        const std::wstring cmd = g_unin[idx].uninst;  // vor der Rueckfrage merken: waehrend sie offen ist, kann die Liste neu eingelesen werden
        const std::wstring q = L"„" + g_unin[idx].name + L"“ deinstallieren?\n\nDas Deinstallationsprogramm des Programms wird gestartet. Dort kannst du noch abbrechen.";
        if (AppBox(h, q.c_str(), kApp, MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
        if (!RunUninstall(cmd)) AppBox(h, L"Das Deinstallationsprogramm konnte nicht gestartet werden.", kApp, MB_OK | MB_ICONWARNING);
        return 0;
    }
    case WM_ERASEBKGND: {
        // PaintWindow zeichnet alles selbst. Fragt jemand anderes (z.B. ein Steuerelement) nach dem Hintergrund,
        // bekommt er die passende Farbe statt Schwarz.
        RECT clip;
        if (GetClipBox((HDC)w, &clip) != ERROR)
            FillRect((HDC)w, &clip, clip.left < D(kSideW) ? g_sideBrush : g_bgBrush);
        return 1;
    }
    case WM_PAINT:
        PaintWindow(h);
        return 0;
    case WM_SIZE:
        if (g_main && w != SIZE_MINIMIZED) Layout(h);
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO*)l)->ptMinTrackSize = {D(960), D(740)};
        return 0;
    case WM_MOUSEMOVE: {
        {
            RECT cr;
            GetClientRect(h, &cr);
            int lx = (int)((short)LOWORD(l) / g_ui), ly = (int)((short)HIWORD(l) / g_ui);

            POINT ip{(LONG)lx, (LONG)ly};
            const int mh = ModeSegAt(ip);
            if (mh != g_modeHot) {
                g_modeHot = mh;
                RECT mr{D(g_modeRect.left) - 2, D(g_modeRect.top) - 2, D(g_modeRect.right) + 2, D(g_modeRect.bottom) + 2};
                InvalidateRect(h, &mr, FALSE);
            }
            bool ih = g_page != 0 && PtInRect(&g_infoRect, ip);
            if (ih != g_infoHot) {
                g_infoHot = ih;
                RECT r{D(kSideW), 0, cr.right, D(kHeaderH + 70)};  // Symbol und Hinweis-Kasten darunter
                InvalidateRect(h, &r, FALSE);
            }
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
        }
        if (g_page == kSettingsPage) {
            POINT p{(LONG)((short)LOWORD(l) / g_ui), (LONG)((short)HIWORD(l) / g_ui)};
            int hot = -1;
            for (int i = 0; i < kSettings; ++i) if (PtInRect(&g_setRow[i], p)) hot = i;
            if (hot != g_setHot) {
                const int old = g_setHot;
                g_setHot = hot;
                for (int i : {old, hot})
                    if (i >= 0) {
                        RECT r{D(g_setRow[i].left), D(g_setRow[i].top), D(g_setRow[i].right) + 1, D(g_setRow[i].bottom) + 1};
                        InvalidateRect(h, &r, FALSE);
                    }
            }
        }
        if (g_page == 0) {
            POINT p{(LONG)((short)LOWORD(l) / g_ui), (LONG)((short)HIWORD(l) / g_ui)};
            int hot = -1;
            for (int i = 0; i < kTiles; ++i) if (PtInRect(&g_tile[i], p)) hot = i;
            if (hot != g_tileHot) {
                int old = g_tileHot;
                g_tileHot = hot;
                for (int i : {old, hot})  // nur die betroffenen Kacheln neu zeichnen
                    if (i >= 0) {
                        RECT r{D(g_tile[i].left), D(g_tile[i].top), D(g_tile[i].right) + 1, D(g_tile[i].bottom) + 1};
                        InvalidateRect(h, &r, FALSE);
                    }
            }
        }
        return 0;
    }
    case WM_SETCURSOR:
        if ((g_infoHot || g_modeHot || g_setHot >= 0) && LOWORD(l) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649))); return TRUE; }
        break;
    case WM_MOUSELEAVE:
        if (g_modeHot) {
            g_modeHot = 0;
            InvalidateRect(h, nullptr, FALSE);
        }
        if (g_infoHot) {
            g_infoHot = false;
            InvalidateRect(h, nullptr, FALSE);
        }
        if (g_setHot != -1) {
            const RECT& t = g_setRow[g_setHot];
            RECT r{D(t.left), D(t.top), D(t.right) + 1, D(t.bottom) + 1};
            g_setHot = -1;
            InvalidateRect(h, &r, FALSE);
        }
        if (g_tileHot != -1) {
            const RECT& t = g_tile[g_tileHot];
            RECT r{D(t.left), D(t.top), D(t.right) + 1, D(t.bottom) + 1};
            g_tileHot = -1;
            InvalidateRect(h, &r, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (IsCleanPage(g_page) && !g_busy && !g_listLoading) {  // Reiter von "Aufraeumen"
            const POINT tp{(LONG)((short)LOWORD(l) / g_ui), (LONG)((short)HIWORD(l) / g_ui)};
            for (int i = 0; i < 4; ++i) {
                const RECT tr = TabRect(i);
                if (PtInRect(&tr, tp)) {
                    if (g_page != i + 1) SetPage(h, i + 1);
                    return 0;
                }
            }
        }
        if (g_modeHot && !g_busy && !g_listLoading) {  // Umschalter Standard | Ultra-Tiefenreinigung
            const int want = g_modeHot - 1;   // 0 Standard, 1 Ultra
            if (want != (DeepOn() ? 1 : 0)) SetMode(h, want);
            return 0;
        }
        if (g_infoHot) {  // Klick aufs Info-Symbol zeigt denselben Text wie der Tooltip
            AppBox(h, PageInfo(), kPageName[g_page], MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        if (g_page == kSettingsPage && g_setHot >= 0) {
            if (g_setHot == kSetAutoRow) {  // Klick auf eines der Auswahlfelder statt auf den Schalter
                RECT pa, pb, pn, pc;
                SettingPills(g_setRow[kSetAutoRow], pa, pb, pn, pc);
                const POINT p{(LONG)((short)LOWORD(l) / g_ui), (LONG)((short)HIWORD(l) / g_ui)};
                if (PtInRect(&pa, p)) {
                    std::vector<std::wstring> labels;
                    int cur = 2;
                    for (int i = 0; i < (int)std::size(kIntervalChoices); ++i) {
                        labels.push_back(IntervalLabel(kIntervalChoices[i]));
                        if (kIntervalChoices[i] == AutoDays()) cur = i;
                    }
                    const int pick = PickFromMenu(h, pa, labels, cur);
                    if (pick >= 0) { SetInt(L"AutoDays", kIntervalChoices[pick]); InvalidateRect(h, nullptr, FALSE); }
                    return 0;
                }
                if (PtInRect(&pn, p)) {  // wie lange neue Downloads liegen bleiben
                    std::vector<std::wstring> labels;
                    int cur = -1;
                    for (int i = 0; i < (int)std::size(kNewChoices); ++i) {
                        const int d = kNewChoices[i];
                        labels.push_back(!d ? std::wstring(L"Kein Schutz: auch neue Downloads werden aufgeräumt")
                                            : L"Downloads der letzten " + (d == 1 ? std::wstring(L"24 Stunden") : std::to_wstring(d) + L" Tage") + L" bleiben liegen");
                        if (d == KeepNewDays()) cur = i;
                    }
                    const int pick = PickFromMenu(h, pn, labels, cur);
                    if (pick >= 0 && kNewChoices[pick] != KeepNewDays()) {
                        SetInt(L"KeepNewDays", kNewChoices[pick]);
                        g_scanned = false;  // die Zahlen der Uebersicht aendern sich
                        ScanAllAsync(h);
                        InvalidateRect(h, nullptr, FALSE);
                    }
                    return 0;
                }
                if (PtInRect(&pc, p)) {  // Temp & Systemdateien beim Auto-Clean: beim Einschalten vorher genau zeigen, was geloescht wird
                    if (GetFlag(L"AutoExtra", false)) SetFlag(L"AutoExtra", false);
                    else if (AppBox(h, L"Beim automatischen Aufräumen werden zusätzlich diese Bereiche geleert:\n\n • Temp-Dateien (AppData\\Local\\Temp)\n • Vorschaubild- und Symbol-Cache des Explorers\n • Absturzabbilder (CrashDumps)\n • Windows-Fehlerberichte\n\nDas wird ENDGÜLTIG gelöscht, nicht in den Papierkorb. Dateien, die gerade benutzt werden, und Einträge der Schutzliste bleiben erhalten.\n\nEinschalten?",
                                         kApp, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES)
                        SetFlag(L"AutoExtra", true);
                    InvalidateRect(h, nullptr, FALSE);
                    return 0;
                }
                if (PtInRect(&pb, p)) {
                    std::vector<std::wstring> labels;
                    int cur = 0;
                    for (int i = 0; i < (int)std::size(kSizeChoices); ++i) {
                        wchar_t b[96];
                        if (kSizeChoices[i]) swprintf_s(b, L"Kleiner als %d MB bleibt erhalten", kSizeChoices[i]);
                        else wcscpy_s(b, L"Keine Ausnahme: alles wird aufgeräumt");
                        labels.push_back(b);
                        if (kSizeChoices[i] == KeepBelowMB()) cur = i;
                    }
                    const int pick = PickFromMenu(h, pb, labels, cur);
                    if (pick >= 0) { SetInt(L"KeepBelowMB", kSizeChoices[pick]); InvalidateRect(h, nullptr, FALSE); }
                    return 0;
                }
            }
            ToggleSetting(h, g_setHot);
            return 0;
        }
        if (g_page == 0 && g_tileHot >= 0 && !g_busy) SetPage(h, 1 + g_tileHot);
        return 0;
    case WM_TIMER:
        if (w == ID_ANIM) TickAnim(h);
        else if (w == ID_TRAYRETRY) { if (g_trayWanted && !g_trayShown) TrayAdd(h, false); else KillTimer(h, ID_TRAYRETRY); }

        return 0;
    case WM_CLEAN_TICK:
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_CLEAN_DONE: {
        InvalidateBrowserScan();  // nach dem Loeschen muss neu gemessen werden
        const bool dlOpt = g_optDl;
        g_optDl = false;
        g_busy = false;
        { std::lock_guard<std::mutex> lk(g_jobMx); g_curName.clear(); }
        int cat = (int)l, ok = g_resOk, failed = g_resFail;
        unsigned long long freed = g_resFreed;
        if (((cat == CAT_DL && w) || dlOpt) && !g_stopClean) MarkCleaned();  // Zaehler nur zuruecksetzen, wenn alles geleert wurde
        RecordFreed(freed);
        if (g_exitWhenDone) { DestroyWindow(h); return 0; }
        ShowWindow(GetDlgItem(h, ID_CLEAN), SW_SHOW);
        std::wstring skipList;
        { std::lock_guard<std::mutex> lk(g_jobMx);
          for (const auto& n : g_skipped) skipList += (skipList.empty() ? L"" : L", ") + n; }
        if (failed > 5) skipList += L" …";
        std::wstring msg = std::to_wstring(ok) + L" Einträge gelöscht (" + FormatSize(freed) + L" frei), " + std::to_wstring(failed) +
                           (cat == CAT_DL ? L" fehlgeschlagen." : L" in Benutzung/übersprungen.");
        if (failed && !skipList.empty()) msg += L"\n\nÜbersprungen: " + skipList;
        if (const int um = g_ultraDone.exchange(0)) {  // Ergebnis der Ultra-Aktionen
            const int res = g_ultraResult;
            if (res < 0) {
                msg += L"\n\nUltra-Aktionen: Die Administrator-Abfrage wurde abgelehnt oder konnte nicht gestartet werden. Es wurde nichts davon ausgeführt.";
            } else {
                msg += L"\n\nUltra-Aktionen:";
                if (um & ULTRA_DISM) msg += std::wstring(L"\n · ") + L"Komponentenspeicher (DISM)" + L": " + ((res & ULTRA_DISM) ? L"fehlgeschlagen" : L"erledigt");
                if (um & ULTRA_VSS) msg += std::wstring(L"\n · ") + L"Alte Schattenkopien" + L": " + ((res & ULTRA_VSS) ? L"fehlgeschlagen" : L"erledigt");
                if (um & ULTRA_EVT) msg += std::wstring(L"\n · ") + L"Ereignisprotokolle" + L": " + ((res & ULTRA_EVT) ? L"fehlgeschlagen" : L"erledigt");
                if (um & ULTRA_WINOLD) msg += std::wstring(L"\n · ") + L"Vorherige Windows-Installation" + L": " + ((res & ULTRA_WINOLD) ? L"fehlgeschlagen" : L"erledigt");
            }
        }
        if (g_page == 0) {
            g_doneText = FormatSize(freed) + L" Speicherplatz erfolgreich freigegeben";
            g_doneSub = std::to_wstring(ok) + L" Einträge entfernt" +
                        (failed ? L", " + std::to_wstring(failed) + L" übersprungen (in Benutzung)" : L"") +
                        (dlOpt ? L"  ·  Downloads liegen im Papierkorb" : L"");
        } else {
            PopulateList();
        }
        ScanAllAsync(h);
        InvalidateRect(h, nullptr, FALSE);
        if (g_page != 0) AppBox(h, msg.c_str(), kApp, MB_OK | MB_ICONINFORMATION);
        if ((cat == CAT_DL || dlOpt) && ok > 0) AskEmptyRecycleBin(h);
        return 0;
    }
    case WM_ADMIN_DONE:
        if (w) { if (g_page == kDrivePage) StartDriveScan(h); }
        else AppBox(h, L"Die Werte konnten nicht gelesen werden (Abfrage abgebrochen oder von Windows nicht gemeldet).", kApp, MB_OK | MB_ICONINFORMATION);
        return 0;
    case WM_TOP_FILES:
        if (!g_busy) StartTopFiles(h, (wchar_t)w);
        return 0;
    case WM_ANALYZE_PATH: {  // Start mit --analyze <Ordner> (Explorer-Kontextmenue der Suite)
        const std::wstring p = g_pendingAnalyze;
        g_pendingAnalyze.clear();
        AnalyzePath(h, p);
        return 0;
    }
    case WM_COPYDATA: {  // ein zweiter Start reicht den Ordner an die laufende Instanz weiter
        const auto* cd = reinterpret_cast<const COPYDATASTRUCT*>(l);
        if (cd && cd->dwData == kAnalyzeMagic && cd->lpData && cd->cbData >= sizeof(wchar_t) && cd->cbData <= 2 * 4096 * sizeof(wchar_t)) {
            std::wstring p(static_cast<const wchar_t*>(cd->lpData), cd->cbData / sizeof(wchar_t));
            while (!p.empty() && p.back() == L'\0') p.pop_back();
            RestoreFromTray(h);
            AnalyzePath(h, p);
        }
        return TRUE;
    }
    case WM_TOP_DONE: {
        InvalidateRect(h, nullptr, FALSE);
        ShowTopDialog(h);
        return 0;
    }
    case WM_DRIVE_DONE: {
        {
            std::lock_guard<std::mutex> lk(g_statMx);
            if (!g_drvTmp.empty()) g_drv = std::move(g_drvTmp);   // leer = ein zweiter Lauf hat das Ergebnis schon abgeholt
        }
        if (g_page == kDrivePage) {
            g_aScroll = 0;
            FilterAutostart();
            UpdateAutoScroll();
        }
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_BROWSER_DONE: {
        {
            std::lock_guard<std::mutex> lk(g_statMx);
            if (!g_browTmp.empty()) g_brow = std::move(g_browTmp);
        }
        if (g_page == kBrowserPage) {
            g_aScroll = 0;
            FilterAutostart();
            UpdateAutoScroll();
        }
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_SCAN_DONE:
        if (g_scanAgain) ScanAllAsync(h);
        if (g_page == 0) LoadAutostart();
        if (!g_busy && !g_listLoading && (PageCat(g_page) >= 0 && PageCat(g_page) != CAT_BROWSER)) {  // Groessen sind jetzt bekannt
            BuildGroupCards(PageCat(g_page));
            FilterAutostart();
            UpdateAutoScroll();
        }
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)w;
        SetTextColor(dc, kText);
        SetBkColor(dc, kPanel);
        return (LRESULT)g_panelBrush;
    }
    case WM_DRAWITEM:
        DrawButton((const DRAWITEMSTRUCT*)l);
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(w);

        if (g_busy && id != ID_EXIT) return 0;  // waehrend der Bereinigung nichts anderes anfassen
        if (id == ID_EXIT) {
            RequestExit(h);
        } else if (id == ID_MORE) {
            g_navMore = !g_navMore;
            if (!g_navMore && NavGrouped(g_page)) SetPage(h, 0);  // aktive Seite wuerde verschwinden: zurueck zur Uebersicht
            SetWindowTextW(GetDlgItem(h, ID_MORE), g_navMore ? L"Weniger" : L"Mehr");
            Layout(h);
            InvalidateRect(h, nullptr, FALSE);
        } else if (id >= ID_NAV0 && id < ID_NAV0 + kPages) {
            if (id == ID_NAV0 + 1 && IsCleanPage(g_page)) return 0;  // schon auf einem Reiter von "Aufraeumen"
            SetPage(h, id - ID_NAV0);
        } else if (id == ID_PROTECT) {
            EnsureWhitelistFile();
            ShowProtectDialog(h);  // Schutzliste im Programm bearbeiten (statt im Editor)
            if (!g_busy) { PopulateList(); ScanAllAsync(h); }  // geschuetzte Eintraege verschwinden bzw. erscheinen sofort in der Liste
        } else if (id == ID_ADMIN) {
            if (g_adminBusy) return 0;
            if (AppBox(h, L"Windows fragt gleich nach Administrator-Rechten. Damit liest das Programm nur die Gesundheitswerte deiner Laufwerke (Temperatur, Abnutzung, Betriebsstunden, Fehler). Es wird nichts verändert oder gelöscht.",
                            kApp, MB_OKCANCEL | MB_ICONINFORMATION) == IDOK)
                StartAdminHealth(h);
        } else if (id == ID_SEARCH && HIWORD(w) == EN_CHANGE) {
            g_aScroll = 0;
            FilterAutostart();
            UpdateAutoScroll();
        } else if (id == ID_TOGGLE && g_page == kUninstPage) {  // Sortierung umschalten: Groesse <-> Name
            g_unSortSize = !g_unSortSize;
            SortUninst();
            SetWindowTextW(GetDlgItem(h, ID_TOGGLE), g_unSortSize ? L"Sortieren: Größe" : L"Sortieren: Name");
            g_aScroll = 0;
            FilterAutostart();
            UpdateAutoScroll();
            InvalidateRect(h, nullptr, FALSE);
        } else if (id == ID_TOGGLE && IsFilePage(g_page)) {  // neue Downloads schaltet "Alle" nicht mit ein (ausser es gibt nur solche)
            const int cat = PageCat(g_page);
            bool onlyFresh = true, anyOff = false;
            for (int g : g_itemGroup) if (!IsFreshGroup(cat, g)) onlyFresh = false;
            auto counts = [&](size_t i) { return onlyFresh || !IsFreshGroup(cat, g_itemGroup[i]); };
            for (size_t i = 0; i < g_items.size(); ++i) if (counts(i) && !g_itemOn[i]) anyOff = true;
            for (size_t i = 0; i < g_items.size(); ++i) if (!anyOff || counts(i)) g_itemOn[i] = anyOff;
            BuildGroupCards(cat);
            UpdateAutoScroll();
        } else if (id == ID_TOGGLE && (g_page == kAutoPage || g_page == kBrowserPage)) {
            bool anyOff = false;
            const bool brow = g_page == kBrowserPage;   // dort nur die Caches: Cookies und Verlauf werden nie versehentlich mitgewaehlt
            for (int i : g_autoVis) if (Cur()[i].avail && !(brow && Cur()[i].bkind) && !Cur()[i].want) anyOff = true;
            for (int i : g_autoVis) if (Cur()[i].avail && !(brow && Cur()[i].bkind)) Cur()[i].want = anyOff;
            InvalidateRect(g_alist, nullptr, FALSE);
            InvalidateRect(h, nullptr, FALSE);
        } else if (id == ID_CLEAN) {
            DoClean(h);
        }
        return 0;
    }
    case WM_DESTROY:
        TrayRemove(h);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---- Selbst-Installation: die .exe richtet sich beim ersten Start selbst ein (statt Install.bat) ----
static const wchar_t* kInstallDirName = L"DuncansTidy";
static const wchar_t* kTaskName = L"DuncansTidy";
static const wchar_t* kShortcutName = L"Duncan's Tidy.lnk";

static fs::path InstalledExe() { return KnownFolder(FOLDERID_LocalAppData) / kInstallDirName / L"DuncansTidy.exe"; }

static std::vector<int> ExeVersion(const fs::path& p) {
    DWORD ignored;
    DWORD n = GetFileVersionInfoSizeW(p.c_str(), &ignored);
    if (!n) return {};
    std::vector<char> buf(n);
    if (!GetFileVersionInfoW(p.c_str(), 0, n, buf.data())) return {};
    VS_FIXEDFILEINFO* fi = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(buf.data(), L"\\", (LPVOID*)&fi, &len) || !fi) return {};
    return {(int)HIWORD(fi->dwFileVersionMS), (int)LOWORD(fi->dwFileVersionMS), (int)HIWORD(fi->dwFileVersionLS), (int)LOWORD(fi->dwFileVersionLS)};
}

static std::wstring PsQuote(const std::wstring& s) {  // fuer PowerShell-Strings in einfachen Anfuehrungszeichen
    std::wstring r;
    for (wchar_t c : s) { r += c; if (c == L'\'' || (c >= 0x2018 && c <= 0x201B)) r += c; }  // PowerShell kennt auch typografische Apostrophe als Anfuehrungszeichen
    return r;
}

// Fuehrt ein PowerShell-Skript unsichtbar aus (per -EncodedCommand, damit keine Anfuehrungszeichen-Probleme entstehen)
static bool RunPowerShell(const std::wstring& script) {
    const std::wstring b64 = PsEncode(script);
    if (b64.empty()) return false;
    std::wstring cmd = L"\"" + SystemFile(L"WindowsPowerShell\\v1.0\\powershell.exe") + L"\"" + kPsArgs + b64;
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    DWORD w = WaitForSingleObject(pi.hProcess, 30000), code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return w == WAIT_OBJECT_0 && code == 0;
}

// Rueckgabe true: Es wurde die installierte Kopie gestartet, dieser Prozess soll sich beenden.
static bool OfferInstall() {
    wchar_t selfBuf[MAX_PATH];
    GetModuleFileNameW(nullptr, selfBuf, MAX_PATH);
    const fs::path self = selfBuf, dest = InstalledExe();
    if (_wcsicmp(self.c_str(), dest.c_str()) == 0) return false;  // laeuft schon aus dem Installationsordner
    std::error_code ec;
    const fs::path flag = StateFile().parent_path() / L"portable.flag";
    if (!fs::exists(dest, ec)) {
        if (fs::exists(flag, ec)) return false;  // frueher abgelehnt: nicht noch einmal fragen
        int a = AppBox(nullptr,
            (std::wstring(L"Duncan's Tidy ist noch nicht installiert. Jetzt installieren?\n\n") +
             L" • Räumt den Downloads-Ordner alle 30 Tage automatisch auf (mit Rückfrage)\n" +
             L" • Legt eine Verknüpfung im Startmenü an\n" +
             L" • Braucht keine Administrator-Rechte\n\n" +
             L"„Nein“ startet das Programm ohne Installation (und fragt nicht wieder).").c_str(),
            kApp, MB_YESNO | MB_ICONQUESTION);
        if (a != IDYES) {
            std::ofstream{flag} << 1;
            return false;
        }
        // Automatisches Leeren des Downloads-Ordners ist freiwillig
        SetAutoClean(AppBox(nullptr,
            (std::wstring(L"Soll der Downloads-Ordner alle 30 Tage automatisch aufgeräumt werden?\n\n") +
             L" • Vorher kommt immer eine Rückfrage\n" +
             L" • Alles landet erst im Papierkorb\n" +
             L" • Du kannst das jederzeit in den Einstellungen ein- oder ausschalten").c_str(),
            kApp, MB_YESNO | MB_ICONQUESTION) == IDYES);
    } else if (ExeVersion(dest) >= ExeVersion(self)) {
        ShellExecuteW(nullptr, L"open", dest.c_str(), nullptr, nullptr, SW_SHOW);  // installierte Version ist gleich neu oder neuer
        return true;
    } else if (AppBox(nullptr, L"Eine ältere Version von Duncan's Tidy ist installiert. Auf diese Version aktualisieren?",
                           kApp, MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return false;
    }

    fs::create_directories(dest.parent_path(), ec);
    if (!CopyFileW(self.c_str(), dest.c_str(), FALSE)) {
        AppBox(nullptr, L"Die Installation ging nicht. Ist Duncan's Tidy schon geöffnet? Bitte erst schließen und noch einmal versuchen.",
                    kApp, MB_OK | MB_ICONWARNING);
        return false;
    }
    std::wstring ps =
        L"$ErrorActionPreference='Stop'; $d='" + PsQuote(dest.wstring()) + L"';"
        L"$a=New-ScheduledTaskAction -Execute $d -Argument '--auto' -WorkingDirectory (Split-Path $d);"
        L"$t=New-ScheduledTaskTrigger -AtLogOn -User $env:USERNAME;"
        L"$s=New-ScheduledTaskSettingsSet -StartWhenAvailable -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries;"
        L"Register-ScheduledTask -TaskName '" + PsQuote(kTaskName) + L"' -Action $a -Trigger $t -Settings $s -Force | Out-Null;"
        L"Unregister-ScheduledTask -TaskName 'DownloadCleaner' -Confirm:$false -ErrorAction SilentlyContinue;"
        L"$l=Join-Path ([Environment]::GetFolderPath('Programs')) '" + PsQuote(kShortcutName) + L"';"
        L"$sc=(New-Object -ComObject WScript.Shell).CreateShortcut($l); $sc.TargetPath=$d; $sc.Save()";
    bool ok = RunPowerShell(ps);
    if (!ok)
        AppBox(nullptr, L"Das Programm wurde kopiert, aber die automatische Bereinigung beim Anmelden konnte nicht eingerichtet werden.",
                    kApp, MB_OK | MB_ICONWARNING);
    ShellExecuteW(nullptr, L"open", dest.c_str(), nullptr, nullptr, SW_SHOW);
    return true;
}
