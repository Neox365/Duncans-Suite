#include "HearingDialog.h"

#include <mmsystem.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

namespace hear {
namespace {

enum { ID_START = 201, ID_HEARD = 202, ID_APPLY = 203, ID_TIMER = 1 };
constexpr int kRate = 48000;
constexpr int kOrder[kFreqCount] = { 2, 3, 4, 5, 1, 0 };     // mit 1000 Hz beginnen: gut hoerbar, zum Eingewoehnen

struct State {
    HWND dlg = nullptr, start = nullptr, heard = nullptr, status = nullptr, result = nullptr, apply = nullptr, close = nullptr;
    std::function<void(bool)> setBypass;
    bool running = false, done = false, accepted = false, finished = false;
    int step = 0;                            // 0 ... 11: erst links, dann rechts
    int silence = 0;                         // Pause vor dem Ton in Samples
    double thr[2][kFreqCount] = {};
    int gain[2][kFreqCount] = {};
    HWAVEOUT out = nullptr;
    WAVEHDR hdr{};
    std::vector<float> buf;                  // Stereo, verschachtelt
};
State* g_st = nullptr;

void StopTone()
{
    State& st = *g_st;
    if (!st.out) return;
    waveOutReset(st.out);
    waveOutUnprepareHeader(st.out, &st.hdr, sizeof st.hdr);
    waveOutClose(st.out);
    st.out = nullptr;
}

// Ein Ton am Stueck: zufaellige Pause, dann pulsierender Sinus, der gleichmaessig lauter wird
bool PlayTone(int ear, int hz)
{
    State& st = *g_st;
    StopTone();
    st.silence = kRate / 2 + std::rand() % kRate;
    const int len = static_cast<int>((kStopDb - kStartDb) / kRisePerSec * kRate) + 2 * kRate;
    st.buf.assign(2 * static_cast<size_t>(st.silence + len), 0.0f);
    const int period = kRate * 2 / 5, on = kRate / 4, fade = kRate / 50;
    for (int n = 0; n < len; ++n) {
        const int p = n % period;
        if (p >= on) continue;
        const double env = std::min({ 1.0, static_cast<double>(p) / fade, static_cast<double>(on - p) / fade });
        const double db = std::min(kStopDb, kStartDb + kRisePerSec * n / kRate);
        st.buf[2 * static_cast<size_t>(st.silence + n) + ear] = static_cast<float>(env * std::pow(10.0, db / 20.0) * std::sin(6.283185307179586 * hz * n / kRate));
    }
    WAVEFORMATEX f{};
    f.wFormatTag = 3;                        // IEEE-Float: auch sehr leise Toene bleiben sauber
    f.nChannels = 2;
    f.nSamplesPerSec = kRate;
    f.wBitsPerSample = 32;
    f.nBlockAlign = 8;
    f.nAvgBytesPerSec = kRate * 8;
    if (waveOutOpen(&st.out, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) { st.out = nullptr; return false; }
    st.hdr = {};
    st.hdr.lpData = reinterpret_cast<LPSTR>(st.buf.data());
    st.hdr.dwBufferLength = static_cast<DWORD>(st.buf.size() * sizeof(float));
    if (waveOutPrepareHeader(st.out, &st.hdr, sizeof st.hdr) != MMSYSERR_NOERROR || waveOutWrite(st.out, &st.hdr, sizeof st.hdr) != MMSYSERR_NOERROR) { StopTone(); return false; }
    return true;
}

long long PlayedSamples()
{
    MMTIME t{};
    t.wType = TIME_SAMPLES;
    if (!g_st->out || waveOutGetPosition(g_st->out, &t, sizeof t) != MMSYSERR_NOERROR) return 0;
    return t.wType == TIME_BYTES ? t.u.cb / 8 : t.u.sample;
}

void Status(const std::wstring& t) { SetWindowTextW(g_st->status, t.c_str()); }

void Update()
{
    State& st = *g_st;
    SetWindowTextW(st.start, st.running ? L"Abbrechen" : (st.finished ? L"Test wiederholen" : L"Test starten"));
    EnableWindow(st.heard, st.running);
    EnableWindow(st.apply, st.finished && !st.running);
}

void EndRun(const wchar_t* why)
{
    State& st = *g_st;
    if (!st.running) return;
    StopTone();
    st.running = false;
    if (st.setBypass) st.setBypass(false);
    Status(why);
    Update();
}

void NextTone()
{
    State& st = *g_st;
    const int ear = st.step / kFreqCount, i = kOrder[st.step % kFreqCount];
    if (!PlayTone(ear, kFreqs[i])) { EndRun(L"Der Ton konnte nicht abgespielt werden. Ist ein Ausgabegerät angeschlossen?"); return; }
    Status(L"Ton " + std::to_wstring(st.step + 1) + L" von " + std::to_wstring(2 * kFreqCount) + L" – " + (ear ? L"rechtes" : L"linkes") +
           L" Ohr. Sobald du ihn hörst: Leertaste.");
    SetFocus(st.heard);
}

std::wstring Describe()
{
    State& st = *g_st;
    std::wstring t = L"Deine Kurve in dB (250, 500, 1k, 2k, 4k, 8k Hz):\r\n";
    for (int e = 0; e < 2; ++e) {
        t += e ? L"Rechts:   " : L"Links:   ";
        for (int i = 0; i < kFreqCount; ++i) {
            const int g = st.gain[e][i];
            t += (g > 0 ? L"+" : L"") + std::to_wstring(g) + (i + 1 < kFreqCount ? L",   " : L"\r\n");
        }
    }
    return t + L"Nach dem Übernehmen mit „A/B halten“ vergleichen.";
}

// Ton gehoert (oder bis zur Obergrenze nicht gehoert): Pegel merken, naechster Ton
void Record(double db)
{
    State& st = *g_st;
    st.thr[st.step / kFreqCount][kOrder[st.step % kFreqCount]] = db;
    if (++st.step < 2 * kFreqCount) { NextTone(); return; }
    Gains(st.thr, st.gain);
    st.finished = true;
    EndRun(L"Fertig.");
    SetWindowTextW(st.result, Describe().c_str());
}

void Heard()
{
    State& st = *g_st;
    if (!st.running) return;
    const long long n = PlayedSamples() - st.silence;
    if (n <= 0) { Status(L"Da war noch kein Ton – bitte erst drücken, wenn du ihn hörst."); return; }
    Record(std::min(kStopDb, kStartDb + kRisePerSec * static_cast<double>(n) / kRate));
}

LRESULT CALLBACK DlgProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (!g_st) return DefWindowProcW(h, m, w, l);
    State& st = *g_st;
    switch (m)
    {
    case WM_COMMAND:
        if (LOWORD(w) == ID_START) {
            if (st.running) { EndRun(L"Abgebrochen."); return 0; }
            st.running = true;
            st.finished = false;
            st.step = 0;
            SetWindowTextW(st.result, L"");
            if (st.setBypass) st.setBypass(true);
            Update();
            NextTone();
        }
        else if (LOWORD(w) == ID_HEARD) Heard();
        else if (LOWORD(w) == ID_APPLY && st.finished && !st.running) { st.accepted = true; st.done = true; }
        else if (LOWORD(w) == IDCANCEL) st.done = true;
        return 0;
    case WM_TIMER:
        if (st.running && (st.hdr.dwFlags & WHDR_DONE)) Record(kStopDb);
        return 0;
    case WM_CLOSE:
        st.done = true;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace

bool RunHearingDialog(HWND owner, HFONT font, UINT dpi, const std::function<void(bool)>& setBypass, int (&gain)[2][kFreqCount])
{
    static bool registered = false;
    const wchar_t* cls = L"DuncansEqHearingTest";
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
    st.setBypass = setBypass;
    g_st = &st;
    const int d = dpi ? static_cast<int>(dpi) : 96;
    auto px = [d](int v) { return MulDiv(v, d, 96); };
    RECT rc{ 0, 0, px(560), px(430) };
    AdjustWindowRectEx(&rc, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    RECT orc{};
    GetWindowRect(owner, &orc);
    const int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    const int x = orc.left + ((orc.right - orc.left) - ww) / 2, y = std::max<int>(0, orc.top + ((orc.bottom - orc.top) - wh) / 2);
    HINSTANCE inst = GetModuleHandleW(nullptr);
    st.dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, cls, L"Hörtest – Kurve für dein Gehör", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                             x, y, ww, wh, owner, nullptr, inst, nullptr);
    if (!st.dlg) { g_st = nullptr; return false; }
    auto mk = [&](const wchar_t* c, const wchar_t* t, DWORD style, int cx, int cy, int cw, int ch, int id) {
        HWND c2 = CreateWindowExW(0, c, t, WS_CHILD | WS_VISIBLE | style, px(cx), px(cy), px(cw), px(ch), st.dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
        SendMessageW(c2, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return c2;
    };
    mk(L"STATIC", L"So geht's: Kopfhörer aufsetzen (links und rechts richtig herum), ruhiger Raum, Windows-Lautstärke wie beim Musikhören "
                  L"und während des Tests nicht ändern. Jeder Ton beginnt unhörbar leise und wird lauter. Drücke die Leertaste, sobald du ihn gerade so hörst. "
                  L"Dauer etwa 3 Minuten. Das ist keine medizinische Messung und ersetzt keinen Hörtest beim Arzt.",
       SS_LEFT, 16, 12, 528, 104, 0);
    st.start = mk(L"BUTTON", L"Test starten", WS_TABSTOP | BS_PUSHBUTTON, 16, 122, 160, 32, ID_START);
    st.status = mk(L"STATIC", L"Bereit.", SS_LEFT, 16, 166, 528, 40, 0);
    st.heard = mk(L"BUTTON", L"Ich höre den Ton (Leertaste)", WS_TABSTOP | BS_PUSHBUTTON, 16, 210, 528, 64, ID_HEARD);
    st.result = mk(L"STATIC", L"", SS_LEFT, 16, 286, 528, 90, 0);
    st.apply = mk(L"BUTTON", L"Kurve übernehmen", WS_TABSTOP | BS_PUSHBUTTON, 280, 384, 168, 32, ID_APPLY);
    st.close = mk(L"BUTTON", L"Schließen", WS_TABSTOP | BS_PUSHBUTTON, 456, 384, 88, 32, IDCANCEL);
    Update();
    EnableWindow(owner, FALSE);
    SetFocus(st.start);
    SetTimer(st.dlg, ID_TIMER, 200, nullptr);
    MSG msg;
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        if (!IsDialogMessageW(st.dlg, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EndRun(L"");
    EnableWindow(owner, TRUE);
    DestroyWindow(st.dlg);
    SetForegroundWindow(owner);
    g_st = nullptr;
    if (st.accepted)
        for (int e = 0; e < 2; ++e)
            for (int i = 0; i < kFreqCount; ++i)
                gain[e][i] = st.gain[e][i];
    return st.accepted;
}

}  // namespace hear
