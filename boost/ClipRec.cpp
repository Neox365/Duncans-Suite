#include "ClipRec.h"
#include "ClipAudio.h"

#include <d3d11.h>
#include <d3d10.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <shlobj.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace cliprec {

int SegmentsToKeep(int seconds, int segmentSeconds)
{
    seconds = std::clamp(seconds, kMinSeconds, kMaxSeconds);
    segmentSeconds = std::max(1, segmentSeconds);
    return (seconds + segmentSeconds - 1) / segmentSeconds + 1;
}

int AutoBitrateKbps(int width, int height, int fps)
{
    const double bits = static_cast<double>(width) * height * std::max(1, fps) * 0.1;
    return std::clamp(static_cast<int>(bits / 1000.0), 3000, 25000);
}

std::wstring ClipFileName(const SYSTEMTIME& t)
{
    wchar_t b[64];
    swprintf(b, 64, L"Clip_%04d-%02d-%02d_%02d-%02d-%02d.mp4", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return b;
}

std::wstring DefaultClipDir()
{
    wchar_t p[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_MYVIDEO, nullptr, SHGFP_TYPE_CURRENT, p)) || !p[0])
        return L"";
    return std::wstring(p) + L"\\Boost-Clips";
}

namespace {

constexpr LONGLONG kSecond = 10000000LL;     // Media-Foundation-Zeit: 100 ns

std::wstring TempBase()
{
    wchar_t t[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, t);
    return std::wstring(t) + L"DuncansBoostClips";
}

void MakeDirs(const std::wstring& dir) { SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr); }

// Ein laufender Abschnitt: Sink-Writer, der Rohbilder (RGB32) in H.264/MP4 verwandelt
struct SegmentWriter {
    ComPtr<IMFSinkWriter> w;
    DWORD audioStream = 0;
    bool hasAudio = false;
    std::wstring path;
    LONGLONG start = -1;       // Zeit des ersten Bildes
    bool ok = false;
};

bool OpenSegment(SegmentWriter& s, const std::wstring& path, UINT w, UINT h, int fps, int kbps, bool audio, IMFDXGIDeviceManager* mgr = nullptr)
{
    s = SegmentWriter();
    s.path = path;
    ComPtr<IMFAttributes> at;
    if (FAILED(MFCreateAttributes(&at, 5))) return false;
    at->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    if (mgr) at->SetUnknown(MF_SINK_WRITER_D3D_MANAGER, mgr);          // Bilder bleiben auf der Grafikkarte: Umrechnen und Kodieren dort
    at->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    if (FAILED(MFCreateSinkWriterFromURL(path.c_str(), nullptr, at.Get(), &s.w))) return false;

    ComPtr<IMFMediaType> out;
    if (FAILED(MFCreateMediaType(&out))) return false;
    out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    out->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(kbps) * 1000);
    out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    out->SetUINT32(MF_MT_MPEG2_PROFILE, 77);                 // eAVEncH264VProfile_Main
    MFSetAttributeSize(out.Get(), MF_MT_FRAME_SIZE, w, h);
    MFSetAttributeRatio(out.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(fps), 1);
    MFSetAttributeRatio(out.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    DWORD stream = 0;
    if (FAILED(s.w->AddStream(out.Get(), &stream))) return false;

    ComPtr<IMFMediaType> in;
    if (FAILED(MFCreateMediaType(&in))) return false;
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    in->SetUINT32(MF_MT_DEFAULT_STRIDE, w * 4);              // positiv: Bild liegt von oben nach unten
    MFSetAttributeSize(in.Get(), MF_MT_FRAME_SIZE, w, h);
    MFSetAttributeRatio(in.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(fps), 1);
    MFSetAttributeRatio(in.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    if (FAILED(s.w->SetInputMediaType(stream, in.Get(), nullptr))) return false;
    if (audio) {                                                     // zweite Spur: AAC (192 kbit/s) aus 16-Bit-PCM bei 48 kHz, Stereo
        ComPtr<IMFMediaType> ao;
        if (FAILED(MFCreateMediaType(&ao))) return false;
        ao->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        ao->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
        ao->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        ao->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kAudioRate);
        ao->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
        ao->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);
        ao->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0);
        ao->SetUINT32(MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0x29);
        if (FAILED(s.w->AddStream(ao.Get(), &s.audioStream))) return false;
        ComPtr<IMFMediaType> ai;
        if (FAILED(MFCreateMediaType(&ai))) return false;
        ai->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        ai->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        ai->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        ai->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kAudioRate);
        ai->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
        ai->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        ai->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kAudioRate * 4);
        if (FAILED(s.w->SetInputMediaType(s.audioStream, ai.Get(), nullptr))) return false;
        s.hasAudio = true;
    }
    if (FAILED(s.w->BeginWriting())) return false;
    s.ok = true;
    return true;
}

bool WriteFrame(SegmentWriter& s, const std::vector<BYTE>& bgra, UINT w, UINT h, LONGLONG now, LONGLONG frameDur)
{
    if (!s.ok) return false;
    if (s.start < 0) s.start = now;
    const DWORD len = w * h * 4;
    ComPtr<IMFMediaBuffer> buf;
    if (FAILED(MFCreateMemoryBuffer(len, &buf))) return false;
    BYTE* dst = nullptr;
    if (FAILED(buf->Lock(&dst, nullptr, nullptr))) return false;
    std::memcpy(dst, bgra.data(), len);
    buf->Unlock();
    buf->SetCurrentLength(len);
    ComPtr<IMFSample> smp;
    if (FAILED(MFCreateSample(&smp))) return false;
    smp->AddBuffer(buf.Get());
    smp->SetSampleTime(now - s.start);
    smp->SetSampleDuration(frameDur);
    return SUCCEEDED(s.w->WriteSample(0, smp.Get()));
}

// Ein Bild, das als Textur auf der Grafikkarte liegt (kein Kopieren in den Arbeitsspeicher)
bool WriteFrameGpu(SegmentWriter& s, ID3D11Texture2D* tex, LONGLONG now, LONGLONG frameDur)
{
    if (!s.ok) return false;
    if (s.start < 0) s.start = now;
    ComPtr<IMFMediaBuffer> buf;
    if (FAILED(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), tex, 0, FALSE, &buf))) return false;
    ComPtr<IMF2DBuffer> b2;
    DWORD len = 0;
    if (SUCCEEDED(buf.As(&b2)) && SUCCEEDED(b2->GetContiguousLength(&len)) && len) buf->SetCurrentLength(len);
    ComPtr<IMFSample> smp;
    if (FAILED(MFCreateSample(&smp))) return false;
    smp->AddBuffer(buf.Get());
    smp->SetSampleTime(now - s.start);
    smp->SetSampleDuration(frameDur);
    return SUCCEEDED(s.w->WriteSample(0, smp.Get()));
}

bool WriteAudio(SegmentWriter& s, const short* pcm, size_t frames, LONGLONG rel)
{
    if (!s.ok || !s.hasAudio || rel < 0) return false;
    const DWORD len = static_cast<DWORD>(frames * 4);
    ComPtr<IMFMediaBuffer> buf;
    if (FAILED(MFCreateMemoryBuffer(len, &buf))) return false;
    BYTE* dst = nullptr;
    if (FAILED(buf->Lock(&dst, nullptr, nullptr))) return false;
    std::memcpy(dst, pcm, len);
    buf->Unlock();
    buf->SetCurrentLength(len);
    ComPtr<IMFSample> smp;
    if (FAILED(MFCreateSample(&smp))) return false;
    smp->AddBuffer(buf.Get());
    smp->SetSampleTime(rel);
    smp->SetSampleDuration(static_cast<LONGLONG>(frames) * kSecond / kAudioRate);
    return SUCCEEDED(s.w->WriteSample(s.audioStream, smp.Get()));
}

void CloseSegment(SegmentWriter& s)
{
    if (s.w) s.w->Finalize();
    s.w.Reset();
    s.ok = false;
}

// Ist der Strom mit diesem Index der Ton? (Video hat im Abschnitt den Index 0, Ton den Index 1)
bool IsAudioIndex(IMFSourceReader* r, DWORD idx)
{
    ComPtr<IMFMediaType> t;
    if (FAILED(r->GetCurrentMediaType(idx, &t)) && FAILED(r->GetNativeMediaType(idx, 0, &t))) return false;
    GUID major{};
    return SUCCEEDED(t->GetGUID(MF_MT_MAJOR_TYPE, &major)) && major == MFMediaType_Audio;
}

// Haengt fertige Abschnitte (H.264 unveraendert, ohne neu zu kodieren) zu einer Datei zusammen
bool Remux(const std::vector<std::wstring>& segs, const std::wstring& out, std::wstring& err)
{
    ComPtr<IMFSinkWriter> w;
    LONGLONG offset = 0;
    bool wrote = false;
    DWORD audioOut = 0;
    bool haveAudioOut = false;
    for (const std::wstring& path : segs) {
        ComPtr<IMFSourceReader> r;
        if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &r))) continue;   // unlesbarer Abschnitt: ueberspringen
        r->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
        r->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
        const bool segAudio = SUCCEEDED(r->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE));
        if (!w) {
            ComPtr<IMFMediaType> nat;
            if (FAILED(r->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &nat))) continue;
            ComPtr<IMFAttributes> at;
            MFCreateAttributes(&at, 1);
            if (at) at->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
            if (FAILED(MFCreateSinkWriterFromURL(out.c_str(), nullptr, at.Get(), &w))) { err = L"Die Zieldatei konnte nicht angelegt werden."; return false; }
            DWORD stream = 0;
            if (FAILED(w->AddStream(nat.Get(), &stream)) || FAILED(w->SetInputMediaType(stream, nat.Get(), nullptr))) {
                err = L"Der Videoabschnitt passt nicht zusammen.";
                return false;
            }
            ComPtr<IMFMediaType> anat;
            if (segAudio && SUCCEEDED(r->GetNativeMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &anat))) {
                if (SUCCEEDED(w->AddStream(anat.Get(), &audioOut)) && SUCCEEDED(w->SetInputMediaType(audioOut, anat.Get(), nullptr))) haveAudioOut = true;
            }
            if (FAILED(w->BeginWriting())) { err = L"Der Videoabschnitt passt nicht zusammen."; return false; }
        }
        LONGLONG segEnd = 0;
        int openStreams = segAudio ? 2 : 1;
        for (;;) {
            DWORD idx = 0, flags = 0;
            ComPtr<IMFSample> smp;
            if (FAILED(r->ReadSample(MF_SOURCE_READER_ANY_STREAM, 0, &idx, &flags, nullptr, &smp))) break;
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { if (--openStreams <= 0) break; continue; }     // jede Spur meldet ihr Ende einzeln
            if (!smp) continue;
            const bool isAudio = segAudio && IsAudioIndex(r.Get(), idx);
            if (isAudio && !haveAudioOut) continue;
            LONGLONG t = 0, d = 0;
            smp->GetSampleTime(&t);
            smp->GetSampleDuration(&d);
            if (d <= 0) d = kSecond / 30;
            segEnd = std::max(segEnd, t + d);
            smp->SetSampleTime(t + offset);
            {   // Dekodierzeit (DTS) mitverschieben, sonst verwirft der MP4-Schreiber spaetere Abschnitte (Zeit laeuft rueckwaerts)
                UINT64 dts = 0;
                if (SUCCEEDED(smp->GetUINT64(MFSampleExtension_DecodeTimestamp, &dts))) smp->SetUINT64(MFSampleExtension_DecodeTimestamp, dts + static_cast<UINT64>(offset));
            }
            if (FAILED(w->WriteSample(isAudio ? audioOut : 0, smp.Get()))) { err = L"Beim Schreiben der Datei ist ein Fehler aufgetreten."; return false; }
            wrote = true;
        }
        offset += segEnd;
    }
    if (!w || !wrote) { err = L"Es ist noch nichts aufgenommen."; return false; }
    if (FAILED(w->Finalize())) { err = L"Die Datei konnte nicht abgeschlossen werden."; return false; }
    return true;
}

}  // namespace

struct Recorder::Impl {
    Options o;
    std::atomic<bool> stop{ false }, running{ false };
    std::thread th;
    std::mutex mu;                           // schuetzt segs, problem, pending, Speicher-Handshake
    std::deque<std::wstring> segs;           // fertige Abschnitte, aelteste zuerst
    std::vector<std::wstring> pendingDelete; // Abschnitte, die gerade gelesen werden und danach geloescht werden
    int saving = 0;
    std::wstring problem;
    std::atomic<unsigned> frames{ 0 };
    HANDLE saveReq = nullptr, saveDone = nullptr, ready = nullptr;
    std::wstring startErr;
    bool startOk = false;
    std::wstring tmp;
    unsigned segCounter = 0;
    UINT width = 0, height = 0;
    AudioSource sys, mic;
    bool useSys = false, useMic = false;
    LONGLONG audioWritten = 0;          // bisher erzeugte Frames (48 kHz) seit Start
    LONGLONG audioBoundary = 0;         // Zeit (100 ns), bis zu der der Ton schon in Abschnitte geschrieben wurde

    // Desktop Duplication
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIOutputDuplication> dup;
    ComPtr<ID3D11Texture2D> staging;
    UINT stW = 0, stH = 0;
    // Grafikkarten-Weg: Ring aus Texturen (das Bild wird per CopyResource dorthin kopiert) und Geraete-Verwalter fuer den Kodierer
    ComPtr<IMFDXGIDeviceManager> mgr;
    std::vector<ComPtr<ID3D11Texture2D>> ring;
    size_t ringPos = 0;
    ComPtr<ID3D11Texture2D> lastTex;
    bool evenDims = false;
    bool gpuMode = false;
    int gpuFails = 0;
    static constexpr size_t kRing = 8;

    bool InitGpuManager()
    {
        mgr.Reset(); ring.clear(); lastTex.Reset(); ringPos = 0;
        if (!dev || !evenDims) return false;
        UINT token = 0;
        if (FAILED(MFCreateDXGIDeviceManager(&token, &mgr))) { mgr.Reset(); return false; }
        if (FAILED(mgr->ResetDevice(dev.Get(), token))) { mgr.Reset(); return false; }
        return true;
    }

    // Neues Bild holen und auf der Grafikkarte in lastTex ablegen. 1 neues Bild, 0 keines, -1 Duplication verloren, -2 Weg nicht moeglich (zurueck zum Arbeitsspeicher)
    int GrabGpu()
    {
        if (!dup) return -1;                 // Neuverbinden ist gescheitert (z. B. Administrator-Rueckfrage oder Sperrbildschirm): spaeter erneut versuchen
        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> res;
        const HRESULT hr = dup->AcquireNextFrame(0, &info, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return 0;
        if (FAILED(hr)) return -1;
        int result = 0;
        if (info.LastPresentTime.QuadPart != 0) {
            ComPtr<ID3D11Texture2D> tex;
            if (SUCCEEDED(res.As(&tex))) {
                D3D11_TEXTURE2D_DESC td{};
                tex->GetDesc(&td);
                if (td.Format != DXGI_FORMAT_B8G8R8A8_UNORM || td.Width != width || td.Height != height) result = -2;
                else {
                    if (ring.size() != kRing) {
                        ring.assign(kRing, nullptr);
                        D3D11_TEXTURE2D_DESC rd = td;
                        rd.Usage = D3D11_USAGE_DEFAULT; rd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; rd.CPUAccessFlags = 0; rd.MiscFlags = 0; rd.MipLevels = 1; rd.ArraySize = 1;
                        for (auto& t : ring) if (FAILED(dev->CreateTexture2D(&rd, nullptr, &t))) { ring.clear(); break; }
                    }
                    if (ring.size() != kRing) result = -2;
                    else {
                        ID3D11Texture2D* slot = ring[ringPos].Get();
                        ringPos = (ringPos + 1) % kRing;
                        ctx->CopyResource(slot, tex.Get());
                        ctx->Flush();                                    // Befehle abschicken, bevor der Kodierer das Bild liest
                        lastTex = slot;
                        result = 1;
                    }
                }
            }
        }
        dup->ReleaseFrame();
        return result;
    }

    void SetProblem(const std::wstring& p) { std::lock_guard<std::mutex> l(mu); problem = p; }

    bool InitDuplication(std::wstring& err)
    {
        dup.Reset(); staging.Reset(); ctx.Reset(); dev.Reset();
        ComPtr<IDXGIFactory1> fac;
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(fac.GetAddressOf())))) { err = L"Die Grafikschnittstelle ist nicht verfuegbar."; return false; }
        HMONITOR primary = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        for (UINT a = 0;; ++a) {
            ComPtr<IDXGIAdapter1> ad;
            if (fac->EnumAdapters1(a, &ad) == DXGI_ERROR_NOT_FOUND) break;
            for (UINT i = 0;; ++i) {
                ComPtr<IDXGIOutput> out;
                if (ad->EnumOutputs(i, &out) == DXGI_ERROR_NOT_FOUND) break;
                DXGI_OUTPUT_DESC d{};
                out->GetDesc(&d);
                if (d.Monitor != primary) continue;
                ComPtr<ID3D11Device> device;
                ComPtr<ID3D11DeviceContext> context;
                D3D_FEATURE_LEVEL fl;
                if (FAILED(D3D11CreateDevice(ad.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &context)) &&
                    FAILED(D3D11CreateDevice(ad.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &context))) continue;
                {   // Kodierer und wir benutzen dasselbe Geraet von verschiedenen Faeden: Mehrfachzugriff absichern
                    ComPtr<ID3D10Multithread> mt;
                    if (SUCCEEDED(device.As(&mt)) && mt) mt->SetMultithreadProtected(TRUE);
                }
                ComPtr<IDXGIOutput1> o1;
                if (FAILED(out.As(&o1))) continue;
                ComPtr<IDXGIOutputDuplication> dd;
                const HRESULT hr = o1->DuplicateOutput(device.Get(), &dd);
                if (FAILED(hr)) { err = L"Der Bildschirm kann gerade nicht aufgenommen werden."; continue; }
                DXGI_OUTDUPL_DESC dd2{};
                dd->GetDesc(&dd2);
                dev = device; ctx = context; dup = dd;
                width = dd2.ModeDesc.Width & ~1u;
                height = dd2.ModeDesc.Height & ~1u;
                evenDims = (dd2.ModeDesc.Width & 1u) == 0 && (dd2.ModeDesc.Height & 1u) == 0;
                return true;
            }
        }
        if (err.empty()) err = L"Der Hauptbildschirm wurde nicht gefunden.";
        return false;
    }

    // holt (falls vorhanden) das neueste Bild in "last"; Rueckgabe: 1 neues Bild, 0 keines, -1 Duplication verloren
    int Grab(std::vector<BYTE>& last)
    {
        if (!dup) return -1;                 // Neuverbinden ist gescheitert (z. B. Administrator-Rueckfrage oder Sperrbildschirm): spaeter erneut versuchen
        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> res;
        const HRESULT hr = dup->AcquireNextFrame(0, &info, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return 0;
        if (hr == DXGI_ERROR_ACCESS_LOST) return -1;
        if (FAILED(hr)) return -1;
        int result = 0;
        if (info.LastPresentTime.QuadPart != 0) {
            ComPtr<ID3D11Texture2D> tex;
            if (SUCCEEDED(res.As(&tex))) {
                D3D11_TEXTURE2D_DESC td{};
                tex->GetDesc(&td);
                if (!staging || stW != td.Width || stH != td.Height) {
                    td.Usage = D3D11_USAGE_STAGING;
                    td.BindFlags = 0;
                    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                    td.MiscFlags = 0;
                    staging.Reset();
                    if (SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &staging))) { stW = td.Width; stH = td.Height; }
                }
                if (staging) {
                    ctx->CopyResource(staging.Get(), tex.Get());
                    D3D11_MAPPED_SUBRESOURCE m{};
                    if (SUCCEEDED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) {
                        last.resize(static_cast<size_t>(width) * height * 4);
                        for (UINT y = 0; y < height && y < stH; ++y)
                            std::memcpy(last.data() + static_cast<size_t>(y) * width * 4, static_cast<const BYTE*>(m.pData) + static_cast<size_t>(y) * m.RowPitch, static_cast<size_t>(std::min(width, stW)) * 4);
                        ctx->Unmap(staging.Get(), 0);
                        result = 1;
                    }
                }
            }
        }
        dup->ReleaseFrame();
        return result;
    }

    std::wstring SegPath() { return tmp + L"\\seg_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(segCounter++) + L".mp4"; }

    void DeleteSegment(const std::wstring& p)
    {
        if (saving > 0) pendingDelete.push_back(p);
        else DeleteFileW(p.c_str());
    }

    void FlushPending()
    {
        if (saving == 0) {
            for (const std::wstring& p : pendingDelete) DeleteFileW(p.c_str());
            pendingDelete.clear();
        }
    }

    void FinishSegment(SegmentWriter& s)
    {
        const std::wstring path = s.path;
        const bool hadFrames = s.start >= 0;
        CloseSegment(s);
        std::lock_guard<std::mutex> l(mu);
        if (hadFrames && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) segs.push_back(path);
        else DeleteFileW(path.c_str());
        const size_t keep = static_cast<size_t>(SegmentsToKeep(o.seconds, o.segmentSeconds));
        while (segs.size() > keep) { DeleteSegment(segs.front()); segs.pop_front(); }
        FlushPending();
    }

    void Run()
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        MFStartup(MF_VERSION);
        std::wstring err;
        bool ok = InitDuplication(err);
        const int fps = std::clamp(o.fps, 10, 60);
        const LONGLONG frameDur = kSecond / fps;
        int kbps = 0;
        if (ok) {
            kbps = o.bitrateKbps > 0 ? o.bitrateKbps : std::max(1500, AutoBitrateKbps(static_cast<int>(width), static_cast<int>(height), fps) * std::clamp(o.bitratePercent, 20, 200) / 100);
            SegmentWriter probe;
            const std::wstring pp = SegPath();
            if (o.gpu && InitGpuManager()) {                                        // erst der Grafikkarten-Weg; klappt der Kodierer so nicht, bleibt der alte Weg
                if (OpenSegment(probe, pp, width, height, fps, kbps, false, mgr.Get())) gpuMode = true;
                else mgr.Reset();
                CloseSegment(probe);
                DeleteFileW(pp.c_str());
            }
            if (!gpuMode) {
                const std::wstring p2 = SegPath();
                if (!OpenSegment(probe, p2, width, height, fps, kbps, false)) { ok = false; err = L"Es wurde kein Videokodierer gefunden."; }
                CloseSegment(probe);
                DeleteFileW(p2.c_str());
            }
        }
        if (ok && o.audio >= kAudioSystem) {                                  // Ton ist Zugabe: Fehler hier stoppen die Aufnahme nicht
            std::wstring ae;
            useSys = sys.Start(true, ae);
            if (!useSys) SetProblem(ae);
            if (o.audio >= kAudioSystemMic) {
                std::wstring me;
                useMic = mic.Start(false, me);
                if (!useMic) SetProblem(me);
            }
            if (useSys || useMic) {
                SegmentWriter probe;
                const std::wstring pp = SegPath();
                if (!OpenSegment(probe, pp, width, height, fps, kbps, true, gpuMode ? mgr.Get() : nullptr)) { useSys = useMic = false; SetProblem(L"Der Ton-Kodierer (AAC) fehlt; es wird ohne Ton aufgenommen."); sys.Stop(); mic.Stop(); }
                CloseSegment(probe);
                DeleteFileW(pp.c_str());
            }
        }
        startOk = ok;
        startErr = err;
        SetEvent(ready);
        if (!ok) { running = false; MFShutdown(); CoUninitialize(); return; }

        LARGE_INTEGER freq, t0;
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&t0);
        auto now = [&]() { LARGE_INTEGER c; QueryPerformanceCounter(&c); return static_cast<LONGLONG>((c.QuadPart - t0.QuadPart) * kSecond / freq.QuadPart); };

        std::vector<BYTE> last;
        bool haveFrame = false;
        const bool withAudio = useSys || useMic;
        std::vector<float> blockSys, blockMic;
        std::vector<short> pcm;
        SegmentWriter seg;
        LONGLONG next = 0, lastNewFrame = 0;
        while (!stop) {
            if (WaitForSingleObject(saveReq, 0) == WAIT_OBJECT_0) {               // Speichern: laufenden Abschnitt abschliessen
                if (seg.ok) FinishSegment(seg);
                SetEvent(saveDone);
            }
            const LONGLONG t = now();
            if (t < next) {
                const LONGLONG waitMs = (next - t) / 10000;
                Sleep(static_cast<DWORD>(std::clamp<LONGLONG>(waitMs, 1, 20)));
                continue;
            }
            next = std::max(next + frameDur, t - frameDur * 3);                    // bei Rueckstand nicht aufholen
            int g = gpuMode ? GrabGpu() : Grab(last);
            if (g == -2) {                                                         // Grafikkarten-Weg geht hier nicht (z. B. HDR): zurueck zum Arbeitsspeicher
                gpuMode = false; mgr.Reset(); ring.clear(); lastTex.Reset();
                if (seg.ok) FinishSegment(seg);
                haveFrame = false;
                continue;
            }
            if (g < 0) {                                                           // z. B. Aufloesungswechsel: neu verbinden
                if (seg.ok) FinishSegment(seg);
                std::wstring e2;
                if (!InitDuplication(e2)) { SetProblem(e2); Sleep(500); continue; }
                if ((width & ~1u) == 0) continue;
                if (gpuMode && !InitGpuManager()) gpuMode = false;                   // neues Geraet: Verwalter und Texturen neu
                SetProblem(L"");
                continue;
            }
            if (g > 0) { haveFrame = true; lastNewFrame = t; SetProblem(L""); }
            if (!haveFrame) { if (t > 3 * kSecond) SetProblem(L"Es kommen keine Bilder vom Bildschirm."); continue; }
            if (!seg.ok) {
                if (!OpenSegment(seg, SegPath(), width, height, fps, kbps, withAudio, gpuMode ? mgr.Get() : nullptr)) { SetProblem(L"Der Videokodierer konnte nicht gestartet werden."); Sleep(500); continue; }
                if (withAudio) seg.start = std::min(t, audioBoundary);             // Ton schliesst ohne Luecke an den vorigen Abschnitt an
            }
            if (gpuMode) {
                if (lastTex && WriteFrameGpu(seg, lastTex.Get(), t, frameDur)) { ++frames; gpuFails = 0; }
                else if (lastTex && ++gpuFails >= 5) {                             // der Kodierer nimmt keine Grafikkarten-Bilder an: alter Weg
                    gpuMode = false; mgr.Reset(); ring.clear(); lastTex.Reset();
                    if (seg.ok) FinishSegment(seg);
                    haveFrame = false;
                    SetProblem(L"");
                    continue;
                }
            }
            else if (last.size() == static_cast<size_t>(width) * height * 4 && WriteFrame(seg, last, width, height, t, frameDur)) ++frames;
            if (withAudio && seg.ok) {                                              // Ton bis "jetzt" in 10-ms-Bloecken nachliefern (Stille, wenn nichts kommt)
                const LONGLONG target = t * kAudioRate / kSecond;
                const size_t blk = kAudioRate / 100;
                while (audioWritten + static_cast<LONGLONG>(blk) <= target) {
                    blockSys.assign(blk * 2, 0.0f);
                    if (useSys) { std::vector<float> g; sys.Read(blk, g); std::copy(g.begin(), g.end(), blockSys.begin()); }
                    if (useMic) { std::vector<float> g; mic.Read(blk, g); if (!g.empty()) MixInto(blockSys.data(), g.data(), g.size(), 1.0f); }
                    pcm.resize(blk * 2);
                    FloatToPcm16(blockSys.data(), blk * 2, pcm.data());
                    const LONGLONG at = audioWritten * kSecond / kAudioRate;
                    if (at >= seg.start) WriteAudio(seg, pcm.data(), blk, at - seg.start);
                    audioWritten += static_cast<LONGLONG>(blk);
                    audioBoundary = audioWritten * kSecond / kAudioRate;
                }
            }
            if (seg.start >= 0 && t - seg.start >= static_cast<LONGLONG>(o.segmentSeconds) * kSecond) FinishSegment(seg);
            (void)lastNewFrame;
        }
        if (seg.ok) CloseSegment(seg);
        sys.Stop();
        mic.Stop();
        const std::wstring leftover = seg.path;
        if (!leftover.empty()) DeleteFileW(leftover.c_str());
        MFShutdown();
        CoUninitialize();
        running = false;
    }
};

Recorder::Recorder() : p(new Impl) {}
Recorder::~Recorder() { Stop(); delete p; }

bool Recorder::Running() const { return p->running; }
unsigned Recorder::FramesWritten() const { return p->frames; }

std::wstring Recorder::Problem() const
{
    std::lock_guard<std::mutex> l(p->mu);
    return p->problem;
}

bool Recorder::Start(const Options& o, std::wstring& err)
{
    if (p->running) return true;
    p->o = o;
    p->o.seconds = std::clamp(o.seconds, kMinSeconds, kMaxSeconds);
    p->o.segmentSeconds = std::clamp(o.segmentSeconds, 1, 30);
    p->tmp = o.tempDir.empty() ? TempBase() : o.tempDir;
    MakeDirs(p->tmp);
    {
        // Reste frueherer Laeufe (z. B. nach Absturz) wegraeumen
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((p->tmp + L"\\seg_*.mp4").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do { DeleteFileW((p->tmp + L"\\" + fd.cFileName).c_str()); } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    p->stop = false;
    p->frames = 0;
    p->segs.clear();
    p->problem.clear();
    p->saveReq = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    p->saveDone = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    p->ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    p->running = true;
    p->th = std::thread([this]() { p->Run(); });
    WaitForSingleObject(p->ready, 8000);
    if (!p->startOk) {
        err = p->startErr.empty() ? L"Die Aufnahme konnte nicht gestartet werden." : p->startErr;
        if (p->th.joinable()) p->th.join();
        CloseHandle(p->saveReq); CloseHandle(p->saveDone); CloseHandle(p->ready);
        p->saveReq = p->saveDone = p->ready = nullptr;
        return false;
    }
    return true;
}

void Recorder::Stop()
{
    if (!p->th.joinable()) { p->running = false; return; }
    p->stop = true;
    p->th.join();
    {
        std::lock_guard<std::mutex> l(p->mu);
        for (const std::wstring& s : p->segs) DeleteFileW(s.c_str());
        p->segs.clear();
        for (const std::wstring& s : p->pendingDelete) DeleteFileW(s.c_str());
        p->pendingDelete.clear();
    }
    for (HANDLE* h : { &p->saveReq, &p->saveDone, &p->ready })
        if (*h) { CloseHandle(*h); *h = nullptr; }
    p->running = false;
}

bool Recorder::Save(std::wstring& outFile, std::wstring& err)
{
    if (!p->running) { err = L"Die Aufnahme laeuft nicht."; return false; }
    ResetEvent(p->saveDone);
    SetEvent(p->saveReq);
    if (WaitForSingleObject(p->saveDone, 8000) != WAIT_OBJECT_0) { err = L"Die Aufnahme antwortet nicht."; return false; }
    std::vector<std::wstring> list;
    {
        std::lock_guard<std::mutex> l(p->mu);
        list.assign(p->segs.begin(), p->segs.end());
        ++p->saving;                                  // diese Abschnitte nicht loeschen, solange sie gelesen werden
    }
    // so viele Abschnitte wie fuer "seconds" noetig, von hinten gezaehlt
    const size_t need = static_cast<size_t>((p->o.seconds + p->o.segmentSeconds - 1) / p->o.segmentSeconds) + 1;
    if (list.size() > need) list.erase(list.begin(), list.end() - static_cast<std::ptrdiff_t>(need));
    std::wstring dir = p->o.outDir.empty() ? DefaultClipDir() : p->o.outDir;
    bool ok = false;
    if (dir.empty()) err = L"Der Videos-Ordner wurde nicht gefunden.";
    else if (list.empty()) err = L"Es ist noch nichts aufgenommen.";
    else {
        MakeDirs(dir);
        SYSTEMTIME st;
        GetLocalTime(&st);
        outFile = dir + L"\\" + ClipFileName(st);
        MFStartup(MF_VERSION);
        ok = Remux(list, outFile, err);
        MFShutdown();
        if (!ok) DeleteFileW(outFile.c_str());
    }
    {
        std::lock_guard<std::mutex> l(p->mu);
        --p->saving;
        p->FlushPending();
    }
    return ok;
}

}  // namespace cliprec
