#pragma once
// Programm-Updates ueber winget (Microsofts Paketmanager): Ausgabe von "winget upgrade" lesen. Reine Textlogik, ohne Oberflaeche (testbar).
// Die Tabelle ist je nach Windows-Sprache beschriftet, deshalb wird nicht nach Spaltennamen gesucht, sondern jede Zeile von rechts gelesen:
// Name (darf Leerzeichen enthalten) | ID | installiert (evtl. mit "<") | verfuegbar | Quelle (fehlt mit --source).
#include <sstream>
#include <string>
#include <vector>

namespace winget {

struct Package {
    std::wstring name, id, version, available;
};

// Nur Zeichen, die in Paket-IDs vorkommen: Die ID landet in einer Befehlszeile.
inline bool SafeId(const std::wstring& id)
{
    if (id.empty() || id.size() > 128 || id[0] == L'-')
        return false;
    for (wchar_t c : id)
        if (!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'.' || c == L'_' || c == L'-' || c == L'+'))
            return false;
    return true;
}

// Erste Tabelle der Ausgabe (die zweite listet Pakete, die winget nur auf ausdruecklichen Wunsch aktualisiert)
inline std::vector<Package> ParseUpgrades(const std::wstring& text)
{
    std::vector<Package> out;
    std::wistringstream in(text);
    std::wstring line;
    bool table = false;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == L'\r' || line.back() == L' '))
            line.pop_back();
        const size_t cr = line.find_last_of(L'\r');          // davor steht nur die Fortschrittsanzeige
        if (cr != std::wstring::npos)
            line.erase(0, cr + 1);
        if (!table) {
            table = line.size() > 20 && line.find_first_not_of(L'-') == std::wstring::npos;
            continue;
        }
        std::vector<std::pair<size_t, std::wstring>> tok;     // Position und Wort
        for (size_t i = line.find_first_not_of(L' '); i != std::wstring::npos;) {
            size_t e = line.find(L' ', i);
            if (e == std::wstring::npos)
                e = line.size();
            tok.push_back({ i, line.substr(i, e - i) });
            i = line.find_first_not_of(L' ', e);
        }
        if (tok.empty() || line.find_first_not_of(L'-') == std::wstring::npos)
            break;                                            // Leerzeile oder naechste Tabelle
        if (tok.back().second == L"winget")                  // Spalte "Quelle" fehlt, wenn winget mit --source gefragt wird
            tok.pop_back();
        if (tok.size() < 4 || tok.back().second.find_first_of(L"0123456789") == std::wstring::npos || tok.back().second.back() == L'.')
            continue;                                         // z. B. die Zusammenfassung
        size_t v = tok.size() - 2;
        std::wstring version = tok[v].second;
        if (v > 0 && (tok[v - 1].second == L"<" || tok[v - 1].second == L">"))
            version = tok[--v].second + L" " + version;
        if (v < 2 || !SafeId(tok[v - 1].second) || tok[v - 1].second.find(L'.') == std::wstring::npos)
            continue;
        std::wstring name = line.substr(0, tok[v - 1].first);
        while (!name.empty() && name.back() == L' ')
            name.pop_back();
        out.push_back({ name, tok[v - 1].second, version, tok.back().second });
    }
    return out;
}

}  // namespace winget
