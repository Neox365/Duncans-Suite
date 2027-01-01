// Test der Dienste-Logik von Duncan's Control (Sperrliste, Anhalten, Fortsetzen). Aendert keine echten Dienste.
#include "../Services.h"

#include <cstdio>
#include <map>
#include <set>

static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

using Names = std::vector<std::wstring>;
static Names g_saved;
static bool g_saveOk = true;
static bool Save(const Names& v) { if (g_saveOk) g_saved = v; return g_saveOk; }

struct Fake : services::Backend {
    std::map<std::wstring, bool> run;              // Dienst -> laeuft
    std::map<std::wstring, Names> deps;
    std::set<std::wstring> locked, stuck, disabled;
    Names log;
    bool Exists(const std::wstring& n) override { return run.count(n) != 0; }
    bool Running(const std::wstring& n) override { return run.count(n) && run[n]; }
    bool Disabled(const std::wstring& n) override { return disabled.count(n) != 0; }
    bool Locked(const std::wstring& n) override { return locked.count(n) != 0; }
    Names ActiveDependents(const std::wstring& n) override { Names v; for (const auto& d : deps[n]) if (run[d]) v.push_back(d); return v; }
    bool Stop(const std::wstring& n) override
    {
        bool noted = false;
        for (const auto& s : g_saved) noted = noted || s == n;
        CHECK(noted);                              // vor jedem Stopp muss der Vermerk schon gespeichert sein
        if (stuck.count(n)) return false;
        run[n] = false; log.push_back(L"-" + n); return true;
    }
    bool Start(const std::wstring& n) override { if (stuck.count(n)) return false; run[n] = true; log.push_back(L"+" + n); return true; }
};

int main()
{
    using namespace services;
    const std::wstring win = L"C:\\Windows";
    CHECK(ExeFromCommand(L"\"C:\\Program Files\\A b\\x.exe\" -sNAME") == L"C:\\Program Files\\A b\\x.exe");
    CHECK(ExeFromCommand(L"C:\\Program Files\\T m\\tm.EXE /svc") == L"C:\\Program Files\\T m\\tm.EXE");
    CHECK(IsWindowsExe(L"c:\\windows\\System32\\svchost.exe", win) && !IsWindowsExe(L"C:\\WindowsApps\\x.exe", win));

    auto lock = [&](const wchar_t* n, const wchar_t* t, const wchar_t* e, bool p = false) { return !LockReason(n, t, e, win, p).empty(); };
    // gesperrt
    CHECK(lock(L"BEService", L"BattlEye Service", L"C:\\Program Files (x86)\\Common Files\\BattlEye\\BEService.exe"));
    CHECK(lock(L"EasyAntiCheat_EOS", L"Easy Anti-Cheat (EOS)", L"C:\\x\\EasyAntiCheat_EOS.exe"));
    CHECK(lock(L"vgc", L"vgc", L"C:\\Program Files\\Riot Vanguard\\vgc.exe"));
    CHECK(lock(L"WinDefend", L"Microsoft Defender", L"C:\\ProgramData\\Microsoft\\Windows Defender\\Platform\\1\\MsMpEng.exe"));
    CHECK(lock(L"Tailscale", L"Tailscale", L"C:\\Program Files\\Tailscale\\tailscaled.exe"));
    CHECK(lock(L"NvContainerLocalSystem", L"NVIDIA LocalSystem Container", L"C:\\Program Files\\NVIDIA Corporation\\NvContainer\\nvcontainer.exe"));
    CHECK(lock(L"Steam Client Service", L"Steam Client Service", L"C:\\Program Files (x86)\\Common Files\\Steam\\steamservice.exe"));
    CHECK(lock(L"CAMService", L"CAM Service", L"C:\\Program Files\\NZXT CAM\\service.exe"));
    CHECK(lock(L"Audiosrv", L"Windows Audio", L"C:\\Windows\\System32\\svchost.exe"));
    CHECK(lock(L"wuauserv", L"Windows Update", L"C:\\Windows\\system32\\svchost.exe"));
    CHECK(lock(L"Irgendwas", L"Irgendwas", L"C:\\x\\y.exe", true));          // von Windows geschuetzt
    CHECK(lock(L"Leer", L"Leer", L""));
    // frei
    CHECK(!lock(L"WSearch", L"Windows Search", L"C:\\Windows\\system32\\SearchIndexer.exe"));
    CHECK(!lock(L"MSSQL$JTLWAWI", L"SQL Server (JTLWAWI)", L"C:\\Program Files\\Microsoft SQL Server\\MSSQL14.JTLWAWI\\MSSQL\\Binn\\sqlservr.exe"));
    CHECK(!lock(L"SQLTELEMETRY$JTLWAWI", L"SQL Server CEIP service (JTLWAWI)", L"C:\\Program Files\\Microsoft SQL Server\\MSSQL14.JTLWAWI\\MSSQL\\Binn\\sqlceip.exe"));
    CHECK(!lock(L"Wallpaper Engine Service", L"Wallpaper Engine Service", L"D:\\Steam\\steamapps\\common\\wallpaper_engine\\wallpaperservice32.exe"));
    CHECK(!lock(L"Tool", L"Tool", L"C:\\Users\\Duncan365\\AppData\\Local\\Tool\\tool.exe"));    // Benutzername sperrt nichts
    CHECK(About(L"MSSQL$JTLWAWI", L"C:\\x\\sqlservr.exe").find(L"JTL") != std::wstring::npos);

    {   // anhalten und in umgekehrter Reihenfolge fortsetzen, abhaengige Dienste zuerst aus
        Fake f; Names p;
        f.run = { { L"DB", true }, { L"Agent", true }, { L"Suche", true }, { L"Aus", false } };
        f.deps[L"DB"] = { L"Agent" };
        CHECK(PauseAll(f, { L"DB", L"Suche", L"Aus", L"Fehlt" }, p, Save) == 0);
        CHECK((f.log == Names{ L"-Agent", L"-DB", L"-Suche" }) && (p == Names{ L"Agent", L"DB", L"Suche" }) && g_saved == p);
        f.log.clear();
        CHECK(ResumeAll(f, p, Save) == 0);
        CHECK((f.log == Names{ L"+Suche", L"+DB", L"+Agent" }) && p.empty() && g_saved.empty() && !f.run[L"Aus"]);
    }
    {   // gesperrte Dienste und solche, an denen ein gesperrter haengt, bleiben an
        Fake f; Names p;
        f.run = { { L"Virenschutz", true }, { L"DB", true }, { L"Schutz2", true } };
        f.deps[L"DB"] = { L"Schutz2" };
        f.locked = { L"Virenschutz", L"Schutz2" };
        CHECK(PauseAll(f, { L"Virenschutz", L"DB" }, p, Save) == 2 && f.log.empty() && p.empty());
    }
    {   // laesst sich nicht beenden: kein falscher Vermerk, der Rest geht weiter
        Fake f; Names p;
        f.run = { { L"Fest", true }, { L"B", true } };
        f.stuck = { L"Fest" };
        CHECK(PauseAll(f, { L"Fest", L"B" }, p, Save) == 1 && (p == Names{ L"B" }) && g_saved == p);
        f.stuck = { L"B" };                        // startet nicht: bleibt vorgemerkt
        CHECK(ResumeAll(f, p, Save) == 1 && (p == Names{ L"B" }));
        f.stuck.clear(); f.disabled = { L"B" };    // inzwischen abgeschaltet: Vermerk weg, nicht starten
        CHECK(ResumeAll(f, p, Save) == 0 && p.empty() && !f.run[L"B"]);
    }
    {   // ohne gespeicherten Vermerk wird nichts angehalten
        Fake f; Names p;
        f.run = { { L"A", true } };
        g_saveOk = false;
        CHECK(PauseAll(f, { L"A" }, p, Save) == 1 && f.run[L"A"] && p.empty());
        g_saveOk = true;
    }
    {   // echte Liste (nur Lesen)
        wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
        const std::wstring ini = std::wstring(tmp) + L"dctl" + std::to_wstring(GetCurrentProcessId()) + L".ini";
        SetIniForTest(ini);
        WritePrivateProfileStringW(L"Dienste", L"BeimZocken", L"WSearch|MSSQL$X", ini.c_str());
        CHECK((PauseList() == Names{ L"WSearch", L"MSSQL$X" }) && PausedList().empty());
        bool lockedSeen = false;
        int running = 0, withRam = 0;
        for (const Info& s : List()) {
            std::wprintf(L"%-28ls %5llu MB  start %lu  %ls\n", s.name.c_str(), s.ram >> 20, s.start, s.lockReason.c_str());
            if (s.state == SERVICE_RUNNING) { ++running; if (s.ram) ++withRam; CHECK(s.ram < (64ull << 30)); }
            if (!s.lockReason.empty()) lockedSeen = true; else CHECK(!lockedSeen);     // gesperrte stehen zuletzt
            CHECK(!s.title.empty() && !s.about.empty() && s.pause == (s.name == L"WSearch"));
        }
        CHECK(withRam * 2 >= running);               // RAM wird wirklich gelesen
        DeleteFileW(ini.c_str());
    }
    if (g_fail) { std::printf("%d von %d Pruefungen fehlgeschlagen\n", g_fail, g_n); return 1; }
    std::printf("Dienste: alle %d Pruefungen bestanden\n", g_n);
    return 0;
}
