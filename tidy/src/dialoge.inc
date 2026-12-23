// dialoge.inc - Dateiwahl, eigene MessageBox, Browser-Abfrage (Teil von Download-Cleaner.cpp, wird dort eingebunden).
// ---- Dateiwahl aus Downloads: Liste im App-Design statt des Windows-Dateidialogs; nur der Dateiname wird uebernommen ----
constexpr int ID_PK_OK = 254, kPkRow = 48, kPkGap = 8;
static std::vector<std::wstring> g_pkItems;
static std::wstring g_pkChosen;
static HWND g_pkListWnd;
static int g_pkScroll = 0, g_pkHover = -1;
static bool g_pkOpen = false;

static void UpdatePkScroll() {
    if (g_pkListWnd) SyncScroll(g_pkListWnd, (int)g_pkItems.size() * D(kPkRow + kPkGap), g_pkScroll);
}

static int PkRowAt(int y) {
    const int step = D(kPkRow + kPkGap);
    const int row = (y + g_pkScroll) / step;
    if (y < 0 || (y + g_pkScroll) % step >= D(kPkRow) || row < 0 || row >= (int)g_pkItems.size()) return -1;
    return row;
}

static LRESULT CALLBACK PkListProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    const int step = D(kPkRow + kPkGap);
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        UpdatePkScroll();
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
        const double scrollL = g_pkScroll / g_ui;
        const int n = (int)g_pkItems.size();
        if (n == 0) {
            SetTextAlign(dc, TA_CENTER);
            DrawTxt(dc, g_fMed, kMuted, W / 2, 30, L"Keine Dateien in Downloads.");
            SetTextAlign(dc, TA_LEFT);
        }
        for (int i = std::max(0, (int)(scrollL / (kPkRow + kPkGap))); i < n; ++i) {
            const int top = (int)std::lround(i * (kPkRow + kPkGap) - scrollL);
            if (top * g_ui > cr.bottom) break;
            RECT card{0, top, W - 2, top + kPkRow};
            FillRound(dc, card, g_pkHover == i ? kCardHot : kCard, 14);
            DrawFit(dc, g_fMed, kStrong, 20, top + 12, W - 2 - 20, g_pkItems[i]);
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
        g_pkScroll = ScrollPosFrom(h, w, step);
        UpdatePkScroll();
        return 0;
    case WM_MOUSEWHEEL:
        g_pkScroll -= GET_WHEEL_DELTA_WPARAM(w) * step / 120;
        UpdatePkScroll();
        return 0;
    case WM_MOUSEMOVE: {
        const int row = PkRowAt((short)HIWORD(l));
        if (row != g_pkHover) {
            g_pkHover = row;
            InvalidateRect(h, nullptr, FALSE);
        }
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        g_pkHover = -1;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_SETCURSOR:
        if (g_pkHover >= 0 && LOWORD(l) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649))); return TRUE; }
        break;
    case WM_LBUTTONDOWN:
        if (g_pkHover >= 0 && g_pkHover < (int)g_pkItems.size()) {
            g_pkChosen = g_pkItems[g_pkHover];
            DestroyWindow(GetParent(h));
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static LRESULT CALLBACK PkDlgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    constexpr int kW = 640, kH = 640;
    switch (m) {
    case WM_CREATE: {
        BOOL dark = g_dark;
        DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
        g_pkScroll = 0;
        g_pkHover = -1;
        g_pkListWnd = CreateWindowW(L"TidyPkList", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL, D(28), D(140), D(kW - 56), D(kH - 140 - 100), h, nullptr,
                                    GetModuleHandleW(nullptr), nullptr);
        SetWindowTheme(g_pkListWnd, ThemeName(), nullptr);
        HWND b = CreateWindowW(L"BUTTON", L"Schließen", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, D((kW - 220) / 2), D(kH - 62), D(220), D(46), h,
                               (HMENU)(INT_PTR)ID_PK_OK, nullptr, nullptr);
        SetWindowSubclass(b, ButtonProc, (UINT_PTR)ID_PK_OK, 0);
        UpdatePkScroll();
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
        DrawFit(dc, g_fBig, RGB(255, 255, 255), 112, 26, W - 24, L"Aus Downloads wählen");
        DrawFit(dc, g_fMed, kHdrSub, 112, 72, W - 24, std::to_wstring(g_pkItems.size()) + (g_pkItems.size() == 1 ? L" Datei" : L" Dateien"));
        DrawFit(dc, g_fSm, kMuted, 30, kH - 98, W - 30, L"Ein Klick auf eine Datei übernimmt ihren Namen in die Schutzliste.");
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
        if (LOWORD(w) == ID_PK_OK) DestroyWindow(h);
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        g_pkOpen = false;
        g_pkListWnd = nullptr;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// Rueckgabe: gewaehlter Dateiname, leer bei Abbruch
static std::wstring ShowPickDialog(HWND owner) {
    g_pkItems.clear();
    g_pkChosen.clear();
    for (const auto& e : DirEntries(KnownFolder(FOLDERID_Downloads))) {
        const DWORD a = GetFileAttributesW(e.path().c_str());
        if (a == INVALID_FILE_ATTRIBUTES || (a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
        g_pkItems.push_back(e.path().filename().wstring());
    }
    std::sort(g_pkItems.begin(), g_pkItems.end(), [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    WNDCLASSW lc{};
    lc.lpfnWndProc = PkListProc;
    lc.hInstance = GetModuleHandleW(nullptr);
    lc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    lc.lpszClassName = L"TidyPkList";
    RegisterClassW(&lc);
    ShowModal(owner, L"DuncansTidyPickDlg", PkDlgProc, L"Aus Downloads wählen", 640, 640, g_pkOpen);
    return g_pkChosen;
}

// ---- Eigene MessageBox im App-Design: gleiche Aufrufe und Rueckgabewerte wie MessageBoxW (OK, OK/Abbrechen, Ja/Nein; Symbol je nach MB_ICON...) ----
constexpr int ID_MB_1 = 270, ID_MB_2 = 271, kMbW = 540, kMbTextW = 412;
struct MsgDlg {
    std::wstring text, title;
    UINT flags = 0;
    int result = IDOK, needH = 0, textH = 0, lh = 0;   // needH: Hoehe des ganzen Textes, textH: davon sichtbar
    HWND edit = nullptr;   // nur bei Texten, die hoeher als der Bildschirm waeren: Textfeld mit Bildlaufleiste
    bool open = false;
};
static MsgDlg* g_mdNew = nullptr;   // Uebergabe an das neue Fenster; danach haelt jedes Fenster seine eigenen Daten (zwei Meldungen koennen gleichzeitig offen sein)

static LRESULT CALLBACK MsgBoxProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_CREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)g_mdNew);
    MsgDlg* const md = (MsgDlg*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!md) return DefWindowProcW(h, m, w, l);
    const UINT type = md->flags & 0xF;
    switch (m) {
    case WM_CREATE: {
        BOOL dark = g_dark;
        DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
        if (md->textH < md->needH) {
            std::wstring t;
            for (wchar_t c : md->text) { if (c == L'\n') t += L'\r'; t += c; }
            md->edit = CreateWindowW(L"EDIT", t.c_str(), WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY, D(100), D(28), D(kMbTextW + 20), D(md->textH), h,
                                     nullptr, nullptr, nullptr);
            SendMessageW(md->edit, WM_SETFONT, (WPARAM)g_fList, TRUE);
            SetWindowTheme(md->edit, ThemeName(), nullptr);
        }
        const int by = md->lh - 70, bw = 130;
        const bool yn = type == MB_YESNO;
        auto btn = [&](int id, const wchar_t* t, int x) {
            HWND c = CreateWindowW(L"BUTTON", t, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, D(x), D(by), D(bw), D(46), h, (HMENU)(INT_PTR)id, nullptr, nullptr);
            SetWindowSubclass(c, ButtonProc, (UINT_PTR)id, 0);
        };
        if (type == MB_OK) {
            btn(ID_MB_1, L"OK", kMbW - 28 - bw);
        } else {
            btn(ID_MB_1, yn ? L"Ja" : L"OK", kMbW - 28 - 2 * bw - 12);
            btn(ID_MB_2, yn ? L"Nein" : L"Abbrechen", kMbW - 28 - bw);
        }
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
        SetLogical(dc);
        const UINT icon = md->flags & 0xF0;
        const wchar_t* glyph = icon == MB_ICONERROR ? L"\xEA39" : icon == MB_ICONWARNING ? L"\xE7BA" : icon == MB_ICONQUESTION ? L"\xE897" : L"\xE946";
        const COLORREF col = icon == MB_ICONERROR ? RGB(239, 68, 68) : icon == MB_ICONWARNING ? RGB(245, 158, 11) : icon == MB_ICONQUESTION ? RGB(168, 85, 247) : RGB(59, 130, 246);
        RECT badge{28, 28, 84, 84};
        FillRound(dc, badge, col, 56);
        SelectObject(dc, g_fIconBig);
        SetTextColor(dc, RGB(255, 255, 255));
        DrawTextW(dc, glyph, -1, &badge, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (!md->edit) {
            RECT tr{100, 28, 100 + kMbTextW, 28 + md->textH};
            SelectObject(dc, g_fNav);
            SetTextColor(dc, kText);
            DrawTextW(dc, md->text.c_str(), -1, &tr, DT_WORDBREAK | DT_NOPREFIX);
        }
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
    case WM_COMMAND: {
        const int id = LOWORD(w);
        if (id == ID_MB_1 || id == ID_MB_2) {
            md->result = id == ID_MB_1 ? (type == MB_YESNO ? IDYES : IDOK) : (type == MB_YESNO ? IDNO : IDCANCEL);
            DestroyWindow(h);
        }
        return 0;
    }
    case WM_CTLCOLORSTATIC: {  // das schreibgeschuetzte Textfeld meldet sich so
        HDC dc = (HDC)w;
        SetTextColor(dc, kText);
        SetBkColor(dc, kBg);
        return (LRESULT)g_bgBrush;
    }
    case WM_MOUSEWHEEL:
        if (md->edit) SendMessageW(md->edit, m, w, l);
        return 0;
    case WM_KEYDOWN:   // Pfeile und Bild auf/ab blaettern im langen Text
        if (md->edit && w >= VK_PRIOR && w <= VK_DOWN)
            SendMessageW(md->edit, EM_SCROLL, w == VK_PRIOR ? SB_PAGEUP : w == VK_NEXT ? SB_PAGEDOWN : w == VK_UP ? SB_LINEUP : SB_LINEDOWN, 0);
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        md->open = false;
        return 0;
    case WM_NCDESTROY:
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

static int AppBox(HWND owner, const wchar_t* text, const wchar_t* title, UINT flags) {
    EnsureUi();
    const UINT type = flags & 0xF;
    MsgDlg md;
    md.text = text;
    md.title = title ? title : kApp;
    md.flags = flags;
    md.result = type == MB_OK ? IDOK : type == MB_YESNO ? IDNO : IDCANCEL;  // Esc oder X
    HDC mdc = CreateCompatibleDC(nullptr);  // Texthoehe vorab messen, mit derselben Skalierung wie beim Zeichnen
    SetLogical(mdc);
    HGDIOBJ of = SelectObject(mdc, g_fNav);
    RECT tr{0, 0, kMbTextW, 0};
    DrawTextW(mdc, text, -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(mdc, of);
    DeleteDC(mdc);
    constexpr int kFrame = 28 + 28 + 46 + 24;   // Raender und Knopfzeile
    RECT fr{};
    AdjustWindowRect(&fr, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE);
    const RECT wa = WorkArea(owner);
    const int maxText = (int)(((wa.bottom - wa.top) - (fr.bottom - fr.top)) / g_ui) - 24 - kFrame;   // mehr passt nicht auf den Bildschirm
    md.needH = std::max(56, (int)tr.bottom + 2);
    md.textH = std::min(md.needH, std::max(120, maxText));
    md.lh = kFrame + md.textH;
    g_mdNew = &md;
    ShowModal(owner, L"DuncansTidyMsgDlg", MsgBoxProc, md.title.c_str(), kMbW, md.lh, md.open);
    return md.result;
}

// ---- Browser-Abfrage: eigenes Fenster im Stil der App statt der Windows-MessageBox ----
constexpr int ID_BP_CLOSE = 260, ID_BP_KEEP = 261, ID_BP_CANCEL = 262, kBpW = 620, kBpH = 380;
struct BrowserPrompt {
    std::wstring names;
    int result = IDCANCEL;  // IDYES = schliessen, IDNO = ohne Schliessen, IDCANCEL = abbrechen
    bool open = false;
};
static BrowserPrompt g_bp;

static LRESULT CALLBACK BrowserPromptProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE: {
        BOOL dark = g_dark;
        DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
        struct B { int id; const wchar_t* text; int x, bw; };
        for (const B& b : {B{ID_BP_CLOSE, L"Browser schließen", 28, 170}, B{ID_BP_KEEP, L"Ohne Schließen fortfahren", 208, 250},
                           B{ID_BP_CANCEL, L"Abbrechen", 468, 124}}) {
            HWND c = CreateWindowW(L"BUTTON", b.text, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, D(b.x), D(kBpH - 74), D(b.bw), D(46), h,
                                   (HMENU)(INT_PTR)b.id, nullptr, nullptr);
            SetWindowSubclass(c, ButtonProc, (UINT_PTR)b.id, 0);
        }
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
        DrawFit(dc, g_fBig, RGB(255, 255, 255), 112, 26, W - 24, L"Browser laufen noch");
        DrawFit(dc, g_fMed, kHdrSub, 112, 72, W - 24, g_bp.names);
        RECT card{28, 140, W - 28, kBpH - 100};
        FillRound(dc, card, kCard, 16);
        RECT tr{card.left + 20, card.top + 16, card.right - 20, card.bottom - 16};
        SelectObject(dc, g_fSm);
        SetTextColor(dc, kText);
        DrawTextW(dc, L"Laufende Browser sperren ihre Cache-Dateien. Jetzt schließen, damit der Cache komplett geleert werden kann?\n\nUngespeicherte Eingaben auf Webseiten können dabei verloren gehen. Ohne Schließen bleiben benutzte Dateien erhalten.", -1, &tr, DT_WORDBREAK | DT_NOPREFIX);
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
    case WM_COMMAND: {
        const int id = LOWORD(w);
        if (id == ID_BP_CLOSE || id == ID_BP_KEEP || id == ID_BP_CANCEL) {
            g_bp.result = id == ID_BP_CLOSE ? IDYES : id == ID_BP_KEEP ? IDNO : IDCANCEL;
            DestroyWindow(h);
        }
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        g_bp.open = false;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static int ShowBrowserPrompt(HWND owner, const std::wstring& names) {
    g_bp.names = names;
    g_bp.result = IDCANCEL;  // Esc oder X = abbrechen
    ShowModal(owner, L"DuncansTidyBrowserDlg", BrowserPromptProc, kApp, kBpW, kBpH, g_bp.open);
    return g_bp.result;
}
