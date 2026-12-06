#include "RoomMeasure.h"

#include <audioclient.h>
#include <propkeydef.h>
#include <propsys.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ks.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <mmsystem.h>

#include <algorithm>
#include <cstring>
#include <future>
#include <mutex>
#include <thread>
#include <vector>

namespace room {
namespace {

IMMDevice* FindCaptureByName(IMMDeviceEnumerator* en, const std::wstring& name)
{
    IMMDeviceCollection* col = nullptr;
    UINT n = 0;
    IMMDevice* found = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col)) && col && SUCCEEDED(col->GetCount(&n))) {
        for (UINT i = 0; i < n && !found; ++i) {
            IMMDevice* dev = nullptr;
            if (FAILED(col->Item(i, &dev)) || !dev) continue;
            IPropertyStore* store = nullptr;
            bool match = false;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &store)) && store) {
                PROPVARIANT v;
                PropVariantInit(&v);
                if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) match = name == v.pwszVal;
                PropVariantClear(&v);
                store->Release();
            }
            if (match) found = dev; else dev->Release();
        }
    }
    if (col) col->Release();
    return found;
}

// Nimmt auf einem Mikrofon (oder dem Ausgang) auf und liefert Mono-Abtastwerte
class Recorder {
public:
    ~Recorder() { Stop(); }

    bool Start(const std::wstring& mic, bool loopback, std::wstring& error)
    {
        std::promise<std::wstring> ready;
        std::future<std::wstring> f = ready.get_future();
        stop_ = false;
        th_ = std::thread([this, mic, loopback, &ready] { Run(mic, loopback, ready); });
        error = f.get();
        if (!error.empty()) { th_.join(); return false; }
        return true;
    }

    void Stop()
    {
        stop_ = true;
        if (th_.joinable()) th_.join();
    }

    std::vector<float> Samples()
    {
        std::lock_guard<std::mutex> lk(mu_);
        return data_;
    }

    double Rate() const { return rate_; }

private:
    void Run(std::wstring mic, bool loopback, std::promise<std::wstring>& ready)
    {
        const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IMMDeviceEnumerator* en = nullptr;
        IMMDevice* dev = nullptr;
        IAudioClient* client = nullptr;
        IAudioCaptureClient* cap = nullptr;
        WAVEFORMATEX* fmt = nullptr;
        std::wstring err;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) || !en)
            err = L"Die Audio-Schnittstelle von Windows ist nicht erreichbar.";
        if (err.empty()) {
            if (loopback) en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
            else {
                if (!mic.empty()) dev = FindCaptureByName(en, mic);
                if (!dev) en->GetDefaultAudioEndpoint(eCapture, eConsole, &dev);
            }
            if (!dev) err = L"Es wurde kein Mikrofon gefunden. Bitte eines anschließen und in den Windows-Einstellungen als Aufnahmegerät aktivieren.";
        }
        bool isFloat = false;
        int ch = 1, bits = 16;
        if (err.empty()) {
            if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client))) || !client || FAILED(client->GetMixFormat(&fmt)) || !fmt)
                err = L"Das Mikrofon lässt sich nicht öffnen (wird es von einem anderen Programm exklusiv benutzt?).";
        }
        if (err.empty()) {
            isFloat = fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
            if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && fmt->cbSize >= 22)
                isFloat = IsEqualGUID(reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(fmt)->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) != 0;
            ch = std::max<int>(1, fmt->nChannels);
            bits = fmt->wBitsPerSample;
            const bool supported = isFloat ? bits == 32 : (bits == 16 || bits == 24 || bits == 32);
            if (!supported) err = L"Das Mikrofon liefert ein Format, das hier nicht unterstützt wird.";
        }
        if (err.empty()) {
            rate_ = fmt->nSamplesPerSec;
            if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0, 2000000, 0, fmt, nullptr)) ||
                FAILED(client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&cap))) || !cap || FAILED(client->Start()))
                err = L"Die Aufnahme konnte nicht gestartet werden. In den Windows-Datenschutz-Einstellungen muss der Zugriff auf das Mikrofon erlaubt sein.";
        }
        ready.set_value(err);
        if (err.empty()) {
            LARGE_INTEGER freq, t0;
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&t0);
            size_t total = 0;
            while (!stop_) {
                Sleep(10);
                bool gotAny = false;
                UINT32 packet = 0;
                while (SUCCEEDED(cap->GetNextPacketSize(&packet)) && packet > 0) {
                    BYTE* data = nullptr;
                    UINT32 frames = 0;
                    DWORD flags = 0;
                    if (FAILED(cap->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
                    std::vector<float> mono(frames, 0.f);
                    if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                        for (UINT32 i = 0; i < frames; ++i) {
                            float sum = 0;
                            for (int c = 0; c < ch; ++c) {
                                const BYTE* p = data + (static_cast<size_t>(i) * ch + c) * (bits / 8);
                                if (isFloat) { float f; std::memcpy(&f, p, 4); sum += f; }
                                else if (bits == 16) { short s; std::memcpy(&s, p, 2); sum += s / 32768.f; }
                                else if (bits == 24) { int s = (p[0] << 8) | (p[1] << 16) | (p[2] << 24); sum += static_cast<float>(s / 2147483648.0); }
                                else { int s; std::memcpy(&s, p, 4); sum += static_cast<float>(s / 2147483648.0); }
                            }
                            mono[i] = sum / static_cast<float>(ch);
                        }
                    }
                    cap->ReleaseBuffer(frames);
                    gotAny = true;
                    std::lock_guard<std::mutex> lk(mu_);
                    data_.insert(data_.end(), mono.begin(), mono.end());
                    total = data_.size();
                }
                if (loopback && !gotAny) {                       // Loopback liefert bei Stille keine Pakete: mit Nullen auf die Uhrzeit auffuellen
                    LARGE_INTEGER now;
                    QueryPerformanceCounter(&now);
                    const double el = static_cast<double>(now.QuadPart - t0.QuadPart) / static_cast<double>(freq.QuadPart);
                    const size_t expected = static_cast<size_t>(el * rate_);
                    if (expected > total + static_cast<size_t>(0.02 * rate_)) {
                        std::lock_guard<std::mutex> lk(mu_);
                        data_.resize(expected, 0.f);
                        total = expected;
                    }
                }
            }
            client->Stop();
        }
        if (cap) cap->Release();
        if (fmt) CoTaskMemFree(fmt);
        if (client) client->Release();
        if (dev) dev->Release();
        if (en) en->Release();
        if (SUCCEEDED(init)) CoUninitialize();
    }

    std::thread th_;
    std::atomic<bool> stop_{ false };
    std::mutex mu_;
    std::vector<float> data_;
    std::atomic<double> rate_{ 0.0 };
};

void Put32(std::string& s, unsigned v) { for (int i = 0; i < 4; ++i) s += static_cast<char>((v >> (8 * i)) & 0xFF); }
void Put16(std::string& s, unsigned v) { for (int i = 0; i < 2; ++i) s += static_cast<char>((v >> (8 * i)) & 0xFF); }

// Wartet sec Sekunden und meldet dabei den Fortschritt von p0 bis p1; false bei Abbruch
bool Wait(double sec, std::atomic<bool>& cancel, const ProgressFn& progress, int p0, int p1, const std::wstring& text)
{
    const DWORD t0 = GetTickCount();
    for (;;) {
        if (cancel) return false;
        const double el = (GetTickCount() - t0) / 1000.0;
        if (el >= sec) break;
        progress(p0 + static_cast<int>((p1 - p0) * el / sec), text);
        Sleep(60);
    }
    progress(p1, text);
    return true;
}

}  // namespace

std::string SweepWav(double amp, bool left)
{
    const int fs = 48000;
    const std::vector<float> sw = MakeSweep(fs, kSweepSec, kF1, kF2, amp);
    const size_t tail = static_cast<size_t>(0.4 * fs), frames = sw.size() + tail;
    std::string w;
    w += "RIFF";
    Put32(w, static_cast<unsigned>(36 + frames * 4));
    w += "WAVEfmt ";
    Put32(w, 16); Put16(w, 1); Put16(w, 2); Put32(w, fs); Put32(w, fs * 4); Put16(w, 4); Put16(w, 16);
    w += "data";
    Put32(w, static_cast<unsigned>(frames * 4));
    for (size_t i = 0; i < frames; ++i) {
        const short v = i < sw.size() ? static_cast<short>(std::lround(sw[i] * 32767.0)) : 0;
        Put16(w, static_cast<unsigned short>(left ? v : 0));
        Put16(w, static_cast<unsigned short>(left ? 0 : v));
    }
    return w;
}

Outcome RunMeasurement(const Options& opt, const ProgressFn& progress, std::atomic<bool>& cancel)
{
    Outcome out;
    std::vector<std::vector<double>> chans;
    double snrMin = 1e9, peakMax = 0, fsRec = 0;
    std::vector<double> chanSnr;
    for (int ch = 0; ch < 2; ++ch) {
        const int base = ch * 47;
        const std::wstring who = ch == 0 ? L"Linker Lautsprecher" : L"Rechter Lautsprecher";
        progress(base + 1, who + L": Aufnahme startet …");
        Recorder rec;
        std::wstring err;
        if (!rec.Start(opt.micName, opt.loopback, err)) { out.problem = err; return out; }
        if (!Wait(kLeadSec, cancel, progress, base + 2, base + 6, who + L": Stille aufnehmen …")) { out.problem = L"Abgebrochen."; return out; }
        const std::string wav = SweepWav(opt.amp > 0 ? opt.amp : (opt.loopback ? 0.02 : 0.1), ch == 0);   // Mikrofon: -20 dBFS (laut genug, schonend fuer Lautsprecher); Selbsttest ueber den Ausgang: sehr leise
        PlaySoundW(reinterpret_cast<LPCWSTR>(wav.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
        const bool waited = Wait(kSweepSec + 1.5, cancel, progress, base + 6, base + 44, who + L": Sweep läuft …");
        PlaySoundW(nullptr, nullptr, 0);
        rec.Stop();
        if (!waited) { out.problem = L"Abgebrochen."; return out; }
        const std::vector<float> samples = rec.Samples();
        const double fs = rec.Rate();
        if (fs < 8000.0 || samples.empty()) { out.problem = L"Es kam keine Aufnahme zustande."; return out; }
        if (ch == 1 && std::fabs(fs - fsRec) > 1.0) { out.problem = L"Die Abtastrate des Mikrofons hat sich während der Messung geändert."; return out; }
        fsRec = fs;
        std::vector<double> db;
        std::string problem;
        double snr = 0, pk = 0;
        if (!MeasureSweep(samples, fs, db, problem, snr, pk, kSweepSec, opt.minSnrDb)) {
            std::wstring w(problem.begin(), problem.end());
            // die Meldungen enthalten Umlaute (UTF-8): richtig umwandeln
            const int n = MultiByteToWideChar(CP_UTF8, 0, problem.c_str(), static_cast<int>(problem.size()), nullptr, 0);
            w.assign(static_cast<size_t>(n), L' ');
            MultiByteToWideChar(CP_UTF8, 0, problem.c_str(), static_cast<int>(problem.size()), &w[0], n);
            out.problem = who + L": " + w;
            out.result.snrDb = snr;                                  // fuer die Fehlersuche: Abstand zum Grundrauschen und Spitze der Aufnahme
            out.result.peak = pk;
            return out;
        }
        chanSnr.push_back(snr);
        snrMin = std::min(snrMin, snr);
        peakMax = std::max(peakMax, pk);
        chans.push_back(db);
        if (ch == 0 && !Wait(0.4, cancel, progress, base + 45, base + 47, L"Pause …")) { out.problem = L"Abgebrochen."; return out; }
    }
    progress(97, L"Korrektur wird berechnet …");
    out.result = Combine(chans, fsRec, snrMin, peakMax, opt.mode);
    out.result.chanSnrDb = chanSnr;
    out.ok = out.result.ok;
    if (!out.ok) out.problem = L"Die Auswertung ist fehlgeschlagen.";
    progress(100, L"Fertig");
    return out;
}

}  // namespace room
