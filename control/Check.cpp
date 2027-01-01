#include "Check.h"

#include <dxgi.h>
#include <powrprof.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <map>

#include "../boost/BoostLogic.h"
#include "../privacy/PrivacyRules.h"

namespace check {

namespace {
std::wstring N(long long v) { return std::to_wstring(v); }

std::wstring Cores(double c)
{
    const int t = static_cast<int>(c * 10 + 0.5);
    return N(t / 10) + L"," + N(t % 10) + (t == 10 ? L" Kern" : L" Kerne");
}

// ---- Messung ----
struct ProcTime { std::wstring name; unsigned long long time; };
std::map<DWORD, ProcTime> ProcessTimes()
{
    struct Entry {                              // Anfang von SYSTEM_PROCESS_INFORMATION (x64)
        ULONG next, threads;
        BYTE reserved[32];
        LARGE_INTEGER user, kernel;
        USHORT nameLen, nameMax;
        PWSTR name;
        LONG priority;
        HANDLE pid;
    };
    static_assert(offsetof(Entry, pid) == 80, "Aufbau von SYSTEM_PROCESS_INFORMATION");
    std::map<DWORD, ProcTime> out;
    using Fn = LONG(WINAPI*)(ULONG, PVOID, ULONG, PULONG);
    const Fn query = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
    if (!query) return out;
    std::vector<BYTE> buf(1u << 20);
    for (int tries = 0; tries < 8; ++tries) {
        ULONG need = 0;
        const LONG r = query(5, buf.data(), static_cast<ULONG>(buf.size()), &need);
        if (r == static_cast<LONG>(0xC0000004)) { buf.resize(std::max<size_t>(buf.size() * 2, need + 65536u)); continue; }
        if (r < 0) return out;
        for (size_t off = 0; off + sizeof(Entry) <= buf.size();) {
            const auto* e = reinterpret_cast<const Entry*>(buf.data() + off);
            const DWORD pid = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(e->pid));
            if (pid && e->name) out[pid] = { boostmode::Lower(std::wstring(e->name, e->nameLen / 2)), static_cast<unsigned long long>(e->user.QuadPart + e->kernel.QuadPart) };
            if (!e->next) break;
            off += e->next;
        }
        return out;
    }
    return out;
}

std::vector<Busy> Measure(const std::vector<std::wstring>& ignore)
{
    const auto a = ProcessTimes();
    const ULONGLONG t0 = GetTickCount64();
    Sleep(3000);
    const auto b = ProcessTimes();
    const double span = static_cast<double>(GetTickCount64() - t0) * 10000.0;
    const DWORD self = GetCurrentProcessId();
    std::map<std::wstring, double> sum;
    for (const auto& p : b) {
        const auto old = a.find(p.first);
        if (p.first == self || old == a.end() || old->second.name != p.second.name || p.second.time < old->second.time) continue;
        if (p.second.name.find(L'.') == std::wstring::npos) continue;            // Kernel-Prozesse wie "System"
        if (std::find(ignore.begin(), ignore.end(), p.second.name) != ignore.end()) continue;
        sum[p.second.name] += static_cast<double>(p.second.time - old->second.time) / span;
    }
    std::vector<Busy> v;
    for (const auto& s : sum) if (s.second >= 0.5) v.push_back({ s.first, s.second });
    std::sort(v.begin(), v.end(), [](const Busy& x, const Busy& y) { return x.cores > y.cores; });
    if (v.size() > 3) v.resize(3);
    return v;
}

void ReadMonitors(Facts& f)
{
    for (DWORD i = 0;; ++i) {
        DISPLAY_DEVICEW d{};
        d.cb = sizeof d;
        if (!EnumDisplayDevicesW(nullptr, i, &d, 0)) break;
        if (!(d.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;
        DEVMODEW cur{};
        cur.dmSize = sizeof cur;
        if (!EnumDisplaySettingsW(d.DeviceName, ENUM_CURRENT_SETTINGS, &cur)) continue;
        Monitor m;
        m.name = L"Bildschirm " + N(static_cast<long long>(f.monitors.size()) + 1) + ((d.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) ? L" (Haupt)" : L"");
        m.width = static_cast<int>(cur.dmPelsWidth);
        m.height = static_cast<int>(cur.dmPelsHeight);
        m.hz = m.maxHz = static_cast<int>(cur.dmDisplayFrequency);
        DEVMODEW t{};
        t.dmSize = sizeof t;
        for (DWORD j = 0; EnumDisplaySettingsW(d.DeviceName, j, &t); ++j)
            if (t.dmPelsWidth == cur.dmPelsWidth && t.dmPelsHeight == cur.dmPelsHeight) m.maxHz = std::max(m.maxHz, static_cast<int>(t.dmDisplayFrequency));
        f.monitors.push_back(m);
    }
}

void ReadAdapters(Facts& f)
{
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory1> fac;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(fac.GetAddressOf())))) return;
    const HMONITOR primary = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    unsigned long long best = 0, screen = 0;
    ComPtr<IDXGIAdapter1> ad;
    for (UINT i = 0; fac->EnumAdapters1(i, ad.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        if (!ad || FAILED(ad->GetDesc1(&d)) || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        const unsigned long long mb = d.DedicatedVideoMemory >> 20;
        if (mb > best) { best = mb; f.bestGpu = d.Description; }
        ComPtr<IDXGIOutput> out;
        for (UINT o = 0; ad->EnumOutputs(o, out.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++o) {
            DXGI_OUTPUT_DESC od{};
            if (out && SUCCEEDED(out->GetDesc(&od)) && od.Monitor == primary) { f.screenGpu = d.Description; screen = mb; }
        }
    }
    f.wrongGpu = !f.laptop && !f.screenGpu.empty() && f.screenGpu != f.bestGpu && best >= 3000 && screen * 2 <= best;
}

void ReadNvidia(Facts& f)
{
    wchar_t sys[MAX_PATH] = {};
    GetSystemDirectoryW(sys, MAX_PATH);
    HMODULE lib = LoadLibraryExW((std::wstring(sys) + L"\\nvml.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);   // nur die Datei aus System32
    if (!lib) return;
    auto get = [&](const char* n) { return reinterpret_cast<void*>(GetProcAddress(lib, n)); };
    const auto init = reinterpret_cast<int (*)()>(get("nvmlInit_v2"));
    const auto end = reinterpret_cast<int (*)()>(get("nvmlShutdown"));
    if (init && end && init() == 0) {
        void* dev = nullptr;
        const auto byIndex = reinterpret_cast<int (*)(unsigned, void**)>(get("nvmlDeviceGetHandleByIndex_v2"));
        if (byIndex && byIndex(0, &dev) == 0) {
            unsigned v = 0;
            struct { unsigned long long a, b, c; } mem{};                       // BAR1: gesamt, frei, belegt; Speicher: gesamt, frei, belegt
            const auto cur = reinterpret_cast<int (*)(void*, unsigned*)>(get("nvmlDeviceGetCurrPcieLinkWidth"));
            const auto max = reinterpret_cast<int (*)(void*, unsigned*)>(get("nvmlDeviceGetMaxPcieLinkWidth"));
            const auto bar = reinterpret_cast<int (*)(void*, void*)>(get("nvmlDeviceGetBAR1MemoryInfo"));
            const auto vram = reinterpret_cast<int (*)(void*, void*)>(get("nvmlDeviceGetMemoryInfo"));
            const auto temp = reinterpret_cast<int (*)(void*, int, unsigned*)>(get("nvmlDeviceGetTemperature"));
            if (cur && cur(dev, &v) == 0) f.pcieWidth = static_cast<int>(v);
            if (max && max(dev, &v) == 0) f.pcieMax = static_cast<int>(v);
            if (bar && bar(dev, &mem) == 0) f.barMb = mem.a >> 20;
            if (vram && vram(dev, &mem) == 0) f.vramMb = mem.a >> 20;
            if (temp && temp(dev, 0, &v) == 0 && v > 0 && v < 150) f.gpuTemp = static_cast<int>(v);
        }
        end();
    }
    FreeLibrary(lib);
}
}  // namespace

int RatedFromPart(const std::wstring& p)
{
    static const int known[] = { 2666, 2800, 2933, 3000, 3200, 3333, 3466, 3600, 3733, 3800, 4000, 4133, 4266, 4400, 4600, 4800, 5200, 5600, 6000, 6200, 6400, 6600, 6800, 7000, 7200, 7600, 8000, 8200, 8400 };
    for (size_t i = 0; i + 4 <= p.size(); ++i) {
        auto digit = [&](size_t k) { return k < p.size() && p[k] >= L'0' && p[k] <= L'9'; };
        if ((i && digit(i - 1)) || !digit(i) || !digit(i + 1) || !digit(i + 2) || !digit(i + 3) || digit(i + 4)) continue;
        // Takt steht bei gaengigen Herstellern direkt vor der Latenz ("3200C16", "3600J3038") - andere Ziffernfolgen sind Artikelnummern
        if (i + 4 >= p.size() || (p[i + 4] != L'C' && p[i + 4] != L'J')) continue;
        const int v = _wtoi(p.substr(i, 4).c_str());
        if (std::find(std::begin(known), std::end(known), v) != std::end(known)) return v;
    }
    return 0;
}

std::vector<Ram> ParseSmbios(const unsigned char* t, size_t size)
{
    std::vector<Ram> out;
    for (size_t o = 0; o + 4 <= size;) {
        const unsigned type = t[o], len = t[o + 1];
        if (len < 4 || o + len > size) break;
        size_t e = o + len;                                                     // Texte enden mit doppelter Null
        std::vector<std::string> text;
        while (e < size && t[e]) {
            std::string s;
            while (e < size && t[e]) s.push_back(static_cast<char>(t[e++]));
            ++e;
            text.push_back(s);
        }
        e += text.empty() ? 2 : 1;
        auto word = [&](size_t k) { return k + 2 <= len ? static_cast<int>(t[o + k] | (t[o + k + 1] << 8)) : 0; };
        if (type == 17 && word(0x0C) != 0) {                                    // Groesse 0: Steckplatz leer
            Ram r;
            r.type = len > 0x12 ? t[o + 0x12] : 0;
            const int raw = word(0x0C);
            r.sizeMb = raw == 0x7FFF && len >= 0x20 ? static_cast<int>((t[o + 0x1C] | (t[o + 0x1D] << 8) | (t[o + 0x1E] << 16) | (static_cast<unsigned>(t[o + 0x1F]) << 24)) & 0x7FFFFFFF)
                     : (raw & 0x8000) ? (raw & 0x7FFF) / 1024 : raw;
            r.rated = word(0x15);
            r.running = word(0x20);
            const unsigned idx = len > 0x1A ? t[o + 0x1A] : 0;
            if (idx && idx <= text.size()) r.part.assign(text[idx - 1].begin(), text[idx - 1].end());
            r.rated = std::max(r.rated == 0xFFFF ? 0 : r.rated, RatedFromPart(r.part));
            if (r.running == 0xFFFF) r.running = 0;
            out.push_back(r);
        }
        if (type == 127) break;                                                 // Ende der Tabelle
        o = e;
    }
    return out;
}

std::vector<Item> Evaluate(const Facts& f)
{
    std::vector<Item> v;
    auto add = [&](Level l, const wchar_t* title, const std::wstring& text, const wchar_t* button = L"", const wchar_t* target = L"") { v.push_back({ l, title, text, button, target }); };

    if (f.wrongGpu)
        add(Level::Bad, L"Monitor am falschen Anschluss", L"Der Hauptbildschirm hängt an „" + f.screenGpu + L"“ statt an „" + f.bestGpu + L"“. Steck das Monitorkabel unten in die Grafikkarte, nicht oben ins Mainboard.");
    else if (!f.screenGpu.empty())
        add(Level::Ok, L"Grafikkarte", f.laptop && f.screenGpu != f.bestGpu ? f.bestGpu + L" ist da. Dass das Bild über den Prozessor läuft, ist bei Laptops normal." : f.screenGpu + L" steuert den Hauptbildschirm.");

    bool slowMonitor = false;
    std::wstring good;
    for (const Monitor& m : f.monitors) {
        if (m.maxHz > m.hz + 3) {                                               // 59/60 oder 119/120 sind dasselbe
            slowMonitor = true;
            add(Level::Bad, L"Monitor läuft zu langsam", m.name + L" läuft mit " + N(m.hz) + L" Hz, kann aber " + N(m.maxHz) + L" Hz. Stell das in den erweiterten Anzeigeeinstellungen um.", L"Anzeige öffnen", L"ms-settings:display-advanced");
        } else good += (good.empty() ? L"" : L", ") + m.name + L": " + N(m.hz) + L" Hz";
    }
    if (!slowMonitor && !good.empty()) add(Level::Ok, L"Bildwiederholrate", good + L". Mehr bietet Windows bei dieser Auflösung nicht an.");

    if (!f.ram.empty()) {
        const Ram* slow = nullptr;
        bool desktop = true, known = true;
        int total = 0;
        for (const Ram& r : f.ram) {
            desktop = desktop && (r.type == 0x18 || r.type == 0x1A || r.type == 0x22);       // DDR3, DDR4, DDR5; verloeteter LPDDR hat kein XMP
            known = known && r.running > 0 && r.rated > 0;
            total += r.sizeMb;
            if (r.running > 0 && r.rated > r.running + 50 && (!slow || r.rated - r.running > slow->rated - slow->running)) slow = &r;
        }
        const int run = f.ram[0].running;
        const std::wstring size = N((total + 512) / 1024) + L" GB";
        if (slow && desktop && !f.laptop)
            add(Level::Bad, L"RAM läuft zu langsam", L"Dein RAM läuft mit " + N(slow->running) + L" MT/s, ist aber für " + N(slow->rated) + L" gebaut. Schalte im BIOS „XMP“, „EXPO“ oder „DOCP“ ein. Startet der PC danach nicht sauber, schalte es wieder aus.");
        else if (known && desktop && !f.laptop && ((f.ram[0].type == 0x1A && run <= 2400) || (f.ram[0].type == 0x22 && run <= 4800)))
            add(Level::Tip, L"RAM-Takt", size + L" mit " + N(run) + L" MT/s, das ist der Grundtakt. Steht auf der Packung mehr, schalte im BIOS „XMP“ oder „EXPO“ ein.");
        else if (known) add(Level::Ok, L"RAM-Takt", size + L" laufen mit " + N(run) + L" MT/s.");
        if (f.ram.size() == 1 && desktop) add(Level::Tip, L"Nur ein RAM-Riegel", L"Zwei gleiche Riegel sind in Spielen oft deutlich schneller als einer.");
        if (total && total < 15500) add(Level::Tip, L"Wenig RAM", size + L" sind für neue Spiele knapp. 16 GB sollten es sein, 32 GB sind bequem.");
    }

    if (f.onBattery) add(Level::Bad, L"Akkubetrieb", L"Der Laptop läuft auf Akku und drosselt. Steck zum Zocken das Netzteil an.");
    if (f.plan == 0) add(Level::Bad, L"Energiesparplan", L"„Energiesparmodus“ ist aktiv und bremst den Prozessor. Nimm „Ausbalanciert“ oder „Höchstleistung“.", L"Energie öffnen", L"powercfg.cpl");
    else if (f.plan == 1) add(Level::Ok, L"Energiesparplan", L"„Ausbalanciert“ ist für den Alltag gut. Der Zock-Modus stellt beim Spielen auf Höchstleistung um.");
    else if (f.plan == 2) add(Level::Ok, L"Energiesparplan", L"Höchstleistung ist aktiv.");

    for (const Busy& b : f.busy)
        add(Level::Tip, L"Läuft nebenbei", L"„" + b.exe + L"“ braucht gerade " + Cores(b.cores) + L" deines Prozessors. Ist das dein Spiel, passt alles. Sonst beende es vor dem Zocken.", L"Zocken öffnen", L"zocken");
    if (f.busy.empty()) add(Level::Ok, L"Hintergrund", L"Kein anderes Programm belastet den Prozessor gerade stark.");

    if (f.pcieWidth > 0 && f.pcieMax > 0) {
        if (f.pcieWidth * 2 < f.pcieMax) add(Level::Bad, L"Anbindung der Grafikkarte", L"Die Grafikkarte nutzt nur " + N(f.pcieWidth) + L" von " + N(f.pcieMax) + L" PCIe-Leitungen. Prüf, ob sie im obersten Steckplatz sitzt und fest eingerastet ist.");
        else if (f.pcieWidth < f.pcieMax) add(Level::Tip, L"Anbindung der Grafikkarte", L"Die Grafikkarte nutzt " + N(f.pcieWidth) + L" von " + N(f.pcieMax) + L" PCIe-Leitungen. Das kostet meist wenig. Oft teilt sie sich die Leitungen mit einer SSD.");
        else add(Level::Ok, L"Anbindung der Grafikkarte", L"Alle " + N(f.pcieWidth) + L" PCIe-Leitungen sind aktiv.");
    }
    const bool rebarCard = f.bestGpu.find(L"RTX 30") != std::wstring::npos || f.bestGpu.find(L"RTX 40") != std::wstring::npos || f.bestGpu.find(L"RTX 50") != std::wstring::npos;
    if (rebarCard && f.barMb && f.vramMb) {
        if (f.barMb >= f.vramMb * 9 / 10) add(Level::Ok, L"Resizable BAR", L"Ist aktiv.");
        else if (!f.laptop) add(Level::Tip, L"Resizable BAR ist aus", L"Das bringt in manchen Spielen ein paar Prozent. Schalte im BIOS „Above 4G Decoding“ und „Resizable BAR“ ein. Ältere PCs können das nicht immer.");
    }
    if (f.gpuTemp >= 85) add(Level::Bad, L"Grafikkarte ist heiß", N(f.gpuTemp) + L" °C. Ab hier drosseln viele Karten. Entstaube den PC und prüf die Lüfter.");
    else if (f.gpuTemp > 0) add(Level::Ok, L"Temperatur der Grafikkarte", N(f.gpuTemp) + L" °C. Aussagekräftig ist der Wert nach einer Weile im Spiel.");

    if (f.gameModeOff) add(Level::Tip, L"Windows-Spielmodus ist aus", L"Er hält Windows Update und anderes beim Spielen zurück. Der Zock-Modus schaltet ihn auch ein.", L"Spielmodus öffnen", L"ms-settings:gaming-gamemode");
    else add(Level::Ok, L"Windows-Spielmodus", L"Ist an.");

    if (f.diskMb) {
        const std::wstring left = N(f.freeMb / 1024) + L" GB frei auf dem Windows-Laufwerk.";
        if (f.freeMb < 20 * 1024 || f.freeMb * 100 < f.diskMb * 8) add(Level::Bad, L"Laufwerk fast voll", left + L" Das macht Windows und die SSD langsam. Räum mit Duncan's Tidy auf.", L"Speicher öffnen", L"ms-settings:storagesense");
        else add(Level::Ok, L"Speicherplatz", left);
    }
    if (f.ssdKnown && !f.ssd) add(Level::Bad, L"Windows liegt auf einer Festplatte", L"Eine SSD macht den ganzen PC spürbar schneller und verkürzt Ladezeiten.");
    if (f.uptimeDays >= 7) add(Level::Tip, L"Lange nicht neu gestartet", L"Windows läuft seit " + N(f.uptimeDays) + L" Tagen. Nimm „Neu starten“, denn „Herunterfahren“ lädt den alten Stand oft nur wieder.");
    if (f.hvci) add(Level::Info, L"Speicherintegrität ist an", L"Dieser Schutz kostet in manchen Spielen ein paar Prozent, hält aber Schadsoftware aus dem Windows-Kern. Lass ihn an.");

    std::stable_sort(v.begin(), v.end(), [](const Item& a, const Item& b) { return a.level < b.level; });
    return v;
}

Facts Read(const std::vector<std::wstring>& ignore)
{
    Facts f;
    SYSTEM_POWER_STATUS ps{};
    if (GetSystemPowerStatus(&ps) && ps.BatteryFlag != 255 && !(ps.BatteryFlag & 128)) { f.laptop = true; f.onBattery = ps.ACLineStatus == 0; }

    const UINT need = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
    if (need > 8) {
        std::vector<BYTE> b(need);
        if (GetSystemFirmwareTable('RSMB', 0, b.data(), need) == need) f.ram = ParseSmbios(b.data() + 8, need - 8);   // 8 Byte Kopf von Windows
    }
    ReadMonitors(f);
    ReadAdapters(f);
    ReadNvidia(f);

    GUID g{};
    if (boostmode::GetActiveScheme(g)) {
        const GUID saver = { 0xa1841308, 0x3541, 0x4fab, { 0xbc, 0x81, 0xf7, 0x15, 0x56, 0xf2, 0x0b, 0x4a } };
        const GUID balanced = { 0x381b4222, 0xf694, 0x41f0, { 0x96, 0x85, 0xff, 0x5b, 0xb2, 0x60, 0xdf, 0x2e } };
        const GUID high = { 0x8c5e7fda, 0xe8bf, 0x4a96, { 0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c } };
        GUID perf{};
        if (IsEqualGUID(g, saver)) f.plan = 0;
        else if (IsEqualGUID(g, balanced)) f.plan = 1;
        else if (IsEqualGUID(g, high) || (boostmode::FindPerformanceScheme(perf) && IsEqualGUID(g, perf))) f.plan = 2;
    }
    const boostmode::RegDword mode = boostmode::GetGameTweak(0);                // fehlt der Wert, ist der Spielmodus an
    f.gameModeOff = mode.exists && mode.value == 0;

    struct { ULONG length, options; } ci{ 8, 0 };
    using Fn = LONG(WINAPI*)(ULONG, PVOID, ULONG, PULONG);
    if (const Fn q = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation"))))
        if (q(103 /* SystemCodeIntegrityInformation */, &ci, sizeof ci, nullptr) >= 0) f.hvci = (ci.options & 0x400) != 0;

    wchar_t win[MAX_PATH] = {};
    GetWindowsDirectoryW(win, MAX_PATH);
    win[3] = 0;
    ULARGE_INTEGER avail{}, total{};
    if (GetDiskFreeSpaceExW(win, &avail, &total, nullptr)) { f.freeMb = avail.QuadPart >> 20; f.diskMb = total.QuadPart >> 20; }
    f.ssd = privacy::SystemDriveIsSsd(f.ssdKnown);
    f.uptimeDays = static_cast<int>(GetTickCount64() / 86400000ull);
    f.busy = Measure(ignore);
    return f;
}

}  // namespace check
