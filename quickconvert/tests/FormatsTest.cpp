// Test der neuen Formate von QuickConvert: TIFF, ICO, SVG (Eingabe), PDF-Seiten als Bilder, WMA, AAC. Nur Windows, mit MSVC (SVG und PDF brauchen Direct2D und WinRT).
// Bauen: als Konsolenprogramm mit Convert.cpp und Render.cpp, Bibliotheken wie DuncansQuickConvert (windowscodecs mf mfplat mfreadwrite mfuuid d2d1 d3d11 dxgi shlwapi windowsapp).
#include <windows.h>
#include <wincodec.h>
#include <mfapi.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../Convert.h"

static int failures = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::printf("FAIL Zeile %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static std::wstring Tmp(const wchar_t* name) {
    wchar_t d[MAX_PATH];
    GetTempPathW(MAX_PATH, d);
    return std::wstring(d) + L"qcf_" + name;
}
static long long Size(const std::wstring& p) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) return -1;
    return (static_cast<long long>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
}
static std::string ReadAll(const std::wstring& p) {
    std::string out;
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return out;
    char buf[65536];
    DWORD n = 0;
    while (ReadFile(f, buf, sizeof(buf), &n, nullptr) && n) out.append(buf, n);
    CloseHandle(f);
    return out;
}
static void WriteText(const std::wstring& path, const std::string& text) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD wr = 0;
    WriteFile(f, text.data(), static_cast<DWORD>(text.size()), &wr, nullptr);
    CloseHandle(f);
}
static void Put(std::vector<BYTE>& d, int o, unsigned v, int n) { for (int i = 0; i < n; ++i) d[o + i] = static_cast<BYTE>(v >> (8 * i)); }
static void WriteSineWav(const std::wstring& path, int seconds) {
    const int rate = 44100, ch = 2, n = rate * seconds;
    std::vector<BYTE> d(44 + n * ch * 2);
    memcpy(&d[0], "RIFF", 4); Put(d, 4, 36 + n * 4, 4); memcpy(&d[8], "WAVEfmt ", 8);
    Put(d, 16, 16, 4); Put(d, 20, 1, 2); Put(d, 22, ch, 2); Put(d, 24, rate, 4); Put(d, 28, rate * 4, 4); Put(d, 32, 4, 2); Put(d, 34, 16, 2);
    memcpy(&d[36], "data", 4); Put(d, 40, n * 4, 4);
    for (int i = 0; i < n; ++i) {
        const short s = static_cast<short>(12000 * std::sin(2 * 3.14159265 * 440 * i / rate));
        Put(d, 44 + i * 4, static_cast<unsigned short>(s), 2); Put(d, 46 + i * 4, static_cast<unsigned short>(s), 2);
    }
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD wr = 0;
    WriteFile(f, d.data(), static_cast<DWORD>(d.size()), &wr, nullptr);
    CloseHandle(f);
}
static void WriteBmp(const std::wstring& path, int w, int h) {
    const int row = (w * 3 + 3) & ~3;
    std::vector<BYTE> d(54 + row * h, 0);
    d[0] = 'B'; d[1] = 'M'; Put(d, 2, static_cast<unsigned>(d.size()), 4); Put(d, 10, 54, 4); Put(d, 14, 40, 4); Put(d, 18, w, 4); Put(d, 22, h, 4);
    d[26] = 1; d[28] = 24; Put(d, 34, row * h, 4);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { BYTE* p = &d[54 + y * row + x * 3]; p[0] = static_cast<BYTE>(x * 4); p[1] = static_cast<BYTE>(y * 4); p[2] = 200; }
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD wr = 0;
    WriteFile(f, d.data(), static_cast<DWORD>(d.size()), &wr, nullptr);
    CloseHandle(f);
}

// Groesse und ein Pixel (BGRA) eines Bildes ueber WIC lesen
static bool ImageInfo(const std::wstring& path, UINT& w, UINT& h, int px, int py, BYTE bgra[4]) {
    IWICImagingFactory* f = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* cv = nullptr;
    bool ok = false;
    if (SUCCEEDED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) && SUCCEEDED(dec->GetFrame(0, &fr)) &&
        SUCCEEDED(f->CreateFormatConverter(&cv)) &&
        SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        cv->GetSize(&w, &h);
        if (px >= 0 && py >= 0 && static_cast<UINT>(px) < w && static_cast<UINT>(py) < h && bgra) {
            WICRect r = {px, py, 1, 1};
            ok = SUCCEEDED(cv->CopyPixels(&r, 4, 4, bgra));
        } else ok = true;
    }
    if (cv) cv->Release();
    if (fr) fr->Release();
    if (dec) dec->Release();
    f->Release();
    return ok;
}

static unsigned Rd(const std::string& s, size_t o, int n) { unsigned v = 0; for (int i = 0; i < n; ++i) v |= static_cast<unsigned>(static_cast<unsigned char>(s[o + i])) << (8 * i); return v; }

int main() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CHECK(conv::MediaStartup());
    std::atomic<bool> cancel{false};
    std::wstring err;

    // ---- Namen, Endungen, Stufen
    CHECK(std::wstring(conv::ImageExt(conv::ImageFmt::Tiff)) == L"tif" && std::wstring(conv::ImageExt(conv::ImageFmt::Ico)) == L"ico");
    CHECK(std::wstring(conv::AudioExt(conv::AudioFmt::Wma)) == L"wma" && std::wstring(conv::AudioExt(conv::AudioFmt::Aac)) == L"aac");
    CHECK(conv::BitrateKbps(conv::AudioFmt::Wma, 0) == 64 && conv::BitrateKbps(conv::AudioFmt::Wma, 100) == 256);
    CHECK(conv::BitrateKbps(conv::AudioFmt::Aac, 0) == 96 && conv::BitrateKbps(conv::AudioFmt::Aac, 100) == 192);
    CHECK(conv::EncoderKbpsForSize(conv::AudioFmt::Wma, 1000000, 60.0) == 128 && conv::EncoderKbpsForSize(conv::AudioFmt::Wma, 1000, 600.0) == 0);   // 1 MB in 60 s = 133 kbit/s
    CHECK(conv::KindOfFile(L"C:/x/logo.SVG") == conv::Kind::Image && conv::KindOfFile(L"a.pdf") == conv::Kind::Pdf && conv::KindOfFile(L"a.tiff") == conv::Kind::Image);
    CHECK(conv::IsAudioOnlyFile(L"a.wma") && conv::IsAudioOnlyFile(L"a.aac"));

    // ---- TIFF
    const std::wstring bmp = Tmp(L"in.bmp"), tiny = Tmp(L"tiny.bmp");
    WriteBmp(bmp, 200, 100);
    WriteBmp(tiny, 8, 8);
    {
        const std::wstring tif = Tmp(L"out.tif"), back = Tmp(L"back.png");
        DeleteFileW(tif.c_str());
        CHECK(conv::ConvertImage(bmp, tif, conv::ImageFmt::Tiff, 85, &err));
        const std::string head = ReadAll(tif).substr(0, 4);
        CHECK(head == std::string("II*\0", 4) || head == std::string("MM\0*", 4));
        UINT w = 0, h = 0;
        BYTE p[4] = {};
        CHECK(ImageInfo(tif, w, h, 50, 20, p) && w == 200 && h == 100);
        DeleteFileW(back.c_str());
        CHECK(conv::ConvertImage(tif, back, conv::ImageFmt::Png, 85, &err));                       // TIFF wird auch wieder gelesen
        BYTE q[4] = {};
        CHECK(ImageInfo(back, w, h, 50, 20, q) && w == 200 && std::abs(int(p[2]) - int(q[2])) <= 1);
        // mit Groessenlimit und verkleinern
        const std::wstring tif2 = Tmp(L"out2.tif");
        DeleteFileW(tif2.c_str());
        CHECK(conv::ConvertImage(bmp, tif2, conv::ImageFmt::Tiff, 85, &err, 100));
        CHECK(ImageInfo(tif2, w, h, -1, -1, nullptr) && w == 100 && h == 50);
        DeleteFileW(tif.c_str()); DeleteFileW(back.c_str()); DeleteFileW(tif2.c_str());
    }

    // ---- ICO
    {
        const std::wstring ico = Tmp(L"out.ico"), back = Tmp(L"icoback.png"), ico2 = Tmp(L"small.ico");
        DeleteFileW(ico.c_str());
        CHECK(conv::ConvertImage(bmp, ico, conv::ImageFmt::Ico, 85, &err));
        const std::string d = ReadAll(ico);
        CHECK(d.size() > 100 && Rd(d, 0, 2) == 0 && Rd(d, 2, 2) == 1);
        const unsigned count = Rd(d, 4, 2);
        CHECK(count == 6);                                                                           // 16, 24, 32, 48, 64, 128 (das Bild ist 200 Pixel breit)
        bool entriesOk = count > 0;
        unsigned prevW = 0;
        for (unsigned i = 0; i < count && entriesOk; ++i) {
            const size_t e = 6 + 16 * i;
            const unsigned ew = static_cast<unsigned char>(d[e]), eh = static_cast<unsigned char>(d[e + 1]), bits = Rd(d, e + 6, 2), len = Rd(d, e + 8, 4), off = Rd(d, e + 12, 4);
            entriesOk = entriesOk && ew == eh && ew > prevW && bits == 32 && off + len <= d.size() && len > 8 && d.compare(off, 4, std::string("\x89PNG", 4)) == 0;
            prevW = ew;
        }
        CHECK(entriesOk && prevW == 128);
        UINT w = 0, h = 0;
        CHECK(conv::ConvertImage(ico, back, conv::ImageFmt::Png, 85, &err));                          // Windows liest das Symbol wieder (groesste Groesse)
        CHECK(ImageInfo(back, w, h, -1, -1, nullptr) && w >= 16 && w == h);
        CHECK(!conv::ConvertImage(bmp, Tmp(L"nolimit.ico"), conv::ImageFmt::Ico, 85, &err, 0, 100000) && !err.empty());   // Zielgroesse geht bei ICO nicht
        DeleteFileW(ico2.c_str());
        CHECK(conv::ConvertImage(tiny, ico2, conv::ImageFmt::Ico, 85, &err));                        // sehr kleines Bild: nur 16 Pixel
        const std::string d2 = ReadAll(ico2);
        CHECK(Rd(d2, 4, 2) == 1 && static_cast<unsigned char>(d2[6]) == 16);
        DeleteFileW(ico.c_str()); DeleteFileW(back.c_str()); DeleteFileW(ico2.c_str());
    }

    // ---- SVG als Eingabe
    {
        const std::wstring svg = Tmp(L"in.svg"), png = Tmp(L"svg.png"), jpg = Tmp(L"svg.jpg"), vb = Tmp(L"vb.svg"), bad = Tmp(L"bad.svg"), big = Tmp(L"svg2.png");
        WriteText(svg, R"(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="50" viewBox="0 0 100 50"><rect x="0" y="0" width="100" height="50" fill="#ff0000"/><circle cx="50" cy="25" r="12" fill="#0000ff"/></svg>)");
        DeleteFileW(png.c_str());
        UINT w = 0, h = 0;
        BYTE c[4] = {}, e[4] = {};
        bool ok = conv::ConvertImage(svg, png, conv::ImageFmt::Png, 85, &err);
        if (!ok) std::printf("SVG-Fehler: %ls\n", err.c_str());
        CHECK(ok);
        CHECK(ImageInfo(png, w, h, 512, 256, c) && w == 1024 && h == 512);                           // natuerliche Groesse 100x50, auf 1024 Pixel gezogen
        CHECK(c[0] > 200 && c[1] < 50 && c[2] < 50 && c[3] == 255);                                   // Mitte: blauer Kreis (BGRA: blau hoch)
        CHECK(ImageInfo(png, w, h, 10, 10, e) && e[2] > 200 && e[0] < 50 && e[3] == 255);             // Ecke: rotes Rechteck
        DeleteFileW(big.c_str());
        CHECK(conv::ConvertImage(svg, big, conv::ImageFmt::Png, 85, &err, 200));                      // 200 Pixel: laengste Kante
        CHECK(ImageInfo(big, w, h, -1, -1, nullptr) && w == 200 && h == 100);
        DeleteFileW(jpg.c_str());
        CHECK(conv::ConvertImage(svg, jpg, conv::ImageFmt::Jpeg, 85, &err) && Size(jpg) > 1000);      // auch in andere Formate (Transparenz wird weiss)
        WriteText(vb, R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 40 40"><circle cx="20" cy="20" r="20" fill="#00ff00"/></svg>)");   // nur viewBox, keine Groesse, mit Transparenz an den Ecken
        const std::wstring vbp = Tmp(L"vb.png");
        DeleteFileW(vbp.c_str());
        CHECK(conv::ConvertImage(vb, vbp, conv::ImageFmt::Png, 85, &err));
        BYTE corner[4] = {}, mid[4] = {};
        CHECK(ImageInfo(vbp, w, h, 2, 2, corner) && w == 1024 && h == 1024 && corner[3] == 0);       // Ecke bleibt durchsichtig
        CHECK(ImageInfo(vbp, w, h, 512, 512, mid) && mid[1] > 200 && mid[3] == 255);
        WriteText(bad, "das ist keine SVG-Datei");
        CHECK(!conv::ConvertImage(bad, Tmp(L"bad.png"), conv::ImageFmt::Png, 85, &err) && !err.empty());
        const std::wstring svgIco = Tmp(L"svg.ico");
        DeleteFileW(svgIco.c_str());
        CHECK(conv::ConvertImage(svg, svgIco, conv::ImageFmt::Ico, 85, &err) && Rd(ReadAll(svgIco), 4, 2) == 7);   // SVG als Symbol: alle 7 Groessen bis 256
        DeleteFileW(svg.c_str()); DeleteFileW(png.c_str()); DeleteFileW(jpg.c_str()); DeleteFileW(vb.c_str()); DeleteFileW(bad.c_str()); DeleteFileW(big.c_str());
        DeleteFileW(vbp.c_str()); DeleteFileW(svgIco.c_str());
    }

    // ---- PDF-Seiten als Bilder (Rundreise: zwei Bilder -> PDF -> zwei Seitenbilder)
    {
        const std::wstring bmp2 = Tmp(L"in2.bmp"), pdf = Tmp(L"two.pdf");
        WriteBmp(bmp2, 100, 200);                                                                    // Hochformat
        DeleteFileW(pdf.c_str());
        CHECK(conv::ConvertImagesToPdf({bmp, bmp2}, pdf, 90, 0, cancel, nullptr, &err));
        std::vector<std::wstring> outs;
        int pages = 0;
        std::wstring first;
        auto nameFor = [&](int page, int count) { const std::wstring p = Tmp((L"page" + std::to_wstring(page + 1) + L"of" + std::to_wstring(count) + L".png").c_str()); DeleteFileW(p.c_str()); outs.push_back(p); return p; };
        const bool ok = conv::ConvertPdfToImages(pdf, conv::ImageFmt::Png, 85, 0, 0, cancel, nullptr, nameFor, &err, &pages, &first);
        if (!ok) std::printf("PDF-Fehler: %ls\n", err.c_str());
        CHECK(ok && pages == 2 && outs.size() == 2 && first == outs[0]);
        UINT w = 0, h = 0;
        BYTE p[4] = {};
        // Seite 1: A4 quer (842 x 595 pt = 1123 x 794 DIP) bei 200 dpi = 2339 x 1654
        CHECK(ImageInfo(outs[0], w, h, 5, 5, p) && std::abs(int(w) - 2339) <= 3 && std::abs(int(h) - 1654) <= 3 && p[0] > 240 && p[1] > 240 && p[2] > 240);   // Rand: weiss
        bool darkFound = false;
        for (int x = 1000; x < 1400 && !darkFound; x += 20) { BYTE q[4] = {}; if (ImageInfo(outs[0], w, h, x, 800, q) && (q[0] < 240 || q[1] < 240 || q[2] < 240)) darkFound = true; }
        CHECK(darkFound);                                                                            // in der Mitte steht das Bild
        CHECK(ImageInfo(outs[1], w, h, -1, -1, nullptr) && h > w && std::abs(int(h) - 2339) <= 3);   // Seite 2: A4 hoch
        // verkleinert und als JPG
        std::vector<std::wstring> outs2;
        auto nameFor2 = [&](int page, int count) { (void)count; const std::wstring q = Tmp((L"small" + std::to_wstring(page + 1) + L".jpg").c_str()); DeleteFileW(q.c_str()); outs2.push_back(q); return q; };
        CHECK(conv::ConvertPdfToImages(pdf, conv::ImageFmt::Jpeg, 80, 800, 0, cancel, nullptr, nameFor2, &err, &pages, &first));
        CHECK(outs2.size() == 2 && ImageInfo(outs2[0], w, h, -1, -1, nullptr) && w == 800);
        // Abbruch: nichts bleibt liegen
        std::atomic<bool> stop{true};
        std::vector<std::wstring> outs3;
        auto nameFor3 = [&](int page, int count) { (void)count; const std::wstring q = Tmp((L"stop" + std::to_wstring(page + 1) + L".png").c_str()); outs3.push_back(q); return q; };
        CHECK(!conv::ConvertPdfToImages(pdf, conv::ImageFmt::Png, 85, 0, 0, stop, nullptr, nameFor3, &err, &pages, &first) && err == L"Abgebrochen");
        for (const auto& q : outs3) CHECK(Size(q) < 0);
        // Ziel PDF geht nicht; keine PDF-Datei
        CHECK(!conv::ConvertPdfToImages(pdf, conv::ImageFmt::Pdf, 85, 0, 0, cancel, nullptr, nameFor, &err, &pages, &first) && !err.empty());
        const std::wstring fake = Tmp(L"fake.pdf");
        WriteText(fake, "das ist kein PDF");
        CHECK(!conv::ConvertPdfToImages(fake, conv::ImageFmt::Png, 85, 0, 0, cancel, nullptr, nameFor, &err, &pages, &first) && !err.empty());
        for (const auto& q : outs) DeleteFileW(q.c_str());
        for (const auto& q : outs2) DeleteFileW(q.c_str());
        DeleteFileW(bmp2.c_str()); DeleteFileW(pdf.c_str()); DeleteFileW(fake.c_str());
    }

    // ---- WMA und AAC
    {
        const std::wstring wav = Tmp(L"in.wav");
        WriteSineWav(wav, 2);
        long long prev = 0;
        for (int q : {0, 50, 100}) {
            const std::wstring wma = Tmp((L"q" + std::to_wstring(q) + L".wma").c_str());
            DeleteFileW(wma.c_str());
            const bool ok = conv::ConvertMedia(wav, wma, conv::AudioFmt::Wma, q, cancel, nullptr, &err);
            if (!ok) std::printf("WMA-Fehler (%d %%): %ls\n", q, err.c_str());
            CHECK(ok);
            const std::string d = ReadAll(wma);
            CHECK(d.size() > 1000 && Rd(d, 0, 4) == 0x75B22630u);                                    // ASF-Kopf
            CHECK(Size(wma) > prev);                                                                 // hoehere Stufe = groessere Datei
            prev = Size(wma);
            if (q == 50) {
                const std::wstring back = Tmp(L"wmaback.wav");
                DeleteFileW(back.c_str());
                CHECK(conv::ConvertMedia(wma, back, conv::AudioFmt::Wav, 85, cancel, nullptr, &err));  // wird wieder gelesen: etwa 2 Sekunden
                CHECK(std::abs(Size(back) - 2 * 44100 * 4) < 44100 * 4 / 2);
                DeleteFileW(back.c_str());
            }
            DeleteFileW(wma.c_str());
        }
        const std::wstring limited = Tmp(L"limit.wma");
        DeleteFileW(limited.c_str());
        CHECK(conv::ConvertMedia(wav, limited, conv::AudioFmt::Wma, 100, cancel, nullptr, &err, 30000) && Size(limited) <= 30000);   // Zielgroesse 30 kB fuer 2 s
        DeleteFileW(limited.c_str());
        const std::wstring aac = Tmp(L"out.aac");
        DeleteFileW(aac.c_str());
        const bool aok = conv::ConvertMedia(wav, aac, conv::AudioFmt::Aac, 50, cancel, nullptr, &err);
        if (!aok) std::printf("AAC-Fehler: %ls\n", err.c_str());
        CHECK(aok);
        const std::string ad = ReadAll(aac);
        CHECK(ad.size() > 1000 && static_cast<unsigned char>(ad[0]) == 0xFF && (static_cast<unsigned char>(ad[1]) & 0xF0) == 0xF0);   // ADTS-Synchronwort
        const std::wstring aback = Tmp(L"aacback.wav");
        DeleteFileW(aback.c_str());
        CHECK(conv::ConvertMedia(aac, aback, conv::AudioFmt::Wav, 85, cancel, nullptr, &err) && std::abs(Size(aback) - 2 * 44100 * 4) < 44100 * 4 / 2);
        DeleteFileW(aback.c_str()); DeleteFileW(aac.c_str()); DeleteFileW(wav.c_str());
    }
    DeleteFileW(bmp.c_str());
    DeleteFileW(tiny.c_str());
    std::printf("%d Pruefungen, %d Fehler\n", checks, failures);
    return failures ? 1 : 0;
}
