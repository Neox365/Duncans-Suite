#pragma once
// Duncan's Equalizer - Kopfhoerer-Suche im AutoEq-Verzeichnis (oeffentliche Daten des Projekts AutoEq auf GitHub).
// Die Liste (INDEX.md) wird einmal geladen und zwischengespeichert; zu einem Modell gehoert eine fertige Korrekturdatei "<Name> ParametricEQ.txt".
// Dieser Teil ist reine Logik (Liste lesen, suchen, Adresse bauen) plus ein kleiner HTTPS-Abruf; die Oberflaeche steht in AutoEqDialog.
#include <string>
#include <vector>

namespace autoeq {

struct Entry {
    std::string name;     // z. B. "Sennheiser HD 650"
    std::string path;     // Pfad im Ergebnisordner, so wie er in der Liste steht (schon mit %20 verschluesselt), z. B. "oratory1990/over-ear/Sennheiser%20HD%20650"
    std::string source;   // wer gemessen hat, z. B. "oratory1990"
};

// Liest die Markdown-Liste: Zeilen der Form "- [Name](./Pfad) by Quelle on Geraet". Unsichere Pfade werden uebersprungen.
std::vector<Entry> ParseIndex(const std::string& markdown);

// Indizes der Treffer: alle Woerter der Suche (Gross/Klein egal) muessen im Namen oder der Quelle vorkommen. Beste zuerst
// (Name faengt an wie die Suche, dann Quelle oratory1990 und crinacle), hoechstens maxResults.
std::vector<int> Search(const std::vector<Entry>& list, const std::string& query, size_t maxResults = 300);

// Nur harmlose Zeichen und keine Pfadtricks (kein "..", kein fuehrender oder doppelter Schraegstrich, kein ? oder #)
bool IsSafePath(const std::string& path);

// Adresse der Korrekturdatei auf raw.githubusercontent.com (nur der Pfad, der Host steht in kHost)
std::wstring ParametricUrlPath(const Entry& e);
extern const wchar_t* const kHost;                // "raw.githubusercontent.com"
extern const wchar_t* const kIndexPath;           // Pfad der Liste

// HTTPS-Abruf (WinHTTP, Antwort 200, hoechstens maxBytes). false bei Fehler.
bool HttpGet(const std::wstring& path, std::string& out, size_t maxBytes);

}  // namespace autoeq
