#pragma once
// Duncan's QuickConvert - SVG und PDF-Seiten zeichnen, mit Bordmitteln von Windows: SVG ueber Direct2D, PDF ueber Windows.Data.Pdf.
// Beides gibt es nur in der MSVC-Version; mit anderen Compilern (MinGW, nur fuer die Logik-Tests) melden die Funktionen, dass sie fehlen.
// Die Funktionen blockieren (Aufruf aus einem Worker-Thread, COM muss dort initialisiert sein).
#include <functional>
#include <string>
#include <vector>

namespace conv {

// SVG zeichnen: laengste Kante longEdge Pixel (0 = natuerliche Groesse, mindestens 1024 Pixel, weil Vektorgrafiken ohne Verlust gross werden duerfen).
// Ergebnis: BGRA, nicht vormultipliziert, w * h * 4 Bytes. false mit err bei Fehler.
bool RenderSvg(const std::wstring& path, int longEdge, std::vector<unsigned char>& bgra, unsigned& w, unsigned& h, std::wstring* err);

// Jede Seite eines PDF als PNG zeichnen (dpi Punkte je Zoll, laengste Kante hoechstens maxEdgePx Pixel; weisser Hintergrund) und an onPage geben.
// onPage(seite (ab 0), anzahl, png) liefert false zum Abbrechen (dann liefert die Funktion false und setzt err nicht selbst). Seiten werden nacheinander
// gezeichnet, der Speicher einer Seite wird danach freigegeben.
bool ForEachPdfPage(const std::wstring& path, int dpi, int maxEdgePx, const std::function<bool(int page, int count, const std::vector<unsigned char>& png)>& onPage,
                    std::wstring* err);

}  // namespace conv
