// start.inc - Splash-Screen und wWinMain (Teil von Download-Cleaner.cpp, wird dort eingebunden).
// ---- Splash-Screen beim Start: kleines Fenster mit Logo, der Besen faegt von links nach rechts, darunter "wird geladen" ----
// Danach erscheint das Hauptfenster, und das Splash-Fenster blendet sanft darueber aus. Die Analyse laeuft schon im Hintergrund.
constexpr int kSplashW = 460, kSplashH = 320;
constexpr ULONGLONG kSplashMs = 1250, kSplashFadeInMs = 220, kSplashFadeOutMs = 280;
static float g_splashP = 0.f;

static LRESULT CALLBACK SplashProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC screen = BeginPaint(h, &ps);
        RECT cr;
        GetClientRect(h, &cr);
        HDC dc = CreateCompatibleDC(screen);
        HBITMAP bmp = CreateCompatibleBitmap(screen, cr.right, cr.bottom);
        HGDIOBJ old = SelectObject(dc, bmp);
        FillRect(dc, &cr, g_bgBrush);
        SetBkMode(dc, TRANSPARENT);
        SetLogical(dc);
        RECT outer{0, 0, kSplashW, kSplashH}, inner{2, 2, kSplashW - 2, kSplashH - 2};  // feiner Rand im Farbton der Spuren
        FillRound(dc, outer, kTrack, 30);
        FillRound(dc, inner, kBg, 28);
        if (HICON ic = AppIcon(D(72))) {
            ResetLogical(dc);
            DrawIconEx(dc, D((kSplashW - 72) / 2), D(24), ic, D(72), D(72), 0, nullptr, DI_NORMAL);
            SetLogical(dc);
        }
        SetTextAlign(dc, TA_CENTER);
        DrawTxt(dc, g_fBig, kStrong, kSplashW / 2, 102, kApp);
        g_sceneP = g_splashP;
        g_sceneSwing = 0.f;
        DrawScene(dc, 0, kSplashW, 133);  // Besen und Spuren; die Grundlinie liegt bei y = 100 + 133
        DrawTxt(dc, g_fSm, kMuted, kSplashW / 2, 268, L"Duncan's Tidy wird geladen …");
        ResetLogical(dc);
        BitBlt(screen, 0, 0, cr.right, cr.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
        DeleteObject(bmp);
        DeleteDC(dc);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// Zeigt den Splash und danach das Hauptfenster. Rueckgabe false, falls das Splash-Fenster nicht erstellt werden konnte.
static bool RunSplash(HINSTANCE inst, HWND mainWnd) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = SplashProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = L"DuncansTidySplash";
    RegisterClassW(&wc);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    const int w = D(kSplashW), h = D(kSplashH);
    HWND sp = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, kApp, WS_POPUP,
                              wa.left + (wa.right - wa.left - w) / 2, wa.top + (wa.bottom - wa.top - h) / 2, w, h, nullptr, nullptr, inst, nullptr);
    if (!sp) return false;
    SetWindowRgn(sp, CreateRoundRectRgn(0, 0, w + 1, h + 1, D(30), D(30)), TRUE);  // abgerundete Ecken
    SetLayeredWindowAttributes(sp, 0, 0, LWA_ALPHA);
    g_splashP = 0.f;
    ShowWindow(sp, SW_SHOWNOACTIVATE);
    timeBeginPeriod(1);
    auto pump = [&]() -> bool {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { PostQuitMessage((int)msg.wParam); return false; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return true;
    };
    bool alive = true;
    const ULONGLONG t0 = GetTickCount64();
    for (ULONGLONG t = 0; alive && t < kSplashMs; t = GetTickCount64() - t0) {
        alive = pump();
        const double fade = std::min(1.0, (double)t / kSplashFadeInMs);
        SetLayeredWindowAttributes(sp, 0, (BYTE)std::lround(255 * fade), LWA_ALPHA);
        g_splashP = (float)std::clamp(((double)t - 120.0) / (kSplashMs - 220.0), 0.0, 1.0);
        InvalidateRect(sp, nullptr, FALSE);
        UpdateWindow(sp);
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 8, QS_ALLINPUT);
    }
    g_sceneP = 1.f;  // das Hauptfenster startet mit ruhendem Besen (der Splash hat schon gefegt)
    g_sceneSwing = 0.f;
    ShowWindow(mainWnd, SW_SHOW);
    UpdateWindow(mainWnd);
    const ULONGLONG f0 = GetTickCount64();
    for (ULONGLONG t = 0; alive && t < kSplashFadeOutMs; t = GetTickCount64() - f0) {  // Splash blendet ueber dem sichtbaren Hauptfenster aus
        alive = pump();
        SetLayeredWindowAttributes(sp, 0, (BYTE)std::lround(255 * (1.0 - (double)t / kSplashFadeOutMs)), LWA_ALPHA);
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 8, QS_ALLINPUT);
    }
    DestroyWindow(sp);
    timeEndPeriod(1);
    SetForegroundWindow(mainWnd);
    return true;
}

static int RunWindow(HINSTANCE inst, bool trayStart) {
    // Nur eine Instanz: ein zweiter Start holt das vorhandene Fenster (auch aus dem Tray) nach vorn
    HANDLE instanceMutex = CreateMutexW(nullptr, FALSE, L"Local\\DuncansTidyWindow");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!g_pendingAnalyze.empty()) {  // --analyze: den Ordner an die laufende Instanz weitergeben und beenden
            if (HWND other = FindWindowW(L"DuncansTidyWnd", nullptr)) {
                COPYDATASTRUCT cd{};
                cd.dwData = kAnalyzeMagic;
                cd.cbData = static_cast<DWORD>((g_pendingAnalyze.size() + 1) * sizeof(wchar_t));
                cd.lpData = const_cast<wchar_t*>(g_pendingAnalyze.c_str());
                SendMessageTimeoutW(other, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cd), SMTO_ABORTIFHUNG, 5000, nullptr);
            }
            CloseHandle(instanceMutex);
            return 0;
        }
        if (!trayStart)
            if (HWND other = FindWindowW(L"DuncansTidyWnd", nullptr)) PostMessageW(other, WM_SHOW_FROM_OTHER, 0, 0);
        CloseHandle(instanceMutex);
        instanceMutex = nullptr;
        for (int i = 0; i < 15 && !instanceMutex; ++i) {  // laeuft gerade ein Update-Neustart, ist die alte Instanz gleich weg
            Sleep(200);
            instanceMutex = CreateMutexW(nullptr, FALSE, L"Local\\DuncansTidyWindow");
            if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(instanceMutex); instanceMutex = nullptr; }
        }
        if (!instanceMutex) return 0;
    }
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_trayOnClose = GetFlag(L"TrayOnClose", false);
    g_animOn = !GetFlag(L"AnimOff", false);
    EnsureUi();


    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));  // Icon aus version.rc
    wc.hbrBackground = CreateSolidBrush(kBg);
    wc.lpszClassName = L"DuncansTidyWnd";
    RegisterClassW(&wc);

    // Groesse an den Bildschirm anpassen und mittig platzieren
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    RECT r{0, 0, std::min<LONG>(D(1080), wa.right - wa.left - D(80)), std::min<LONG>(D(720), wa.bottom - wa.top - D(120))};
    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    AdjustWindowRect(&r, style, FALSE);
    int ww = r.right - r.left, wh = r.bottom - r.top;
    HWND hwnd = CreateWindowW(wc.lpszClassName, kApp, style, wa.left + (wa.right - wa.left - ww) / 2,
                              wa.top + (wa.bottom - wa.top - wh) / 2, ww, wh, nullptr, nullptr, inst, nullptr);
    if (trayStart) {  // mit Windows gestartet: unsichtbar im Tray, Fenster erst auf Klick
        TrayAdd(hwnd, false);
    } else {
        if (MotionAllowed() && RunSplash(inst, hwnd)) {
            // Splash lief und hat das Hauptfenster gezeigt; der Besen hat dort schon gefegt, deshalb kein zweites Intro
        } else {
            if (MotionAllowed()) g_sceneP = 0.f;  // der erste sichtbare Frame zeigt schon den Startzustand (Besen links, Schmutz liegt da)
            ShowWindow(hwnd, SW_SHOW);
            UpdateWindow(hwnd);
            StartAnim(hwnd, true);
        }
    }
    if (!g_pendingAnalyze.empty()) PostMessageW(hwnd, WM_ANALYZE_PATH, 0, 0);  // --analyze: Ordner nach dem Start untersuchen
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Gdiplus::GdiplusShutdown(g_gdiToken);
    return 0;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int) {
    // --analyze <Ordner|Laufwerk>: Fenster mit der Analyse der groessten Dateien (Explorer-Kontextmenue der Suite).
    // Wichtig: genau diese Form gesondert behandeln, denn jedes andere Argument wuerde den Kommandozeilen-Reinigungsmodus starten.
    {
        int wargc = 0;
        LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
        const bool analyze = wargv && wargc == 3 && wcscmp(wargv[1], L"--analyze") == 0;
        if (analyze) g_pendingAnalyze = wargv[2];
        if (wargv) LocalFree(wargv);
        if (analyze) {
            return RunWindow(inst, false);
        }
    }
    bool dryRun = false, permanent = false, force = false, autoMode = false, trayStart = false;
    for (int i = 1; i < __argc; ++i) {
        std::string a = __argv[i];
        if (a == "--tray") trayStart = true;
        else if (a == "--dry-run") dryRun = true;
        else if (a == "--permanent") permanent = true;
        else if (a == "--force") force = true;
        else if (a == "--auto") autoMode = true;
    }

    if (__argc == 1 || (__argc == 2 && trayStart)) {  // Doppelklick (oder Start mit Windows = --tray): Fenster
        wchar_t self[MAX_PATH];
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        DeleteFileW((std::wstring(self) + L".old").c_str());  // Rest eines frueheren Updates
        if (!trayStart && OfferInstall()) return 0;           // nicht installiert: anbieten, sich selbst einzurichten
        return RunWindow(inst, trayStart);
    }

    // --verify <datei> <signatur>: prueft eine Signatur (Exit-Code 0 = gueltig); fuer Tests
    if (__argc == 4 && std::string(__argv[1]) == "--verify") {
        auto readAll = [](const char* path) {
            std::ifstream in(path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(in), {});
        };
        return VerifyUpdateSignature(readAll(__argv[2]), readAll(__argv[3])) ? 0 : 1;
    }

    // Kommandozeilenmodus: Ausgabe in die Konsole des Aufrufers leiten
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* f;
        freopen_s(&f, "CONOUT$", "w", stdout);
        freopen_s(&f, "CONOUT$", "w", stderr);
    }

    // Nur --force und --dry-run laufen ohne Rueckfrage. Alles andere (auch eine auf die exe gezogene Datei) verhaelt sich wie --auto.
    const bool ask = !force && !dryRun;
    if (ask && !AutoCleanOn()) return 0;  // Auto-Clean wurde ausgeschaltet
    if (!Due(force)) return 0;
    if (KnownFolder(FOLDERID_Downloads).empty()) {
        std::cerr << "Downloads-Ordner nicht gefunden.\n";
        return 1;
    }
    const auto downloads = AutoDownloads(), extras = AutoExtras();
    if (dryRun) {
        for (const auto* v : {&downloads, &extras})
            for (const auto& p : *v) std::wcout << L"[dry-run] " << p.wstring() << L"\n";
        return 0;
    }
    if (ask && !(downloads.empty() && extras.empty()) && !AskAutoClean(downloads, extras, permanent)) {
        MarkCleaned();  // abgelehnt: erst beim naechsten Termin wieder fragen, nicht bei jeder Anmeldung
        return 0;
    }
    int ok = 0, failed = 0;
    CleanPaths(downloads, permanent, ok, failed);
    MarkCleaned();
    std::cout << ok << " Eintraege geloescht, " << failed << " fehlgeschlagen.\n";
    int extraOk = 0, extraFailed = 0;  // Temp/System: benutzte Dateien bleiben normal liegen, zaehlt nicht als Fehler
    CleanPaths(extras, true, extraOk, extraFailed);
    if (extraOk || extraFailed) std::cout << "Temp/System: " << extraOk << " Eintraege geloescht, " << extraFailed << " in Benutzung.\n";
    // Nach der automatischen Bereinigung nachfragen, ob auch der Papierkorb geleert werden soll
    if (autoMode && !permanent && ok > 0) AskEmptyRecycleBin(nullptr);
    return failed ? 2 : 0;
}

































































































