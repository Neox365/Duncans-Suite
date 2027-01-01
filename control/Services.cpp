#include "Services.h"

#include <shellapi.h>
#include <taskschd.h>

#include <algorithm>
#include <cwchar>
#include <map>

#include "../src/SuiteSafety.h"

namespace services {

namespace {
using Names = std::vector<std::wstring>;

std::wstring g_ini;
const wchar_t* const kTaskPause = L"Duncans Control - Dienste anhalten";
const wchar_t* const kTaskResume = L"Duncans Control - Dienste fortsetzen";
const wchar_t* const kLog = L"Control";

std::wstring Low(std::wstring s)
{
    if (!s.empty()) CharLowerBuffW(&s[0], static_cast<DWORD>(s.size()));
    return s;
}
bool Same(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }
bool Contains(const Names& v, const std::wstring& n) { return std::any_of(v.begin(), v.end(), [&](const std::wstring& x) { return Same(x, n); }); }
bool StartsWith(const std::wstring& s, const wchar_t* p) { return s.rfind(p, 0) == 0; }

std::wstring WinDir()
{
    wchar_t b[MAX_PATH] = {};
    GetSystemWindowsDirectoryW(b, MAX_PATH);
    return b;
}

// ---- services.ini ----
std::wstring Ini()
{
    if (!g_ini.empty()) return g_ini;
    const std::wstring dir = suite_safety::DataDir();       // "" bei nicht vertrauenswuerdigem Ordner
    if (dir.empty()) return L"";
    const std::wstring p = dir + L"\\services.ini";
    if (suite_safety::IsElevated()) { if (!suite_safety::EnsureTrustedFile(p)) return L""; }
    else if (!suite_safety::IsTrustedFile(p)) return L"";
    return p;
}

std::wstring Get(const wchar_t* section, const wchar_t* key)
{
    const std::wstring p = Ini();
    if (p.empty()) return L"";
    std::vector<wchar_t> b(16384);
    const DWORD n = GetPrivateProfileStringW(section, key, L"", b.data(), static_cast<DWORD>(b.size()), p.c_str());
    return std::wstring(b.data(), n);
}

bool Put(const wchar_t* section, const wchar_t* key, const wchar_t* value)
{
    const std::wstring p = Ini();
    return !p.empty() && WritePrivateProfileStringW(section, key, value, p.c_str()) != FALSE;
}

Names Split(const std::wstring& s)
{
    Names v;
    for (size_t a = 0; a < s.size();) {
        size_t e = s.find(L'|', a);
        if (e == std::wstring::npos) e = s.size();
        if (e > a) v.push_back(s.substr(a, e - a));
        a = e + 1;
    }
    return v;
}

std::wstring Join(const Names& v)
{
    std::wstring r;
    for (const std::wstring& n : v) r += (r.empty() ? L"" : L"|") + n;
    return r;
}

bool SavePaused(const Names& v) { return Put(L"Dienste", L"Angehalten", Join(v).c_str()); }

// ---- Dienstverwaltung ----
struct Handle {
    SC_HANDLE h = nullptr;
    Handle(SC_HANDLE x) : h(x) {}
    ~Handle() { if (h) CloseServiceHandle(h); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    operator SC_HANDLE() const { return h; }
};

template <class T> const T* Config2(SC_HANDLE svc, DWORD level, std::vector<BYTE>& buf)
{
    DWORD need = 0;
    QueryServiceConfig2W(svc, level, nullptr, 0, &need);
    if (need < sizeof(T)) return nullptr;
    buf.assign(need, 0);
    return QueryServiceConfig2W(svc, level, buf.data(), need, &need) ? reinterpret_cast<const T*>(buf.data()) : nullptr;
}

struct Conf {
    bool ok = false, delayed = false, isProtected = false;
    DWORD start = 0, type = 0;
    std::wstring exe, title, text;
};

Conf ReadConf(SC_HANDLE scm, const std::wstring& name)
{
    Conf c;
    Handle svc(OpenServiceW(scm, name.c_str(), SERVICE_QUERY_CONFIG));
    if (!svc) return c;
    DWORD need = 0;
    QueryServiceConfigW(svc, nullptr, 0, &need);
    if (!need) return c;
    std::vector<BYTE> buf(need);
    auto* q = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
    if (!QueryServiceConfigW(svc, q, need, &need)) return c;
    c.ok = true;
    c.start = q->dwStartType;
    c.type = q->dwServiceType;
    c.exe = ExeFromCommand(q->lpBinaryPathName ? q->lpBinaryPathName : L"");
    c.title = q->lpDisplayName ? q->lpDisplayName : name;
    std::vector<BYTE> b2;
    if (auto* d = Config2<SERVICE_DELAYED_AUTO_START_INFO>(svc, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, b2)) c.delayed = d->fDelayedAutostart != FALSE;
    struct Protected { DWORD level; };
    if (auto* p = Config2<Protected>(svc, 12 /* SERVICE_CONFIG_LAUNCH_PROTECTED */, b2)) c.isProtected = p->level != 0;
    if (auto* t = Config2<SERVICE_DESCRIPTIONW>(svc, SERVICE_CONFIG_DESCRIPTION, b2)) if (t->lpDescription) c.text = t->lpDescription;
    return c;
}

DWORD StateOf(SC_HANDLE svc)
{
    SERVICE_STATUS_PROCESS st{};
    DWORD n = 0;
    return QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<BYTE*>(&st), sizeof st, &n) ? st.dwCurrentState : 0;
}

bool WaitState(SC_HANDLE svc, DWORD wanted, DWORD timeoutMs)
{
    const ULONGLONG end = GetTickCount64() + timeoutMs;
    for (;;) {
        const DWORD s = StateOf(svc);
        if (s == wanted) return true;
        if (!s || GetTickCount64() > end) return false;
        if (wanted == SERVICE_RUNNING && s == SERVICE_STOPPED) return false;      // beim Starten wieder ausgegangen
        Sleep(150);
    }
}

struct RealBackend : Backend {
    Handle scm{ OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT) };
    const std::wstring win = WinDir();
    DWORD lastError = 0;

    bool Exists(const std::wstring& n) override
    {
        Handle s(OpenServiceW(scm, n.c_str(), SERVICE_QUERY_STATUS));
        return s != nullptr || GetLastError() != ERROR_SERVICE_DOES_NOT_EXIST;
    }
    bool Running(const std::wstring& n) override
    {
        Handle s(OpenServiceW(scm, n.c_str(), SERVICE_QUERY_STATUS));
        const DWORD st = s ? StateOf(s) : 0;
        return st && st != SERVICE_STOPPED && st != SERVICE_STOP_PENDING;
    }
    bool Disabled(const std::wstring& n) override
    {
        const Conf c = ReadConf(scm, n);
        return c.ok && c.start == SERVICE_DISABLED;
    }
    bool Locked(const std::wstring& n) override
    {
        const Conf c = ReadConf(scm, n);
        return !c.ok || !LockReason(n, c.title, c.exe, win, c.isProtected).empty();
    }
    Names ActiveDependents(const std::wstring& n) override
    {
        Names v;
        Handle s(OpenServiceW(scm, n.c_str(), SERVICE_ENUMERATE_DEPENDENTS));
        if (!s) return v;
        DWORD need = 0, count = 0;
        EnumDependentServicesW(s, SERVICE_ACTIVE, nullptr, 0, &need, &count);
        if (!need) return v;
        std::vector<BYTE> buf(need);
        auto* l = reinterpret_cast<ENUM_SERVICE_STATUSW*>(buf.data());
        if (EnumDependentServicesW(s, SERVICE_ACTIVE, l, need, &need, &count))
            for (DWORD i = 0; i < count; ++i) v.push_back(l[i].lpServiceName);
        return v;
    }
    bool Stop(const std::wstring& n) override
    {
        Handle s(OpenServiceW(scm, n.c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS));
        if (!s) { lastError = GetLastError(); return false; }
        SERVICE_STATUS st{};
        if (!ControlService(s, SERVICE_CONTROL_STOP, &st)) {
            lastError = GetLastError();
            if (lastError == ERROR_SERVICE_NOT_ACTIVE) return true;
            if (StateOf(s) != SERVICE_STOP_PENDING) return false;
        }
        if (WaitState(s, SERVICE_STOPPED, 30000)) return true;
        lastError = ERROR_SERVICE_REQUEST_TIMEOUT;
        return false;
    }
    bool Start(const std::wstring& n) override
    {
        Handle s(OpenServiceW(scm, n.c_str(), SERVICE_START | SERVICE_QUERY_STATUS));
        if (!s) { lastError = GetLastError(); return false; }
        if (StateOf(s) == SERVICE_STOP_PENDING) WaitState(s, SERVICE_STOPPED, 30000);
        if (!StartServiceW(s, 0, nullptr) && GetLastError() != ERROR_SERVICE_ALREADY_RUNNING) { lastError = GetLastError(); return false; }
        if (WaitState(s, SERVICE_RUNNING, 30000)) return true;
        lastError = ERROR_SERVICE_REQUEST_TIMEOUT;
        return false;
    }
};

// Privater Arbeitsspeicher je Prozess (wie im Task-Manager). Ueber die Prozessliste des Kernels, weil sich Dienstprozesse ohne
// Administratorrechte nicht oeffnen lassen.
std::map<DWORD, unsigned long long> ProcessRam()
{
    struct Entry {                                  // Anfang von SYSTEM_PROCESS_INFORMATION (x64)
        ULONG next, threads;
        LARGE_INTEGER privateWorkingSet;
        BYTE reserved[40];
        USHORT nameLen, nameMax;
        PWSTR name;
        LONG priority;
        HANDLE pid;
    };
    std::map<DWORD, unsigned long long> out;
    using Fn = LONG(WINAPI*)(ULONG, PVOID, ULONG, PULONG);
    static const Fn query = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
    if (!query) return out;
    std::vector<BYTE> buf(1u << 20);
    for (int tries = 0; tries < 8; ++tries) {
        ULONG need = 0;
        const LONG r = query(5 /* SystemProcessInformation */, buf.data(), static_cast<ULONG>(buf.size()), &need);
        if (r == static_cast<LONG>(0xC0000004)) { buf.resize(std::max<size_t>(buf.size() * 2, need + 65536u)); continue; }
        if (r < 0) return out;
        for (size_t off = 0; off + sizeof(Entry) <= buf.size();) {
            const auto* e = reinterpret_cast<const Entry*>(buf.data() + off);
            out[static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(e->pid))] = static_cast<unsigned long long>(e->privateWorkingSet.QuadPart);
            if (!e->next) break;
            off += e->next;
        }
        return out;
    }
    return out;
}

bool SetStart(SC_HANDLE scm, const std::wstring& name, DWORD start, bool delayed, std::wstring& error)
{
    Handle svc(OpenServiceW(scm, name.c_str(), SERVICE_CHANGE_CONFIG));
    if (!svc || !ChangeServiceConfigW(svc, SERVICE_NO_CHANGE, start, SERVICE_NO_CHANGE, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr)) {
        error = L"Der Starttyp von „" + name + L"“ lässt sich nicht ändern (Fehler " + std::to_wstring(GetLastError()) + L").";
        return false;
    }
    if (start == SERVICE_AUTO_START) {
        SERVICE_DELAYED_AUTO_START_INFO d{ delayed ? TRUE : FALSE };
        ChangeServiceConfig2W(svc, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, &d);
    }
    return true;
}

// ---- geplante Aufgaben ----
struct Com {
    bool ok = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    ~Com() { if (ok) CoUninitialize(); }
};
struct Bstr {
    BSTR b;
    explicit Bstr(const std::wstring& s) : b(SysAllocString(s.c_str())) {}
    ~Bstr() { SysFreeString(b); }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
};

ITaskFolder* RootFolder()
{
    ITaskService* svc = nullptr;
    if (FAILED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService, reinterpret_cast<void**>(&svc)))) return nullptr;
    VARIANT none;
    VariantInit(&none);
    ITaskFolder* folder = nullptr;
    const Bstr root(L"\\");
    if (FAILED(svc->Connect(none, none, none, none)) || FAILED(svc->GetFolder(root.b, &folder))) folder = nullptr;
    svc->Release();
    return folder;
}

std::wstring CopyPath()
{
    const std::wstring d = suite_safety::DataDir();
    return d.empty() ? L"" : d + L"\\watch\\DuncansControl.exe";
}

std::wstring Xml(const std::wstring& s)
{
    std::wstring o;
    for (wchar_t c : s) {
        if (c == L'&') o += L"&amp;";
        else if (c == L'<') o += L"&lt;";
        else if (c == L'>') o += L"&gt;";
        else o += c;
    }
    return o;
}

bool EnsureTasks(std::wstring& error)
{
    const std::wstring target = CopyPath();
    if (target.empty()) { error = L"Der Datenordner unter %ProgramData% ist nicht vertrauenswürdig."; return false; }
    CreateDirectoryW(target.substr(0, target.rfind(L'\\')).c_str(), nullptr);
    wchar_t self[MAX_PATH] = {}, user[256] = {}, domain[256] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    if (!suite_safety::EnsureTrustedFile(target) || (!Same(self, target) && !CopyFileW(self, target.c_str(), FALSE))) {
        error = L"Die geschützte Programmkopie konnte nicht angelegt werden.";
        return false;
    }
    GetEnvironmentVariableW(L"USERNAME", user, 256);
    GetEnvironmentVariableW(L"USERDOMAIN", domain, 256);
    Com com;
    ITaskFolder* folder = RootFolder();
    if (!folder) { error = L"Die Aufgabenplanung ist nicht erreichbar."; return false; }
    HRESULT hr = S_OK;
    for (const bool pause : { true, false }) {
        // Kein Ausloeser: laeuft nur, wenn der Zock-Modus sie startet
        const Bstr xml(L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">"
                       L"<RegistrationInfo><Description>Duncan's Control: h\x00E4lt ausgew\x00E4hlte Dienste beim Zocken an bzw. startet sie wieder.</Description></RegistrationInfo>"
                       L"<Principals><Principal id=\"Author\"><UserId>" + Xml(std::wstring(domain) + L"\\" + user) +
                       L"</UserId><LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>"
                       L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
                       L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries><AllowStartOnDemand>true</AllowStartOnDemand><ExecutionTimeLimit>PT10M</ExecutionTimeLimit>"
                       L"<Priority>5</Priority></Settings><Actions Context=\"Author\"><Exec><Command>" + Xml(target) + L"</Command><Arguments>" +
                       (pause ? L"--pause-services" : L"--resume-services") + L"</Arguments></Exec></Actions></Task>");
        const Bstr name(pause ? kTaskPause : kTaskResume);
        VARIANT none;
        VariantInit(&none);
        IRegisteredTask* task = nullptr;
        hr = folder->RegisterTask(name.b, xml.b, TASK_CREATE_OR_UPDATE, none, none, TASK_LOGON_INTERACTIVE_TOKEN, none, &task);
        if (task) task->Release();
        if (FAILED(hr)) break;
    }
    folder->Release();
    if (FAILED(hr)) {
        wchar_t code[16];
        swprintf(code, 16, L"0x%08X", static_cast<unsigned>(hr));
        error = std::wstring(L"Die geplante Aufgabe konnte nicht angelegt werden (") + code + L").";
        return false;
    }
    return true;
}

void RemoveTasks()
{
    Com com;
    if (ITaskFolder* folder = RootFolder()) {
        for (const wchar_t* n : { kTaskPause, kTaskResume }) { const Bstr b(n); folder->DeleteTask(b.b, 0); }
        folder->Release();
    }
    const std::wstring copy = CopyPath();
    if (!copy.empty()) DeleteFileW(copy.c_str());
}

// Startet die Aufgabe und wartet auf ihr Ende. false: fehlt, startet nicht oder wird nicht fertig.
bool RunTask(const wchar_t* taskName)
{
    Com com;
    ITaskFolder* folder = RootFolder();
    if (!folder) return false;
    IRegisteredTask* task = nullptr;
    const Bstr name(taskName);
    folder->GetTask(name.b, &task);
    folder->Release();
    if (!task) return false;
    VARIANT none;
    VariantInit(&none);
    IRunningTask* run = nullptr;
    bool done = false;
    if (SUCCEEDED(task->Run(none, &run))) {
        if (run) run->Release();
        for (const ULONGLONG end = GetTickCount64() + 180000; !done && GetTickCount64() < end;) {
            Sleep(250);
            TASK_STATE st = TASK_STATE_UNKNOWN;
            if (FAILED(task->get_State(&st))) break;
            done = st != TASK_STATE_RUNNING && st != TASK_STATE_QUEUED;
        }
    }
    task->Release();
    return done;
}

int RunLocked(bool pause)          // mit Administratorrechten; nie zwei Umschaltungen gleichzeitig
{
    HANDLE m = CreateMutexW(nullptr, FALSE, L"DuncansControl.Services");
    if (!m) return 1;
    const DWORD w = WaitForSingleObject(m, 180000);
    if (w != WAIT_OBJECT_0 && w != WAIT_ABANDONED) { CloseHandle(m); return 1; }
    RealBackend b;
    Names paused = PausedList();
    const int errors = pause ? PauseAll(b, PauseList(), paused, SavePaused) : ResumeAll(b, paused, SavePaused);
    suite_safety::Log(kLog, std::wstring(pause ? L"Dienste angehalten: " : L"Dienste fortgesetzt, noch offen: ") + Join(paused) +
                            (errors ? L" (" + std::to_wstring(errors) + L" Fehler)" : L""));
    ReleaseMutex(m);
    CloseHandle(m);
    return errors ? 1 : 0;
}

Names StillStopped()               // angehalten und wirklich nicht laufend (nach einem Neustart laufen sie schon wieder)
{
    Names v;
    RealBackend b;
    for (const std::wstring& n : PausedList()) if (b.Exists(n) && !b.Disabled(n) && !b.Running(n)) v.push_back(n);
    return v;
}

std::wstring Count(size_t n) { return std::to_wstring(n) + (n == 1 ? L" Dienst" : L" Dienste"); }
}  // namespace

// ---------- Logik ----------
std::wstring ExeFromCommand(const std::wstring& command)
{
    std::wstring s = command;
    if (!s.empty() && s[0] == L'"') {
        const size_t e = s.find(L'"', 1);
        s = s.substr(1, e == std::wstring::npos ? std::wstring::npos : e - 1);
    } else {
        const size_t e = Low(s).find(L".exe");
        if (e != std::wstring::npos) s = s.substr(0, e + 4);
    }
    wchar_t b[1024] = {};
    const DWORD n = ExpandEnvironmentStringsW(s.c_str(), b, 1024);
    return n && n <= 1024 ? std::wstring(b) : s;
}

bool IsWindowsExe(const std::wstring& exe, const std::wstring& winDir)
{
    const std::wstring e = Low(exe);
    return StartsWith(e, (Low(winDir) + L"\\").c_str()) || StartsWith(e, L"\\systemroot\\") || StartsWith(e, L"system32\\");
}

std::wstring LockReason(const std::wstring& name, const std::wstring& title, const std::wstring& exe, const std::wstring& winDir, bool launchProtected)
{
    const std::wstring n = Low(name), e = Low(exe), all = n + L"|" + Low(title) + L"|" + e;
    if (e.empty()) return L"Unbekanntes Programm";
    if (launchProtected) return L"Von Windows geschützt";
    if (n == L"wsearch") return L"";                                            // einziger Windows-Dienst, der pausiert werden darf
    struct Rule { const wchar_t* text; const wchar_t* reason; };
    static const Rule rules[] = {
        { L"battleye", L"Anti-Cheat" }, { L"beservice", L"Anti-Cheat" }, { L"easyanticheat", L"Anti-Cheat" }, { L"vanguard", L"Anti-Cheat" }, { L"faceit", L"Anti-Cheat" },
        { L"punkbuster", L"Anti-Cheat" }, { L"anticheat", L"Anti-Cheat" }, { L"anti-cheat", L"Anti-Cheat" }, { L"xigncode", L"Anti-Cheat" }, { L"gameguard", L"Anti-Cheat" }, { L"ricochet", L"Anti-Cheat" },
        { L"windows defender", L"Virenschutz" }, { L"\\avast", L"Virenschutz" }, { L"\\avg\\", L"Virenschutz" }, { L"\\avira", L"Virenschutz" }, { L"kaspersky", L"Virenschutz" },
        { L"bitdefender", L"Virenschutz" }, { L"\\eset\\", L"Virenschutz" }, { L"\\norton", L"Virenschutz" }, { L"symantec", L"Virenschutz" }, { L"mcafee", L"Virenschutz" },
        { L"malwarebytes", L"Virenschutz" }, { L"sophos", L"Virenschutz" }, { L"g data", L"Virenschutz" }, { L"f-secure", L"Virenschutz" }, { L"trend micro", L"Virenschutz" },
        { L"antivirus", L"Virenschutz" }, { L"firewall", L"Firewall" }, { L"glasswire", L"Firewall" }, { L"simplewall", L"Firewall" }, { L"portmaster", L"Firewall" },
        { L"vpn", L"Netzwerk" }, { L"tailscale", L"Netzwerk" }, { L"wireguard", L"Netzwerk" }, { L"zerotier", L"Netzwerk" }, { L"mullvad", L"Netzwerk" }, { L"hamachi", L"Netzwerk" },
        { L"cloudflare", L"Netzwerk" }, { L"killer", L"Netzwerk" }, { L"radmin", L"Netzwerk" }, { L"network", L"Netzwerk" },
        { L"audio", L"Ton" }, { L"nahimic", L"Ton" }, { L"realtek", L"Ton" }, { L"dolby", L"Ton" }, { L"\\dts", L"Ton" }, { L"steelseries", L"Ton und Geräte" }, { L"voicemeeter", L"Ton" },
        { L"nvidia", L"Grafiktreiber" }, { L"\\amd\\", L"Grafiktreiber" }, { L"radeon", L"Grafiktreiber" }, { L"\\intel", L"Treiber" }, { L"driver", L"Treiber" },
        { L"nzxt", L"Kühlung und Geräte" }, { L"corsair", L"Kühlung und Geräte" }, { L"\\asus", L"Kühlung und Geräte" }, { L"armoury", L"Kühlung und Geräte" }, { L"\\msi\\", L"Kühlung und Geräte" },
        { L"gigabyte", L"Kühlung und Geräte" }, { L"fancontrol", L"Kühlung und Geräte" }, { L"logitech", L"Eingabegeräte" }, { L"lghub", L"Eingabegeräte" }, { L"razer", L"Eingabegeräte" }, { L"gameinput", L"Eingabegeräte" },
        { L"thrustmaster", L"Eingabegeräte" }, { L"vigem", L"Eingabegeräte" }, { L"xbox", L"Spiele und Controller" }, { L"gamingservices", L"Spiele und Controller" },
        { L"steam client", L"Spiele-Launcher" }, { L"steamservice", L"Spiele-Launcher" }, { L"epic", L"Spiele-Launcher" }, { L"ea desktop", L"Spiele-Launcher" }, { L"eabackground", L"Spiele-Launcher" }, { L"origin client", L"Spiele-Launcher" },
        { L"ubisoft", L"Spiele-Launcher" }, { L"rockstar", L"Spiele-Launcher" }, { L"battle.net", L"Spiele-Launcher" }, { L"\\gog", L"Spiele-Launcher" }, { L"riot client", L"Spiele-Launcher" }, { L"riot games", L"Spiele-Launcher" },
        { L"veracrypt", L"Verschlüsselung" }, { L"duncans", L"Gehört zur Suite" },
    };
    if (n == L"vgc") return L"Anti-Cheat";
    for (const Rule& r : rules) if (all.find(r.text) != std::wstring::npos) return r.reason;
    if (IsWindowsExe(exe, winDir)) return L"Gehört zu Windows";
    return L"";
}

std::wstring About(const std::wstring& name, const std::wstring& exe)
{
    const std::wstring n = Low(name), all = n + L"|" + Low(exe);
    auto has = [&](const wchar_t* t) { return all.find(t) != std::wstring::npos; };
    if (n == L"wsearch") return L"Sucht in Dateien und Startmenü. Angehalten findet die Suche weniger und ist langsamer.";
    if (StartsWith(n, L"sqltelemetry")) return L"Sendet Nutzungsdaten der Datenbank an Microsoft. Dauerhaft abschalten geht unter Privatsphäre.";
    if (has(L"jtlwawi") && StartsWith(n, L"mssql")) return L"Datenbank von JTL-Wawi. Ohne sie startet JTL-Wawi nicht, dann hier vorher auf „Starten“ klicken.";
    if (StartsWith(n, L"mssql")) return L"Datenbank für andere Programme. Ohne sie gehen diese nicht, dann hier auf „Starten“ klicken.";
    if (n == L"sqlbrowser") return L"Hilft Programmen, eine SQL-Datenbank im Netzwerk zu finden. JTL-Wawi kann ihn brauchen.";
    if (n == L"sqlwriter") return L"Nur für Sicherungen von SQL-Datenbanken nötig.";
    if (has(L"mysql") || has(L"mariadb") || has(L"postgres") || has(L"mongo")) return L"Datenbank. Programme, die sie nutzen, gehen ohne sie nicht.";
    if (has(L"docker")) return L"Für Docker-Container. Laufende Container können dabei stehen bleiben.";
    if (has(L"vmware") || has(L"virtualbox")) return L"Für virtuelle Maschinen. Nicht anhalten, solange eine läuft.";
    if (has(L"parsec") || has(L"teamviewer") || has(L"anydesk") || has(L"rustdesk") || has(L"sunshine")) return L"Fernzugriff. Nicht anhalten, wenn du dich von außen mit dem PC verbindest.";
    if (has(L"adobe")) return L"Updates und Lizenzen von Adobe. Adobe-Programme starten ihn bei Bedarf.";
    if (has(L"edgeupdate") || has(L"googleupdater") || has(L"braveupdate") || n == L"brave" || n == L"bravem" || n == L"gupdate") return L"Hält den Browser aktuell. Läuft nur kurz, Anhalten bringt kaum etwas.";
    if (has(L"wallpaper")) return L"Für bewegte Hintergrundbilder.";
    if (has(L"cowork-svc")) return L"Gehört zur Claude-App.";
    if (has(L"bonjour") || has(L"mdnsresponder")) return L"Findet Apple-Geräte und Drucker im Netzwerk.";
    if (has(L"printer") || has(L"epson") || has(L"canon") || has(L"\\hp\\")) return L"Für Drucker und Scanner.";
    return L"";
}

int PauseAll(Backend& b, const Names& wanted, Names& paused, bool (*save)(const Names&))
{
    int errors = 0;
    for (const std::wstring& name : wanted) {
        if (!b.Exists(name) || !b.Running(name)) continue;
        if (b.Locked(name)) { ++errors; continue; }                             // Sperrliste gilt auch hier, nicht nur in der Oberflaeche
        Names order = b.ActiveDependents(name);
        if (std::any_of(order.begin(), order.end(), [&](const std::wstring& d) { return b.Locked(d); })) { ++errors; continue; }
        order.push_back(name);
        for (const std::wstring& n : order) {
            const Names before = paused;
            if (!Contains(paused, n)) paused.push_back(n);
            if (!save(paused)) { paused = before; ++errors; break; }            // ohne Vermerk nichts anhalten
            if (!b.Stop(n)) {
                ++errors;
                if (b.Running(n)) { paused = before; save(paused); }            // laeuft weiter: nichts fortzusetzen
                break;
            }
        }
    }
    return errors;
}

int ResumeAll(Backend& b, Names& paused, bool (*save)(const Names&))
{
    int errors = 0;
    Names left;
    for (auto it = paused.rbegin(); it != paused.rend(); ++it) {
        if (!b.Exists(*it) || b.Disabled(*it) || b.Running(*it) || b.Start(*it)) continue;   // inzwischen entfernt oder abgeschaltet: nichts zu tun
        ++errors;
        left.insert(left.begin(), *it);
    }
    paused = left;
    if (!save(paused)) ++errors;
    return errors;
}

// ---------- System ----------
void SetIniForTest(const std::wstring& path) { g_ini = path; }
Names PauseList() { return Split(Get(L"Dienste", L"BeimZocken")); }
Names PausedList() { return Split(Get(L"Dienste", L"Angehalten")); }

std::vector<Info> List()
{
    std::vector<Info> out;
    Handle scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE));
    if (!scm) return out;
    DWORD need = 0, count = 0, resume = 0;
    EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL, nullptr, 0, &need, &count, &resume, nullptr);
    std::vector<BYTE> buf(need + 16384u);
    resume = 0;
    if (!EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL, buf.data(), static_cast<DWORD>(buf.size()), &need, &count, &resume, nullptr)) return out;
    const auto* l = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buf.data());
    const auto ram = ProcessRam();
    const std::wstring win = WinDir();
    const Names pause = PauseList(), paused = PausedList();
    for (DWORD i = 0; i < count; ++i) {
        Info s;
        s.name = l[i].lpServiceName;
        const Conf c = ReadConf(scm, s.name);
        if (!c.ok || !(c.type & SERVICE_WIN32_OWN_PROCESS) || (c.type & 0xC0)) continue;      // 0xC0: Dienste je Benutzer
        if (IsWindowsExe(c.exe, win) && !Same(s.name, L"WSearch")) continue;                  // Windows selbst steht nicht in der Liste
        s.title = l[i].lpDisplayName ? l[i].lpDisplayName : s.name;
        s.exe = c.exe;
        s.state = l[i].ServiceStatusProcess.dwCurrentState;
        s.start = c.start;
        s.delayed = c.delayed;
        s.pause = Contains(pause, s.name);
        s.paused = s.state == SERVICE_STOPPED && Contains(paused, s.name);
        s.demandByUs = !Get(L"Original", s.name.c_str()).empty();
        if (s.state == SERVICE_STOPPED && s.start != SERVICE_AUTO_START && !s.pause && !s.paused && !s.demandByUs) continue;
        s.lockReason = LockReason(s.name, s.title, s.exe, win, c.isProtected);
        s.demandAllowed = !Same(s.name, L"WSearch") && !StartsWith(Low(s.name), L"sqltelemetry");
        s.about = About(s.name, s.exe);
        if (s.about.empty()) s.about = c.text.empty() ? L"Control kennt diesen Dienst nicht. Nur anhalten, wenn du weißt, wofür er da ist." : c.text;
        const auto it = ram.find(l[i].ServiceStatusProcess.dwProcessId);
        if (l[i].ServiceStatusProcess.dwProcessId && it != ram.end()) s.ram = it->second;
        out.push_back(std::move(s));
    }
    std::stable_sort(out.begin(), out.end(), [](const Info& a, const Info& b) {
        if (a.lockReason.empty() != b.lockReason.empty()) return a.lockReason.empty();
        return a.ram > b.ram;
    });
    return out;
}

bool SetPause(const std::wstring& name, bool on, std::wstring& error)
{
    Names v = PauseList();
    if (on) {
        RealBackend b;
        if (b.Locked(name)) { error = L"Dieser Dienst ist gesperrt."; return false; }
        if (!EnsureTasks(error)) return false;
        if (!Contains(v, name)) v.push_back(name);
    } else v.erase(std::remove_if(v.begin(), v.end(), [&](const std::wstring& x) { return Same(x, name); }), v.end());
    if (!Put(L"Dienste", L"BeimZocken", Join(v).c_str())) { error = L"Die Auswahl konnte nicht gespeichert werden."; return false; }
    if (v.empty() && PausedList().empty()) RemoveTasks();
    return true;
}

bool SetDemand(const std::wstring& name, bool on, std::wstring& error)
{
    RealBackend b;
    const Conf c = ReadConf(b.scm, name);
    if (!c.ok || b.Locked(name)) { error = L"Dieser Dienst ist gesperrt."; return false; }
    const std::wstring old = Get(L"Original", name.c_str());
    if (on) {
        if (c.start != SERVICE_AUTO_START) return true;
        if (old.empty() && !Put(L"Original", name.c_str(), (std::to_wstring(c.start) + (c.delayed ? L":1" : L":0")).c_str())) {
            error = L"Der bisherige Starttyp konnte nicht gesichert werden.";
            return false;
        }
        if (!SetStart(b.scm, name, SERVICE_DEMAND_START, false, error)) { if (old.empty()) Put(L"Original", name.c_str(), nullptr); return false; }
    } else {
        if (old.empty()) return true;
        if (!SetStart(b.scm, name, wcstoul(old.c_str(), nullptr, 10), old.find(L":1") != std::wstring::npos, error)) return false;
        Put(L"Original", name.c_str(), nullptr);
    }
    suite_safety::Log(kLog, L"Dienst " + name + (on ? L": startet nur noch bei Bedarf" : L": Starttyp wiederhergestellt"));
    return true;
}

bool StartNow(const std::wstring& name, std::wstring& error)
{
    RealBackend b;
    if (b.Locked(name)) { error = L"Dieser Dienst ist gesperrt."; return false; }
    if (!b.Start(name)) { error = L"„" + name + L"“ lässt sich nicht starten (Fehler " + std::to_wstring(b.lastError) + L")."; return false; }
    Names p = PausedList();
    p.erase(std::remove_if(p.begin(), p.end(), [&](const std::wstring& x) { return Same(x, name); }), p.end());
    SavePaused(p);
    return true;
}

bool StopNow(const std::wstring& name, std::wstring& error)
{
    RealBackend b;
    Names order = b.ActiveDependents(name);
    order.push_back(name);
    for (const std::wstring& n : order) if (b.Locked(n)) { error = L"„" + n + L"“ ist gesperrt und hängt daran."; return false; }
    for (const std::wstring& n : order)
        if (!b.Stop(n)) { error = L"„" + n + L"“ lässt sich nicht beenden (Fehler " + std::to_wstring(b.lastError) + L")."; return false; }
    return true;
}

bool ResetAll(std::wstring& error)
{
    bool ok = RunLocked(false) == 0;
    if (!ok) error = L"Mindestens ein angehaltener Dienst lässt sich nicht starten.";
    std::vector<wchar_t> keys(32768);
    const std::wstring ini = Ini();
    if (!ini.empty()) GetPrivateProfileStringW(L"Original", nullptr, L"", keys.data(), static_cast<DWORD>(keys.size()), ini.c_str());
    RealBackend b;
    for (const wchar_t* k = keys.data(); *k; k += wcslen(k) + 1) {
        if (!b.Exists(k)) Put(L"Original", k, nullptr);                         // Programm inzwischen deinstalliert
        else ok = SetDemand(k, false, error) && ok;
    }
    ok = Put(L"Dienste", L"BeimZocken", nullptr) && ok;
    if (PausedList().empty()) RemoveTasks();
    return ok;
}

void RefreshCopy()
{
    const std::wstring target = CopyPath();
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    WIN32_FILE_ATTRIBUTE_DATA a{}, b{};
    if (target.empty() || Same(self, target) || !GetFileAttributesExW(target.c_str(), GetFileExInfoStandard, &a) || !GetFileAttributesExW(self, GetFileExInfoStandard, &b)) return;
    if (a.nFileSizeLow == b.nFileSizeLow && CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime) == 0) return;
    if (suite_safety::EnsureTrustedFile(target)) CopyFileW(self, target.c_str(), FALSE);
}

bool Pause(std::wstring& note)
{
    note.clear();
    RealBackend b;
    Names want;
    for (const std::wstring& n : PauseList()) if (b.Running(n)) want.push_back(n);
    if (want.empty()) return true;
    const bool ran = suite_safety::IsElevated() ? (RunLocked(true), true) : RunTask(kTaskPause);
    size_t stopped = 0;
    for (const std::wstring& n : want) if (!b.Running(n)) ++stopped;
    if (stopped) note = Count(stopped) + L" angehalten";
    if (stopped < want.size()) note += (note.empty() ? L"" : L", ") + Count(want.size() - stopped) + L" nicht angehalten";
    return ran && stopped == want.size();
}

bool Resume(std::wstring& note)
{
    note.clear();
    const size_t before = StillStopped().size();
    if (!before) return true;
    if (suite_safety::IsElevated()) RunLocked(false);
    else RunTask(kTaskResume);
    const size_t left = StillStopped().size();
    if (left < before) note = Count(before - left) + L" wieder gestartet";
    if (left) note += (note.empty() ? L"" : L", ") + Count(left) + L" nicht gestartet (siehe Seite Dienste)";
    return left == 0;
}

bool HandleCommandLine(int& exitCode)
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const std::wstring a = argv && argc >= 2 ? argv[1] : L"";
    if (argv) LocalFree(argv);
    if (a != L"--pause-services" && a != L"--resume-services") return false;
    exitCode = suite_safety::IsElevated() ? RunLocked(a == L"--pause-services") : 5;
    return true;
}

}  // namespace services
