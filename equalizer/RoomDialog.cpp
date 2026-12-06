#include "RoomDialog.h"

#include "RoomMeasure.h"

#include <commctrl.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <thread>

namespace room {
namespace {

constexpr UINT WM_PROG = WM_APP + 41, WM_DONE = WM_APP + 42;
enum { ID_MODE = 208, ID_MIC = 201, ID_START = 202, ID_PROG = 203, ID_STATUS = 204, ID_INFO = 205, ID_APPLY = 206, ID_LEGEND = 207 };

struct State {
    HWND dlg = nullptr, mode = nullptr, combo = nullptr, start = nullptr, progress = nullptr, status = nullptr, info = nullptr, apply = nullptr, close = nullptr;
    HFONT font = nullptr;
    UINT dpi = 96;
    std::function<void(bool)> setBypass;
    bool replaces = false;
    bool measuring = false, done = false, accepted = false, hasResult = false, closeAfter = false;
    std::atomic<bool> cancel{ false };
    std::thread worker;
    Result result;
    std::vector<std::wstring> mics;
    RECT graph{};
};
State* g_st = nullptr;

int Px(int v) { return MulDiv(v, static_cast<int>(g_st->dpi), 96); }

std::wstring Num(double v, int dec)
{
    wchar_t b[32];
    swprintf(b, 32, dec == 0 ? L"%.0f" : L"%.1f", v);
    std::wstring s = b;
    for (wchar_t& c : s) if (c == L'.') c = L',';
    return s;
}

void SetStatusText(const std::wstring& t) { SetWindowTextW(g_st->status, t.c_str()); }

// Diagramm: Frequenz 20 Hz ... 20 kHz (logarithmisch), Pegel in dB
void DrawGraph(HDC dc)
{
    State& st = *g_st;
    const RECT& r = st.graph;
    HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(dc, &r, white);
    DeleteObject(white);
    HPEN border = CreatePen(PS_SOLID, 1, RGB(150, 150, 150));
    HGDIOBJ oldPen = SelectObject(dc, border);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(border);
    const RECT pl{ r.left + Px(44), r.top + Px(12), r.right - Px(12), r.bottom - Px(26) };
    double range = 10.0;
    if (st.hasResult) {
        double mx = 0;
        for (size_t i = 0; i < st.result.freq.size(); ++i) mx = std::max({ mx, std::fabs(st.result.measDb[i]), std::fabs(st.result.predDb[i]) });
        range = std::clamp(std::ceil(mx / 5.0) * 5.0, 10.0, 30.0);
    }
    auto xOf = [&](double f) { return pl.left + static_cast<int>(std::lround(std::log10(f / 20.0) / 3.0 * (pl.right - pl.left))); };
    auto yOf = [&](double d) { return pl.top + static_cast<int>(std::lround((range - std::clamp(d, -range, range)) / (2.0 * range) * (pl.bottom - pl.top))); };
    SelectObject(dc, st.font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(90, 90, 90));
    HPEN grid = CreatePen(PS_SOLID, 1, RGB(225, 225, 225)), zero = CreatePen(PS_SOLID, 1, RGB(170, 170, 170));
    for (int d = -static_cast<int>(range); d <= static_cast<int>(range); d += 5) {
        SelectObject(dc, d == 0 ? zero : grid);
        MoveToEx(dc, pl.left, yOf(d), nullptr);
        LineTo(dc, pl.right, yOf(d));
        RECT tr{ r.left + Px(2), yOf(d) - Px(8), pl.left - Px(4), yOf(d) + Px(8) };
        const std::wstring s = (d > 0 ? L"+" : L"") + std::to_wstring(d);
        DrawTextW(dc, s.c_str(), -1, &tr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
    static const struct { double f; const wchar_t* t; } marks[] = { { 50, L"50" }, { 100, L"100" }, { 200, L"200" }, { 500, L"500" }, { 1000, L"1k" }, { 2000, L"2k" }, { 5000, L"5k" }, { 10000, L"10k" } };
    SelectObject(dc, grid);
    for (const auto& m : marks) {
        MoveToEx(dc, xOf(m.f), pl.top, nullptr);
        LineTo(dc, xOf(m.f), pl.bottom);
        RECT tr{ xOf(m.f) - Px(20), pl.bottom + Px(4), xOf(m.f) + Px(20), pl.bottom + Px(22) };
        DrawTextW(dc, m.t, -1, &tr, DT_CENTER | DT_SINGLELINE);
    }
    DeleteObject(grid);
    DeleteObject(zero);
    if (!st.hasResult) {
        RECT tr{ pl.left, pl.top, pl.right, pl.bottom };
        DrawTextW(dc, L"Hier erscheint nach der Messung der Frequenzgang.", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    auto line = [&](const std::vector<double>& v, COLORREF c, int w) {
        HPEN pen = CreatePen(PS_SOLID, w, c);
        HGDIOBJ old = SelectObject(dc, pen);
        for (size_t i = 0; i < st.result.freq.size(); ++i) {
            const int x = xOf(st.result.freq[i]), y = yOf(v[i]);
            if (i == 0) MoveToEx(dc, x, y, nullptr); else LineTo(dc, x, y);
        }
        SelectObject(dc, old);
        DeleteObject(pen);
    };
    line(st.result.measDb, RGB(150, 150, 150), Px(2));          // gemessen
    line(st.result.corrDb, RGB(60, 160, 90), Px(1));             // Korrektur
    line(st.result.predDb, RGB(30, 110, 220), Px(2));            // berechnet nach der Korrektur
}

void Update()
{
    State& st = *g_st;
    EnableWindow(st.start, !st.measuring);
    EnableWindow(st.combo, !st.measuring);
    EnableWindow(st.mode, !st.measuring);
    EnableWindow(st.apply, st.hasResult && !st.measuring);
    SetWindowTextW(st.close, st.measuring ? L"Abbrechen" : L"Schließen");
    InvalidateRect(st.dlg, &st.graph, FALSE);
}

void StartMeasurement()
{
    State& st = *g_st;
    if (st.measuring) return;
    if (st.worker.joinable()) st.worker.join();
    Options opt;
    const LRESULT sel = SendMessageW(st.combo, CB_GETCURSEL, 0, 0);
    if (sel > 0 && static_cast<size_t>(sel - 1) < st.mics.size()) opt.micName = st.mics[static_cast<size_t>(sel - 1)];
    opt.mode = SendMessageW(st.mode, CB_GETCURSEL, 0, 0) == 1 ? Mode::Full : Mode::Resonances;
    st.measuring = true;
    st.hasResult = false;
    st.cancel = false;
    SetWindowTextW(st.info, L"");
    SendMessageW(st.progress, PBM_SETPOS, 0, 0);
    SetStatusText(L"Der Equalizer wird kurz ausgeschaltet …");
    if (st.setBypass) st.setBypass(true);
    Update();
    HWND dlg = st.dlg;
    std::atomic<bool>* cancel = &st.cancel;
    st.worker = std::thread([dlg, opt, cancel] {
        for (int i = 0; i < 25 && !*cancel; ++i) Sleep(60);          // etwa 1,5 s: Equalizer APO braucht einen Moment, bis die leere Konfiguration gilt
        auto progress = [dlg](int p, const std::wstring& text) {
            std::wstring* s = new std::wstring(text);
            if (!PostMessageW(dlg, WM_PROG, static_cast<WPARAM>(p), reinterpret_cast<LPARAM>(s))) delete s;
        };
        Outcome* o = new Outcome(RunMeasurement(opt, progress, *cancel));
        if (!PostMessageW(dlg, WM_DONE, 0, reinterpret_cast<LPARAM>(o))) delete o;
    });
}

void ShowResultInfo()
{
    State& st = *g_st;
    const Result& r = st.result;
    double worst = 0;
    for (double v : r.measDb) worst = std::max(worst, std::fabs(v));
    double after = 0;
    for (double v : r.predDb) after = std::max(after, std::fabs(v));
    std::wstring t = L"Größte Abweichung vorher ±" + Num(worst, 1) + L" dB, nachher (berechnet) ±" + Num(after, 1) + L" dB. Messqualität: " + Num(r.snrDb, 0) + L" dB über dem Grundrauschen. ";
    if (r.snrDb < 10.0) t += L"Die Messung ist verrauscht (Ruhe im Raum, Mikrofon näher oder Lautstärke etwas höher), das Ergebnis mit Vorsicht ansehen. ";
    if (r.maxBoostDb > 0.05) t += L"Die Lautstärke wird um " + Num(std::ceil(r.maxBoostDb * 10.0) / 10.0, 1) + L" dB abgesenkt, damit nichts übersteuert. ";
    if (st.replaces) t += L"Achtung: „Korrektur übernehmen“ ersetzt die vorhandene Korrektur dieses Profils (z. B. AutoEq).";
    SetWindowTextW(st.info, t.c_str());
}

void Finish()
{
    State& st = *g_st;
    if (st.worker.joinable()) st.worker.join();
    st.measuring = false;
    if (st.setBypass) st.setBypass(false);
}

LRESULT CALLBACK DlgProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (!g_st) return DefWindowProcW(h, m, w, l);
    State& st = *g_st;
    switch (m)
    {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        DrawGraph(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(w) == ID_START) StartMeasurement();
        else if (LOWORD(w) == ID_APPLY && st.hasResult && !st.measuring) { st.accepted = true; st.done = true; }
        else if (LOWORD(w) == IDCANCEL) {
            if (st.measuring) { st.cancel = true; SetStatusText(L"Wird abgebrochen …"); }
            else st.done = true;
        }
        return 0;
    case WM_CLOSE:
        if (st.measuring) { st.cancel = true; st.closeAfter = true; SetStatusText(L"Wird abgebrochen …"); }
        else st.done = true;
        return 0;
    case WM_PROG: {
        std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(l));
        if (st.measuring && !st.cancel) { SendMessageW(st.progress, PBM_SETPOS, w, 0); if (text) SetStatusText(*text); }
        return 0;
    }
    case WM_DONE: {
        std::unique_ptr<Outcome> o(reinterpret_cast<Outcome*>(l));
        Finish();
        if (o && o->ok) {
            st.result = o->result;
            st.hasResult = true;
            SendMessageW(st.progress, PBM_SETPOS, 100, 0);
            SetStatusText(L"Fertig. Grau: gemessen · Blau: nach der Korrektur (berechnet) · Grün: die Korrektur selbst.");
            ShowResultInfo();
        } else {
            SendMessageW(st.progress, PBM_SETPOS, 0, 0);
            SetStatusText(o ? o->problem : std::wstring(L"Die Messung ist fehlgeschlagen."));
        }
        Update();
        if (st.closeAfter) st.done = true;
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace

bool RunRoomDialog(HWND owner, HFONT font, UINT dpi, const std::vector<std::wstring>& mics, const std::wstring& preselect,
                   const std::function<void(bool)>& setBypass, bool replacesExisting, std::vector<std::string>& lines)
{
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_PROGRESS_CLASS };
    InitCommonControlsEx(&icc);
    static bool registered = false;
    const wchar_t* cls = L"DuncansEqRoomMeasure";
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DlgProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = cls;
        RegisterClassW(&wc);
        registered = true;
    }
    State st;
    st.font = font;
    st.dpi = dpi ? dpi : 96;
    st.setBypass = setBypass;
    st.replaces = replacesExisting;
    st.mics = mics;
    g_st = &st;
    const int cw = Px(620), ch = Px(700);
    RECT rc{ 0, 0, cw, ch };
    AdjustWindowRectEx(&rc, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    RECT orc{};
    GetWindowRect(owner, &orc);
    const int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    const int x = orc.left + ((orc.right - orc.left) - ww) / 2, y = std::max<int>(0, orc.top + ((orc.bottom - orc.top) - wh) / 2);
    st.dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, cls, L"Raum-Messung – Lautsprecher und Raum ausgleichen", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                             x, y, ww, wh, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!st.dlg) { g_st = nullptr; return false; }
    HINSTANCE inst = GetModuleHandleW(nullptr);
    auto mk = [&](const wchar_t* c, const wchar_t* t, DWORD style, int px, int py, int pw, int ph, int id, DWORD ex = 0) {
        HWND c2 = CreateWindowExW(ex, c, t, WS_CHILD | WS_VISIBLE | style, Px(px), Px(py), Px(pw), Px(ph), st.dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
        SendMessageW(c2, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return c2;
    };
    mk(L"STATIC", L"So geht's: Mikrofon an die Hörposition stellen (Ohrhöhe, Kapsel zu den Lautsprechern), Raum ruhig halten, Lautstärke wie beim Musikhören. "
                  L"Es laufen zwei Sweeps (links, rechts) in etwa 20 Sekunden; der Equalizer ist dabei kurz aus. "
                  L"Tipp: Rauschunterdrückung und automatische Lautstärke des Mikrofons in Windows ausschalten.",
       SS_LEFT, 16, 12, 588, 112, 0);
    mk(L"STATIC", L"Mikrofon:", SS_LEFT, 16, 134, 80, 20, 0);
    st.combo = mk(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 100, 130, 310, 200, ID_MIC);
    SendMessageW(st.combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Standard-Mikrofon von Windows"));
    int sel = 0;
    for (size_t i = 0; i < mics.size(); ++i) {
        SendMessageW(st.combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(mics[i].c_str()));
        if (!preselect.empty() && mics[i] == preselect) sel = static_cast<int>(i) + 1;
    }
    SendMessageW(st.combo, CB_SETCURSEL, sel, 0);
    mk(L"STATIC", L"Korrektur:", SS_LEFT, 16, 168, 80, 20, 0);
    st.mode = mk(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 100, 164, 504, 200, ID_MODE);
    SendMessageW(st.mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Nur Raumresonanzen dämpfen (sicher, für jedes Mikrofon)"));
    SendMessageW(st.mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Ganzen Frequenzgang angleichen (nur mit Messmikrofon)"));
    SendMessageW(st.mode, CB_SETCURSEL, 0, 0);
    st.start = mk(L"BUTTON", L"Messung starten", WS_TABSTOP | BS_DEFPUSHBUTTON, 424, 126, 180, 32, ID_START);
    st.progress = mk(PROGRESS_CLASSW, L"", 0, 16, 202, 588, 16, ID_PROG);
    st.status = mk(L"STATIC", L"Bereit. Mikrofon positionieren und „Messung starten“ klicken.", SS_LEFT, 16, 224, 588, 40, ID_STATUS);
    st.graph = { Px(16), Px(270), Px(604), Px(540) };
    st.info = mk(L"STATIC", L"", SS_LEFT, 16, 548, 588, 92, ID_INFO);
    st.apply = mk(L"BUTTON", L"Korrektur übernehmen", WS_TABSTOP | BS_PUSHBUTTON, 340, 652, 168, 32, ID_APPLY);
    st.close = mk(L"BUTTON", L"Schließen", WS_TABSTOP | BS_PUSHBUTTON, 516, 652, 88, 32, IDCANCEL);
    Update();
    EnableWindow(owner, FALSE);
    SetFocus(st.start);
    MSG msg;
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        if (!IsDialogMessageW(st.dlg, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    st.cancel = true;
    if (st.worker.joinable()) st.worker.join();
    if (st.measuring && st.setBypass) st.setBypass(false);
    EnableWindow(owner, TRUE);
    DestroyWindow(st.dlg);
    SetForegroundWindow(owner);
    g_st = nullptr;
    if (st.accepted) lines = EqLines(st.result);
    return st.accepted && !lines.empty();
}

}  // namespace room
