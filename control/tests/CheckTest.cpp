// Test des PC-Checks (Bewertung, RAM-Tabelle) und einmal echtes Auslesen. Aendert nichts.
#include "../Check.h"

#include <cstdio>

static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

using namespace check;

static bool Has(const std::vector<Item>& v, Level l, const wchar_t* title)
{
    for (const Item& i : v) if (i.level == l && i.title == title) return true;
    return false;
}
static int Count(const std::vector<Item>& v, Level l) { int n = 0; for (const Item& i : v) n += i.level == l; return n; }

static Facts Good()
{
    Facts f;
    f.ram = { { 0x1A, 3200, 3200, 16384, L"" }, { 0x1A, 3200, 3200, 16384, L"" } };
    f.monitors = { { L"Bildschirm 1", 2560, 1440, 143, 144 } };
    f.plan = 2;
    f.screenGpu = f.bestGpu = L"NVIDIA GeForce RTX 3080 Ti";
    f.pcieWidth = f.pcieMax = 16;
    f.barMb = 16384; f.vramMb = 12288; f.gpuTemp = 60;
    f.ssdKnown = f.ssd = true;
    f.freeMb = 400 * 1024; f.diskMb = 1000 * 1024;
    f.autostartKnown = true; f.autostart = { L"Steam", L"Discord" };
    f.driverDate = L"28.11.2026"; f.driverDays = 34;
    f.disks = { { L"SSD A", 0 }, { L"SSD B", 0 } };
    f.net = 1; f.netMbit = 1000;
    f.blueScreens = f.gpuResets = f.hardOffs = 0;
    return f;
}

int main()
{
    CHECK(RatedFromPart(L"CMK64GX4M2E3200C16") == 3200 && RatedFromPart(L"F4-3600C16-16GVKC") == 3600 && RatedFromPart(L"F5-6000J3038F16G") == 6000);
    CHECK(RatedFromPart(L"M378A1K43CB2-CTD") == 0 && RatedFromPart(L"KF432C16BB/8") == 0 && RatedFromPart(L"") == 0 && RatedFromPart(L"X3200") == 0 && RatedFromPart(L"13200C16") == 0);

    {   // SMBIOS: belegter Riegel, leerer Steckplatz, Ende
        std::vector<unsigned char> t;
        auto stick = [&](int mb, int rated, int run, const char* part) {
            std::vector<unsigned char> s(0x28, 0);
            s[0] = 17; s[1] = 0x28; s[0x12] = 0x1A; s[0x1A] = 1;
            s[0x0C] = mb & 255; s[0x0D] = static_cast<unsigned char>(mb >> 8); s[0x15] = rated & 255; s[0x16] = static_cast<unsigned char>(rated >> 8); s[0x20] = run & 255; s[0x21] = static_cast<unsigned char>(run >> 8);
            for (const char* p = part; *p; ++p) s.push_back(static_cast<unsigned char>(*p));
            s.push_back(0); s.push_back(0);
            t.insert(t.end(), s.begin(), s.end());
        };
        stick(16384, 2133, 2133, "F4-3600C16-16GVKC");
        stick(0, 0, 0, "leer");
        const unsigned char end[] = { 127, 4, 0, 0, 0, 0 };
        t.insert(t.end(), end, end + 6);
        const auto r = ParseSmbios(t.data(), t.size());
        CHECK(r.size() == 1 && r[0].sizeMb == 16384 && r[0].rated == 3600 && r[0].running == 2133 && r[0].type == 0x1A);
        for (size_t cut = 0; cut < t.size(); ++cut) ParseSmbios(t.data(), cut);      // abgeschnittene Tabelle darf nicht abstuerzen
    }

    const auto ok = Evaluate(Good());
    CHECK(Count(ok, Level::Bad) == 0 && Count(ok, Level::Tip) == 0 && Count(ok, Level::Ok) >= 8);

    Facts f = Good();
    f.ram[0].running = f.ram[1].running = 2133;
    f.monitors[0].hz = 60;
    f.plan = 0; f.pcieWidth = 4; f.gpuTemp = 90; f.freeMb = 5 * 1024; f.ssd = false; f.barMb = 256; f.uptimeDays = 9; f.gameModeOff = true; f.hvci = true;
    f.busy = { { L"voicecord.exe", 1.24 } };
    auto v = Evaluate(f);
    CHECK(Has(v, Level::Bad, L"RAM läuft zu langsam") && Has(v, Level::Bad, L"Monitor läuft zu langsam") && Has(v, Level::Bad, L"Energiesparplan"));
    CHECK(Has(v, Level::Bad, L"Anbindung der Grafikkarte") && Has(v, Level::Bad, L"Grafikkarte ist heiß") && Has(v, Level::Bad, L"Laufwerk fast voll") && Has(v, Level::Bad, L"Windows liegt auf einer Festplatte"));
    CHECK(Has(v, Level::Tip, L"Resizable BAR ist aus") && Has(v, Level::Tip, L"Läuft nebenbei") && Has(v, Level::Tip, L"Windows-Spielmodus ist aus") && Has(v, Level::Tip, L"Lange nicht neu gestartet"));
    CHECK(Has(v, Level::Info, L"Speicherintegrität ist an"));
    for (size_t i = 1; i < v.size(); ++i) CHECK(v[i - 1].level <= v[i].level);       // Wichtigstes zuerst
    for (const Item& i : v) {
        CHECK(!i.text.empty() && i.button.empty() == i.target.empty());
        if (i.title == L"Läuft nebenbei") CHECK(i.text.find(L"1,2 Kerne") != std::wstring::npos);
    }

    f = Good(); f.wrongGpu = true; f.screenGpu = L"AMD Radeon(TM) Graphics";
    CHECK(Has(Evaluate(f), Level::Bad, L"Monitor am falschen Anschluss"));
    f = Good(); f.ram = { { 0x23, 7467, 6400, 16384, L"" } }; f.laptop = true; f.screenGpu = L"Intel(R) UHD"; // Laptop mit verloetetem RAM: keine Fehlalarme
    CHECK(Count(Evaluate(f), Level::Bad) == 0 && Count(Evaluate(f), Level::Tip) == 0);
    f = Good(); f.ram = { { 0x1A, 2133, 2133, 8192, L"" } };
    CHECK(Has(Evaluate(f), Level::Tip, L"RAM-Takt") && Has(Evaluate(f), Level::Tip, L"Nur ein RAM-Riegel") && Has(Evaluate(f), Level::Tip, L"Wenig RAM"));
    CHECK(!Evaluate(Facts{}).empty());                                                // nichts auslesbar: kein Absturz

    f = Good(); f.disks[1].health = 1; f.driverDays = 400; f.net = 1; f.netMbit = 100; f.blueScreens = 3; f.gpuResets = 1; f.hardOffs = 3;
    for (int i = 0; i < 15; ++i) f.autostart.push_back(L"Programm " + std::to_wstring(i));
    v = Evaluate(f);
    CHECK(Has(v, Level::Bad, L"Laufwerk meldet Probleme") && !Has(v, Level::Ok, L"Zustand der Laufwerke") && Has(v, Level::Tip, L"Alter Grafiktreiber") && Has(v, Level::Tip, L"Langsames Netzwerkkabel"));
    CHECK(Has(v, Level::Bad, L"Bluescreens") && !Has(v, Level::Tip, L"PC ging unerwartet aus") && Has(v, Level::Tip, L"Grafiktreiber abgestürzt") && !Has(v, Level::Ok, L"Abstürze"));
    for (const Item& i : v) if (i.title == L"Voller Autostart") CHECK(i.level == Level::Tip && i.text.find(L"17 Programme") == 0 && i.text.find(L"und 5 weitere") != std::wstring::npos);
    CHECK(Has(v, Level::Tip, L"Voller Autostart"));
    f = Good(); f.hardOffs = 1; f.net = 2;
    CHECK(Has(Evaluate(f), Level::Tip, L"PC ging unerwartet aus") && Has(Evaluate(f), Level::Tip, L"Du spielst über WLAN"));
    f.laptop = true;
    CHECK(Has(Evaluate(f), Level::Info, L"Du spielst über WLAN"));
    f = Good(); f.blueScreens = f.gpuResets = f.hardOffs = -1;                         // Protokoll nicht lesbar: nichts behaupten
    CHECK(!Has(Evaluate(f), Level::Ok, L"Abstürze"));

    std::wstring g;
    SYSTEMTIME now{}; now.wYear = 2027; now.wMonth = 1; now.wDay = 1; now.wHour = 15;
    CHECK(DriverAge(L"11-28-2026", now, g) == 34 && g == L"28.11.2026");
    CHECK(DriverAge(L"1-5-2027", now, g) == 0 && DriverAge(L"", now, g) == -1 && DriverAge(L"2-31-2026", now, g) == -1 && DriverAge(L"x-1-2026", now, g) == -1);

    f = Good(); f.cpu = L"Testprozessor"; f.windows = L"Windows 11, Build 1";
    std::wstring rep = Report(f, Evaluate(f), L"9.9.9");
    CHECK(rep.find(L"Duncan's Control 9.9.9") != std::wstring::npos && rep.find(L"Testprozessor") != std::wstring::npos && rep.find(L"RAM: 32 GB") != std::wstring::npos && rep.size() <= 1900);
    f.disks[0].health = 2; f.blueScreens = 3; f.driverDays = 999; f.hvci = true; f.uptimeDays = 20; f.gameModeOff = true; f.netMbit = 100;
    rep = Report(f, Evaluate(f), L"9.9.9");
    CHECK(rep.size() <= 1900 && rep.find(L"BREMSE - Laufwerk meldet Probleme") != std::wstring::npos);
    CHECK(Report(f, std::vector<Item>(60, { Level::Tip, L"Titel", std::wstring(90, L'x'), L"", L"" }), L"1").size() <= 1900);

    CHECK(NeverClose(L"beservice.exe") && NeverClose(L"easyanticheat_eos.exe") && NeverClose(L"vgc.exe") && NeverClose(L"msmpeng.exe") && NeverClose(L"dwm.exe") && NeverClose(L"svchost.exe"));
    CHECK(!NeverClose(L"voicecord.exe") && !NeverClose(L"chrome.exe") && !NeverClose(L"discord.exe"));
    CHECK(CountEvents(L"*") > 0 && CountEvents(L"*[System[Provider[@Name='Gibt-es-nicht']]]") == 0 && CountEvents(L"*[kaputt") == -1);

    SetConsoleOutputCP(CP_UTF8);
    const Facts real = Read({});
    for (const Item& i : Evaluate(real)) {
        const std::wstring l = (i.level == Level::Bad ? L"[!!] " : i.level == Level::Tip ? L"[Tipp] " : i.level == Level::Ok ? L"[ok] " : L"[i] ") + i.title + L": " + i.text + L"\n";
        char b[2048] = {};
        WideCharToMultiByte(CP_UTF8, 0, l.c_str(), -1, b, sizeof b, nullptr, nullptr);
        std::fputs(b, stdout);
    }
    {
        const std::wstring r = L"--- Bericht ---\n" + Report(real, Evaluate(real), L"Test") + L"\n";
        std::vector<char> b(r.size() * 4 + 1);
        WideCharToMultiByte(CP_UTF8, 0, r.c_str(), -1, b.data(), static_cast<int>(b.size()), nullptr, nullptr);
        std::printf("%s(%d Zeichen; Netz %d mit %d Mbit/s; Ereignisse %d/%d/%d)\n", b.data(), static_cast<int>(r.size()), real.net, real.netMbit, real.blueScreens, real.gpuResets, real.hardOffs);
    }
    CHECK(real.autostartKnown && !real.cpu.empty() && !real.windows.empty());
    CHECK(real.diskMb > 0 && real.uptimeDays >= 0);
    if (g_fail) { std::printf("%d von %d Pruefungen fehlgeschlagen\n", g_fail, g_n); return 1; }
    std::printf("PC-Check: alle %d Pruefungen bestanden\n", g_n);
    return 0;
}
