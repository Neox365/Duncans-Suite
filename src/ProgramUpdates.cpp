#include "ProgramUpdates.h"

#include "Winget.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <thread>

namespace {

constexpr UINT WM_LIST = WM_APP + 61, WM_STEP = WM_APP + 62, WM_FINISHED = WM_APP + 63;
enum { ID_LIST = 201, ID_RUN = 202, ID_RELOAD = 203 };
constexpr COLORREF kBg = RGB(24, 24, 28), kPanel = RGB(33, 33, 39), kText = RGB(235, 235, 240), kDim = RGB(150, 150, 160), kAccent = RGB(242, 140, 40);

struct State {
    HWND dlg = nullptr, list = nullptr, status = nullptr, run = nullptr, reload = nullptr, close = nullptr;
    UINT dpi = 96;
    bool busy = false, installing = false, done = false;
    std::atomic<bool> cancel{ false };
    std::thread worker;
    std::vector<winget::Package> items;
    std::vector<int> queue;
};
State* g_st = nullptr;

// winget starten und die Ausgabe (UTF-8) einsammeln. Rueckgabe: Fehlercode des Programms, -1 wenn es nicht gestartet werden konnte.
long RunWinget(const std::wstring& args, std::wstring& output, const std::atomic<bool>* abort)
{
    wchar_t local[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH))
        return -1;
    const std::wstring exe = std::wstring(local) + L"\\Microsoft\\WindowsApps\\winget.exe";     // fester Pfad statt Suche im PATH
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    SECURITY_ATTRIBUTES sa{ sizeof sa, nullptr, TRUE };
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0))
        return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = wr;
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        return -1;
    }
    std::string bytes;
    char buf[4096];
    for (;;) {
        DWORD avail = 0, got = 0;
        if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr))
            break;
        if (avail && ReadFile(rd, buf, sizeof buf, &got, nullptr) && got) {
            if (bytes.size() < (1u << 20))
                bytes.append(buf, got);
            continue;
        }
        if (abort && *abort) {                       // nur beim Auflisten: abbrechen ist dort gefahrlos
            TerminateProcess(pi.hProcess, 1);
            break;
        }
        if (WaitForSingleObject(pi.hProcess, 80) == WAIT_OBJECT_0 && PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && !avail)
            break;
    }
    DWORD code = 1;
    WaitForSingleObject(pi.hProcess, 5000);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(rd);
    const int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    output.assign(static_cast<size_t>(n), L'\0');
    if (n)
        MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), &output[0], n);
    return static_cast<long>(code);
}

void Status(const std::wstring& t) { SetWindowTextW(g_st->status, t.c_str()); }

void Cell(int row, int col, const std::wstring& t) { ListView_SetItemText(g_st->list, row, col, const_cast<wchar_t*>(t.c_str())); }

int CheckedCount()
{
    int n = 0;
    for (int i = 0; i < static_cast<int>(g_st->items.size()); ++i)
        if (ListView_GetCheckState(g_st->list, i)) ++n;
    return n;
}

void Update()
{
    State& st = *g_st;
    const int n = CheckedCount();
    SetWindowTextW(st.run, st.installing ? L"Nach diesem anhalten" : (L"Aktualisieren (" + std::to_wstring(n) + L")").c_str());
    EnableWindow(st.run, st.installing || (!st.busy && n > 0));
    EnableWindow(st.reload, !st.busy);
    InvalidateRect(st.run, nullptr, TRUE);
}

void Join()
{
    if (g_st->worker.joinable()) g_st->worker.join();
}

void Load()
{
    State& st = *g_st;
    if (st.busy) return;
    Join();
    st.busy = true;
    st.cancel = false;
    st.items.clear();
    ListView_DeleteAllItems(st.list);
    Status(L"Suche nach neuen Versionen … (das kann eine Minute dauern)");
    Update();
    HWND dlg = st.dlg;
    const std::atomic<bool>* cancel = &st.cancel;
    st.worker = std::thread([dlg, cancel] {
        std::wstring out;
        const long code = RunWinget(L"upgrade --source winget --accept-source-agreements --disable-interactivity", out, cancel);
        auto* list = new std::vector<winget::Package>(winget::ParseUpgrades(out));
        if (!PostMessageW(dlg, WM_LIST, static_cast<WPARAM>(code), reinterpret_cast<LPARAM>(list))) delete list;
    });
}

void Install()
{
    State& st = *g_st;
    st.queue.clear();
    for (int i = 0; i < static_cast<int>(st.items.size()); ++i)
        if (ListView_GetCheckState(st.list, i)) st.queue.push_back(i);
    if (st.queue.empty()) return;
    Join();
    st.busy = st.installing = true;
    st.cancel = false;
    Update();
    HWND dlg = st.dlg;
    std::vector<std::pair<int, std::wstring>> jobs;
    for (int i : st.queue) jobs.push_back({ i, st.items[static_cast<size_t>(i)].id });
    std::atomic<bool>* cancel = &st.cancel;
    st.worker = std::thread([dlg, jobs, cancel] {
        int good = 0, bad = 0;
        for (const auto& j : jobs) {
            if (*cancel) break;
            PostMessageW(dlg, WM_STEP, static_cast<WPARAM>(j.first), -1);
            std::wstring out;
            // Ein laufendes Setup wird nie abgebrochen (abort = nullptr)
            const long code = RunWinget(L"upgrade --id " + j.second + L" --exact --source winget --silent --accept-package-agreements --accept-source-agreements --disable-interactivity", out, nullptr);
            (code == 0 ? good : bad)++;
            PostMessageW(dlg, WM_STEP, static_cast<WPARAM>(j.first), code == 0 ? 1 : 0);
        }
        PostMessageW(dlg, WM_FINISHED, static_cast<WPARAM>(good), static_cast<LPARAM>(bad));
    });
}

void DrawButton(const DRAWITEMSTRUCT& d)
{
    const bool off = (d.itemState & ODS_DISABLED) != 0, primary = d.CtlID == ID_RUN && !off;
    HBRUSH bg = CreateSolidBrush(primary ? kAccent : kPanel);
    FillRect(d.hDC, &d.rcItem, bg);
    DeleteObject(bg);
    wchar_t t[64];
    GetWindowTextW(d.hwndItem, t, 64);
    SetBkMode(d.hDC, TRANSPARENT);
    SetTextColor(d.hDC, off ? kDim : (primary ? RGB(20, 20, 20) : kText));
    RECT r = d.rcItem;
    DrawTextW(d.hDC, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (d.itemState & ODS_FOCUS) {
        InflateRect(&r, -3, -3);
        DrawFocusRect(d.hDC, &r);
    }
}

LRESULT CALLBACK DlgProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (!g_st) return DefWindowProcW(h, m, w, l);
    State& st = *g_st;
    switch (m)
    {
    case WM_CTLCOLORSTATIC: {
        static HBRUSH bg = CreateSolidBrush(kBg);
        SetTextColor(reinterpret_cast<HDC>(w), kText);
        SetBkColor(reinterpret_cast<HDC>(w), kBg);
        return reinterpret_cast<LRESULT>(bg);
    }
    case WM_DRAWITEM:
        DrawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
        return TRUE;
    case WM_NOTIFY: {
        const NMHDR* n = reinterpret_cast<NMHDR*>(l);
        if (n->idFrom == ID_LIST && n->code == LVN_ITEMCHANGED && !st.busy) Update();
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(w) == ID_RUN) {
            if (st.installing) { st.cancel = true; Status(L"Hält nach dem laufenden Programm an …"); }
            else if (!st.busy) Install();
        }
        else if (LOWORD(w) == ID_RELOAD) Load();
        else if (LOWORD(w) == IDCANCEL) SendMessageW(h, WM_CLOSE, 0, 0);
        return 0;
    case WM_CLOSE:
        if (st.installing) { st.cancel = true; Status(L"Ein Setup läuft noch. Bitte warten, danach lässt sich das Fenster schließen."); return 0; }
        st.cancel = true;
        st.done = true;
        return 0;
    case WM_LIST: {
        std::unique_ptr<std::vector<winget::Package>> list(reinterpret_cast<std::vector<winget::Package>*>(l));
        st.busy = false;
        st.items = *list;
        for (int i = 0; i < static_cast<int>(st.items.size()); ++i) {
            const winget::Package& p = st.items[static_cast<size_t>(i)];
            LVITEMW it{};
            it.mask = LVIF_TEXT;
            it.iItem = i;
            it.pszText = const_cast<wchar_t*>(p.name.c_str());
            ListView_InsertItem(st.list, &it);
            Cell(i, 1, p.version);
            Cell(i, 2, p.available);
            ListView_SetCheckState(st.list, i, TRUE);
        }
        if (static_cast<long>(w) == -1) Status(L"winget wurde nicht gefunden. Installiere im Microsoft Store den „App-Installer“.");
        else if (st.items.empty()) Status(w == 0 ? L"Alle Programme, die winget kennt, sind aktuell." : L"Es wurde nichts gefunden. Ist der PC online?");
        else Status(std::to_wstring(st.items.size()) + L" Updates gefunden. Hake ab, was du nicht willst. Beim Aktualisieren stimmst du den Lizenzen der Hersteller zu.");
        Update();
        return 0;
    }
    case WM_STEP: {
        const int row = static_cast<int>(w);
        if (l == -1) {
            Cell(row, 3, L"läuft …");
            ListView_EnsureVisible(st.list, row, FALSE);
            Status(L"Aktualisiere " + st.items[static_cast<size_t>(row)].name + L" …");
        } else {
            Cell(row, 3, l == 1 ? L"✓ fertig" : L"✗ fehlgeschlagen");
            if (l == 1) ListView_SetCheckState(st.list, row, FALSE);
        }
        return 0;
    }
    case WM_FINISHED:
        Join();
        st.busy = st.installing = false;
        Status(std::to_wstring(w) + L" aktualisiert, " + std::to_wstring(l) + L" fehlgeschlagen." +
               (l ? L" Oft hilft es, das Programm zu schließen und es noch einmal zu versuchen." : L""));
        Update();
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace

void RunProgramUpdates(HWND owner, HFONT font, UINT dpi)
{
    INITCOMMONCONTROLSEX icc{ sizeof icc, ICC_LISTVIEW_CLASSES };
    InitCommonControlsEx(&icc);
    static bool registered = false;
    const wchar_t* cls = L"DuncansProgramUpdates";
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DlgProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(kBg);
        wc.lpszClassName = cls;
        RegisterClassW(&wc);
        registered = true;
    }
    State st;
    st.dpi = dpi ? dpi : 96;
    g_st = &st;
    auto px = [&st](int v) { return MulDiv(v, static_cast<int>(st.dpi), 96); };
    RECT rc{ 0, 0, px(760), px(520) };
    AdjustWindowRectEx(&rc, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    RECT orc{};
    GetWindowRect(owner, &orc);
    const int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    const int x = orc.left + ((orc.right - orc.left) - ww) / 2, y = std::max<int>(0, orc.top + ((orc.bottom - orc.top) - wh) / 2);
    HINSTANCE inst = GetModuleHandleW(nullptr);
    st.dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, cls, L"Programme aktualisieren", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                             x, y, ww, wh, owner, nullptr, inst, nullptr);
    if (!st.dlg) { g_st = nullptr; return; }
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(st.dlg, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    auto mk = [&](const wchar_t* c, const wchar_t* t, DWORD style, int cx, int cy, int cw, int ch, int id) {
        HWND c2 = CreateWindowExW(0, c, t, WS_CHILD | WS_VISIBLE | style, px(cx), px(cy), px(cw), px(ch), st.dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
        SendMessageW(c2, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return c2;
    };
    st.status = mk(L"STATIC", L"", SS_LEFT, 16, 12, 728, 44, 0);
    st.list = mk(WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_NOSORTHEADER, 16, 60, 728, 396, ID_LIST);
    ListView_SetExtendedListViewStyle(st.list, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    SetWindowTheme(st.list, L"DarkMode_Explorer", nullptr);
    ListView_SetBkColor(st.list, kPanel);
    ListView_SetTextBkColor(st.list, kPanel);
    ListView_SetTextColor(st.list, kText);
    const wchar_t* heads[4] = { L"Programm", L"Installiert", L"Neu", L"Status" };
    const int widths[4] = { 340, 126, 126, 112 };
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.pszText = const_cast<wchar_t*>(heads[i]);
        c.cx = px(widths[i]);
        ListView_InsertColumn(st.list, i, &c);
    }
    st.reload = mk(L"BUTTON", L"Neu suchen", WS_TABSTOP | BS_OWNERDRAW, 16, 470, 130, 34, ID_RELOAD);
    st.run = mk(L"BUTTON", L"Aktualisieren", WS_TABSTOP | BS_OWNERDRAW, 420, 470, 214, 34, ID_RUN);
    st.close = mk(L"BUTTON", L"Schließen", WS_TABSTOP | BS_OWNERDRAW, 644, 470, 100, 34, IDCANCEL);
    EnableWindow(owner, FALSE);
    Load();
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
    Join();
    EnableWindow(owner, TRUE);
    DestroyWindow(st.dlg);
    SetForegroundWindow(owner);
    g_st = nullptr;
}
