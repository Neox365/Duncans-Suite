// seiten.inc - Gruppen-Karten, Auswahlmenues und Zeichnen der Seiten (Teil von Download-Cleaner.cpp, wird dort eingebunden).
// ---- Gruppen ("Ordner") in der Liste von Temp und Systemdateien ----
// Statt hunderter kryptischer Namen sieht man ein paar verstaendliche Gruppen, die sich per Klick aufklappen lassen.
// Es werden keine Dateien verschoben; die Gruppen gibt es nur in der Anzeige.
static std::vector<int> g_itemGroup;  // Gruppe pro Eintrag in g_items (parallel), leer = keine Gruppen
constexpr int kFreshGroup = 9;        // Downloads: "Neue Downloads", ist zu Beginn aus
static bool IsFreshGroup(int cat, int g) { return cat == CAT_DL && g == kFreshGroup; }

static bool LooksRandom(const std::wstring& n) {  // GUID oder lange Hex-Zeichenfolge
    int hex = 0;
    for (wchar_t c : n) {
        if (iswxdigit(c)) ++hex;
        else if (c != L'-' && c != L'{' && c != L'}' && c != L'_' && c != L'.') return false;
    }
    return hex >= 8;
}

static int GroupOf(int cat, const fs::path& p) {
    const std::wstring n = p.filename().wstring();
    if (cat == CAT_TEMP) {
        std::error_code ec;
        if (fs::is_directory(p, ec)) return LooksRandom(n) ? 1 : 0;
        std::wstring e = p.extension().wstring();
        for (auto& c : e) c = (wchar_t)towlower(c);
        if (e == L".tmp") return 2;
        if (e == L".log" || e == L".txt" || e == L".etl" || e == L".dmp") return 3;
        if (e == L".msi" || e == L".msp" || e == L".msu" || e == L".exe" || e == L".cab") return 4;
        return 5;
    }
    if (cat == CAT_SYS) {
        if (_wcsnicmp(n.c_str(), L"thumbcache_", 11) == 0) return 0;
        if (_wcsnicmp(n.c_str(), L"iconcache_", 10) == 0 || _wcsicmp(n.c_str(), L"IconCache.db") == 0) return 1;
        if (const int dg = DeepGroupOf(p); dg >= 0) return dg;
        if (_wcsicmp(p.parent_path().filename().wstring().c_str(), L"CrashDumps") == 0) return 2;
        if (StrStrIW(p.c_str(), L"\\WER\\")) return 3;
        return 4;
    }
    if (cat == CAT_DL) {  // Downloads: nach Dateityp
        std::error_code ec;
        if (fs::is_directory(p, ec)) return 6;
        std::wstring e = p.extension().wstring();
        for (auto& c : e) c = (wchar_t)towlower(c);
        auto in = [&](std::initializer_list<const wchar_t*> l) { for (const wchar_t* x : l) if (e == x) return true; return false; };
        if (in({L".pdf", L".doc", L".docx", L".xls", L".xlsx", L".ppt", L".pptx", L".txt", L".rtf", L".odt", L".ods", L".csv", L".md"})) return 0;
        if (in({L".jpg", L".jpeg", L".png", L".gif", L".bmp", L".webp", L".svg", L".heic", L".tif", L".tiff", L".ico"})) return 1;
        if (in({L".mp4", L".mkv", L".avi", L".mov", L".wmv", L".webm", L".flv", L".m4v"})) return 2;
        if (in({L".mp3", L".wav", L".flac", L".aac", L".ogg", L".m4a", L".wma"})) return 3;
        if (in({L".zip", L".rar", L".7z", L".tar", L".gz", L".iso", L".img"})) return 4;
        if (in({L".exe", L".msi", L".msix", L".bat", L".cmd", L".ps1", L".apk", L".jar"})) return 5;
        return 7;
    }
    return -1;
}

static const wchar_t* GroupName(int cat, int g) {
    static const wchar_t* t[] = {L"Programm-Ordner", L"Ordner mit Zufallsnamen", L"Zwischendateien (.tmp)", L"Protokolle und Berichte",
                                 L"Installationsdateien", L"Sonstige Dateien"};
    static const wchar_t* s[] = {L"Vorschaubilder", L"Symbol-Cache", L"Absturzabbilder", L"Windows-Fehlerberichte", L"Sonstiges",
                                 L"Shader-Caches (DirectX, NVIDIA, AMD)", L"Windows-Update-Reste", L"Treiber-Installer-Reste", L"Setup-Reste (Windows-Temp)",
                                 L"App-Caches (Discord, Slack, Steam, VS Code …)", L"Microsoft-Store-Reste", L"Diagnose- und ETL-Protokolle",
                                 L"Entwickler-Caches (npm, pip, NuGet, Yarn, Go, JetBrains …)"};
    static const wchar_t* d[] = {L"Dokumente", L"Bilder", L"Videos", L"Musik", L"Archive", L"Programme und Installer", L"Ordner", L"Sonstiges", L"Doppelte Dateien", L"Neue Downloads"};
    return cat == CAT_TEMP ? t[g] : cat == CAT_SYS ? s[g] : d[g];
}

static const wchar_t* GroupNote(int cat, int g) {
    static const wchar_t* t[] = {L"Zwischenordner von Programmen",
                                 L"Reste von Installationen und Updates",
                                 L"Kurzlebige Arbeitsdateien von Programmen",
                                 L"Logdateien und Textprotokolle",
                                 L"Entpackte Installer und Update-Pakete",
                                 L"Alles andere, was sich nicht eindeutig zuordnen lässt"};
    static const wchar_t* s[] = {L"Vorschaubilder-Cache des Explorers, wird neu aufgebaut",
                                 L"Symbol-Cache des Explorers, wird neu aufgebaut",
                                 L"Speicherabbilder abgestürzter Programme",
                                 L"Fehlerberichte von Windows (Benutzer und System)",
                                 L"Weitere Dateien",
                                 L"Shader-Cache der Grafiktreiber, wird neu aufgebaut",
                                 L"Update-Pakete und -Protokolle; Gesperrtes bleibt",
                                 L"Entpackte Treiber-Installer; der installierte Treiber bleibt",
                                 L"Temporäre Setup-Dateien; Gesperrtes bleibt",
                                 L"Caches von Discord, Steam, VS Code u. a.; Anmeldung bleibt",
                                 L"Zwischengespeicherte Downloads des Microsoft Store",
                                 L"Windows-Protokolle (.etl, CBS, DISM); Benutztes bleibt",
                                 L"Paket-Caches von npm, pip, NuGet, Go u. a.; werden neu geladen"};
    static const wchar_t* d[] = {L"PDF, Word, Excel, PowerPoint, Text …", L"JPG, PNG, GIF, WebP …", L"MP4, MKV, AVI, MOV …", L"MP3, WAV, FLAC, M4A …",
                                 L"ZIP, RAR, 7z, ISO …", L"Installer, EXE, MSI, Skripte …", L"Ganze Ordner im Downloads-Ordner",
                                 L"Alles andere, was sich nicht eindeutig zuordnen lässt",
                                 L"Gleicher Inhalt; die Kopie in Downloads kommt in den Papierkorb",
                                 L"Frisch geladen oder noch nicht fertig; bleibt liegen"};
    return cat == CAT_TEMP ? t[g] : cat == CAT_SYS ? s[g] : d[g];
}

// Gruppen-Kacheln (Downloads, Temp, Systemdateien): pro Gruppe eine Karte mit Symbol, Anzahl, Groesse, Schalter und (per Maus darueber) Beispielen.
// Welche Dateien gewaehlt sind, steht in g_itemOn; der Schalter der Kachel ist an, sobald eine ihrer Dateien gewaehlt ist.
static void BuildGroupCards(int cat) {
    static const wchar_t* kTempGlyph[] = {L"\xE8B7", L"\xE7B8", L"\xE823", L"\xE8A5", L"\xE896", L"\xE712"};  // Ordner, Paket, Uhr, Dokument, Download, mehr
    static const wchar_t* kSysGlyph[] = {L"\xE91B", L"\xE734", L"\xE7BA", L"\xE783", L"\xE712", L"\xE7F4", L"\xE895", L"\xE7B8", L"\xE74C", L"\xE71D", L"\xE719", L"\xE9D9", L"\xE943"};  // Bild, Stern, Warnung, Fehler, mehr, Monitor, Sync, Paket, OEM, Apps, Store, Diagnose
    static const wchar_t* kDlGlyph[] = {L"\xE8A5", L"\xE91B", L"\xE714", L"\xE8D6", L"\xE7B8", L"\xE756", L"\xE8B7", L"\xE712", L"\xE8C8", L"\xE823"};  // Dokument, Bild, Video, Musik, Paket, Konsole, Ordner, mehr, Kopie
    int count[kMaxGroups]{}, onCount[kMaxGroups]{}, first[kMaxGroups]{};
    unsigned long long bytes[kMaxGroups]{}, onBytes[kMaxGroups]{};
    bool known[kMaxGroups];
    std::fill(std::begin(known), std::end(known), true);
    std::vector<std::wstring> names[kMaxGroups];
    {
        std::lock_guard<std::mutex> lk(g_statMx);
        for (size_t i = 0; i < g_items.size() && i < g_itemGroup.size(); ++i) {
            const int g = g_itemGroup[i];
            if (g < 0 || g >= kMaxGroups) continue;
            if (!count[g]++) first[g] = (int)i;  // g_items ist nach Gruppe sortiert, jede Gruppe liegt also am Stueck
            onCount[g] += g_itemOn[i] ? 1 : 0;
            auto it = g_sizeCache.find(g_items[i].wstring());
            if (it == g_sizeCache.end()) known[g] = false;
            else {
                bytes[g] += it->second;
                if (g_itemOn[i]) onBytes[g] += it->second;
            }
            if (names[g].size() < 8) names[g].push_back(ItemLabel(cat, g_items[i]));
        }
    }
    std::vector<AutoEntry> old = std::move(g_grp);
    g_grp.clear();
    for (int g = 0; g < kMaxGroups; ++g) {
        if (!count[g]) continue;
        AutoEntry e;
        e.name = GroupName(cat, g);
        const bool partly = onCount[g] > 0 && onCount[g] < count[g];
        e.sub = partly ? std::to_wstring(onCount[g]) + L" von " + std::to_wstring(count[g]) + L" ausgewählt"
                       : std::to_wstring(count[g]) + (count[g] == 1 ? L" Eintrag" : L" Einträge");
        if (known[g]) e.sub += L"  ·  " + FormatSize(partly ? onBytes[g] : bytes[g]);
        e.sub += L"  ·  " + std::wstring(GroupNote(cat, g));
        e.level = g;
        e.glyph = (cat == CAT_TEMP ? kTempGlyph : cat == CAT_SYS ? kSysGlyph : kDlGlyph)[g];
        e.col = kCatColor[g % 6];
        e.orig = e.want = onCount[g] > 0;
        e.first = first[g];
        e.cnt = count[g];
        for (const auto& o : old) if (o.level == g) e.open = o.open;
        for (const auto& n : names[g]) e.cmd += (e.cmd.empty() ? L"" : L"\n") + n;
        if (count[g] > 8) e.cmd += L"\n… und " + std::to_wstring(count[g] - 8) + L" weitere";
        g_grp.push_back(std::move(e));
    }
}
// Dateiseiten (Downloads, Temp, Systemdateien): Auflisten, Gruppieren und Sortieren laeuft im Hintergrund, damit das Fenster auch bei sehr vielen
// Eintraegen bedienbar bleibt. Das Ergebnis kommt per WM_LIST_DONE; veraltete Ergebnisse (andere Seite, neuer Scan) werden verworfen.
constexpr UINT WM_LIST_DONE = WM_APP + 18;
struct ListResult {
    int cat = -1, gen = 0;
    bool failed = false;   // Auflisten mit einem Fehler abgebrochen
    std::vector<fs::path> items;
    std::vector<int> groups;
};
static ListResult g_listTmp;
static std::atomic<int> g_listGen{0};
static std::atomic<bool> g_listLoading{false};
static bool g_listFailed = false;   // die Seite zeigt dann einen Hinweis statt "Alles sauber"

// Ergebnis fuer die Oberflaeche ablegen. Eine aeltere, spaeter fertige Auflistung darf eine neuere nicht ueberschreiben (die Seite bliebe sonst bei "Analyse laeuft ...").
static void StoreListResult(ListResult&& r) {
    std::lock_guard<std::mutex> lk(g_statMx);
    if (r.gen > g_listTmp.gen) g_listTmp = std::move(r);
}

// Dateien in Dokumenten, Bildern, Videos, Musik und auf dem Desktop (nur Groesse und Pfad, nichts wird gelesen), soweit eine Download-Datei
// gleich gross ist. Cloud-Platzhalter (OneDrive "nur online") werden ausgelassen, damit nichts heruntergeladen wird.
// Groesse und Attribute kommen direkt aus der Ordnerauflistung (FindFirstFileEx); jede Datei einzeln abzufragen war gut zehnmal so langsam.
static std::vector<dupes::File> CollectReferenceFiles(const std::set<unsigned long long>& wantedSizes, const fs::path& downloads, const std::function<bool()>& cancelled) {
    std::vector<dupes::File> out;
    size_t seen = 0;
    const std::wstring dl = downloads.wstring();
    auto inDownloads = [&](const std::wstring& d) {  // Downloads liegt ggf. unter einem der Ordner
        return !dl.empty() && _wcsnicmp(d.c_str(), dl.c_str(), dl.size()) == 0 && (d.size() == dl.size() || d[dl.size()] == L'\\');
    };
    for (const KNOWNFOLDERID* id : {&FOLDERID_Documents, &FOLDERID_Pictures, &FOLDERID_Videos, &FOLDERID_Music, &FOLDERID_Desktop}) {
        const std::wstring root = KnownFolder(*id).wstring();
        if (root.empty()) continue;
        std::vector<std::wstring> stack{root};
        while (!stack.empty()) {
            const std::wstring dir = std::move(stack.back());
            stack.pop_back();
            if (inDownloads(dir)) continue;
            WIN32_FIND_DATAW fd;
            HANDLE f = FindFirstFileExW(LongPath(dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (f == INVALID_HANDLE_VALUE) continue;
            do {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                if (cancelled() || ++seen > 400000) { FindClose(f); return out; }
                const DWORD a = fd.dwFileAttributes;
                if (a & FILE_ATTRIBUTE_DIRECTORY) {  // Verknuepfungen (Junction, Symlink) nie verfolgen; OneDrive-Ordner tragen zwar auch eine Markierung, sind aber echte Ordner
                    if (!(a & FILE_ATTRIBUTE_REPARSE_POINT) || !IsReparseTagNameSurrogate(fd.dwReserved0)) stack.push_back(dir + L"\\" + fd.cFileName);
                    continue;
                }
                if (a & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) continue;
                dupes::File e;
                e.size = (static_cast<unsigned long long>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
                if (!wantedSizes.count(e.size)) continue;
                e.path = dir + L"\\" + fd.cFileName;
                out.push_back(std::move(e));
            } while (FindNextFileW(f, &fd));
            FindClose(f);
        }
    }
    return out;
}

static void StartListScan(HWND h, int cat) {
    const int gen = ++g_listGen;
    g_listLoading = true;
    g_listFailed = false;
    Bg([cat, gen] {
        struct Row { fs::path p; std::wstring label; int group; };
        std::vector<Row> rows;
        const int newDays = KeepNewDays();
        for (auto& p : ListItems(cat, cat == CAT_SYS && DeepOn(), true)) {
            std::wstring label = ItemLabel(cat, p);
            const int group = cat == CAT_DL && IsFreshDownload(p, newDays) ? kFreshGroup : GroupOf(cat, p);
            rows.push_back({std::move(p), std::move(label), group});
        }
        if (cat == CAT_DL && GetFlag(L"DupeScan", true)) {  // inhaltlich gleiche Dateien (nur Dateien, keine Ordner/Verknuepfungen) in die Gruppe "Doppelte Dateien"
            std::vector<dupes::File> fl;
            std::vector<size_t> idx;
            for (size_t i = 0; i < rows.size(); ++i) {
                WIN32_FILE_ATTRIBUTE_DATA a;
                if (!GetFileAttributesExW(rows[i].p.c_str(), GetFileExInfoStandard, &a)) continue;
                if (a.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
                dupes::File f;
                f.path = rows[i].p.wstring();
                f.size = (static_cast<unsigned long long>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
                f.mtime = (static_cast<unsigned long long>(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime;
                fl.push_back(std::move(f));
                idx.push_back(i);
            }
            const auto hashOf = [](const std::wstring& path) { return dupes::HashFile(path); };
            const auto cancelled = [gen] { return g_listGen.load() != gen; };
            auto markDupe = [&](size_t k) { if (rows[idx[k]].group != kFreshGroup) rows[idx[k]].group = 8; };  // neue Downloads bleiben auch doppelt liegen
            for (size_t k : dupes::FindRedundant(fl, hashOf, cancelled)) markDupe(k);
            // Downloads, die es schon in Dokumenten, Bildern, Videos, Musik oder auf dem Desktop gibt: nur die Download-Kopie wird angeboten
            std::set<unsigned long long> sizes;
            for (const dupes::File& f : fl) if (f.size > 0) sizes.insert(f.size);
            if (!sizes.empty() && !cancelled()) {
                const std::vector<dupes::File> refs = CollectReferenceFiles(sizes, KnownFolder(FOLDERID_Downloads), cancelled);
                for (size_t k : dupes::FindCoveredByRefs(fl, refs, hashOf, cancelled)) markDupe(k);
            }
        }
        std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {  // erst nach Gruppe, dann alphabetisch
            if (a.group != b.group) return a.group < b.group;
            return _wcsicmp(a.label.c_str(), b.label.c_str()) < 0;
        });
        ListResult r;
        r.cat = cat;
        r.gen = gen;
        for (auto& row : rows) {
            r.items.push_back(std::move(row.p));
            r.groups.push_back(row.group);
        }
        StoreListResult(std::move(r));
    }, [h, cat, gen] {
        ListResult r;   // greift nur, wenn oben nichts abgelegt wurde
        r.cat = cat;
        r.gen = gen;
        r.failed = true;
        StoreListResult(std::move(r));
        PostMessageW(h, WM_LIST_DONE, 0, 0);
    });
}

// Wird dieselbe Seite neu eingelesen (nach dem Aufraeumen, nach einer Aenderung der Schutzliste), bleibt die Auswahl erhalten. Sonst waere eine
// gerade abgewaehlte Datei danach still wieder ausgewaehlt. Ein Seitenwechsel setzt die Auswahl zurueck.
static int g_selCat = -1;
static std::unordered_map<std::wstring, bool> g_selItem;  // Pfad -> gewaehlt
static std::set<int> g_selOffGroups;                      // Gruppen, die ganz aus waren: neue Dateien darin bleiben auch aus

static void RememberSelection(int cat) {
    if (cat != g_selCat) { g_selItem.clear(); g_selOffGroups.clear(); g_selCat = cat; return; }
    if (g_items.empty()) return;  // Liste wird noch gelesen: das zuletzt Gemerkte gilt weiter
    g_selItem.clear();
    g_selOffGroups.clear();
    for (size_t i = 0; i < g_items.size(); ++i) g_selItem[g_items[i].wstring()] = g_itemOn[i] != 0;
    for (const auto& e : g_grp) if (!e.want) g_selOffGroups.insert(e.level);
}

static void RestoreSelection(int cat) {
    g_itemOn.assign(g_items.size(), 1);
    for (size_t i = 0; i < g_items.size(); ++i) {
        const int g = g_itemGroup[i];
        const auto it = g_selItem.find(g_items[i].wstring());
        g_itemOn[i] = it != g_selItem.end() ? it->second : !IsFreshGroup(cat, g) && !g_selOffGroups.count(g);
    }
}

static void PopulateList() {
    RememberSelection(PageCat(g_page));
    g_items.clear();
    g_itemOn.clear();
    g_itemGroup.clear();
    g_grp.clear();
    g_listLoading = false;
    ++g_listGen;  // laufende Auflistungen anderer Seiten verwerfen
    if (g_page == kAutoPage) { PopulateAutostart(); return; }
    if (g_page == kBrowserPage) { g_aScroll = 0; StartBrowserScan(g_main); UpdateAutoScroll(); return; }
    if (g_page == kUninstPage) {
        g_aScroll = 0;
        if (g_unin.empty() || UninstStamp() != g_uninStamp) StartUninstScan(g_main);  // sonst die schon gelesene Liste zeigen
        FilterAutostart();
        UpdateAutoScroll();
        return;
    }
    if (g_page == kDrivePage) { g_aScroll = 0; StartDriveScan(g_main); UpdateAutoScroll(); return; }
    const int cat = PageCat(g_page);
    if (cat < 0) return;
    g_aScroll = 0;
    FilterAutostart();  // alte Kacheln weg
    UpdateAutoScroll();
    ShowWindow(g_alist, SW_HIDE);  // waehrend der Analyse zeigt das Fenster "Analyse laeuft ..."
    StartListScan(g_main, cat);
    InvalidateRect(g_main, nullptr, FALSE);
}

static std::atomic<bool> g_scanAgain{false};   // waehrend eines Scans kam ein neuer Auftrag (Standard/Ultra umgeschaltet, etwas geloescht): danach noch einmal messen
static void ScanAllAsync(HWND h) {
    if (g_scanning.exchange(true)) { g_scanAgain = true; return; }
    g_scanAgain = false;
    Bg([] {
        CatStat local[CAT_N];
        std::unordered_map<std::wstring, unsigned long long> sizes, part[CAT_N];
        {   // die vier Kategorien gleichzeitig scannen (jede in einem eigenen Thread, eigene Groessen-Tabelle)
            auto scan = [&](int c) {  // eine Ausnahme darf den Thread nicht verlassen, sonst endet das ganze Programm
                try { local[c] = ScanCategory(c, &part[c]); } catch (...) {}
            };
            std::vector<std::thread> th;
            th.reserve(CAT_N);
            for (int c = 1; c < CAT_N; ++c) {
                try { th.emplace_back(scan, c); } catch (...) { scan(c); }   // kein Thread frei: hier nacheinander
            }
            scan(0);
            for (auto& t : th) t.join();
            for (int c = 0; c < CAT_N; ++c) sizes.merge(part[c]);
        }
        {   // Laufwerke fuer die Uebersicht: Anzahl und freier Speicher
            unsigned long long fr = 0, tt = 0;
            int n = 0;
            const DWORD mask = GetLogicalDrives();
            for (int i = 2; i < 26; ++i) {
                if (!(mask & (1u << i))) continue;
                wchar_t root[4] = {(wchar_t)(L'A' + i), L':', L'\\', 0};
                const UINT ty = GetDriveTypeW(root);
                if (ty != DRIVE_FIXED && ty != DRIVE_REMOVABLE) continue;
                ULARGE_INTEGER a{}, b{}, c{};
                if (GetDiskFreeSpaceExW(root, &a, &b, &c) && b.QuadPart && !IsHiddenDrive(root, b.QuadPart)) { ++n; fr += a.QuadPart; tt += b.QuadPart; }
            }
            g_ovDrives = n;
            g_ovFree = fr;
            g_ovTotal = tt;
        }
        {
            std::lock_guard<std::mutex> lk(g_statMx);
            for (int c = 0; c < CAT_N; ++c) g_stat[c] = local[c];
            g_sizeCache = std::move(sizes);
        }
    }, [h] {
        g_scanned = !g_scanAgain;   // mit neuem Auftrag sind die Zahlen schon wieder veraltet
        g_scanning = false;
        PostMessageW(h, WM_SCAN_DONE, 0, 0);
    });
}

static CatStat Stat(int c) {
    std::lock_guard<std::mutex> lk(g_statMx);
    return g_stat[c];
}

// Umschalter in der Kopfzeile: 0 = Standard, 1 = Ultra. Schalter merken, Uebersicht und (falls offen) die Systemdateien-Liste neu vermessen
static void SetMode(HWND h, int mode) {
    SetFlag(L"DeepClean", mode >= 1);
    g_scanned = false;
    ScanAllAsync(h);
    if (g_page == 3) PopulateList();
    InvalidateRect(h, nullptr, FALSE);
}

static void DrawButton(const DRAWITEMSTRUCT* d) {
    int id = (int)d->CtlID;
    bool down = d->itemState & ODS_SELECTED, hot = g_hover == id;
    bool nav = (id >= ID_NAV0 && id < ID_NAV0 + kPages) || id == ID_MORE;
    wchar_t text[64];
    GetWindowTextW(d->hwndItem, text, 64);
    // Erst im Speicher zeichnen und dann in einem Rutsch auf den Bildschirm: kein Flackern beim Hovern
    const int bw = d->rcItem.right - d->rcItem.left, bh = d->rcItem.bottom - d->rcItem.top;
    HDC screenDc = d->hDC;
    HDC dc = CreateCompatibleDC(screenDc);
    HBITMAP bmp = CreateCompatibleBitmap(screenDc, bw, bh);
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    RECT rc{0, 0, (LONG)std::ceil(bw / g_ui), (LONG)std::ceil(bh / g_ui)};
    SetBkMode(dc, TRANSPARENT);
    SetLogical(dc);
    if (nav) {
        bool sel = id != ID_MORE && (g_page == id - ID_NAV0 || (id == ID_NAV0 + 1 && IsCleanPage(g_page)));
        FillRect(dc, &rc, g_sideBrush);
        if (sel || hot) FillRound(dc, rc, sel ? kNavSel : kNavHot, 14);
        if (sel) {
            RECT bar{0, 11, 4, rc.bottom - 11};
            FillRound(dc, bar, RGB(79, 140, 255), 4);
        }
        COLORREF col = sel ? kStrong : hot ? kText : kMuted;
        RECT rg{18, 0, 50, rc.bottom}, rt{54, 0, rc.right, rc.bottom};
        SelectObject(dc, g_fIcon);
        SetTextColor(dc, sel ? RGB(79, 140, 255) : col);
        DrawTextW(dc, id == ID_MORE ? (g_navMore ? L"\xE70E" : L"\xE70D") : kNavGlyphBase[id - ID_NAV0], -1, &rg, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, g_fNav);
        SetTextColor(dc, col);
        DrawTextW(dc, text, -1, &rt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    } else {
        COLORREF c = ButtonColor(id);
        c = down ? Shade(c, 0.75) : hot ? Shade(c, 1.2) : c;
        FillRect(dc, &rc, g_bgBrush);
        FillRound(dc, rc, c, 14);
        SelectObject(dc, g_fMed);
        SetTextColor(dc, RGB(255, 255, 255));
        DrawTextW(dc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    ResetLogical(dc);
    BitBlt(screenDc, d->rcItem.left, d->rcItem.top, bw, bh, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static LRESULT CALLBACK ButtonProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    int id = GetDlgCtrlID(h);
    if (m == WM_ERASEBKGND) return 1;  // der Button zeichnet alles selbst; Hintergrund loeschen wuerde kurz schwarz aufblitzen
    if (m == WM_MOUSEMOVE && g_hover != id) {
        g_hover = id;
        InvalidateRect(h, nullptr, FALSE);
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
    } else if (m == WM_MOUSELEAVE) {
        g_hover = 0;
        InvalidateRect(h, nullptr, FALSE);
    }
    return DefSubclassProc(h, m, w, l);
}

static void ClientLogical(HWND h, int& W, int& H) {
    RECT rc;
    GetClientRect(h, &rc);
    W = (int)std::ceil(rc.right / g_ui);
    H = (int)std::ceil(rc.bottom / g_ui);
}

// Info-Symbol (i) sitzt direkt hinter dem Seitentitel; x0 = linker Rand des Titels
static RECT TitleInfoRect(HWND h, int x0, int page) {
    HDC mdc = GetDC(h);
    HGDIOBJ of = SelectObject(mdc, g_fTitle);
    SIZE tsz{};
    GetTextExtentPoint32W(mdc, kPageName[page], (int)wcslen(kPageName[page]), &tsz);
    SelectObject(mdc, of);
    ReleaseDC(h, mdc);
    return {x0 + (int)tsz.cx + 14, 16, x0 + (int)tsz.cx + 40, 42};
}

static void Layout(HWND h) {
    int W, H;
    ClientLogical(h, W, H);
    const int cx = kSideW + kMargin, cw = W - kSideW - 2 * kMargin, btnH = 52;
    g_noteRect = {};
    int navRows = 2;  // "Mehr"/"Weniger" plus Einstellungen unten zaehlen mit
    for (int i = 0; i < kPages - 1; ++i) if (!NavHidden(i) && (!NavGrouped(i) || g_navMore)) ++navRows;
    const int navStep = std::clamp((H - 92 - 112 - 14) / std::max(navRows, 1), 38, 48), navH = std::min(42, navStep - 4);
    int row = 0;
    for (int i = 0; i < kPages - 1; ++i) {
        if (i == 5) { MW(GetDlgItem(h, ID_MORE), 10, 112 + row * navStep, kSideW - 20, navH); ++row; }  // "Mehr" gruppiert die selteneren Seiten
        HWND b = GetDlgItem(h, ID_NAV0 + i);
        bool show = !NavHidden(i) && (!NavGrouped(i) || g_navMore);
        ShowWindow(b, show ? SW_SHOWNA : SW_HIDE);
        if (show) { MW(b, 10, 112 + row * navStep, kSideW - 20, navH); ++row; }
    }
    MW(GetDlgItem(h, ID_NAV0 + kSettingsPage), 10, std::max(112 + row * navStep, H - 92 - 62), kSideW - 20, navH);  // Einstellungen sitzen unten, ueber Exit
    MW(GetDlgItem(h, ID_EXIT), 14, H - 92, kSideW - 28, 40);
    HWND clean = GetDlgItem(h, ID_CLEAN), toggle = GetDlgItem(h, ID_TOGGLE);
    if (g_page == 0) {
        MW(clean, W - kMargin - kOptW, kActTop, kOptW, kActH);  // Aktionszeile unter dem Banner: der Besen im Banner hat die ganze Breite fuer sich
        const int gap = 24, top = kActTop + kActH + 22, areaH = H - kMargin - top, rows = (kShownTiles + 1) / 2;
        const int th = std::clamp((areaH - (rows - 1) * gap) / rows, 110, 150), colW = (cw - gap) / 2;  // vier Kacheln in zwei Spalten
        for (int i = 0; i < kTiles; ++i) {
            if (i >= kShownTiles) { g_tile[i] = {}; continue; }  // ausgeblendete Kacheln: leeres Rechteck, damit Hover und Klick sie ignorieren
            const int x = cx + (i % 2) * (colW + gap), y = top + (i / 2) * (th + gap);
            g_tile[i] = {x, y, x + colW, y + th};
        }
        const int sy = top + rows * (th + gap);
        g_sumRect = sy + 90 <= H - kMargin ? RECT{cx, sy, cx + cw, std::min(sy + 110, H - kMargin)} : RECT{};
    } else {
        MW(toggle, W - kMargin - 150, kHeaderH + 14, 150, 38);
        MW(GetDlgItem(h, ID_PROTECT), W - kMargin - 150 - 12 - 160, kHeaderH + 14, 160, 38);
        g_infoRect = {};
        if (g_page == kAutoPage) {
            const int sw = cw - 150 - 12, btnY2 = H - kMargin - btnH, listY2 = kHeaderH + 64;
            const int barY = kHeaderH + 12, barH = 40;  // Suchfeld und "Alle / Keine" haben dieselbe Oberkante, Hoehe und Mitte
            g_searchCard = {cx, barY, cx + sw, barY + barH};
            MW(g_search, cx + 44, barY + (barH - 22) / 2, sw - 60, 22);
            MW(toggle, W - kMargin - 150, barY, 150, barH);
            MW(g_alist, cx, listY2, cw, std::max(60, btnY2 - 12 - listY2));
            MW(clean, cx, btnY2, cw, btnH);
            g_btnRect = {cx, btnY2, cx + cw, btnY2 + btnH};
            g_infoRect = TitleInfoRect(h, cx, kAutoPage);
        } else if (g_page == kDrivePage) {
            const int listY2 = kHeaderH + 64;
            MW(GetDlgItem(h, ID_ADMIN), W - kMargin - 190, kHeaderH + 14, 190, 38);
            g_searchCard = {};
            g_btnRect = {};
            MW(g_alist, cx, listY2, cw, std::max(60, H - kMargin - listY2));
            g_infoRect = TitleInfoRect(h, cx, kDrivePage);
        } else if (g_page == kBrowserPage) {
            const int btnY2 = H - kMargin - btnH, listY2 = kHeaderH + 64;
            g_searchCard = {};
            MW(g_alist, cx, listY2, cw, std::max(60, btnY2 - 12 - listY2));
            MW(clean, cx, btnY2, cw, btnH);
            g_btnRect = {cx, btnY2, cx + cw, btnY2 + btnH};
            g_infoRect = TitleInfoRect(h, cx, kBrowserPage);
        } else if (g_page == kUninstPage) {  // Programme: Suchfeld, Sortier-Knopf und Liste bis nach unten
            const int sw = cw - 170 - 12, barY = kHeaderH + 12, barH = 40, listY2 = kHeaderH + 64;
            g_searchCard = {cx, barY, cx + sw, barY + barH};
            MW(g_search, cx + 44, barY + (barH - 22) / 2, sw - 60, 22);
            MW(toggle, W - kMargin - 170, barY, 170, barH);
            g_btnRect = {};
            MW(g_alist, cx, listY2, cw, std::max(60, H - kMargin - listY2));
            g_infoRect = TitleInfoRect(h, cx, kUninstPage);
        } else if (g_page >= 1 && g_page <= 3) {  // Downloads, Temp, Systemdateien: Kacheln (Temp/System mit Hinweisleiste)
            const int btnY2 = H - kMargin - btnH, listY2 = kHeaderH + 64;
            const bool note = g_page != 1;
            const int listH2 = std::max(60, std::max(60, btnY2 - 12 - listY2) - (note ? 52 : 0));
            g_searchCard = {};
            if (note) g_noteRect = {cx, listY2 + listH2 + 8, cx + cw, listY2 + listH2 + 8 + 44};
            MW(g_alist, cx, listY2, cw, listH2);
            g_listRect = {cx, listY2, cx + cw, listY2 + listH2};
            MW(clean, cx, btnY2, cw, btnH);
            g_btnRect = {cx, btnY2, cx + cw, btnY2 + btnH};
            g_infoRect = TitleInfoRect(h, cx, g_page);
        } else if (g_page == kSettingsPage) {
            g_searchCard = {};
            g_btnRect = {};
            const int rw = std::min(cw, 860), gap = 6, top0 = kHeaderH + 10;
            // Die Zeile "Downloads automatisch aufraeumen" ist um eine Leiste mit den beiden Auswahlmenues hoeher
            const int rh = std::clamp((H - kMargin - top0 - (kSettings - 1) * gap - kSetExtra) / kSettings, 52, 80);  // bei kleinem Fenster etwas flacher
            int y = top0;
            for (int i = 0; i < kSettings; ++i) {
                const int hh = rh + (i == kSetAutoRow ? kSetExtra : 0);
                g_setRow[i] = {cx, y, cx + rw, y + hh};
                y += hh + gap;
            }
        }
    }
    if (g_page == 0) g_infoRect = {};
    InvalidateRect(h, nullptr, FALSE);
}

// Zeigt den echten Zustand der Schalter (Registry, Run-Eintrag, Marker-Datei)
static void LoadSettings() {
    g_set[0] = StartWithWindowsOn();
    g_set[1] = g_trayOnClose;
    g_set[2] = AutoCleanOn();
    g_set[3] = !g_dark;  // an = helles Design
    g_set[4] = g_animOn;
    g_set[5] = GetFlag(L"DupeScan", true);
    g_set[6] = SecureOn();
}

static void SetPage(HWND h, int p) {
    g_page = p;
    if (NavGrouped(p) && !g_navMore) { g_navMore = true; SetWindowTextW(GetDlgItem(h, ID_MORE), L"Weniger"); Layout(h); }
    g_setHot = -1;
    g_diagCopied = false;
    if (p == kSettingsPage) LoadSettings();
    SetWindowTextW(GetDlgItem(h, ID_CLEAN), p == 0 ? L"Optimieren" : p == kAutoPage ? L"Änderungen übernehmen" : L"Jetzt aufräumen");
    SetWindowTextW(GetDlgItem(h, ID_TOGGLE), p == kUninstPage ? (g_unSortSize ? L"Sortieren: Größe" : L"Sortieren: Name") : L"Alle / Keine");
    bool listPage = p != 0 && p != kDrivePage && p != kSettingsPage;
    ShowWindow(GetDlgItem(h, ID_CLEAN), (p == kDrivePage || p == kUninstPage || p == kSettingsPage) ? SW_HIDE : SW_SHOW);  // Laufwerke/Einstellungen: nichts zu bereinigen
    const bool plainList = PageCat(p) >= 0 && p != kBrowserPage;  // Seiten mit Dateiliste und Protokoll
    ShowWindow(GetDlgItem(h, ID_TOGGLE), listPage ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(h, ID_PROTECT), plainList ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(h, ID_ADMIN), p == kDrivePage ? SW_SHOW : SW_HIDE);
    if (p == 0) LoadAutostart();  // fuer die Autostart-Kachel der Uebersicht
    ShowWindow(g_alist, (p == kAutoPage || p == kBrowserPage || p == kDrivePage || p == kUninstPage || (p >= 1 && p <= 3)) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_search, (p == kAutoPage || p == kUninstPage) ? SW_SHOW : SW_HIDE);
    SetWindowTextW(g_search, L"");  // sonst filtert ein alter Suchtext die Kacheln der anderen Seiten
    PopulateList();
    for (int i = 0; i < kPages; ++i) InvalidateRect(GetDlgItem(h, ID_NAV0 + i), nullptr, FALSE);
    Layout(h);
}

// Animation des Besens: g_sceneP = Fortschritt des Intros (0 = links am Start, 1 = Ruheposition),
// g_sceneSwing = Schwung beim Aufraeumen (-1..1, 0 = ruhig)
static float g_sceneP = 1.f, g_sceneSwing = 0.f;

// Banner-Szene: Besen faegt eine rote Schmutzspur weg und hinterlaesst eine saubere gruene Linie
static void DrawScene(HDC dc, int xStart, int W, int yOff = 0) {  // yOff: Verschiebung nach unten (Splash-Fenster), 0 = Kopfzeile
    using namespace Gdiplus;
    int saved = SaveDC(dc);
    ResetLogical(dc);
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.ScaleTransform((REAL)g_ui, (REAL)g_ui);
    g.TranslateTransform(0.f, (REAL)yOff);
    const float x0 = (float)(xStart + kMargin), x1 = (float)(W - kMargin), base = (float)(kHeaderH - 24);
    if (x1 - x0 < 300) { RestoreDC(dc, saved); return; }
    const float kPi = 3.14159265f;
    // sanft anfahren und abbremsen (ease-in-out), damit es als gewollte Bewegung wirkt und nicht als Ruckler
    const float ease = g_sceneP < 0.5f ? 4.f * g_sceneP * g_sceneP * g_sceneP : 1.f - powf(-2.f * g_sceneP + 2.f, 3.f) / 2.f;
    const float restX = x0 + (x1 - x0) * 0.68f;
    const float bx = x0 + (restX - x0) * ease + g_sceneSwing * 26.f;  // beim Fegen deutlich hin und her
    const float tilt = 16.f + 12.f * sinf(g_sceneP * 9.4f) * (1.f - g_sceneP * g_sceneP) + g_sceneSwing * 17.f;  // Wippen beim Fegen

    if (bx - 22 > x0 + 8) {
        LinearGradientBrush fade(PointF(x0, 0), PointF(bx - 20, 0), Color(0, 74, 222, 128), Color(255, 74, 222, 128));
        Pen green(&fade, 4.5f);
        green.SetStartCap(LineCapRound);
        green.SetEndCap(LineCapRound);
        std::vector<PointF> gp;
        for (float x = x0; x <= bx - 22; x += 6) gp.push_back(PointF(x, base + 1.5f * sinf((x - x0) / 60.f)));
        if (gp.size() > 2) g.DrawCurve(&green, gp.data(), (INT)gp.size());
    }

    Pen red(Color(255, 251, 113, 133), 3.5f);
    red.SetLineJoin(LineJoinRound);
    red.SetStartCap(LineCapRound);
    red.SetEndCap(LineCapRound);
    std::vector<PointF> rp;
    const float rs = bx + 34;
    for (float x = rs; x <= x1; x += 4) {
        float t = (x - rs) / (x1 - rs);
        rp.push_back(PointF(x, base - 2 - 12.f * sinf(t * kPi) + 5.f * t * sinf(x * 0.85f)));
    }
    if (rp.size() > 2) g.DrawLines(&red, rp.data(), (INT)rp.size());

    g.TranslateTransform(bx, base);
    g.RotateTransform(tilt);
    Pen wood(Color(255, 214, 160, 110), 5.5f);
    wood.SetStartCap(LineCapRound);
    wood.SetEndCap(LineCapRound);
    g.DrawLine(&wood, 0.f, -24.f, 0.f, -78.f);
    SolidBrush ferrule(Color(255, 251, 146, 60));
    g.FillRectangle(&ferrule, -13.f, -32.f, 26.f, 13.f);
    SolidBrush head(Color(255, 251, 191, 36));
    PointF hp[4] = {PointF(-13, -19), PointF(13, -19), PointF(27, 2), PointF(-27, 2)};
    g.FillPolygon(&head, hp, 4);
    Pen bristle(Color(255, 217, 119, 6), 1.6f);
    for (int i = 0; i < 7; ++i) g.DrawLine(&bristle, -11.f + i * 22.f / 6.f, -19.f, -25.f + i * 50.f / 6.f, 1.f);
    // Staub liegt im Koordinatensystem des Besens: er dreht sich mit und huepft beim Fegen
    SolidBrush dust(Color(200, 255, 255, 255));
    for (int i = 0; i < 7; ++i) {
        const float r = 1.6f + (i % 3) * 0.7f;
        const float ph = g_sceneSwing * 6.f + i * 1.7f;
        const float hop = g_sceneSwing != 0.f ? 4.f * sinf(ph) : 0.f;
        const float drift = g_sceneSwing != 0.f ? 3.f * cosf(ph) : 0.f;
        g.FillEllipse(&dust, 30.f + i * 6.f + drift, -32.f - (i % 3) * 8.f + hop, r * 2, r * 2);
    }
    RestoreDC(dc, saved);
}

// Kreis mit Symbol (Kategorie-Icon)
static void DrawBadge(HDC dc, int x, int y, int size, int cat) {
    RECT r{x, y, x + size, y + size};
    FillRound(dc, r, kCatColor[cat], size);
    SelectObject(dc, g_fIcon);
    SetTextColor(dc, RGB(255, 255, 255));
    DrawTextW(dc, kCatGlyph[cat], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

// Waehrend die Dateiseiten im Hintergrund aufgelistet werden (oder das misslang): ruhige Anzeige statt der Leer-Ansicht
static void DrawListNote(HDC dc, const RECT& area, const wchar_t* text) {
    FillRound(dc, area, kPanel, 18);
    SetTextAlign(dc, TA_CENTER);
    DrawTxt(dc, g_fMed, kMuted, (area.left + area.right) / 2, (area.top + area.bottom) / 2 - 12, text);
    SetTextAlign(dc, TA_LEFT);
}

// Leer-Ansicht fuer eine Kategorie ohne Eintraege: Haken-Abzeichen in der Kategoriefarbe und ein paar freundliche Zeilen
static void DrawEmpty(HDC dc, const RECT& area, int cat) {
    FillRound(dc, area, kPanel, 18);
    const int cx = (area.left + area.right) / 2, cy = (area.top + area.bottom) / 2;
    const int lines = 2 + (g_protCount[cat] > 0 ? 1 : 0);
    const int blockH = 96 + 16 + 34 + 8 + lines * 24;  // Abzeichen + Abstand + Titel + Abstand + Zeilen
    const int top = std::max((int)area.top + 10, cy - blockH / 2);
    const COLORREF col = kCatColor[cat];

    RECT halo{cx - 48, top, cx + 48, top + 96};  // zarter Hof hinter dem Abzeichen
    FillRound(dc, halo, Tint(col, kPanel, 0.22), 96);
    RECT badge{cx - 33, top + 15, cx + 33, top + 81};
    FillRound(dc, badge, col, 66);
    SelectObject(dc, g_fIconBig);
    SetTextColor(dc, RGB(255, 255, 255));
    RECT gr = badge;
    DrawTextW(dc, L"", -1, &gr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);  // Haken

    SetTextAlign(dc, TA_CENTER);
    DrawTxt(dc, g_fBig, kStrong, cx, top + 112, L"Alles sauber");
    std::wstring l1, l2;
    if (cat == CAT_BROWSER) {
        l1 = L"Keine Browser-Caches gefunden.";
        l2 = L"Chrome, Edge, Brave, Opera GX und Firefox sind aufgeräumt.";
    } else
    if (cat == CAT_DL) {
        l1 = L"Dein Downloads-Ordner ist leer.";
        l2 = AutoCleanOn() ? L"Auto-Clean räumt ihn regelmäßig für dich auf." : L"Auto-Clean ist aus – er wird nur von Hand geleert.";
    } else if (cat == CAT_TEMP) {
        l1 = L"Keine temporären Dateien gefunden.";
        l2 = L"Dein PC ist an dieser Stelle aufgeräumt.";
    } else {
        l1 = L"Keine Vorschau-Caches oder Absturzberichte gefunden.";
        l2 = L"Hier gibt es nichts aufzuräumen.";
    }
    DrawTxt(dc, g_fSm, kMuted, cx, top + 158, l1);
    DrawTxt(dc, g_fSm, kMuted, cx, top + 182, l2);
    if (g_protCount[cat] > 0)
        DrawTxt(dc, g_fSm, RGB(140, 110, 220), cx, top + 206,
                g_protCount[cat] == 1 ? std::wstring(L"1 geschützter Eintrag bleibt erhalten.")
                                      : std::to_wstring(g_protCount[cat].load()) + L" geschützte Einträge bleiben erhalten.");
    SetTextAlign(dc, TA_LEFT);
}

// Zustands-Ring: Hintergrundring plus farbiger Bogen, der sich je nach Punktzahl (0-100) fuellt
static void DrawHealth(HDC dc, int cx, int cy, int r, int score, COLORREF col) {
    int saved = SaveDC(dc);
    ResetLogical(dc);
    {
        using namespace Gdiplus;
        Graphics g(dc);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.ScaleTransform((REAL)g_ui, (REAL)g_ui);
        Pen track(Color(255, GetRValue(kTrack), GetGValue(kTrack), GetBValue(kTrack)), 7.f);
        g.DrawEllipse(&track, (REAL)(cx - r), (REAL)(cy - r), (REAL)(2 * r), (REAL)(2 * r));
        if (score > 0) {
            Pen arc(Color(255, GetRValue(col), GetGValue(col), GetBValue(col)), 7.f);
            arc.SetStartCap(LineCapRound);
            arc.SetEndCap(LineCapRound);
            g.DrawArc(&arc, (REAL)(cx - r), (REAL)(cy - r), (REAL)(2 * r), (REAL)(2 * r), -90.f, (REAL)(3.6 * std::min(score, 100)));
        }
    }
    RestoreDC(dc, saved);
}

// Fortschrittsbalken: gruener Fuellstand, Prozent und Zaehler in der Mitte, darunter (falls Platz) die aktuelle Datei
static void DrawProgress(HDC dc, const RECT& r, COLORREF nameCol = kMuted) {
    int total = g_progTotal, done = g_progDone;
    double f = total > 0 ? std::min(1.0, (double)done / total) : 1.0;
    FillRound(dc, r, kCard, 14);
    int w = (int)((r.right - r.left) * f);
    if (w > 0) {
        RECT fr{r.left, r.top, r.left + std::max(w, 14), r.bottom};
        FillRound(dc, fr, RGB(34, 197, 94), 14);
    }
    wchar_t buf[128];
    if (const ULONGLONG us = g_ultraStart.load()) {  // Windows-Aktionen: kein Prozentwert, dafuer die Laufzeit (DISM meldet keinen Fortschritt)
        const unsigned sec = (unsigned)((GetTickCount64() - us) / 1000);
        swprintf_s(buf, L"Windows-Aktionen laufen …  %u:%02u Min.", sec / 60, sec % 60);
    } else if (g_exitWhenDone) {
        wcscpy_s(buf, L"Tidy wird beendet …");
    } else {
        swprintf_s(buf, L"Bereinige …  %d %%   (%d / %d)", (int)(f * 100), done, total);
    }
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, g_fMed);
    SetTextColor(dc, kStrong);
    RECT t = r;
    DrawTextW(dc, buf, -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    std::wstring name;
    { std::lock_guard<std::mutex> lk(g_jobMx); name = g_curName; }
    if (!name.empty()) {
        RECT nr{r.left, r.bottom + 6, r.right, r.bottom + 28};
        SelectObject(dc, g_fSm);
        SetTextColor(dc, nameCol);
        std::wstring s = L"Löscht: " + name;
        DrawTextW(dc, s.c_str(), -1, &nr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

// Punktzahl (0-100), Wort und Farbe aus der Menge an Ballast (Temp + Systemdateien)
static void HealthOf(unsigned long long junk, int& score, const wchar_t*& label, COLORREF& col) {
    const double gb = junk / 1073741824.0;
    score = gb <= 1 ? (int)(100 - 6 * gb) : gb <= 8 ? (int)(94 - (gb - 1) * (33.0 / 7)) : (int)std::max(5.0, 61 - (gb - 8) * 7);
    if (gb < 1) { label = L"Gut"; col = kGood; }
    else if (gb < 8) { label = L"Aufräumen"; col = kWarn; }
    else { label = L"Viel Ballast"; col = kBad; }
}

// Umschalter "Standard | Ultra" rechts in der Kopfzeile (nur Uebersicht und Systemdateien)
static void DrawModePill(HDC dc, int W) {
    g_modeRect = {};
    if (g_page != 0 && g_page != 3) return;
    const int py = g_page == 0 ? kActTop + (kActH - kModeH) / 2 : 84;  // Uebersicht: in der Aktionszeile unter dem Banner, Systemdateien: im Banner
    const int px = g_page == 0 ? W - kMargin - kOptW - 16 - (kModeW1 + kModeW2) : W - kMargin - (kModeW1 + kModeW2);
    RECT all{px, py, px + kModeW1 + kModeW2, py + kModeH};
    g_modeRect = all;
    FillRound(dc, all, RGB(20, 22, 44), kModeH);
    const int mode = DeepOn() ? 1 : 0;
    RECT a{all.left + 3, all.top + 3, all.left + kModeW1, all.bottom - 3}, b{all.left + kModeW1, all.top + 3, all.right - 3, all.bottom - 3};
    FillRound(dc, mode == 1 ? b : a, mode == 1 ? RGB(236, 100, 75) : RGB(79, 140, 255), kModeH - 6);
    SelectObject(dc, g_fSm);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, mode == 0 || g_modeHot == 1 ? RGB(255, 255, 255) : RGB(190, 198, 235));
    DrawTextW(dc, L"Standard", -1, &a, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SetTextColor(dc, mode == 1 || g_modeHot == 2 ? RGB(255, 255, 255) : RGB(190, 198, 235));
    DrawTextW(dc, L"Ultra", -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
static int ModeSegAt(const POINT& p) {
    if (!PtInRect(&g_modeRect, p)) return 0;
    return p.x < g_modeRect.left + kModeW1 ? 1 : 2;
}

// Dezentes Info-Symbol hinter dem Seitentitel (Hover = kurzer Tooltip, Klick = ausfuehrliche Uebersicht)
static void DrawInfoIcon(HDC dc) {
    if (g_infoRect.right <= g_infoRect.left) return;
    {
        int saved = SaveDC(dc);
        ResetLogical(dc);
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.ScaleTransform((Gdiplus::REAL)g_ui, (Gdiplus::REAL)g_ui);
        Gdiplus::Pen pen(Gdiplus::Color(g_infoHot ? 255 : 170, 255, 255, 255), 1.8f);
        g.DrawEllipse(&pen, (Gdiplus::REAL)g_infoRect.left + 1, (Gdiplus::REAL)g_infoRect.top + 1,
                      (Gdiplus::REAL)(g_infoRect.right - g_infoRect.left - 2), (Gdiplus::REAL)(g_infoRect.bottom - g_infoRect.top - 2));
        RestoreDC(dc, saved);
    }
    RECT ir = g_infoRect;
    SelectObject(dc, g_fMed);
    SetTextColor(dc, RGB(255, 255, 255));
    DrawTextW(dc, L"i", -1, &ir, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static const wchar_t* PageTip();

// Eigener Hinweis-Kasten unter dem Info-Symbol (statt des Windows-Tooltips, der bei manchen Rechnern nicht erschien):
// wird direkt ins Fenster gezeichnet und ist deshalb immer sichtbar
static void DrawInfoTip(HDC dc, int W) {
    if (!g_infoHot || g_infoRect.right <= g_infoRect.left) return;
    const wchar_t* tip = PageTip();
    const int maxW = std::min(560, W - (kSideW + kMargin) - 2 * kMargin);
    SelectObject(dc, g_fSm);
    RECT tr{0, 0, maxW, 0};
    DrawTextW(dc, tip, -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    const int bw = tr.right + 32, bh = tr.bottom + 24;
    int x = std::min((int)g_infoRect.left - 6, W - kMargin - bw);
    x = std::max(x, kSideW + kMargin);
    const int y = g_infoRect.bottom + 8;
    RECT outer{x - 1, y - 1, x + bw + 1, y + bh + 1}, box{x, y, x + bw, y + bh};
    FillRound(dc, outer, RGB(79, 140, 255), 14);
    FillRound(dc, box, RGB(26, 28, 48), 14);
    RECT txt{x + 16, y + 12, x + bw - 16, y + bh - 12};
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(240, 242, 252));
    DrawTextW(dc, tip, -1, &txt, DT_WORDBREAK | DT_NOPREFIX);
}

// ---- Auswahlmenues der Auto-Clean-Zeile in den Einstellungen: Intervall und Groessengrenze ----
static const int kIntervalChoices[] = {7, 14, 30, 60, 90};
static const int kSizeChoices[] = {0, 1, 5, 10, 50, 100};
static const int kNewChoices[] = {0, 1, 3, 7, 14, 30};

static std::wstring IntervalLabel(int days) {
    wchar_t b[64];
    swprintf_s(b, L"Alle %d Tage", days);
    return b;
}
static std::wstring KeepLabel(int mb) {
    return mb ? L"Ab " + std::to_wstring(mb) + L" MB" : std::wstring(L"Jede Größe");
}

static std::wstring NewLabel(int days) {
    return L"Neue: " + std::to_wstring(days) + (days == 1 ? L" Tag" : L" Tage");
}

// Position der vier Felder in der Leiste unter dem Text der Zeile (logische Einheiten): Intervall, Groesse, neue Downloads, Temp und System.
// Zusammen passen sie auch in die kleinste Fensterbreite.
static void SettingPills(const RECT& r, RECT& a, RECT& b, RECT& n, RECT& c) {
    const int y0 = r.bottom - kSetPillBar, gap = 8, extra = std::clamp((int)(r.right - r.left) - 660, 0, 100) / 4;
    a = {r.left + 22, y0, r.left + 22 + 134 + extra, y0 + 34};
    b = {a.right + gap, y0, a.right + gap + 146 + extra, y0 + 34};
    n = {b.right + gap, y0, b.right + gap + 142 + extra, y0 + 34};
    c = {n.right + gap, y0, n.right + gap + 174 + extra, y0 + 34};
}

static void DrawPill(HDC dc, const RECT& p, const std::wstring& text, bool enabled, bool menu = true) {
    FillRound(dc, p, kBadgeBg, 34);
    RECT tr{p.left + 16, p.top, p.right - (menu ? 34 : 16), p.bottom};
    SelectObject(dc, g_fSm);
    SetTextColor(dc, enabled ? kStrong : kMuted);
    DrawTextW(dc, text.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    if (!menu) return;  // reiner Ein/Aus-Schalter ohne Pfeil
    RECT cr{p.right - 32, p.top, p.right - 8, p.bottom};
    SelectObject(dc, g_fIcon);
    SetTextColor(dc, kMuted);
    DrawTextW(dc, L"\xE70D", -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);  // Pfeil nach unten
}

// Reiter von "Aufraeumen": Downloads | Temp | System | Browser (Seiten 1..4)
static RECT TabRect(int i) {
    const int x = kSideW + kMargin + i * (108 + 6), y = kHeaderH + 12;
    return {x, y, x + 108, y + 34};
}
static void DrawTabs(HDC dc) {
    static const wchar_t* kTab[4] = {L"Downloads", L"Temp", L"System", L"Browser"};
    for (int i = 0; i < 4; ++i) {
        RECT r = TabRect(i);
        const bool on = g_page == i + 1;
        FillRound(dc, r, on ? RGB(79, 140, 255) : kBadgeBg, 34);
        SelectObject(dc, g_fSm);
        SetTextColor(dc, on ? RGB(255, 255, 255) : kSub);
        DrawTextW(dc, kTab[i], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
}

// Klappt unter dem Feld ein Auswahlmenue auf; Rueckgabe: Index des gewaehlten Eintrags oder -1
static int PickFromMenu(HWND h, const RECT& pill, const std::vector<std::wstring>& labels, int checked) {
    HMENU menu = CreatePopupMenu();
    for (int i = 0; i < (int)labels.size(); ++i) AppendMenuW(menu, MF_STRING | (i == checked ? MF_CHECKED : 0), 1000 + i, labels[i].c_str());
    POINT pt{D(pill.left), D(pill.bottom) + 2};
    ClientToScreen(h, &pt);
    SetForegroundWindow(h);
    const int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, h, nullptr);
    DestroyMenu(menu);
    return cmd >= 1000 ? cmd - 1000 : -1;
}

static void PaintWindow(HWND h) {
    PAINTSTRUCT ps;
    HDC wdc = BeginPaint(h, &ps);
    RECT crc;
    GetClientRect(h, &crc);
    int W, H;
    ClientLogical(h, W, H);
    const int cx = kSideW + kMargin;
    HDC dc = CreateCompatibleDC(wdc);
    HBITMAP bm = CreateCompatibleBitmap(wdc, crc.right, crc.bottom);
    HGDIOBJ obm = SelectObject(dc, bm);
    SetBkMode(dc, TRANSPARENT);
    SetLogical(dc);
    RECT all{0, 0, W + 2, H + 2}, sb{0, 0, kSideW, H + 2};
    FillRect(dc, &all, g_bgBrush);
    FillRect(dc, &sb, g_sideBrush);
    // Waehrend der Besen-Animation wird nur der Banner neu gezeichnet: Der Rest wird gar nicht erst aufgebaut
    const bool bannerOnly = ps.rcPaint.left >= D(kSideW) && ps.rcPaint.bottom <= D(kHeaderH) + 2;

    // Sidebar oben: Zustands-Ring mit Punktzahl und freier Speicher des Systemlaufwerks
    if (!bannerOnly) {
        unsigned long long sideJunk = Stat(CAT_TEMP).bytes + Stat(CAT_SYS).bytes;
        int sideScore = 0;
        const wchar_t* sideLabel = L"Analyse …";
        COLORREF sideCol = kMuted;
        if (g_scanned) HealthOf(sideJunk, sideScore, sideLabel, sideCol);
        const int rcx = 46, rcy = 48, rr = 24;
        DrawHealth(dc, rcx, rcy, rr, g_scanned ? sideScore : 0, sideCol);
        RECT rs{rcx - rr, rcy - 12, rcx + rr, rcy + 12};
        SelectObject(dc, g_fMed);
        SetTextColor(dc, kStrong);
        DrawTextW(dc, g_scanned ? std::to_wstring(sideScore).c_str() : L"…", -1, &rs, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DrawFit(dc, g_fMed, sideCol, 86, 28, kSideW - 10, sideLabel);
        DrawFit(dc, g_fSm, kMuted, 86, 52, kSideW - 10, L"Zustand");
    }
    DrawTxt(dc, g_fSm, kMuted, 18, H - 34, std::wstring(L"© 2026 Duncan · v") + kVersion);

    // Kopfzeile mit Farbverlauf (GDI+), Titel, Status und Besen-Szene
    {
        int saved = SaveDC(dc);
        ResetLogical(dc);
        Gdiplus::Graphics g(dc);
        g.ScaleTransform((Gdiplus::REAL)g_ui, (Gdiplus::REAL)g_ui);
        Gdiplus::LinearGradientBrush gb(Gdiplus::RectF((Gdiplus::REAL)kSideW, 0, (Gdiplus::REAL)(W - kSideW + 2), (Gdiplus::REAL)kHeaderH),
                                        Gdiplus::Color(255, 112, 72, 240), Gdiplus::Color(255, 24, 168, 232),
                                        Gdiplus::LinearGradientModeHorizontal);
        g.FillRectangle(&gb, kSideW, 0, W - kSideW + 2, kHeaderH);
        RestoreDC(dc, saved);
    }
    DrawScene(dc, kSideW, W);  // vor den Texten, damit der Besen beim Fegen hinter Titel und Status laeuft
    std::wstring status;
    if (g_page == 0) {
        status = (g_scanning || !g_scanned) ? L"Analyse läuft …" : L"Analyse abgeschlossen  ·  " + DaysLeftText();
    } else if (g_page == kAutoPage) {
        int active = 0;
        for (const auto& e : g_auto) active += (e.orig && !e.missing) ? 1 : 0;
        status = std::to_wstring(g_auto.size()) + L" Programme starten mit Windows  ·  " + std::to_wstring(active) + L" aktiv";
    } else if (g_page == kUninstPage) {
        unsigned long long tot = 0;
        for (const auto& e : g_unin) tot += e.bytes;
        status = g_uninLoading ? std::wstring(L"Analyse läuft …") : std::to_wstring(g_unin.size()) + L" Programme installiert  ·  " + FormatSize(tot) + L" belegt";
    } else if (g_page == kSettingsPage) {
        status = L"Verhalten des Programms  ·  Änderungen gelten sofort";
    } else {
        int c = PageCat(g_page);
        CatStat s = Stat(c);
        const std::wstring note = (c == CAT_SYS && DeepOn()) ? std::wstring(L"Ultra: alles inklusive Shader-, Update-, Treiber-, App-Cache-, Store- und ETL-Reste") : std::wstring(kCatNote[c]);
        status = g_scanned ? std::to_wstring(s.count) + L" Einträge  ·  " + FormatSize(s.bytes) + L"  ·  " + note
                           : std::wstring(L"Analyse läuft …  ·  ") + note;
        if (c == CAT_DL) status += L"  ·  " + DaysLeftText();
        if (g_protCount[c] > 0) status += L"  ·  " + std::to_wstring(g_protCount[c].load()) + L" geschützt";
    }
    if (g_page == kDrivePage) {
        unsigned long long fr = 0, tt = 0;
        for (const auto& e : g_drv) { fr += e.freeB; tt += e.totalB; }
        status = g_drvLoading ? std::wstring(L"Analyse läuft …  ·  nur Anzeige, es wird nichts verändert")
                              : std::to_wstring(g_drv.size()) + L" Laufwerke  ·  " + FormatSize(fr) + L" frei von " + FormatSize(tt);
    }
    if (g_page == kDrivePage && g_topBusy) status = L"Suche größte Dateien auf " + g_topLabel + L": …";
    if (g_page == kBrowserPage) {
        unsigned long long bb = 0;
        int found = 0;
        for (const auto& e : g_brow) { if (e.bkind) continue; bb += e.avail ? e.bytes : 0; found += e.avail ? 1 : 0; }
        status = g_browLoading ? std::wstring(L"Analyse läuft …  ·  nur Cache, nichts Persönliches")
                               : std::to_wstring(found) + L" von 5 Browsern gefunden  ·  " + FormatSize(bb) + L" Cache  ·  wird endgültig gelöscht";
    }
    DrawTxt(dc, g_fTitle, RGB(255, 255, 255), cx, 8, kPageName[g_page]);
    if (g_page == 0) {
        // Uebersicht: Fund-Menge, Hinweis und Fortschritt sitzen im Banner (eine Kopfzeile statt Banner plus Textblock)
        long long totalN = 0;
        unsigned long long totalB = 0;
        for (int c = 0; c < CAT_N; ++c) {
            const CatStat cs = Stat(c);
            totalN += cs.count;
            totalB += cs.bytes;
        }
        DrawFit(dc, g_fMed, RGB(255, 255, 255), cx, 50, W - kMargin - 280,
                g_busy ? L"Bereinigung läuft …"
                       : !g_doneText.empty() ? g_doneText
                       : g_scanned ? std::to_wstring(totalN) + L" Objekte (" + FormatSize(totalB) + L") gefunden" : L"Analyse läuft …");
    } else {
        DrawTxt(dc, g_fSm, kHdrSub, cx, 50, status);
    }
    DrawModePill(dc, W);
    if (bannerOnly && g_page != kAutoPage && g_page != kBrowserPage && g_page != kDrivePage && g_page != kUninstPage) {
        // Banner-Animation: Kacheln, Liste und Seitenleiste bleiben unveraendert
        DrawInfoIcon(dc);  // der Banner wurde neu aufgebaut, das Symbol liegt darauf und muss mit
    } else if (g_page == 0) {
        CatStat st[CAT_N];
        unsigned long long junk = 0;
        for (int c = 0; c < CAT_N; ++c) {
            st[c] = Stat(c);
            if (c != CAT_BROWSER) junk += st[c].bytes;  // Optimieren: Downloads, Temp, Systemdateien; Browser-Cache hat einen eigenen Reiter
        }
        {   // Aktionszeile: links Hinweis bzw. Fortschritt, rechts Umschalter und (als Fenster) der Optimieren-Knopf
            const int textRight = W - kMargin - kOptW - 16 - (kModeW1 + kModeW2) - 16;
            if (g_busy) {
                RECT pr{cx, kActTop, textRight, kActTop + 18};  // der Dateiname steht darunter
                DrawProgress(dc, pr);
            } else if (!g_doneText.empty()) {
                DrawFit(dc, g_fMed, kGood, cx, kActTop - 2, textRight, g_doneText);
                DrawFit(dc, g_fSm, kMuted, cx, kActTop + 24, textRight, g_doneSub);
            } else {
                if (g_scanned) {
                    DrawFit(dc, g_fMed, kSub, cx, kActTop - 2, textRight, std::wstring(L"Mit „Optimieren“ entfernbar: ") + FormatSize(junk));
                    DrawFit(dc, g_fSm, kMuted, cx, kActTop + 24, textRight,
                            std::wstring() +
                                (FreedTotal() ? std::wstring(L"Freigeräumt: ") + FormatSize(FreedTotal()) + L" (30 Tage: " + FormatSize(g_freed30.load()) + L")"
                                              : std::wstring()));
                } else {
                    DrawFit(dc, g_fMed, kSub, cx, kActTop + 8, textRight, L"Bitte einen Moment warten");
                }
            }
        }
        int autoActive = 0;
        for (const auto& e : g_auto) autoActive += (e.orig && !e.missing) ? 1 : 0;
        for (int i = 0; i < kShownTiles; ++i) {
            const RECT& t = g_tile[i];
            const int th = t.bottom - t.top;
            FillRound(dc, t, g_tileHot == i ? kCardHot : kCard, 20);
            DrawBadge(dc, t.left + 22, t.top + (th - 52) / 2, 52, i);
            std::wstring name, note, cnt, sz;
            if (i < CAT_N) {
                name = kCatName[i];
                note = i == CAT_DL ? DaysLeftText() : (i == CAT_SYS && DeepOn()) ? std::wstring(L"Ultra-Tiefenreinigung aktiv") : std::wstring(kCatNote[i]);
                cnt = g_scanned ? std::to_wstring(st[i].count) : L"…";
                sz = g_scanned ? FormatSize(st[i].bytes) : L"";
            } else if (i == CAT_N) {  // Laufwerke
                name = L"Laufwerke";
                note = L"Belegung und Gesundheit";
                cnt = g_scanned ? std::to_wstring(g_ovDrives.load()) : L"…";
                sz = g_scanned && g_ovTotal ? FormatSize(g_ovFree) + L" frei" : L"";
            } else if (i == CAT_N + 2) {  // Programme
                name = L"Programme";
                note = L"Installierte Programme";
                cnt = g_scanned ? std::to_wstring(g_ovProgs.load()) : L"…";
                sz = L"";
            } else {  // Autostart
                name = L"Autostart";
                note = L"Programme mit Windows";
                cnt = std::to_wstring(autoActive);
                wchar_t of[64];
                swprintf_s(of, L"von %d aktiv", (int)g_auto.size());
                sz = of;
            }
            DrawFit(dc, g_fMed, kStrong, t.left + 92, t.top + th / 2 - 28, t.right - 130, name);
            DrawFit(dc, g_fSm, kMuted, t.left + 92, t.top + th / 2 + 2, t.right - 130, note);
            RECT rc1{t.left, t.top + th / 2 - 36, t.right - 26, t.top + th / 2 + 4}, rc2{t.left, t.top + th / 2 + 6, t.right - 26, t.top + th / 2 + 34};
            SelectObject(dc, g_fBig);
            SetTextColor(dc, kStrong);
            DrawTextW(dc, cnt.c_str(), -1, &rc1, DT_RIGHT | DT_SINGLELINE | DT_BOTTOM);
            SelectObject(dc, g_fSm);
            SetTextColor(dc, kSub);
            DrawTextW(dc, sz.c_str(), -1, &rc2, DT_RIGHT | DT_SINGLELINE);
            RECT bar{t.left + 22, t.bottom - 9, t.right - 22, t.bottom - 6};
            FillRound(dc, bar, kCatColor[i], 3);
        }
        if (g_sumRect.right > g_sumRect.left && g_ovTotal) {  // Speicherplatz aller Laufwerke
            const RECT& c = g_sumRect;
            FillRound(dc, c, kCard, 20);
            const unsigned long long tot = g_ovTotal, fr = g_ovFree, used = tot > fr ? tot - fr : 0;
            const double uf = tot ? (double)used / (double)tot : 0.0;
            DrawFit(dc, g_fMed, kStrong, c.left + 24, c.top + 14, c.right - 220, L"Speicherplatz");
            RECT rr{c.left, c.top + 12, c.right - 24, c.top + 44};
            SelectObject(dc, g_fSm);
            SetTextColor(dc, kSub);
            DrawTextW(dc, (FormatSize(fr) + L" frei von " + FormatSize(tot)).c_str(), -1, &rr, DT_RIGHT | DT_SINGLELINE);
            RECT bar{c.left + 24, c.top + 56, c.right - 24, c.top + 56 + 14};
            FillRound(dc, bar, kTrack, 14);
            const int fw = (int)((bar.right - bar.left) * uf);
            if (fw > 0) FillRound(dc, RECT{bar.left, bar.top, bar.left + std::max(fw, 14), bar.bottom}, uf > 0.9 ? RGB(239, 68, 68) : uf > 0.75 ? RGB(245, 158, 11) : RGB(79, 140, 255), 14);
            DrawFit(dc, g_fSm, kMuted, c.left + 24, c.top + 78, c.right - 24, std::to_wstring((int)(uf * 100.0 + 0.5)) + L" % belegt auf allen Laufwerken");
        }
    } else if (g_page == kSettingsPage) {
        static const wchar_t* kSetTitle[kSettings] = {L"Mit Windows starten", L"Im Hintergrund weiterlaufen", L"Downloads automatisch aufräumen",
                                                          L"Helles Design", L"Besen-Animation", L"Doppelte Downloads erkennen", L"Sicher löschen (überschreiben)", L"Diagnose kopieren"};
        static const wchar_t* kSetText[kSettings] = {
            L"Startet beim Anmelden unsichtbar im System-Tray (neben der Uhr).",
            L"X minimiert in den Tray. Beenden über „Beenden“ oder Rechtsklick auf das Symbol.",
            L"Räumt nach Rückfrage in den Papierkorb. „Neue“: So lange bleiben frische Downloads immer liegen.",
            L"Aus = dunkles Design (wie bisher), an = helles Design. Der Wechsel gilt sofort.",
            L"Der Besen in der Kopfzeile fegt beim Start und beim Aufräumen.",
            L"Findet doppelte Downloads. Deine Dateien in anderen Ordnern bleiben immer unberührt.",
            L"Überschreibt Dateien vor dem endgültigen Löschen. Dauert deutlich länger.",
            L"Kopiert Version, Windows und Skalierung für den Support (ohne Pfade)."};
        static const wchar_t* kSetGlyph[kSettings] = {L"\xE7E8", L"\xE73F", L"\xE777", L"\xE706", L"\xE768", L"\xE8C8", L"\xE72E", L"\xE9D9"};  // E9D9 = Diagnose, E706 = Sonne, E768 = Play, E8C8 = Kopie
        for (int i = 0; i < kSettings; ++i) {
            const RECT& r = g_setRow[i];
            const int rh = r.bottom - r.top - (i == kSetAutoRow ? kSetExtra : 0);  // Hoehe ohne die Leiste mit den Auswahlmenues
            FillRound(dc, r, g_setHot == i ? kCardHot : kCard, 20);
            RECT bd{r.left + 22, r.top + (rh - 48) / 2, r.left + 70, r.top + (rh - 48) / 2 + 48};
            FillRound(dc, bd, kBadgeBg, 16);
            SelectObject(dc, g_fIcon);
            SetTextColor(dc, RGB(79, 140, 255));
            DrawTextW(dc, kSetGlyph[i], -1, &bd, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            RECT sw{r.right - 24 - 56, r.top + (rh - 30) / 2, r.right - 24, r.top + (rh - 30) / 2 + 30};
            if (i == kSetDiagRow) {  // Diagnose: Schaltflaeche statt Schalter
                sw = {r.right - 24 - 150, r.top + (rh - 34) / 2, r.right - 24, r.top + (rh - 34) / 2 + 34};
                DrawPill(dc, sw, g_diagCopied ? L"Kopiert \u2713" : L"Kopieren", true, false);
            } else {
                FillRound(dc, sw, g_set[i] ? RGB(34, 197, 94) : kSwitchOff, 30);
                const int kx = g_set[i] ? sw.right - 4 - 22 : sw.left + 4;
                RECT knob{kx, sw.top + 4, kx + 22, sw.top + 26};
                FillRound(dc, knob, RGB(255, 255, 255), 22);
            }
            DrawFit(dc, g_fMed, kStrong, r.left + 92, r.top + (rh < 62 ? 4 : 10), sw.left - 18, kSetTitle[i]);
            RECT tr{r.left + 92, r.top + (rh < 62 ? 28 : 36), sw.left - 18, r.top + rh + (i == kSetAutoRow ? kSetTextExtra : 0) - 6};
            SelectObject(dc, g_fSm);
            SetTextColor(dc, kMuted);
            DrawTextW(dc, kSetText[i], -1, &tr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
            if (i == kSetAutoRow) {  // Auswahlmenues: Intervall und Groessengrenze
                RECT pa, pb, pn, pc;
                SettingPills(r, pa, pb, pn, pc);
                DrawPill(dc, pn, NewLabel(KeepNewDays()), true);  // gilt auch, wenn das automatische Aufraeumen aus ist
                DrawPill(dc, pa, IntervalLabel(AutoDays()), g_set[i]);
                DrawPill(dc, pb, KeepLabel(KeepBelowMB()), g_set[i]);
                DrawPill(dc, pc, GetFlag(L"AutoExtra", false) ? L"Temp & System: An" : L"Temp & System: Aus", g_set[i], false);
            }
        }
    } else if (g_page == kAutoPage || g_page == kBrowserPage || g_page == kDrivePage || g_page == kUninstPage) {
        if (g_page == kBrowserPage) {
            DrawTabs(dc);
            if (g_busy) DrawProgress(dc, g_btnRect);
        }
        FillRound(dc, g_searchCard, kPanel, 14);  // Rahmen des Suchfelds (das Eingabefeld liegt darauf)
        SelectObject(dc, g_fIcon);
        SetTextColor(dc, kMuted);
        RECT mg{g_searchCard.left + 14, g_searchCard.top, g_searchCard.left + 40, g_searchCard.bottom};
        DrawTextW(dc, L"", -1, &mg, DT_LEFT | DT_VCENTER | DT_SINGLELINE);  // Lupe
        DrawInfoIcon(dc);
    } else {
        if (IsCleanPage(g_page)) DrawTabs(dc);
        else DrawTxt(dc, g_fMed, kText, cx, kHeaderH + 22, L"Auswahl");
        DrawInfoIcon(dc);
        if (PageCat(g_page) >= 0) {
            if (g_listLoading) DrawListNote(dc, g_listRect, L"Analyse läuft …");
            else if (g_listFailed) DrawListNote(dc, g_listRect, L"Dieser Bereich konnte nicht gelesen werden. Bitte die Seite noch einmal öffnen.");
            else if (g_items.empty()) DrawEmpty(dc, g_listRect, PageCat(g_page));
        }
        if (g_noteRect.right > g_noteRect.left) {  // Hinweisleiste
            FillRound(dc, g_noteRect, kCard, 14);
            SelectObject(dc, g_fIcon);
            SetTextColor(dc, kGood);
            RECT gi{g_noteRect.left + 16, g_noteRect.top, g_noteRect.left + 46, g_noteRect.bottom};
            DrawTextW(dc, L"\xE73E", -1, &gi, DT_LEFT | DT_VCENTER | DT_SINGLELINE);  // Haken
            RECT nt{g_noteRect.left + 52, g_noteRect.top, g_noteRect.right - 16, g_noteRect.bottom};
            SelectObject(dc, g_fSm);
            SetTextColor(dc, kSub);
            DrawTextW(dc, (g_page == 3 && DeepOn()) ? L"Ultra-Tiefenreinigung: Vor dem Löschen kommt eine Vorschau je Gruppe. Systemordner, Schutzliste und benutzte Dateien bleiben erhalten."
                                                    : L"Sicherer Modus: Nur dein Benutzerkonto, benutzte Dateien bleiben erhalten.", -1, &nt,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
        if (g_busy) DrawProgress(dc, g_btnRect);
    }

    DrawInfoTip(dc, W);  // zuletzt, damit der Kasten ueber allem liegt
    ResetLogical(dc);
    BitBlt(wdc, 0, 0, crc.right, crc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, obm);
    DeleteObject(bm);
    DeleteDC(dc);
    EndPaint(h, &ps);
}

// Besen-Animation: Timer laeuft nur, solange etwas in Bewegung ist (Intro oder Aufraeumen)
constexpr UINT_PTR ID_ANIM = 77, ID_TRAYRETRY = 79;
static bool g_trayWanted = false;  // das Tray-Symbol soll da sein (auch wenn das Hinzufuegen noch scheiterte)
constexpr float kIntroMs = 1000.f, kIntroDelayMs = 250.f;  // Anlaufpause, damit das Auge die Bewegung findet
static bool g_introOn = false;
static ULONGLONG g_introStart = 0;

static bool MotionAllowed() {
    if (!g_animOn) return false;  // in den Einstellungen ausgeschaltet
    BOOL on = TRUE;  // Windows-Einstellung "Animationseffekte"
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    return on != FALSE;
}

static bool g_fineTimer = false;  // Systemtakt auf 1 ms, solange animiert wird (sonst kommen Timer nur alle ~16-31 ms an)

static void StartAnim(HWND h, bool intro) {
    if (!MotionAllowed()) return;
    if (intro) {
        g_introOn = true;
        g_introStart = GetTickCount64() + (ULONGLONG)kIntroDelayMs;
        g_sceneP = 0.f;
    }
    if (!g_fineTimer) { timeBeginPeriod(1); g_fineTimer = true; }
    SetTimer(h, ID_ANIM, g_introOn ? 10 : 33, nullptr);  // ~60 FPS im Intro, ~30 FPS beim Aufraeumen
}

static void TickAnim(HWND h) {
    const ULONGLONG now = GetTickCount64();
    bool keep = false;
    if (g_introOn) {
        float p = std::max(0.f, (float)((long long)now - (long long)g_introStart) / kIntroMs);
        if (p >= 1.f) { p = 1.f; g_introOn = false; }
        g_sceneP = p;
        keep = g_introOn;
    }
    if (g_busy) {
        g_sceneSwing = sinf((float)now / 140.f);
        keep = true;
    } else {
        g_sceneSwing = 0.f;
    }
    RECT cr;
    GetClientRect(h, &cr);
    RECT banner{D(kSideW), 0, cr.right, D(kHeaderH)};
    InvalidateRect(h, &banner, FALSE);
    if (g_ultraStart.load()) {
        static ULONGLONG lastSec = 0;
        if (now - lastSec >= 1000) { lastSec = now; InvalidateRect(h, nullptr, FALSE); }
    }
    if (!keep) {
        KillTimer(h, ID_ANIM);
        if (g_fineTimer) { timeEndPeriod(1); g_fineTimer = false; }
    }
}

// Loescht im Hintergrund, damit das Fenster bedienbar bleibt und der Fortschritt sichtbar ist
// Explorer fuer das Leeren des Symbol-/Vorschau-Caches kurz beenden (nur eigene Sitzung) und danach sicherstellen, dass er wieder laeuft
static void KillExplorer() {
    DWORD mine = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &mine);
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{sizeof pe};
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe)) {
        if (_wcsicmp(pe.szExeFile, L"explorer.exe") != 0) continue;
        DWORD sess = 0;
        if (!ProcessIdToSessionId(pe.th32ProcessID, &sess) || sess != mine) continue;
        if (HANDLE hp = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID)) { TerminateProcess(hp, 0); CloseHandle(hp); }
    }
    CloseHandle(s);
}
static void EnsureExplorer() {
    for (int i = 0; i < 16 && !IsRunning(L"explorer.exe"); ++i) Sleep(250);  // Windows startet die Shell normalerweise selbst neu
    if (IsRunning(L"explorer.exe")) return;
    wchar_t win[MAX_PATH]{};
    GetWindowsDirectoryW(win, MAX_PATH);
    const std::wstring exe = std::wstring(win) + L"\\explorer.exe";
    ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
