// Duncan's Control - Zocken (Boost), Privatsphaere (Privacy Shield) und Dienste in einem Fenster: Seitenleiste, Uebersicht und die Seiten.
// Das Programm startet ohne Administratorrechte. Nur zum Aendern von Privatsphaere und Diensten startet es sich auf Wunsch als Administrator neu.
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <objbase.h>
#include <dwmapi.h>

#include <string>

#include "Pages.h"
#include "Services.h"
#include "Check.h"
#include "../privacy/PrivacyRules.h"
#include "../src/Icons.h"
#include "../src/SuiteSafety.h"
#include "../common/DarkMenus.h"

#ifndef APP_VERSION
#define APP_VERSION L"0.4.0"
#endif

namespace {

constexpr COLORREF kBase = RGB(22, 23, 26), kSide = RGB(29, 31, 35), kCard = RGB(34, 36, 41), kEdge = RGB(51, 54, 61), kSel = RGB(43, 46, 52),
                   kText = RGB(242, 243, 245), kDim = RGB(167, 171, 180), kBlue = RGB(76, 194, 255), kBlueBg = RGB(23, 51, 74),
                   kGreen = RGB(108, 203, 143), kGreenBg = RGB(23, 58, 43), kCalm = RGB(95, 211, 179), kWarm = RGB(242, 184, 75), kHot = RGB(242, 140, 75);

enum Page { P_HOME, P_BOOST, P_PRIVACY, P_SERVICES, P_CHECK, P_COUNT };
enum Hit { H_NONE = -1, H_NAV0, H_BOOST = P_COUNT, H_APPLY, H_DETAILS, H_COUNT };   // 0 ... P_COUNT - 1: Seitenleiste

struct App {
    HWND hwnd = nullptr, boost = nullptr, privacy = nullptr, services = nullptr, check = nullptr;
    UINT dpi = 96;
    HFONT fBig = nullptr, fHead = nullptr, fBody = nullptr, fSmall = nullptr, fIcon = nullptr, fIconSmall = nullptr;
    Page page = P_HOME;
    bool elevated = false;
    int hover = H_NONE;
    int protectedCount = 0, total = 0, pauseCount = 0;
    RECT hit[H_COUNT]{};
} g;

int S(int v) { return MulDiv(v, static_cast<int>(g.dpi), 96); }

void MakeFonts()
{
    for (HFONT* f : { &g.fBig, &g.fHead, &g.fBody, &g.fSmall, &g.fIcon, &g.fIconSmall })
        if (*f) { DeleteObject(*f); *f = nullptr; }
    auto make = [](int px, int weight, const wchar_t* face) {
        return CreateFontW(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
    };
    g.fBig = make(26, FW_SEMIBOLD, L"Segoe UI");
    g.fHead = make(18, FW_SEMIBOLD, L"Segoe UI");
    g.fBody = make(15, FW_NORMAL, L"Segoe UI");
    g.fSmall = make(13, FW_NORMAL, L"Segoe UI");
    g.fIcon = make(22, FW_NORMAL, L"Segoe MDL2 Assets");
    g.fIconSmall = make(15, FW_NORMAL, L"Segoe MDL2 Assets");
}

void ReadPrivacy()
{
    g.protectedCount = g.total = 0;
    g.pauseCount = static_cast<int>(services::PauseList().size());
    for (const privacy::Setting& s : privacy::AllSettings()) {
        if (s.manualOnly) continue;                 // nur die empfohlenen zaehlen
        ++g.total;
        if (privacy::IsApplied(s)) ++g.protectedCount;
    }
}

void Box(HDC dc, const RECT& r, COLORREF fill, COLORREF edge, int radius)
{
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, 1, edge);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, S(radius), S(radius));
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}

void Text(HDC dc, HFONT f, COLORREF c, RECT r, const std::wstring& t, UINT flags = DT_LEFT | DT_VCENTER)
{
    SelectObject(dc, f);
    SetTextColor(dc, c);
    DrawTextW(dc, t.c_str(), -1, &r, flags | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

void Button(HDC dc, int id, const RECT& r, const wchar_t* t, bool primary)
{
    g.hit[id] = r;
    const bool hot = g.hover == id;
    Box(dc, r, primary ? (hot ? RGB(112, 208, 255) : kBlue) : (hot ? RGB(55, 58, 66) : RGB(45, 48, 54)), primary ? kBlue : RGB(61, 65, 73), 8);
    Text(dc, g.fBody, primary ? RGB(8, 32, 46) : kText, r, t, DT_CENTER | DT_VCENTER);
}

void Badge(HDC dc, int x, int y, wchar_t glyph, COLORREF fg, COLORREF bg)
{
    const RECT r{ x, y, x + S(40), y + S(40) };
    Box(dc, r, bg, bg, 10);
    Text(dc, g.fIcon, fg, r, std::wstring(1, glyph), DT_CENTER | DT_VCENTER);
}

COLORREF LevelColor(int level) { return level >= 2 ? kHot : (level == 1 ? kWarm : kCalm); }

void Paint(HDC dc, const RECT& cr)
{
    HBRUSH base = CreateSolidBrush(kBase);
    FillRect(dc, &cr, base);
    DeleteObject(base);
    SetBkMode(dc, TRANSPARENT);
    for (RECT& r : g.hit) r = RECT{};

    const RECT side{ 0, 0, S(190), cr.bottom };
    HBRUSH sb = CreateSolidBrush(kSide);
    FillRect(dc, &side, sb);
    DeleteObject(sb);
    const RECT line{ side.right - 1, 0, side.right, cr.bottom };
    HBRUSH eb = CreateSolidBrush(kEdge);
    FillRect(dc, &line, eb);
    DeleteObject(eb);
    Text(dc, g.fHead, kText, { S(20), S(16), side.right, S(48) }, L"Duncan's Control");
    static const struct { const wchar_t* name; wchar_t glyph; } nav[P_COUNT] = { { L"Übersicht", 0xE80F }, { L"Zocken", 0xE7FC }, { L"Privatsphäre", 0xEA18 }, { L"Dienste", 0xE9F5 }, { L"PC-Check", 0xE9D9 } };
    for (int i = 0; i < P_COUNT; ++i) {
        const RECT r{ S(8), S(64) + i * S(42), side.right - S(9), S(64) + i * S(42) + S(38) };
        g.hit[i] = r;
        const bool on = g.page == i;
        if (on || g.hover == i) Box(dc, r, kSel, kSel, 8);
        if (on) {
            const RECT bar{ r.left, r.top + S(10), r.left + S(3), r.bottom - S(10) };
            Box(dc, bar, kBlue, kBlue, 3);
        }
        Text(dc, g.fIconSmall, on ? kBlue : kDim, { r.left + S(14), r.top, r.left + S(34), r.bottom }, std::wstring(1, nav[i].glyph));
        Text(dc, g.fBody, on ? kText : kDim, { r.left + S(42), r.top, r.right, r.bottom }, nav[i].name);
    }

    const int x0 = side.right + S(20), x1 = cr.right - S(20);
    if (g.page == P_PRIVACY && !g.privacy) {
        const RECT card{ x0, S(20), x1, S(190) };
        Box(dc, card, kCard, kEdge, 12);
        Badge(dc, x0 + S(16), S(36), 0xEA18, kGreen, kGreenBg);
        Text(dc, g.fHead, kText, { x0 + S(70), S(36), x1 - S(12), S(76) }, L"Zum Ändern braucht es Administratorrechte");
        Text(dc, g.fSmall, kDim, { x0 + S(16), S(90), x1 - S(12), S(112) }, L"Windows fragt einmal nach, dann öffnet sich dieses Fenster hier wieder.");
        Button(dc, H_APPLY, { x0 + S(16), S(130), x0 + S(276), S(166) }, L"Als Administrator öffnen", true);
        return;
    }
    if (g.page != P_HOME) return;

    const boostpage::Info b = boostpage::Get();
    const RECT hero{ x0, S(20), x1, S(104) };
    Box(dc, hero, kCard, kEdge, 12);
    Badge(dc, x0 + S(16), S(42), 0xE7FC, kBlue, kBlueBg);
    Text(dc, g.fHead, kText, { x0 + S(70), S(38), x1 - S(150), S(64) }, b.busy ? L"Zock-Modus wird umgestellt …" : (b.active ? L"Zock-Modus läuft" : L"Zock-Modus ist aus"));
    std::wstring plan = b.closeCount ? std::to_wstring(b.closeCount) + (b.closeCount == 1 ? L" Programm wird beim Start beendet" : L" Programme werden beim Start beendet")
                                     : std::wstring(L"Programme zum Beenden wählst du unter Zocken");
    if (g.pauseCount) plan += L", " + std::to_wstring(g.pauseCount) + (g.pauseCount == 1 ? L" Dienst wird angehalten" : L" Dienste werden angehalten");
    Text(dc, g.fSmall, kDim, { x0 + S(70), S(64), x1 - S(150), S(86) }, plan);
    Button(dc, H_BOOST, { x1 - S(140), S(44), x1 - S(16), S(80) }, b.active ? L"Beenden" : L"Starten", !b.active);

    const boostmode::Live& l = b.live;
    auto pct = [](int v) { return v < 0 ? std::wstring(L"–") : std::to_wstring(v) + L" %"; };
    struct Tile { const wchar_t* name; wchar_t glyph; std::wstring value; COLORREF color; };
    const Tile tiles[4] = {
        { L"CPU", 0xE950, pct(l.cpu), LevelColor(l.cpu < 0 ? 0 : boostmode::LoadLevel(l.cpu)) },
        { L"RAM", 0xE964, pct(l.ram), LevelColor(l.ram < 0 ? 0 : boostmode::LoadLevel(l.ram)) },
        { L"GPU", 0xE7F4, pct(l.gpu), LevelColor(l.gpu < 0 ? 0 : boostmode::LoadLevel(l.gpu)) },
        { L"GPU-Temp.", 0xE9CA, l.gpuTemp < 0 ? std::wstring(L"–") : std::to_wstring(l.gpuTemp) + L" °C", LevelColor(l.gpuTemp < 0 ? 0 : boostmode::TempLevel(l.gpuTemp)) },
    };
    const int gap = S(12), w = (x1 - x0 - 3 * gap) / 4;
    for (int i = 0; i < 4; ++i) {
        const RECT r{ x0 + i * (w + gap), S(116), x0 + i * (w + gap) + w, S(196) };
        Box(dc, r, kCard, kEdge, 12);
        Text(dc, g.fIconSmall, tiles[i].color, { r.left + S(12), r.top + S(10), r.left + S(32), r.top + S(32) }, std::wstring(1, tiles[i].glyph));
        Text(dc, g.fSmall, kDim, { r.left + S(36), r.top + S(10), r.right - S(4), r.top + S(32) }, tiles[i].name);
        Text(dc, g.fBig, tiles[i].color == kCalm ? kText : tiles[i].color, { r.left + S(12), r.top + S(36), r.right - S(4), r.bottom - S(8) }, tiles[i].value);
    }

    const RECT priv{ x0, S(208), x1, S(352) };
    Box(dc, priv, kCard, kEdge, 12);
    Badge(dc, x0 + S(16), S(224), 0xEA18, kGreen, kGreenBg);
    Text(dc, g.fHead, kText, { x0 + S(70), S(222), x1 - S(12), S(248) }, L"Privatsphäre");
    Text(dc, g.fSmall, kDim, { x0 + S(70), S(246), x1 - S(12), S(266) }, std::to_wstring(g.protectedCount) + L" von " + std::to_wstring(g.total) + L" empfohlenen Einstellungen geschützt");
    const RECT track{ x0 + S(16), S(280), x1 - S(16), S(286) };
    Box(dc, track, RGB(52, 55, 62), RGB(52, 55, 62), 6);
    if (g.total && g.protectedCount) {
        RECT fill = track;
        fill.right = fill.left + MulDiv(track.right - track.left, g.protectedCount, g.total);
        Box(dc, fill, kGreen, kGreen, 6);
    }
    Button(dc, H_APPLY, { x0 + S(16), S(302), x0 + S(216), S(336) }, L"Empfohlene anwenden", false);
    Button(dc, H_DETAILS, { x0 + S(228), S(302), x0 + S(388), S(336) }, L"Details ansehen", false);
}

RECT PageRect()
{
    RECT cr;
    GetClientRect(g.hwnd, &cr);
    return { S(190), 0, cr.right, cr.bottom };
}

void Layout()
{
    const RECT r = PageRect();
    for (HWND h : { g.boost, g.privacy, g.services, g.check })
        if (h) MoveWindow(h, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
}

void RestartElevated(const wchar_t* args);

HWND PageWindow(Page p) { return p == P_BOOST ? g.boost : p == P_PRIVACY ? g.privacy : p == P_SERVICES ? g.services : p == P_CHECK ? g.check : nullptr; }

void Show(Page p)
{
    g.page = p;
    if (p == P_PRIVACY && !g.privacy && g.elevated) g.privacy = privacypage::Create(GetModuleHandleW(nullptr), g.hwnd);
    if (p == P_SERVICES && !g.services) g.services = servicespage::Create(GetModuleHandleW(nullptr), g.hwnd, g.elevated, [] { RestartElevated(L"--services --wait"); });
    if (p == P_CHECK && !g.check) g.check = checkpage::Create(GetModuleHandleW(nullptr), g.hwnd, [] { Show(P_BOOST); }, APP_VERSION);
    Layout();
    for (Page q : { P_BOOST, P_PRIVACY, P_SERVICES, P_CHECK })
        if (HWND h = PageWindow(q)) ShowWindow(h, q == p ? SW_SHOW : SW_HIDE);
    if (p == P_HOME) ReadPrivacy();
    SetFocus(PageWindow(p) ? PageWindow(p) : g.hwnd);
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void RestartElevated(const wchar_t* args)
{
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    // --wait: die neue Instanz wartet, bis diese beendet ist
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(g.hwnd, L"runas", exe, args, nullptr, SW_SHOWNORMAL)) > 32)
        DestroyWindow(g.hwnd);
}

void Click(int id)
{
    if (id >= H_NAV0 && id < P_COUNT) Show(static_cast<Page>(id));
    else if (id == H_BOOST) { Show(P_BOOST); boostpage::Toggle(); }
    else if (id == H_DETAILS) Show(P_PRIVACY);
    else if (id == H_APPLY) {
        if (!g.elevated) RestartElevated(L"--privacy --wait");
        else { Show(P_PRIVACY); privacypage::ApplyRecommended(); }
    }
}

int HitTest(POINT p)
{
    for (int i = 0; i < H_COUNT; ++i)
        if (PtInRect(&g.hit[i], p)) return i;
    return H_NONE;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT cr;
        GetClientRect(hwnd, &cr);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, cr.right, cr.bottom);
        HGDIOBJ old = SelectObject(mem, bmp);
        Paint(mem, cr);
        BitBlt(dc, 0, 0, cr.right, cr.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE:
        if (g.hwnd) { Layout(); InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        mmi->ptMinTrackSize.x = S(990);
        mmi->ptMinTrackSize.y = S(560);
        return 0;
    }
    case WM_DPICHANGED: {
        g.dpi = HIWORD(wp);
        MakeFonts();
        const RECT* r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        for (HWND h : { g.boost, g.privacy, g.services, g.check })
            if (h) { RECT page = PageRect(); SendMessageW(h, WM_DPICHANGED, wp, reinterpret_cast<LPARAM>(&page)); }
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE && g.hwnd) { boostpage::Activated(); servicespage::Refresh(); ReadPrivacy(); InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_MOUSEMOVE: {
        const int h = HitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
        if (h != g.hover) { g.hover = h; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && reinterpret_cast<HWND>(wp) == hwnd) { SetCursor(LoadCursorW(nullptr, g.hover == H_NONE ? IDC_ARROW : IDC_HAND)); return TRUE; }
        break;
    case WM_LBUTTONUP: Click(HitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) })); return 0;
    case WM_MOUSEWHEEL: {                             // Mausrad an die sichtbare Seite weitergeben
        if (const HWND page = PageWindow(g.page)) SendMessageW(page, msg, wp, lp);
        return 0;
    }
    case WM_TIMER:
        if (g.page == P_HOME) InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_ENDSESSION:
        if (g.boost) SendMessageW(g.boost, msg, wp, lp);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool HasArg(const wchar_t* name)
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool found = false;
    for (int i = 1; argv && i < argc; ++i)
        found = found || std::wstring(argv[i]) == name;
    if (argv) LocalFree(argv);
    return found;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int show)
{
    int code = 0;
    if (privacypage::HandleReapply(code) || services::HandleCommandLine(code)) return code;
    darkmenus::Enable();
    // Dieselben Sperren wie die Einzelprogramme: nie zweimal derselbe Zock-Modus gleichzeitig
    const bool wait = HasArg(L"--wait");
    for (const wchar_t* name : { L"DuncansControl.Single", L"DuncansBoost.Single" }) {
        for (int tries = 0;; ++tries) {
            HANDLE m = CreateMutexW(nullptr, TRUE, name);
            if (!m || GetLastError() != ERROR_ALREADY_EXISTS) break;
            CloseHandle(m);
            if (wait && tries < 150) { Sleep(100); continue; }
            if (HWND other = FindWindowW(L"DuncansControl", nullptr)) { ShowWindow(other, SW_RESTORE); SetForegroundWindow(other); }
            else MessageBoxW(nullptr, L"Duncan's Boost läuft noch. Bitte erst schließen, dann Duncan's Control starten.", L"Duncan's Control", MB_ICONINFORMATION);
            return 0;
        }
    }
    IconsInit();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"DuncansControl";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = wc.hIconSm = LoadIconW(inst, MAKEINTRESOURCEW(1));
    RegisterClassExW(&wc);
    g.dpi = GetDpiForSystem();
    g.elevated = suite_safety::IsElevated();
    g.hwnd = CreateWindowExW(0, wc.lpszClassName, L"Duncan's Control", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, S(1040), S(760), nullptr, nullptr, inst, nullptr);
    if (!g.hwnd) return 1;
    g.dpi = GetDpiForWindow(g.hwnd);
    MakeFonts();
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(g.hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    ReadPrivacy();
    if (g.elevated) services::RefreshCopy();
    g.boost = boostpage::Create(inst, g.hwnd);        // laeuft immer mit (Automatik, Tastenkuerzel, Overlay), auch wenn eine andere Seite offen ist
    SetTimer(g.hwnd, 1, 1000, nullptr);
    Show(HasArg(L"--privacy") ? P_PRIVACY : HasArg(L"--services") ? P_SERVICES : P_HOME);
    ShowWindow(g.hwnd, show);
    UpdateWindow(g.hwnd);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    IconsShutdown();
    CoUninitialize();
    return static_cast<int>(m.wParam);
}
