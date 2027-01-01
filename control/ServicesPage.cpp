// Duncan's Control - Seite "Dienste": Dienste anderer Programme mit RAM, Erklaerung und den Schaltern "Beim Zocken anhalten" und "Nur bei Bedarf".
#include <windows.h>
#include <windowsx.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "Services.h"

namespace {

constexpr COLORREF kBase = RGB(22, 23, 26), kCard = RGB(34, 36, 41), kEdge = RGB(51, 54, 61), kText = RGB(242, 243, 245), kDim = RGB(167, 171, 180),
                   kBlue = RGB(76, 194, 255), kGreen = RGB(108, 203, 143), kWarm = RGB(242, 184, 75), kHot = RGB(242, 140, 75);
constexpr UINT WM_LIST = WM_APP + 1, WM_DONE = WM_APP + 2;
constexpr UINT_PTR kTimer = 1;

enum Action { A_NONE, A_PAUSE, A_DEMAND, A_RUN, A_ADMIN, A_RESET };
struct Target {
    Action a = A_NONE;
    std::wstring name;
    bool operator==(const Target& o) const { return a == o.a && name == o.name; }
};
struct Spot { RECT r; Target t; };
struct Done { bool ok; std::wstring text; };

struct State {
    HWND hwnd = nullptr;
    UINT dpi = 96;
    HFONT fHead = nullptr, fBody = nullptr, fSmall = nullptr;
    bool elevated = false, loading = false, loaded = false, busy = false;
    void (*elevate)() = nullptr;
    std::vector<services::Info> list;
    std::vector<Spot> spots;
    Target hover, confirm;              // confirm: zweiter Klick noetig ("Wirklich?")
    std::wstring status;
    COLORREF statusColor = kDim;
    int scroll = 0, content = 0, top = 0;
} g;

int S(int v) { return MulDiv(v, static_cast<int>(g.dpi), 96); }

void MakeFonts()
{
    for (HFONT* f : { &g.fHead, &g.fBody, &g.fSmall }) if (*f) DeleteObject(*f);
    auto make = [](int px, int w) { return CreateFontW(-S(px), 0, 0, 0, w, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI"); };
    g.fHead = make(18, FW_SEMIBOLD);
    g.fBody = make(15, FW_NORMAL);
    g.fSmall = make(13, FW_NORMAL);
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

void Text(HDC dc, HFONT f, COLORREF c, RECT r, const std::wstring& t, UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE)
{
    SelectObject(dc, f);
    SetTextColor(dc, c);
    DrawTextW(dc, t.c_str(), -1, &r, flags | DT_NOPREFIX | DT_END_ELLIPSIS);
}

int Width(HDC dc, HFONT f, const std::wstring& t)
{
    SelectObject(dc, f);
    SIZE s{};
    GetTextExtentPoint32W(dc, t.c_str(), static_cast<int>(t.size()), &s);
    return s.cx;
}

std::wstring Ram(unsigned long long b)
{
    const unsigned long long mb = (b + (1u << 19)) >> 20;
    return mb ? std::to_wstring(mb) + L" MB" : L"unter 1 MB";
}

void Button(HDC dc, const RECT& r, const std::wstring& t, const Target& target, bool primary, bool enabled = true)
{
    const bool hot = enabled && g.hover == target;
    Box(dc, r, primary ? (hot ? RGB(112, 208, 255) : kBlue) : (hot ? RGB(55, 58, 66) : RGB(45, 48, 54)), primary ? kBlue : RGB(61, 65, 73), 8);
    Text(dc, g.fBody, primary ? RGB(8, 32, 46) : (enabled ? kText : RGB(110, 114, 122)), r, t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (enabled) g.spots.push_back({ r, target });
}

void Toggle(HDC dc, int x, int y, int w, const wchar_t* label, bool on, const Target& target, bool enabled)
{
    Text(dc, g.fSmall, kDim, { x, y, x + w, y + S(20) }, label);
    const RECT r{ x, y + S(24), x + S(42), y + S(46) };
    const bool hot = enabled && g.hover == target;
    const COLORREF fill = on ? (enabled ? kBlue : RGB(48, 96, 122)) : (hot ? RGB(70, 74, 83) : RGB(55, 58, 66));
    Box(dc, r, fill, on ? fill : RGB(88, 92, 102), 22);
    const int d = S(14), kx = on ? r.right - d - S(4) : r.left + S(4);
    const COLORREF knob = on ? RGB(8, 32, 46) : (enabled ? kText : kDim);
    Box(dc, { kx, r.top + S(4), kx + d, r.top + S(4) + d }, knob, knob, 14);
    if (enabled) g.spots.push_back({ { x, y, x + w, y + S(50) }, target });
}

void Row(HDC dc, const services::Info& s, const RECT& r)
{
    const bool running = s.state == SERVICE_RUNNING, can = g.elevated && !g.busy;
    Box(dc, r, kCard, kEdge, 12);
    const int bw = S(104), tw = S(142);
    const int xRun = r.right - S(14) - bw, xDemand = xRun - S(6) - S(112), xPause = xDemand - tw;
    const int x = r.left + S(14), right = xPause - S(16);
    const std::wstring ram = running ? Ram(s.ram) : (s.paused ? L"angehalten" : L"aus");
    const int w = Width(dc, g.fBody, ram);
    Text(dc, g.fBody, kText, { x, r.top + S(8), right - w - S(12), r.top + S(32) }, s.title);
    Text(dc, g.fBody, running ? (s.ram >= (200ull << 20) ? kWarm : kText) : (s.paused ? kBlue : kDim), { right - w, r.top + S(8), right + S(2), r.top + S(32) }, ram);
    Text(dc, g.fSmall, kDim, { x, r.top + S(34), right, r.bottom - S(8) }, s.about, DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL);
    Toggle(dc, xPause, r.top + S(16), tw, L"Beim Zocken anhalten", s.pause, { A_PAUSE, s.name }, can);
    if (s.demandAllowed) {
        const bool byItself = s.start != SERVICE_AUTO_START && !s.demandByUs;          // startet schon von Haus aus nur bei Bedarf
        Toggle(dc, xDemand, r.top + S(16), S(112), L"Nur bei Bedarf", s.start != SERVICE_AUTO_START, { A_DEMAND, s.name }, can && !byItself);
    }
    const Target run{ A_RUN, s.name };
    const bool settled = running || s.state == SERVICE_STOPPED;
    Button(dc, { xRun, r.top + S(29), xRun + bw, r.top + S(63) }, g.confirm == run ? L"Wirklich?" : (running ? L"Beenden" : L"Starten"), run, false, can && settled && (running || s.start != SERVICE_DISABLED));
}

void Paint(HDC dc, const RECT& cr)
{
    HBRUSH base = CreateSolidBrush(kBase);
    FillRect(dc, &cr, base);
    SetBkMode(dc, TRANSPARENT);
    g.spots.clear();
    const int x0 = S(20), x1 = cr.right - S(20);

    // Kopf (bleibt stehen)
    size_t open = 0, chosen = 0;
    unsigned long long all = 0, sel = 0;
    bool changed = false;
    for (const auto& s : g.list) {
        if (!s.lockReason.empty()) continue;
        if (s.state == SERVICE_RUNNING) { ++open; all += s.ram; }
        if (s.pause) { ++chosen; sel += s.ram; }
        changed = changed || s.pause || s.paused || s.demandByUs;
    }
    g.top = S(128);

    // Liste (gescrollt); zuerst gezeichnet, der Kopf liegt darueber
    HRGN clip = CreateRectRgn(0, g.top, cr.right, cr.bottom);
    SelectClipRgn(dc, clip);
    int y = g.top - g.scroll;
    const int rowH = S(92);
    bool lockedHead = false;
    for (const auto& s : g.list) {
        if (!s.lockReason.empty()) {
            if (!lockedHead) {
                lockedHead = true;
                Text(dc, g.fHead, kText, { x0, y + S(8), x1, y + S(36) }, L"Bleiben immer an");
                Text(dc, g.fSmall, kDim, { x0, y + S(34), x1, y + S(54) }, L"Fest gesperrt, damit Spiele, Ton, Schutz und Treiber weiter funktionieren.");
                y += S(62);
            }
            if (y < cr.bottom && y + S(28) > g.top) {
                Text(dc, g.fSmall, kDim, { x0 + S(14), y, x1 - S(290), y + S(28) }, s.title);
                Text(dc, g.fSmall, kDim, { x1 - S(280), y, x1 - S(100), y + S(28) }, s.lockReason);
                Text(dc, g.fSmall, kDim, { x1 - S(100), y, x1 - S(14), y + S(28) }, s.state == SERVICE_RUNNING ? Ram(s.ram) : L"aus", DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            }
            y += S(28);
            continue;
        }
        if (y < cr.bottom && y + rowH > g.top) Row(dc, s, { x0, y, x1, y + rowH });
        y += rowH + S(8);
    }
    if (g.loaded && g.list.empty()) Text(dc, g.fBody, kDim, { x0, y, x1, y + S(30) }, L"Auf diesem PC laufen keine Dienste anderer Programme.");
    if (!g.loaded) Text(dc, g.fBody, kDim, { x0, y, x1, y + S(30) }, L"Dienste werden gelesen …");
    g.content = y + g.scroll - g.top + S(16);
    SelectClipRgn(dc, nullptr);
    DeleteObject(clip);
    for (auto it = g.spots.begin(); it != g.spots.end();) {                     // unter dem Kopf nicht anklickbar
        it->r.top = std::max<LONG>(it->r.top, g.top);
        it = it->r.bottom <= it->r.top ? g.spots.erase(it) : it + 1;
    }

    const RECT head{ 0, 0, cr.right, g.top };
    FillRect(dc, &head, base);
    DeleteObject(base);
    const RECT card{ x0, S(20), x1, S(116) };
    Box(dc, card, kCard, kEdge, 12);
    Text(dc, g.fHead, kText, { x0 + S(16), S(28), x1 - S(250), S(54) }, L"Dienste anderer Programme");
    Text(dc, g.fSmall, kDim, { x0 + S(16), S(54), x1 - S(250), S(74) },
         !g.loaded ? L"" : std::to_wstring(open) + L" laufen und belegen " + Ram(all) + L". " +
         (chosen ? std::to_wstring(chosen) + L" ausgewählt (" + Ram(sel) + L")." : std::wstring(L"Zum Anhalten ist nichts ausgewählt.")));
    Text(dc, g.fSmall, g.status.empty() ? kDim : g.statusColor, { x0 + S(16), S(74), x1 - S(250), S(114) },
         !g.status.empty() ? g.status : (g.elevated ? L"Der Zock-Modus hält ausgewählte Dienste an und startet sie danach wieder." : L"Zum Ändern braucht es einmal Administratorrechte."),
         DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL);
    const RECT btn{ x1 - S(236), S(51), x1 - S(16), S(85) };
    if (!g.elevated) Button(dc, btn, L"Als Administrator öffnen", { A_ADMIN, L"" }, true);
    else Button(dc, btn, g.confirm == Target{ A_RESET, L"" } ? L"Wirklich?" : L"Alles zurücksetzen", { A_RESET, L"" }, false, changed && !g.busy);

    const int view = cr.bottom - g.top;
    if (g.content > view && view > 0) {                                         // schmale Bildlaufanzeige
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

void Load()
{
    if (g.loading) return;
    g.loading = true;
    std::thread([h = g.hwnd] {
        auto* v = new std::vector<services::Info>(services::List());
        if (!PostMessageW(h, WM_LIST, 0, reinterpret_cast<LPARAM>(v))) delete v;
    }).detach();
}

void Run(const std::wstring& progress, std::function<bool(std::wstring&)> job)
{
    g.busy = true;
    g.status = progress;
    g.statusColor = kBlue;
    InvalidateRect(g.hwnd, nullptr, FALSE);
    std::thread([h = g.hwnd, job = std::move(job)] {
        auto* d = new Done{};
        d->ok = job(d->text);
        if (!PostMessageW(h, WM_DONE, 0, reinterpret_cast<LPARAM>(d))) delete d;
    }).detach();
}

void Click(const Target& t)
{
    const Target asked = g.confirm;
    g.confirm = {};
    InvalidateRect(g.hwnd, nullptr, FALSE);
    if (t.a == A_NONE) return;
    if (t.a == A_ADMIN) { g.elevate(); return; }
    if (g.busy) return;
    if (t.a == A_RESET) {
        if (!(asked == t)) { g.confirm = t; return; }
        Run(L"Alles wird zurückgesetzt …", [](std::wstring& e) { const bool ok = services::ResetAll(e); if (ok) e = L"Alles steht wieder wie vorher."; return ok; });
        return;
    }
    const auto it = std::find_if(g.list.begin(), g.list.end(), [&](const services::Info& s) { return s.name == t.name; });
    if (it == g.list.end()) return;
    const std::wstring name = it->name, title = it->title;
    if (t.a == A_PAUSE) {
        const bool on = !it->pause;
        Run(L"Wird gespeichert …", [=](std::wstring& e) {
            const bool ok = services::SetPause(name, on, e);
            if (ok) e = on ? L"„" + title + L"“ wird beim Zocken angehalten." : L"„" + title + L"“ läuft beim Zocken weiter.";
            return ok;
        });
    } else if (t.a == A_DEMAND) {
        const bool on = it->start == SERVICE_AUTO_START;
        Run(L"Wird umgestellt …", [=](std::wstring& e) {
            const bool ok = services::SetDemand(name, on, e);
            if (ok) e = on ? L"„" + title + L"“ startet nicht mehr mit Windows. Jetzt läuft er noch, bis du ihn beendest." : L"„" + title + L"“ startet wieder mit Windows.";
            return ok;
        });
    } else if (t.a == A_RUN) {
        const bool stop = it->state == SERVICE_RUNNING;
        if (stop && !(asked == t)) {
            g.confirm = t;
            g.status = L"Programme, die „" + title + L"“ gerade nutzen, verlieren die Verbindung. Zum Beenden noch einmal klicken.";
            g.statusColor = kWarm;
            return;
        }
        Run(stop ? L"Dienst wird beendet …" : L"Dienst wird gestartet …", [=](std::wstring& e) {
            const bool ok = stop ? services::StopNow(name, e) : services::StartNow(name, e);
            if (ok) e = L"„" + title + (stop ? L"“ ist beendet." : L"“ läuft.");
            return ok;
        });
    }
}

Target HitTest(POINT p)
{
    for (const Spot& s : g.spots) if (PtInRect(&s.r, p)) return s.t;
    return {};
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
        ClampScroll();                                  // Liste kuerzer geworden oder Fenster groesser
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
        if (wp) { Load(); SetTimer(hwnd, kTimer, 3000, nullptr); }
        else { KillTimer(hwnd, kTimer); g.confirm = {}; }
        return 0;
    case WM_TIMER:
        if (!g.busy && !IsIconic(GetAncestor(hwnd, GA_ROOT))) Load();
        return 0;
    case WM_LIST: {
        std::unique_ptr<std::vector<services::Info>> v(reinterpret_cast<std::vector<services::Info>*>(lp));
        g.loading = false;
        g.loaded = true;
        // Reihenfolge beibehalten, damit die Zeilen nicht unter der Maus wegspringen; neue Dienste kommen ans Ende ihres Blocks
        std::stable_sort(v->begin(), v->end(), [](const services::Info& a, const services::Info& b) {
            auto pos = [](const services::Info& s) {
                return std::find_if(g.list.begin(), g.list.end(), [&](const services::Info& x) { return x.name == s.name; }) - g.list.begin();
            };
            if (a.lockReason.empty() != b.lockReason.empty()) return a.lockReason.empty();
            return pos(a) < pos(b);
        });
        g.list = std::move(*v);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_DONE: {
        std::unique_ptr<Done> d(reinterpret_cast<Done*>(lp));
        g.busy = false;
        g.status = d->text;
        g.statusColor = d->ok ? kGreen : kHot;
        Load();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE: {
        const Target t = HitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
        if (!(t == g.hover)) { g.hover = t; InvalidateRect(hwnd, nullptr, FALSE); }
        TRACKMOUSEEVENT tm{ sizeof tm, TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tm);
        return 0;
    }
    case WM_MOUSELEAVE: g.hover = {}; InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, g.hover.a == A_NONE ? IDC_ARROW : IDC_HAND)); return TRUE; }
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

namespace servicespage {

HWND Create(HINSTANCE inst, HWND parent, bool elevated, void (*elevate)())
{
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"DuncansServicesPage";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);
    g.elevated = elevated;
    g.elevate = elevate;
    g.dpi = GetDpiForWindow(parent);
    MakeFonts();
    g.hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 100, 100, parent, nullptr, inst, nullptr);
    return g.hwnd;
}

void Refresh() { if (g.hwnd && IsWindowVisible(g.hwnd)) Load(); }

}  // namespace servicespage
