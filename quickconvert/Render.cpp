#include "Render.h"

#if defined(_MSC_VER)

#include <unknwn.h>
#include <windows.h>
#include <d2d1_3.h>
#include <d3d11.h>
#include <dxgi.h>
#include <shlwapi.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Data.Pdf.h>

#include <algorithm>
#include <cmath>

namespace conv {

namespace {
void SetErr(std::wstring* err, const std::wstring& t) { if (err) *err = t; }
}

// ---------------------------------------------------------------------------------------------------------------------
// SVG (Direct2D)
// ---------------------------------------------------------------------------------------------------------------------

bool RenderSvg(const std::wstring& path, int longEdge, std::vector<unsigned char>& bgra, unsigned& w, unsigned& h, std::wstring* err) {
    using winrt::com_ptr;
    com_ptr<ID3D11Device> d3d;
    D3D_FEATURE_LEVEL fl{};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, d3d.put(), &fl, nullptr);
    if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, d3d.put(), &fl, nullptr);
    if (FAILED(hr)) { SetErr(err, L"SVG: Grafikschnittstelle nicht verfügbar"); return false; }

    com_ptr<ID2D1Factory5> factory;
    com_ptr<ID2D1Device4> dev;
    com_ptr<ID2D1DeviceContext4> dc4;
    com_ptr<ID2D1DeviceContext5> dc;
    hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory5), nullptr, factory.put_void());
    if (SUCCEEDED(hr)) hr = factory->CreateDevice(d3d.as<IDXGIDevice>().get(), dev.put());
    if (SUCCEEDED(hr)) hr = dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, dc4.put());
    if (SUCCEEDED(hr)) hr = dc4->QueryInterface(__uuidof(ID2D1DeviceContext5), dc.put_void());
    if (FAILED(hr)) { SetErr(err, L"SVG wird erst ab Windows 10 (Version 1703) unterstützt"); return false; }

    com_ptr<IStream> stream;
    if (FAILED(SHCreateStreamOnFileEx(path.c_str(), STGM_READ | STGM_SHARE_DENY_WRITE, FILE_ATTRIBUTE_NORMAL, FALSE, nullptr, stream.put()))) {
        SetErr(err, L"SVG-Datei kann nicht gelesen werden");
        return false;
    }
    com_ptr<ID2D1SvgDocument> svg;
    if (FAILED(dc->CreateSvgDocument(stream.get(), D2D1::SizeF(100.f, 100.f), svg.put()))) { SetErr(err, L"Das ist keine lesbare SVG-Datei"); return false; }
    com_ptr<ID2D1SvgElement> root;
    svg->GetRoot(root.put());
    if (!root) { SetErr(err, L"Das ist keine lesbare SVG-Datei"); return false; }

    // natuerliche Groesse: width/height, sonst viewBox, sonst 300 x 150 wie in Browsern
    D2D1_SVG_VIEWBOX vb{};
    const bool hasVb = SUCCEEDED(root->GetAttributeValue(L"viewBox", D2D1_SVG_ATTRIBUTE_POD_TYPE_VIEWBOX, &vb, sizeof(vb))) && vb.width > 0 && vb.height > 0;
    D2D1_SVG_LENGTH wl{}, hl{};
    const bool hasW = SUCCEEDED(root->GetAttributeValue(L"width", D2D1_SVG_ATTRIBUTE_POD_TYPE_LENGTH, &wl, sizeof(wl))) && wl.units == D2D1_SVG_LENGTH_UNITS_NUMBER && wl.value > 0;
    const bool hasH = SUCCEEDED(root->GetAttributeValue(L"height", D2D1_SVG_ATTRIBUTE_POD_TYPE_LENGTH, &hl, sizeof(hl))) && hl.units == D2D1_SVG_LENGTH_UNITS_NUMBER && hl.value > 0;
    double natW = hasW ? wl.value : (hasVb ? vb.width : 300.0), natH = hasH ? hl.value : (hasVb ? vb.height : 150.0);
    if (hasVb && hasW && !hasH) natH = natW * vb.height / vb.width;        // nur eine Seite angegeben: Seitenverhaeltnis der viewBox
    if (hasVb && hasH && !hasW) natW = natH * vb.width / vb.height;
    const double longNat = std::max(natW, natH);
    const double target = std::clamp(longEdge > 0 ? static_cast<double>(longEdge) : std::max(1024.0, std::round(longNat)), 16.0, 6000.0);
    const double scale = target / longNat;
    const UINT tw = std::max<UINT>(1, static_cast<UINT>(std::lround(natW * scale))), th = std::max<UINT>(1, static_cast<UINT>(std::lround(natH * scale)));

    if (!hasVb) {                                                          // ohne viewBox wuerde Skalieren nur die Zeichenflaeche aendern
        D2D1_SVG_VIEWBOX v{0.f, 0.f, static_cast<float>(natW), static_cast<float>(natH)};
        root->SetAttributeValue(L"viewBox", D2D1_SVG_ATTRIBUTE_POD_TYPE_VIEWBOX, &v, sizeof(v));
    }
    const D2D1_SVG_LENGTH nw{static_cast<float>(tw), D2D1_SVG_LENGTH_UNITS_NUMBER}, nh{static_cast<float>(th), D2D1_SVG_LENGTH_UNITS_NUMBER};
    root->SetAttributeValue(L"width", D2D1_SVG_ATTRIBUTE_POD_TYPE_LENGTH, &nw, sizeof(nw));
    root->SetAttributeValue(L"height", D2D1_SVG_ATTRIBUTE_POD_TYPE_LENGTH, &nh, sizeof(nh));
    svg->SetViewportSize(D2D1::SizeF(static_cast<float>(tw), static_cast<float>(th)));

    const D2D1_PIXEL_FORMAT pf = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    com_ptr<ID2D1Bitmap1> targetBmp, staging;
    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, pf);
    hr = dc->CreateBitmap(D2D1::SizeU(tw, th), nullptr, 0, &bp, targetBmp.put());
    if (SUCCEEDED(hr)) {
        const D2D1_BITMAP_PROPERTIES1 sp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, pf);
        hr = dc->CreateBitmap(D2D1::SizeU(tw, th), nullptr, 0, &sp, staging.put());
    }
    if (FAILED(hr)) { SetErr(err, L"Zu wenig Speicher für die SVG-Grafik"); return false; }
    dc->SetTarget(targetBmp.get());
    dc->BeginDraw();
    dc->Clear(D2D1::ColorF(0.f, 0.f, 0.f, 0.f));
    dc->DrawSvgDocument(svg.get());
    hr = dc->EndDraw();
    dc->SetTarget(nullptr);
    if (FAILED(hr)) { SetErr(err, L"Die SVG-Grafik lässt sich nicht zeichnen"); return false; }
    D2D1_POINT_2U origin = D2D1::Point2U(0, 0);
    const D2D1_RECT_U whole = D2D1::RectU(0, 0, tw, th);
    D2D1_MAPPED_RECT mapped{};
    if (FAILED(staging->CopyFromBitmap(&origin, targetBmp.get(), &whole)) || FAILED(staging->Map(D2D1_MAP_OPTIONS_READ, &mapped))) {
        SetErr(err, L"Die SVG-Grafik lässt sich nicht lesen");
        return false;
    }
    bgra.assign(static_cast<size_t>(tw) * th * 4, 0);
    for (UINT y = 0; y < th; ++y) {                                        // von vormultipliziert zu normalem Alpha
        const BYTE* s = mapped.bits + static_cast<size_t>(y) * mapped.pitch;
        unsigned char* d = bgra.data() + static_cast<size_t>(y) * tw * 4;
        for (UINT x = 0; x < tw; ++x, s += 4, d += 4) {
            const unsigned a = s[3];
            if (a == 0) { d[0] = d[1] = d[2] = d[3] = 0; continue; }
            for (int c = 0; c < 3; ++c) d[c] = static_cast<unsigned char>(std::min(255u, (s[c] * 255u + a / 2) / a));
            d[3] = static_cast<unsigned char>(a);
        }
    }
    staging->Unmap();
    w = tw;
    h = th;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// PDF-Seiten (Windows.Data.Pdf)
// ---------------------------------------------------------------------------------------------------------------------

bool ForEachPdfPage(const std::wstring& path, int dpi, int maxEdgePx, const std::function<bool(int, int, const std::vector<unsigned char>&)>& onPage, std::wstring* err) {
    using namespace winrt::Windows::Data::Pdf;
    using namespace winrt::Windows::Storage;
    using namespace winrt::Windows::Storage::Streams;
    try {
        StorageFile file = StorageFile::GetFileFromPathAsync(winrt::hstring(path)).get();
        PdfDocument doc{nullptr};
        try {
            doc = PdfDocument::LoadFromFileAsync(file).get();
        } catch (const winrt::hresult_error&) {
            SetErr(err, L"Die PDF-Datei ist passwortgeschützt oder beschädigt");
            return false;
        }
        const int count = static_cast<int>(doc.PageCount());
        if (count <= 0) { SetErr(err, L"Die PDF-Datei enthält keine Seiten"); return false; }
        double k = 1.0;            // Windows zeichnet je nach Bildschirm-Skalierung des Rechners groesser als angefordert: den Faktor bei der ersten Seite messen und ausgleichen
        bool kKnown = false;
        auto render = [&](PdfPage& page, uint32_t dw, uint32_t dh, std::vector<unsigned char>& png) {
            PdfPageRenderOptions opt;
            opt.DestinationWidth(dw);
            opt.DestinationHeight(dh);
            opt.BackgroundColor(winrt::Windows::UI::Color{255, 255, 255, 255});
            InMemoryRandomAccessStream ms;
            page.RenderToStreamAsync(ms, opt).get();
            const uint32_t n = static_cast<uint32_t>(ms.Size());
            DataReader reader(ms.GetInputStreamAt(0));
            reader.LoadAsync(n).get();
            png.assign(n, 0);
            reader.ReadBytes(winrt::array_view<uint8_t>(png.data(), png.data() + n));
        };
        auto pngWidth = [](const std::vector<unsigned char>& b) { return b.size() > 24 ? (static_cast<uint32_t>(b[16]) << 24) | (static_cast<uint32_t>(b[17]) << 16) | (static_cast<uint32_t>(b[18]) << 8) | b[19] : 0u; };
        for (int i = 0; i < count; ++i) {
            PdfPage page = doc.GetPage(static_cast<uint32_t>(i));
            const winrt::Windows::Foundation::Size size = page.Size();                  // in 1/96 Zoll
            double f = std::clamp(dpi, 36, 600) / 96.0;
            const double longest = std::max(size.Width, size.Height) * f;
            if (maxEdgePx > 0 && longest > maxEdgePx) f *= maxEdgePx / longest;          // riesige Seiten (Plakate) begrenzen
            auto dims = [&](double scale, uint32_t& dw, uint32_t& dh) {
                dw = std::max<uint32_t>(1, static_cast<uint32_t>(std::lround(size.Width * f / scale)));
                dh = std::max<uint32_t>(1, static_cast<uint32_t>(std::lround(size.Height * f / scale)));
            };
            uint32_t dw = 0, dh = 0;
            dims(k, dw, dh);
            std::vector<unsigned char> png;
            render(page, dw, dh, png);
            if (!kKnown) {
                kKnown = true;
                const uint32_t got = pngWidth(png);
                if (got > 0 && std::fabs(static_cast<double>(got) / dw - 1.0) > 0.02) {
                    k = static_cast<double>(got) / dw;
                    dims(k, dw, dh);
                    render(page, dw, dh, png);
                }
            }
            page.Close();
            if (!onPage(i, count, png)) return false;
        }
        return true;
    } catch (const winrt::hresult_error& e) {
        SetErr(err, L"Die PDF-Datei lässt sich nicht lesen (" + std::wstring(e.message().c_str()) + L")");
        return false;
    }
}

}  // namespace conv

#else   // andere Compiler: nicht verfuegbar

namespace conv {

bool RenderSvg(const std::wstring&, int, std::vector<unsigned char>&, unsigned&, unsigned&, std::wstring* err) {
    if (err) *err = L"SVG braucht die Windows-Version des Programms (mit Direct2D)";
    return false;
}

bool ForEachPdfPage(const std::wstring&, int, int, const std::function<bool(int, int, const std::vector<unsigned char>&)>&, std::wstring* err) {
    if (err) *err = L"PDF-Seiten brauchen die Windows-Version des Programms";
    return false;
}

}  // namespace conv

#endif
