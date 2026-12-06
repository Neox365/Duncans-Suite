#include "AutoEqDialog.h"

#include "AutoEqSearch.h"

#include <algorithm>
#include <memory>
#include <thread>
#include <vector>

namespace autoeq {
namespace {

constexpr UINT WM_INDEX = WM_APP + 31, WM_PARAM = WM_APP + 32;
enum { ID_EDIT = 101, ID_LIST = 102, ID_STATUS = 103, ID_OK = IDOK, ID_CANCEL = IDCANCEL };

struct State {
    HWND dlg = nullptr, edit = nullptr, list = nullptr, status = nullptr, ok = nullptr, cancel = nullptr;
    HFONT font = nullptr;
    UINT dpi = 96;
    std::wstring cacheFile;
    std::vector<Entry> entries;
    std::vector<int> shown;
    bool loading = true, busy = false, done = false, accepted = false;
    std::string outText;
    std::wstring outLabel;
    std::wstring pendingLabel;
};
State* g_st = nullptr;

int Px(int v) { return MulDiv(v, static_cast<int>(g_st->dpi), 96); }

std::wstring Wide(const std::string& s)
{
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L' ');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

std::string Utf8(const std::wstring& w)
{
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), ' ');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

bool ReadFileText(const std::wstring& p, std::string& out, FILETIME* written)
{
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    if (written) GetFileTime(h, nullptr, nullptr, written);
    char buf[65536];
    DWORD n = 0;
    out.clear();
    while (out.size() < (8u << 20) && ReadFile(h, buf, sizeof(buf), &n, nullptr) && n) out.append(buf, n);
    CloseHandle(h);
    return !out.empty();
}

void WriteFileText(const std::wstring& p, const std::string& text)
{
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD n = 0;
    WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &n, nullptr);
    CloseHandle(h);
}

// Hintergrund: Modellliste aus dem Zwischenspeicher (jünger als 14 Tage) oder aus dem Internet
void IndexThread(HWND dlg, std::wstring cache)
{
    std::string* text = new std::string;
    FILETIME w{};
    bool have = ReadFileText(cache, *text, &w);
    bool fresh = false;
    if (have)
    {
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        ULARGE_INTEGER a, b;
        a.LowPart = now.dwLowDateTime; a.HighPart = now.dwHighDateTime;
        b.LowPart = w.dwLowDateTime; b.HighPart = w.dwHighDateTime;
        fresh = a.QuadPart >= b.QuadPart && (a.QuadPart - b.QuadPart) < 14ull * 24 * 3600 * 10000000ull;
    }
    if (!fresh)
    {
        std::string net;
        if (HttpGet(kIndexPath, net, 8u << 20) && net.size() > 1000)
        {
            *text = net;
            have = true;
            WriteFileText(cache, net);
        }
    }
    if (!PostMessageW(dlg, WM_INDEX, have ? 1 : 0, reinterpret_cast<LPARAM>(text)))
        delete text;
}

// Hintergrund: Korrekturdatei laden
void ParamThread(HWND dlg, std::wstring path)
{
    std::string* text = new std::string;
    const bool ok = HttpGet(path, *text, 256 * 1024);
    if (!PostMessageW(dlg, WM_PARAM, ok ? 1 : 0, reinterpret_cast<LPARAM>(text)))
        delete text;
}

void SetStatusText(const std::wstring& t) { SetWindowTextW(g_st->status, t.c_str()); }

void RefreshList()
{
    State& st = *g_st;
    if (st.loading) return;
    wchar_t buf[200] = {};
    GetWindowTextW(st.edit, buf, 200);
    const std::string q = Utf8(buf);
    st.shown = Search(st.entries, q);
    SendMessageW(st.list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(st.list, LB_RESETCONTENT, 0, 0);
    for (int idx : st.shown)
    {
        const Entry& e = st.entries[static_cast<size_t>(idx)];
        const std::wstring line = Wide(e.name) + L"   –   " + Wide(e.source);
        SendMessageW(st.list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line.c_str()));
    }
    if (!st.shown.empty()) SendMessageW(st.list, LB_SETCURSEL, 0, 0);
    SendMessageW(st.list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(st.list, nullptr, TRUE);
    if (q.empty()) SetStatusText(L"Tippe den Namen deines Kopfhörers, zum Beispiel „HD 650“ oder „Galaxy Buds“. " + std::to_wstring(st.entries.size()) + L" Modelle in der Liste.");
    else if (st.shown.empty()) SetStatusText(L"Kein Treffer. Versuche weniger oder andere Wörter.");
    else SetStatusText(std::to_wstring(st.shown.size()) + L" Treffer. Die Messung von oratory1990 steht meist oben und gilt als besonders zuverlässig.");
}

void SetBusy(bool busy)
{
    State& st = *g_st;
    st.busy = busy;
    EnableWindow(st.ok, !busy);
    EnableWindow(st.edit, !busy);
    EnableWindow(st.list, !busy);
}

void OnOk()
{
    State& st = *g_st;
    if (st.loading || st.busy) return;
    const LRESULT sel = SendMessageW(st.list, LB_GETCURSEL, 0, 0);
    if (sel == LB_ERR || sel < 0 || static_cast<size_t>(sel) >= st.shown.size()) { SetStatusText(L"Bitte erst ein Modell in der Liste wählen."); return; }
    const Entry& e = st.entries[static_cast<size_t>(st.shown[static_cast<size_t>(sel)])];
    st.pendingLabel = Wide(e.name) + L" (" + Wide(e.source) + L")";
    SetBusy(true);
    SetStatusText(L"Lade die Korrektur für " + st.pendingLabel + L" …");
    std::thread(ParamThread, st.dlg, ParametricUrlPath(e)).detach();
}

LRESULT CALLBACK DlgProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (!g_st) return DefWindowProcW(h, m, w, l);
    State& st = *g_st;
    switch (m)
    {
    case WM_COMMAND:
        if (LOWORD(w) == ID_EDIT && HIWORD(w) == EN_CHANGE) RefreshList();
        else if (LOWORD(w) == ID_LIST && HIWORD(w) == LBN_DBLCLK) OnOk();
        else if (LOWORD(w) == ID_OK) OnOk();
        else if (LOWORD(w) == ID_CANCEL) st.done = true;
        return 0;
    case WM_CLOSE:
        st.done = true;
        return 0;
    case WM_INDEX: {
        std::unique_ptr<std::string> text(reinterpret_cast<std::string*>(l));
        st.loading = false;
        if (w && text) st.entries = ParseIndex(*text);
        if (st.entries.empty()) SetStatusText(L"Die Liste konnte nicht geladen werden. Ist der Computer mit dem Internet verbunden?");
        else { EnableWindow(st.edit, TRUE); RefreshList(); }
        return 0;
    }
    case WM_PARAM: {
        std::unique_ptr<std::string> text(reinterpret_cast<std::string*>(l));
        if (w && text && !text->empty())
        {
            st.outText = *text;
            st.outLabel = st.pendingLabel;
            st.accepted = true;
            st.done = true;
        }
        else
        {
            SetBusy(false);
            SetStatusText(L"Die Korrektur konnte nicht geladen werden. Internet prüfen oder ein anderes Modell wählen.");
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace

bool RunSearchDialog(HWND owner, HFONT font, UINT dpi, const std::wstring& cacheFile, std::string& text, std::wstring& label)
{
    static bool registered = false;
    const wchar_t* cls = L"DuncansEqAutoEqSearch";
    if (!registered)
    {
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
    st.cacheFile = cacheFile;
    g_st = &st;
    const int cw = Px(520), ch = Px(470);
    RECT rc{ 0, 0, cw, ch };
    AdjustWindowRectEx(&rc, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    RECT orc{};
    GetWindowRect(owner, &orc);
    const int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    const int x = orc.left + ((orc.right - orc.left) - ww) / 2, y = orc.top + ((orc.bottom - orc.top) - wh) / 2;
    st.dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, cls, L"AutoEq-Suche – Kopfhörer-Korrektur", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                             x, y, ww, wh, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!st.dlg) { g_st = nullptr; return false; }
    HINSTANCE inst = GetModuleHandleW(nullptr);
    auto mk = [&](const wchar_t* c, const wchar_t* t, DWORD style, int px, int py, int pw, int ph, int id, DWORD ex = 0) {
        HWND c2 = CreateWindowExW(ex, c, t, WS_CHILD | WS_VISIBLE | style, Px(px), Px(py), Px(pw), Px(ph), st.dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
        SendMessageW(c2, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return c2;
    };
    mk(L"STATIC", L"Kopfhörer-Modell suchen:", SS_LEFT, 16, 12, 488, 20, 0);
    st.edit = mk(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 16, 34, 488, 28, ID_EDIT, WS_EX_CLIENTEDGE);
    st.list = mk(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 16, 70, 488, 290, ID_LIST, WS_EX_CLIENTEDGE);
    st.status = mk(L"STATIC", L"Lade die Liste der Kopfhörer aus dem AutoEq-Verzeichnis …", SS_LEFT, 16, 368, 488, 44, ID_STATUS);
    st.ok = mk(L"BUTTON", L"Übernehmen", WS_TABSTOP | BS_DEFPUSHBUTTON, 300, 424, 100, 32, ID_OK);
    st.cancel = mk(L"BUTTON", L"Abbrechen", WS_TABSTOP | BS_PUSHBUTTON, 408, 424, 96, 32, ID_CANCEL);
    SendMessageW(st.edit, EM_SETLIMITTEXT, 100, 0);
    EnableWindow(st.edit, FALSE);
    EnableWindow(owner, FALSE);
    std::thread(IndexThread, st.dlg, cacheFile).detach();
    SetFocus(st.edit);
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
    if (st.accepted) { text = st.outText; label = st.outLabel; }
    return st.accepted;
}

}  // namespace autoeq
