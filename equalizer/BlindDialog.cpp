#include "BlindDialog.h"

#include <algorithm>
#include <random>
#include <string>

namespace blind {
namespace {

enum { ID_A = 201, ID_B = 202, ID_PICK_A = 203, ID_PICK_B = 204, ID_AGAIN = 205 };
constexpr int kRounds = 8;

struct State {
    HWND dlg = nullptr, status = nullptr, playA = nullptr, playB = nullptr, pickA = nullptr, pickB = nullptr, again = nullptr;
    std::function<void(bool)> play;
    std::mt19937 rng{ std::random_device{}() };
    int round = 0, forEq = 0, playing = -1;     // playing: 0 = A, 1 = B
    bool aIsOriginal = false, heard[2] = {}, done = false;
};
State* g_st = nullptr;

void Show()
{
    State& st = *g_st;
    const bool running = st.round < kRounds, ready = running && st.heard[0] && st.heard[1];
    std::wstring t;
    if (running) {
        t = L"Runde " + std::to_wstring(st.round + 1) + L" von " + std::to_wstring(kRounds) + L". ";
        t += st.playing < 0 ? L"Lass Musik laufen und höre dir A und B an." : (st.playing ? L"Du hörst gerade B." : L"Du hörst gerade A.");
    } else {
        t = L"Ergebnis: Du hast " + std::to_wstring(st.forEq) + L"-mal den Equalizer gewählt und " + std::to_wstring(kRounds - st.forEq) + L"-mal das Original.\r\n";
        if (st.forEq >= kRounds - 1) t += L"Dein Profil gefällt dir wirklich besser, nicht nur weil es lauter ist.";
        else if (st.forEq <= 1) t += L"Ohne Equalizer gefällt es dir besser. Das Profil ist einen zweiten Blick wert.";
        else t += L"Kein klarer Sieger: Der Unterschied könnte Zufall sein.";
    }
    SetWindowTextW(st.status, t.c_str());
    EnableWindow(st.playA, running);
    EnableWindow(st.playB, running);
    EnableWindow(st.pickA, ready);
    EnableWindow(st.pickB, ready);
    EnableWindow(st.again, !running);
}

void NextRound()
{
    State& st = *g_st;
    st.aIsOriginal = (st.rng() & 1) != 0;
    st.playing = -1;
    st.heard[0] = st.heard[1] = false;
}

void Play(int side)
{
    State& st = *g_st;
    st.playing = side;
    st.heard[side] = true;
    st.play(side == 0 ? st.aIsOriginal : !st.aIsOriginal);
    Show();
}

void Pick(int side)
{
    State& st = *g_st;
    const bool original = side == 0 ? st.aIsOriginal : !st.aIsOriginal;
    if (!original) ++st.forEq;
    if (++st.round < kRounds) NextRound();
    else st.play(false);
    Show();
}

LRESULT CALLBACK DlgProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (!g_st) return DefWindowProcW(h, m, w, l);
    State& st = *g_st;
    if (m == WM_COMMAND) {
        const int id = LOWORD(w);
        if (id == ID_A) Play(0);
        else if (id == ID_B) Play(1);
        else if (id == ID_PICK_A && st.round < kRounds) Pick(0);
        else if (id == ID_PICK_B && st.round < kRounds) Pick(1);
        else if (id == ID_AGAIN) { st.round = st.forEq = 0; NextRound(); Show(); }
        else if (id == IDCANCEL) st.done = true;
        return 0;
    }
    if (m == WM_CLOSE) { st.done = true; return 0; }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace

void RunBlindDialog(HWND owner, HFONT font, UINT dpi, const std::function<void(bool)>& play)
{
    static bool registered = false;
    const wchar_t* cls = L"DuncansEqBlindTest";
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
    st.play = play;
    g_st = &st;
    const int d = dpi ? static_cast<int>(dpi) : 96;
    auto px = [d](int v) { return MulDiv(v, d, 96); };
    RECT rc{ 0, 0, px(520), px(340) };
    AdjustWindowRectEx(&rc, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    RECT orc{};
    GetWindowRect(owner, &orc);
    const int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    const int x = orc.left + ((orc.right - orc.left) - ww) / 2, y = std::max<int>(0, orc.top + ((orc.bottom - orc.top) - wh) / 2);
    HINSTANCE inst = GetModuleHandleW(nullptr);
    st.dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, cls, L"Blindvergleich – Equalizer oder Original?", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                             x, y, ww, wh, owner, nullptr, inst, nullptr);
    if (!st.dlg) { g_st = nullptr; return; }
    auto mk = [&](const wchar_t* c, const wchar_t* t, DWORD style, int cx, int cy, int cw, int ch, int id) {
        HWND c2 = CreateWindowExW(0, c, t, WS_CHILD | WS_VISIBLE | style, px(cx), px(cy), px(cw), px(ch), st.dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
        SendMessageW(c2, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return c2;
    };
    mk(L"STATIC", L"Hinter A und B stecken dein Profil und das Original, in jeder Runde neu gemischt. Die Lautstärke ist rechnerisch angeglichen "
                  L"(Kompressor und Raumeffekte sind darin nur ungefähr berücksichtigt). Wähle jeweils, was dir besser gefällt.",
       SS_LEFT, 16, 12, 488, 84, 0);
    st.status = mk(L"STATIC", L"", SS_LEFT, 16, 100, 488, 66, 0);
    st.playA = mk(L"BUTTON", L"A hören", WS_TABSTOP | BS_PUSHBUTTON, 16, 172, 238, 52, ID_A);
    st.playB = mk(L"BUTTON", L"B hören", WS_TABSTOP | BS_PUSHBUTTON, 266, 172, 238, 52, ID_B);
    st.pickA = mk(L"BUTTON", L"A gefällt mir besser", WS_TABSTOP | BS_PUSHBUTTON, 16, 232, 238, 34, ID_PICK_A);
    st.pickB = mk(L"BUTTON", L"B gefällt mir besser", WS_TABSTOP | BS_PUSHBUTTON, 266, 232, 238, 34, ID_PICK_B);
    st.again = mk(L"BUTTON", L"Noch einmal", WS_TABSTOP | BS_PUSHBUTTON, 276, 292, 130, 32, ID_AGAIN);
    mk(L"BUTTON", L"Schließen", WS_TABSTOP | BS_PUSHBUTTON, 416, 292, 88, 32, IDCANCEL);
    NextRound();
    Show();
    EnableWindow(owner, FALSE);
    SetFocus(st.playA);
    MSG msg;
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        if (!IsDialogMessageW(st.dlg, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(owner, TRUE);
    DestroyWindow(st.dlg);
    SetForegroundWindow(owner);
    g_st = nullptr;
}

}  // namespace blind
