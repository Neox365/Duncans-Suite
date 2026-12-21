// update.inc - Update ueber GitHub Releases (Teil von Download-Cleaner.cpp, wird dort eingebunden).
// ---- Update ueber GitHub Releases ----
// Im Repo-Release liegen: DuncansTidy.exe, DuncansTidy.exe.sha256, version.txt und changelog.txt.
static const wchar_t* kRepo = L"Neox365/Duncans-Tidy-ToolSet";  // "Besitzer/Repository" auf GitHub
constexpr UINT WM_UPDATE_FOUND = WM_APP + 1;
constexpr UINT WM_SHOW_WHATSNEW = WM_APP + 2;
constexpr UINT WM_SCAN_DONE = WM_APP + 3;
constexpr size_t kMaxDownload = 50u * 1024 * 1024;
static std::wstring g_newVersion;
// Beschriftung des Update-Knopfs; %s wird durch die Versionsnummer ersetzt (Satzbau je Sprache verschieden)
static std::wstring UpdateButtonText() {
    std::wstring s = L"Update auf v%s installieren";
    const size_t p = s.find(L"%s");
    if (p != std::wstring::npos) s.replace(p, 2, g_newVersion);
    return s;
}
static std::wstring g_notes;  // Aenderungen der neuen Version (aus changelog.txt)

// got/total (optional): Fortschritt des Downloads in Bytes, fuer den Fortschrittsbalken
static bool HttpGet(const std::wstring& path, std::string& out, std::atomic<unsigned long long>* got = nullptr,
                    std::atomic<unsigned long long>* total = nullptr) {
    bool ok = false;
    HINTERNET s = WinHttpOpen(L"DuncansTidy-Updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (s) WinHttpSetTimeouts(s, 5000, 8000, 10000, 15000);  // Aufloesen, Verbinden, Senden, Empfangen (ms)
    HINTERNET c = s ? WinHttpConnect(s, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr;
    if (r && WinHttpSendRequest(r, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr)) {
        DWORD status = 0, sz = sizeof status;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &sz, nullptr);
        if (status == 200) {
            ok = true;
            DWORD n;
            char buf[16384];
            DWORD len = 0, ls = sizeof len;
            if (total && WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &len, &ls, nullptr)) *total = len;
            while (WinHttpReadData(r, buf, sizeof buf, &n) && n) {
                out.append(buf, n);
                if (got) *got = out.size();
                if (out.size() > kMaxDownload) { ok = false; break; }
            }
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    return ok;
}

static std::wstring AssetPath(const wchar_t* file) {
    return std::wstring(L"/") + kRepo + L"/releases/latest/download/" + file;
}

// "0.5.1" -> {0,5,1}; true, wenn a neuer als b ist
static bool IsNewer(const std::string& a, const std::wstring& bw) {
    auto parse = [](const std::string& s) {
        std::vector<int> v;
        size_t i = 0;
        while (i < s.size()) {
            while (i < s.size() && !isdigit((unsigned char)s[i])) ++i;
            if (i >= s.size()) break;
            v.push_back(atoi(s.c_str() + i));
            while (i < s.size() && isdigit((unsigned char)s[i])) ++i;
        }
        return v;
    };
    std::string b;
    for (wchar_t ch : bw) b.push_back((char)ch);
    auto x = parse(a), y = parse(b);
    x.resize(std::max(x.size(), y.size()));
    y.resize(x.size());
    return x > y;
}

static std::string Sha256Hex(const std::string& data) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::string hex;
    UCHAR digest[32];
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0 &&
        BCryptHashData(hash, (PUCHAR)data.data(), (ULONG)data.size(), 0) == 0 &&
        BCryptFinishHash(hash, digest, sizeof digest, 0) == 0) {
        for (UCHAR b : digest) {
            char t[3];
            sprintf_s(t, "%02x", b);
            hex += t;
        }
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return hex;
}

// Prueft die Signatur (ECDSA P-256 ueber SHA-256) mit dem einkompilierten oeffentlichen Schluessel.
// Nur wer den privaten Schluessel besitzt, kann gueltige Updates signieren.
static bool VerifyUpdateSignature(const std::string& data, const std::string& sig) {
    if (sig.size() != 64) return false;
    BCRYPT_ALG_HANDLE sha = nullptr, ecc = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    UCHAR digest[32];
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&sha, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptHash(sha, nullptr, 0, (PUCHAR)data.data(), (ULONG)data.size(), digest, sizeof digest) == 0 &&
        BCryptOpenAlgorithmProvider(&ecc, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptImportKeyPair(ecc, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, (PUCHAR)kUpdatePublicKey, (ULONG)sizeof kUpdatePublicKey, 0) == 0 &&
        BCryptVerifySignature(key, nullptr, digest, sizeof digest, (PUCHAR)sig.data(), (ULONG)sig.size(), 0) == 0)
        ok = true;
    if (key) BCryptDestroyKey(key);
    if (ecc) BCryptCloseAlgorithmProvider(ecc, 0);
    if (sha) BCryptCloseAlgorithmProvider(sha, 0);
    return ok;
}

static std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    if (!w.empty() && w[0] == 0xFEFF) w.erase(0, 1);  // BOM
    return w;
}

static fs::path WhatsNewFile() { return StateFile().parent_path() / L"whatsnew.txt"; }

// Laedt die neue .exe, prueft die SHA-256-Summe, tauscht sich selbst aus und startet neu.
// Laeuft im Hintergrund; die Oberflaeche zeigt einen Fortschrittsbalken (g_updPhase, g_updGot, g_updTotal)
constexpr UINT WM_UPDATE_RESULT = WM_APP + 7;  // wParam 1 = installiert (Programm beenden), 0 = Fehler (Text in g_updMsg)
static std::atomic<bool> g_updating{false};
static std::atomic<unsigned long long> g_updGot{0}, g_updTotal{0};
static std::atomic<int> g_updPhase{0};  // 0 = laden, 1 = pruefen, 2 = installieren
static std::wstring g_updMsg;
static std::mutex g_updMx;

static void UpdateWorker(HWND h) {
    auto fail = [h](const wchar_t* msg) {
        { std::lock_guard<std::mutex> lk(g_updMx); g_updMsg = msg; }
        PostMessageW(h, WM_UPDATE_RESULT, 0, 0);
    };
    g_updPhase = 0;
    g_updGot = 0;
    g_updTotal = 0;
    std::string exe, sum;
    if (!HttpGet(AssetPath(L"DuncansTidy.exe"), exe, &g_updGot, &g_updTotal) || !HttpGet(AssetPath(L"DuncansTidy.exe.sha256"), sum)) {
        fail(L"Download fehlgeschlagen. Bitte später erneut versuchen.");
        return;
    }
    g_updPhase = 1;
    std::string want = sum.substr(0, 64);
    for (auto& ch : want) ch = (char)tolower((unsigned char)ch);
    if (exe.size() < 1024 || Sha256Hex(exe) != want) {
        fail(L"Die heruntergeladene Datei ist ungültig (Prüfsumme stimmt nicht). Update abgebrochen.");
        return;
    }
    // Echtheit: nur von Duncan signierte Updates werden installiert
    std::string sig;
    if (!HttpGet(AssetPath(L"DuncansTidy.exe.sig"), sig) || !VerifyUpdateSignature(exe, sig)) {
        fail(L"Die Signatur des Updates ist ungültig oder fehlt. Aus Sicherheitsgründen wird es NICHT installiert.");
        return;
    }
    g_updPhase = 2;
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring cur = self, nw = cur + L".new", old = cur + L".old";
    {
        std::ofstream f(nw, std::ios::binary);
        f.write(exe.data(), (std::streamsize)exe.size());
        if (!f) {
            fail(L"Konnte die neue Datei nicht speichern.");
            return;
        }
    }
    // Kein Rueckschritt: nur eine echt neuere Version installieren (die Signatur allein wuerde auch eine alte, signierte Version zulassen)
    const auto newVer = ExeVersion(nw), curVer = ExeVersion(cur);
    if (newVer.empty() || !(newVer > curVer)) {
        DeleteFileW(nw.c_str());
        fail(L"Das Update ist nicht neuer als die installierte Version und wird nicht installiert.");
        return;
    }
    DeleteFileW(old.c_str());
    // Laufende .exe kann umbenannt, aber nicht ueberschrieben werden
    if (!MoveFileW(cur.c_str(), old.c_str()) || !MoveFileW(nw.c_str(), cur.c_str())) {
        MoveFileW(old.c_str(), cur.c_str());  // zurueckrollen
        DeleteFileW(nw.c_str());
        fail(L"Update konnte nicht installiert werden.");
        return;
    }
    // Aenderungen merken, damit die neue Version sie einmal anzeigt
    if (!g_notes.empty()) {
        std::wstring text = L"Version " + g_newVersion + L"\n\n" + g_notes;
        int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
        std::string u(n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), u.data(), n, nullptr, nullptr);
        std::ofstream{WhatsNewFile(), std::ios::binary} << u;
    }
    ShellExecuteW(nullptr, L"open", cur.c_str(), nullptr, nullptr, SW_SHOW);
    PostMessageW(h, WM_UPDATE_RESULT, 1, 0);
}

static void DoUpdate(HWND h) {
    if (g_updating.exchange(true)) return;
    Bg([h] { UpdateWorker(h); });
}

