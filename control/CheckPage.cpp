// Duncan's Control - Seite "PC-Check": zeigt, was den PC beim Spielen bremst, und oeffnet die passende Windows-Einstellung.
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "../boost/BoostLogic.h"
#include "Check.h"

namespace {

constexpr COLORREF kBase = RGB(22, 23, 26), kCard = RGB(34, 36, 41), kEdge = RGB(51, 54, 61), kText = RGB(242, 243, 245), kDim = RGB(167, 171, 180),
                   kBlue = RGB(76, 194, 255), kGreen = RGB(108, 203, 143), kWarm = RGB(242, 184, 75), kHot = RGB(242, 140, 75);
constexpr UINT WM_RESULT = WM_APP + 1;
constexpr int H_NONE = -1, H_RUN = 1000, H_COPY = 1001;            // 0 ...: Knopf des Eintrags

struct Result { std::vector<check::Item> items; std::wstring report; };
struct Spot { RECT r; int id; };
struct State {
    HWND hwnd = nullptr;
    UINT dpi = 96;
    HFONT fHead = nullptr, fBold = nullptr, fBody = nullptr, fSmall = nullptr, fIcon = nullptr;
    bool running = false, done = false, copied = false;
    std::wstring version, report;
    void (*openBoost)() = nullptr;
    std::vector<check::Item> items;
    std::vector<Spot> spots;
    int hover = H_NONE, scroll = 0, content = 0, top = 0;
} g;

int S(int v) { return MulDiv(v, static_cast<int>(g.dpi), 96); }

void MakeFonts()
{
    for (HFONT* f : { &g.fHead, &g.fBold, &g.fBody, &g.fSmall, &g.fIcon }) if (*f) DeleteObject(*f);
    auto make = [](int px, int w, const wchar_t* face) { return CreateFontW(-S(px), 0, 0, 0, w, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face); };
    g.fHead = make(18, FW_SEMIBOLD, L"Segoe UI");
    g.fBold = make(15, FW_SEMIBOLD, L"Segoe UI");
    g.fBody = make(15, FW_NORMAL, L"Segoe UI");
    g.fSmall = make(13, FW_NORMAL, L"Segoe UI");
    g.fIcon = make(18, FW_NORMAL, L"Segoe MDL2 Assets");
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

void Text(HDC dc, HFONT f, COLORREF c, RECT r, const std::wstring& t, UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS)
{
    SelectObject(dc, f);
    SetTextColor(dc, c);
    DrawTextW(dc, t.c_str(), -1, &r, flags | DT_NOPREFIX);
}

int Height(HDC dc, const std::wstring& t, int width)
{
    SelectObject(dc, g.fSmall);
    RECT r{ 0, 0, width, 0 };
    DrawTextW(dc, t.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    return r.bottom;
}

void Button(HDC dc, const RECT& r, const std::wstring& t, int id, bool primary, bool enabled = true)
{
    const bool hot = enabled && g.hover == id;
    Box(dc, r, primary && enabled ? (hot ? RGB(112, 208, 255) : kBlue) : (hot ? RGB(55, 58, 66) : RGB(45, 48, 54)), primary && enabled ? kBlue : RGB(61, 65, 73), 8);
    Text(dc, g.fBody, primary && enabled ? RGB(8, 32, 46) : (enabled ? kText : RGB(110, 114, 122)), r, t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (enabled) g.spots.push_back({ r, id });
}

void Paint(HDC dc, const RECT& cr)
{
    HBRUSH base = CreateSolidBrush(kBase);
    FillRect(dc, &cr, base);
    SetBkMode(dc, TRANSPARENT);
    g.spots.clear();
    const int x0 = S(20), x1 = cr.right - S(20);
    g.top = S(116);

    HRGN clip = CreateRectRgn(0, g.top, cr.right, cr.bottom);
    SelectClipRgn(dc, clip);
    int y = g.top - g.scroll;
    int bad = 0, tips = 0;
    for (size_t i = 0; i < g.items.size(); ++i) {
        const check::Item& it = g.items[i];
        bad += it.level == check::Level::Bad;
        tips += it.level == check::Level::Tip;
        const bool quiet = it.level == check::Level::Ok || it.level == check::Level::Info;
        const int right = it.button.empty() ? x1 - S(16) : x1 - S(190);
        const int h = S(quiet ? 30 : 36) + Height(dc, it.text, right - x0 - S(54)) + S(12);
        const RECT r{ x0, y, x1, y + h };
        if (r.top < cr.bottom && r.bottom > g.top) {
            const wchar_t glyph = it.level == check::Level::Bad ? 0xE7BA : it.level == check::Level::Tip ? 0xE82F : it.level == check::Level::Ok ? 0xE73E : 0xE946;
            const COLORREF color = it.level == check::Level::Bad ? kHot : it.level == check::Level::Tip ? kWarm : it.level == check::Level::Ok ? kGreen : kDim;
            Box(dc, r, kCard, it.level == check::Level::Bad ? RGB(122, 78, 50) : kEdge, 12);
            Text(dc, g.fIcon, color, { x0 + S(16), r.top + S(8), x0 + S(46), r.top + S(32) }, std::wstring(1, glyph));
            Text(dc, g.fBold, kText, { x0 + S(54), r.top + S(8), right, r.top + S(30) }, it.title);
            Text(dc, g.fSmall, kDim, { x0 + S(54), r.top + S(32), right, r.bottom }, it.text, DT_LEFT | DT_WORDBREAK);
            if (!it.button.empty()) Button(dc, { x1 - S(174), r.top + (h - S(34)) / 2, x1 - S(14), r.top + (h - S(34)) / 2 + S(34) }, it.button, static_cast<int>(i), false);
        }
        y += h + S(8);
    }
    g.content = y + g.scroll - g.top + S(12);
    SelectClipRgn(dc, nullptr);
    DeleteObject(clip);
    for (auto s = g.spots.begin(); s != g.spots.end();) {                       // unter dem Kopf nicht anklickbar
        s->r.top = std::max<LONG>(s->r.top, g.top);
        s = s->r.bottom <= s->r.top ? g.spots.erase(s) : s + 1;
    }

    const RECT head{ 0, 0, cr.right, g.top };
    FillRect(dc, &head, base);
    DeleteObject(base);
    Box(dc, { x0, S(20), x1, S(104) }, kCard, kEdge, 12);
    std::wstring title = L"PC-Check", sub = L"Prüft, was deinen PC beim Spielen bremst. Dabei wird nichts geändert.";
    if (g.running) sub = L"Wird geprüft, das dauert etwa 3 Sekunden …";
    else if (g.done) {
        title = bad ? (bad == 1 ? L"1 Bremse gefunden" : std::to_wstring(bad) + L" Bremsen gefunden") : L"Keine große Bremse gefunden";
        sub = tips ? std::to_wstring(tips) + (tips == 1 ? L" Tipp dazu. " : L" Tipps dazu. ") : L"";
        sub += L"Der Check selbst ändert nichts.";
    }
    const bool copy = g.done && !g.running;
    const int textEnd = x1 - S(copy ? 366 : 200);
    Text(dc, g.fHead, g.done && !g.running && bad ? kHot : kText, { x0 + S(16), S(34), textEnd, S(62) }, title);
    Text(dc, g.fSmall, kDim, { x0 + S(16), S(64), textEnd, S(88) }, sub);
    if (copy) Button(dc, { x1 - S(350), S(45), x1 - S(186), S(79) }, g.copied ? L"Kopiert" : L"Bericht kopieren", H_COPY, false);
    Button(dc, { x1 - S(176), S(45), x1 - S(16), S(79) }, g.running ? L"Prüft …" : g.done ? L"Erneut prüfen" : L"Prüfen", H_RUN, true, !g.running);

    const int view = cr.bottom - g.top;
    if (g.content > view && view > 0) {
        const int h = std::max(S(30), MulDiv(view, view, g.content)), ty = g.top + MulDiv(view - h, g.scroll, g.content - view);
        Box(dc, { cr.right - S(10), ty, cr.right - S(5), ty + h }, RGB(80, 84, 93), RGB(80, 84, 93), 5);
    }
}

void ClampScroll()
{
    RECT cr;
    GetClientRect(g.hwnd, &cr);
    g.scroll = std::max(0, std::min(g.scroll, g.content - static_cast<int>(cr.bottom) + g.top));
}

void Run()
{
    if (g.running) return;
    g.running = true;
    InvalidateRect(g.hwnd, nullptr, FALSE);
    std::thread([h = g.hwnd, version = g.version] {
        const check::Facts f = check::Read(boostmode::LoadSettings().gameApps);         // angehakte Spiele sind keine Bremse
        auto* v = new Result{ check::Evaluate(f), L"" };
        v->report = check::Report(f, v->items, version);
        if (!PostMessageW(h, WM_RESULT, 0, reinterpret_cast<LPARAM>(v))) delete v;
    }).detach();
}

bool CopyReport()
{
    if (!OpenClipboard(g.hwnd)) return false;
    const size_t bytes = (g.report.size() + 1) * sizeof(wchar_t);
    bool ok = false;
    if (HGLOBAL m = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* p = GlobalLock(m)) {
            memcpy(p, g.report.c_str(), bytes);
            GlobalUnlock(m);
            ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, m);       // danach gehoert der Speicher Windows
        }
        if (!ok) GlobalFree(m);
    }
    CloseClipboard();
    return ok;
}

void Click(int id)
{
    if (id == H_RUN) { Run(); return; }
    if (id == H_COPY) {
        if (CopyReport()) { g.copied = true; SetTimer(g.hwnd, 1, 2000, nullptr); InvalidateRect(g.hwnd, nullptr, FALSE); }
        else MessageBoxW(g.hwnd, L"Die Zwischenablage wird gerade von einem anderen Programm benutzt. Versuch es gleich noch einmal.", L"PC-Check", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (id < 0 || id >= static_cast<int>(g.items.size())) return;
    const std::wstring target = g.items[static_cast<size_t>(id)].target;
    if (target == L"zocken") { g.openBoost(); return; }
    if (target.rfind(L"ms-settings:", 0) == 0) { ShellExecuteW(g.hwnd, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return; }
    wchar_t sys[MAX_PATH] = {};
    GetSystemDirectoryW(sys, MAX_PATH);
    ShellExecuteW(g.hwnd, L"open", (std::wstring(sys) + L"\\control.exe").c_str(), target.c_str(), nullptr, SW_SHOWNORMAL);
}

int HitTest(POINT p)
{
    for (const Spot& s : g.spots) if (PtInRect(&s.r, p)) return s.id;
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
        HBITMAP bmp = CreateCompatibleBitmap(dc, std::max<LONG>(cr.right, 1), std::max<LONG>(cr.bottom, 1));
        HGDIOBJ old = SelectObject(mem, bmp);
        Paint(mem, cr);
        const int before = g.scroll;
        ClampScroll();
        if (g.scroll != before) Paint(mem, cr);
        BitBlt(dc, 0, 0, cr.right, cr.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE: InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_DPICHANGED:
        g.dpi = HIWORD(wp);
        MakeFonts();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_SHOWWINDOW:
        if (wp && !g.done) Run();                       // beim ersten Oeffnen gleich pruefen
        return 0;
    case WM_RESULT: {
        std::unique_ptr<Result> v(reinterpret_cast<Result*>(lp));
        g.items = std::move(v->items);
        g.report = std::move(v->report);
        g.copied = false;
        g.running = false;
        g.done = true;
        g.scroll = 0;
        g.hover = H_NONE;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_TIMER: KillTimer(hwnd, 1); g.copied = false; InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_MOUSEMOVE: {
        const int h = HitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
        if (h != g.hover) { g.hover = h; InvalidateRect(hwnd, nullptr, FALSE); }
        TRACKMOUSEEVENT tm{ sizeof tm, TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tm);
        return 0;
    }
    case WM_MOUSELEAVE: g.hover = H_NONE; InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, g.hover == H_NONE ? IDC_ARROW : IDC_HAND)); return TRUE; }
        break;
    case WM_LBUTTONUP: SetFocus(hwnd); Click(HitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) })); return 0;
    case WM_MOUSEWHEEL:
        g.scroll -= MulDiv(GET_WHEEL_DELTA_WPARAM(wp), S(100), WHEEL_DELTA);
        ClampScroll();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_KEYDOWN: {
        const int step = wp == VK_DOWN ? 100 : wp == VK_UP ? -100 : wp == VK_NEXT ? 500 : wp == VK_PRIOR ? -500 : wp == VK_END ? 100000 : wp == VK_HOME ? -100000 : 0;
        if (step) { g.scroll += S(step); ClampScroll(); InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

namespace checkpage {

HWND Create(HINSTANCE inst, HWND parent, void (*openBoost)(), const wchar_t* version)
{
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"DuncansCheckPage";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);
    g.openBoost = openBoost;
    g.version = version;
    g.dpi = GetDpiForWindow(parent);
    MakeFonts();
    g.hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 100, 100, parent, nullptr, inst, nullptr);
    return g.hwnd;
}

}  // namespace checkpage
