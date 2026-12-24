// oberflaeche.inc - Farben, Schriften, Layout-Konstanten der Oberflaeche (Teil von Download-Cleaner.cpp, wird dort eingebunden).
// ---- Oberflaeche: Sidebar, Uebersicht mit Kacheln, Kategorie-Seiten (DPI-bewusst) ----
static const wchar_t* kApp = L"Duncan's Tidy";
// Farben des aktuellen Designs (dunkel oder hell); SetPalette() setzt sie um
static COLORREF kBg, kSide, kPanel, kCard, kCardHot, kText, kSub, kMuted, kStrong, kTrack, kBadgeBg, kNavSel, kNavHot, kSwitchOff, kSwitchOffHot,
                kGood, kWarn, kBad;
static const COLORREF kHdrSub = RGB(214, 220, 255);  // Untertitel auf dem Farbverlauf der Kopfzeile (in beiden Designs hell)
static bool g_dark = true;
constexpr int ID_CLEAN = 101, ID_EXIT = 102, ID_TOGGLE = 103, ID_PROTECT = 107, ID_ADMIN = 110, ID_NAV0 = 200, ID_MORE = 190;  // ID_MORE: Eintrag "Mehr" in der Seitenleiste, klappt Laufwerke bis Programme auf
// Alle Masse unten sind "logische" Einheiten (96 DPI); g_ui rechnet sie auf die Bildschirmskalierung um.
constexpr int kModeW1 = 120, kModeW2 = 120, kModeH = 28;  // Umschalter "Standard | Ultra" in der Kopfzeile
constexpr int kOptW = 200, kActH = 44;  // Aktionszeile der Uebersicht unter dem Banner: Hinweis/Fortschritt links, Umschalter und Optimieren-Knopf rechts
constexpr int kSideW = 224, kHeaderH = 124, kMargin = 28, kPages = 9, kAutoPage = 6, kBrowserPage = 4, kDrivePage = 5, kUninstPage = 7, kSettingsPage = 8;  // Seite 0 = Uebersicht, 1..4 = Kategorien, 5 = Laufwerke, 6 = Autostart, 7 = Programme, 8 = Einstellungen
constexpr int kActTop = kHeaderH + 14;  // Oberkante der Aktionszeile der Uebersicht
static const wchar_t* kPageName[kPages] = {L"Übersicht", L"Downloads", L"Temp-Dateien", L"Systemdateien", L"Browser", L"Laufwerke", L"Autostart", L"Programme", L"Einstellungen"};
static const wchar_t* kNavGlyphBase0[4] = {L"", L"", L"", L""};

static const wchar_t* kNavGlyphBase[kPages] = {kNavGlyphBase0[0], kNavGlyphBase0[1], kNavGlyphBase0[2], kNavGlyphBase0[3], L"\xE774", L"\xEDA2", L"\xE7E8", L"\xE71D", L"\xE9E9"};  // EDA2 = Festplatte, E7E8 = Power, E71D = Appsl, E9E9 = Regler

static double g_ui = 1.0;
static HBRUSH g_bgBrush, g_panelBrush, g_sideBrush, g_cardBrush;
static COLORREF Tint(COLORREF c, COLORREF base, double t) {  // c mit Anteil t ueber base legen
    auto mix = [&](int a, int b) { return (int)std::lround(a * t + b * (1 - t)); };
    return RGB(mix(GetRValue(c), GetRValue(base)), mix(GetGValue(c), GetGValue(base)), mix(GetBValue(c), GetBValue(base)));
}
static void SetPalette(bool dark) {
    g_dark = dark;
    if (dark) {
        kBg = RGB(22, 23, 36); kSide = RGB(14, 15, 26); kPanel = RGB(15, 16, 26); kCard = RGB(30, 33, 56); kCardHot = RGB(40, 44, 74);
        kText = RGB(226, 229, 244); kSub = RGB(214, 220, 255); kMuted = RGB(140, 146, 175); kStrong = RGB(255, 255, 255);
        kTrack = RGB(42, 45, 74); kBadgeBg = RGB(40, 45, 82); kNavSel = RGB(40, 45, 82); kNavHot = RGB(28, 30, 52);
        kSwitchOff = RGB(62, 66, 98); kSwitchOffHot = RGB(92, 99, 140);
        kGood = RGB(74, 222, 128); kWarn = RGB(251, 191, 36); kBad = RGB(248, 113, 113);
    } else {
        kBg = RGB(241, 243, 250); kSide = RGB(228, 232, 245); kPanel = RGB(255, 255, 255); kCard = RGB(255, 255, 255); kCardHot = RGB(232, 237, 252);
        kText = RGB(30, 34, 56); kSub = RGB(70, 78, 110); kMuted = RGB(102, 110, 142); kStrong = RGB(16, 20, 42);
        kTrack = RGB(214, 220, 240); kBadgeBg = RGB(222, 231, 253); kNavSel = RGB(208, 220, 252); kNavHot = RGB(218, 224, 244);
        kSwitchOff = RGB(172, 180, 206); kSwitchOffHot = RGB(150, 159, 190);
        kGood = RGB(22, 150, 72); kWarn = RGB(196, 130, 0); kBad = RGB(214, 40, 40);
    }
    for (HBRUSH* b : {&g_bgBrush, &g_panelBrush, &g_sideBrush, &g_cardBrush}) if (*b) DeleteObject(*b);
    g_bgBrush = CreateSolidBrush(kBg);
    g_panelBrush = CreateSolidBrush(kPanel);
    g_sideBrush = CreateSolidBrush(kSide);
    g_cardBrush = CreateSolidBrush(kCard);
}
static const wchar_t* ThemeName() { return g_dark ? L"DarkMode_Explorer" : L"Explorer"; }
static HFONT g_fSm, g_fMed, g_fNav, g_fBig, g_fTitle, g_fIcon, g_fIconBig, g_fList;
static RECT g_listRect{};  // Bereich der Liste auf den Kategorie-Seiten (logisch); dort erscheint bei leerer Liste die Leer-Ansicht
static HICON g_logo;
static HWND g_main;  // Hauptfenster (fuer Hilfsfunktionen, die Meldungen dorthin schicken)
static HWND MainWnd() { return g_main; }
static int g_hover = 0, g_page = 0, g_tileHot = -1;
static bool g_navMore = false;  // Seitenleiste: Seiten 5..7 (Laufwerke, Autostart, Programme) aufgeklappt
static bool NavGrouped(int i) { return i >= 5 && i <= 7; }
static bool NavHidden(int i) { return i >= 2 && i <= 4; }  // Temp, Systemdateien, Browser: stecken als Reiter in "Aufraeumen" (Seite 1)
static bool IsCleanPage(int p) { return p >= 1 && p <= 4; }
static std::vector<fs::path> g_items;
static std::vector<char> g_itemOn;     // parallel zu g_items: 1 = wird aufgeraeumt (Schalter der Kachel oder Haken der einzelnen Datei)
static bool IsFilePage(int p) { return p >= 1 && p <= 3; }  // Downloads, Temp, Systemdateien: Gruppen-Kacheln, die sich aufklappen lassen
constexpr int kTiles = 7;  //Kacheln der Uebersicht: eine pro Seite ausser der Uebersicht selbst
static_assert(kTiles == kPages - 2, "Eine Kachel pro Seite (ohne Uebersicht und Einstellungen)");
constexpr int kShownTiles = CAT_N;  // auf der Uebersicht nur die vier Kernbereiche (Downloads, Temp, Systemdateien, Browser-Cache); der Rest ist ueber die Seitenleiste erreichbar
static RECT g_tile[kTiles];
static RECT g_sumRect{};  // Karte "Speicherplatz" unter den Kacheln der Uebersicht
constexpr int kSettings = 8;  // Zeilen auf der Einstellungen-Seite (Schalter, Diagnose)
constexpr int kSetDiagRow = 7;   // "Diagnose kopieren" (Schaltflaeche statt Schalter)
static bool g_diagCopied = false;
constexpr int kSetAutoRow = 2, kSetTextExtra = 26, kSetPillBar = 44, kSetExtra = kSetTextExtra + kSetPillBar;  // Auto-Clean-Zeile: Platz fuer 2 Textzeilen plus Leiste mit den Auswahlmenues (34 hoch, 16 Abstand unten)
static RECT g_setRow[kSettings];
static bool g_set[kSettings];
static int g_setHot = -1;
static bool g_trayOnClose = false, g_trayShown = false, g_animOn = true;  // g_animOn: Besen-Animation erlaubt
static UINT g_msgTaskbarCreated = 0;
static std::atomic<int> g_ovProgs{0};   // Anzahl installierter Programme fuer die Kachel
static std::atomic<int> g_ovDrives{0};  // Laufwerke und Speicher fuer die Kachel (beim Scan ermittelt)
static std::atomic<unsigned long long> g_ovFree{0}, g_ovTotal{0};
static RECT g_noteRect{};  // Hinweisleiste unter der Liste (Temp, Systemdateien), leer = keine
static RECT g_btnRect{};  // Position des Clean-Buttons auf Listen-Seiten (dort erscheint waehrenddessen der Fortschrittsbalken)

// Zustand der Hintergrund-Bereinigung
constexpr UINT WM_SCAN_DONE = WM_APP + 3, WM_CLEAN_TICK = WM_APP + 4, WM_CLEAN_DONE = WM_APP + 5, WM_BROWSER_DONE = WM_APP + 6, WM_DRIVE_DONE = WM_APP + 8;
static std::atomic<bool> g_busy{false};
static bool g_exitWhenDone = false;       // "Beenden" waehrend einer Bereinigung: sauber anhalten und danach schliessen (nur Oberflaeche)
static std::atomic<bool> g_optDl{false};  // Optimieren hat auch die Downloads (in den Papierkorb) bereinigt
static std::atomic<int> g_progDone{0}, g_progTotal{0}, g_resOk{0}, g_resFail{0};
static std::atomic<ULONGLONG> g_ultraStart{0};   // Beginn der Ultra-Aktionen (GetTickCount64), 0 = keine laufen
static std::atomic<unsigned long long> g_resFreed{0};
static std::mutex g_jobMx;
static std::vector<std::wstring> g_skipped;  // Namen der ersten uebersprungenen Eintraege (max. 5)
static std::wstring g_curName;            // Datei, die gerade geloescht wird
static std::wstring g_doneText, g_doneSub;  // Zusammenfassung nach Optimieren (Uebersicht), zwei Zeilen

static int D(int v) { return (int)std::lround(v * g_ui); }
static void MW(HWND w, int x, int y, int cw, int ch) { MoveWindow(w, D(x), D(y), D(cw), D(ch), TRUE); }
static int PageCat(int page) { return page >= 1 && page <= CAT_N ? page - 1 : -1; }

static void SetLogical(HDC dc) {
    SetGraphicsMode(dc, GM_ADVANCED);
    XFORM xf{(FLOAT)g_ui, 0, 0, (FLOAT)g_ui, 0, 0};
    SetWorldTransform(dc, &xf);
}
static void ResetLogical(HDC dc) { ModifyWorldTransform(dc, nullptr, MWT_IDENTITY); }

static COLORREF Shade(COLORREF c, double f) {
    auto s = [f](int v) { return (int)std::min(255.0, v * f); };
    return RGB(s(GetRValue(c)), s(GetGValue(c)), s(GetBValue(c)));
}

// Weich geglaettetes Rechteck mit runden Ecken (GDI+), Koordinaten in logischen Einheiten
static void FillRound(HDC dc, const RECT& r, COLORREF c, int diameter) {
    int saved = SaveDC(dc);
    ResetLogical(dc);
    {
        using namespace Gdiplus;
        Graphics g(dc);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.ScaleTransform((REAL)g_ui, (REAL)g_ui);
        REAL x = (REAL)r.left, y = (REAL)r.top, w = (REAL)(r.right - r.left), h = (REAL)(r.bottom - r.top);
        REAL d = std::min((REAL)diameter, std::min(w, h));
        GraphicsPath path;
        path.AddArc(x, y, d, d, 180, 90);
        path.AddArc(x + w - d, y, d, d, 270, 90);
        path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
        path.AddArc(x, y + h - d, d, d, 90, 90);
        path.CloseFigure();
        SolidBrush b(Color(255, GetRValue(c), GetGValue(c), GetBValue(c)));
        g.FillPath(&b, &path);
    }
    RestoreDC(dc, saved);
}

static void DrawTxt(HDC dc, HFONT f, COLORREF c, int x, int y, const std::wstring& s) {
    SelectObject(dc, f);
    SetTextColor(dc, c);
    TextOutW(dc, x, y, s.c_str(), (int)s.size());
}

// Text, der nicht ueber "right" hinausragt (wird mit ... gekuerzt), z.B. damit er nicht in den Button daneben laeuft
static void DrawFit(HDC dc, HFONT f, COLORREF c, int x, int y, int right, const std::wstring& s) {
    SelectObject(dc, f);
    SetTextColor(dc, c);
    RECT r{x, y, right, y + 40};
    DrawTextW(dc, s.c_str(), -1, &r, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
}

static COLORREF ButtonColor(int id) {
    switch (id) {
    case ID_CLEAN:  return RGB(34, 197, 94);    // gruen
    case ID_EXIT:   return RGB(150, 60, 78);    // gedecktes rot
    case ID_TOGGLE: return RGB(70, 76, 110);    // blaugrau

    case 250:       return RGB(34, 197, 94);    // "Hinzufuegen" im Schutzlisten-Fenster
    case 260:       return RGB(34, 197, 94);    // "Browser schliessen" in der Browser-Abfrage
    case 270:       return RGB(34, 197, 94);    // erster Knopf (OK / Ja) der App-MessageBox
    }
    return RGB(70, 76, 110);
}
