// Test fuer das Lesen der winget-Ausgabe: cl /std:c++17 /EHsc /utf-8 src\tests\WingetTest.cpp
#include "../Winget.h"

#include <cstdio>

static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

int main()
{
    const std::wstring text =
        L"   - \r   \\ \rName            ID                    Version      Available    Source\r\n"
        L"-----------------------------------------------------------------\r\n"
        L"4K YouTube to MP3   OpenMedia.4KYoutubetoMP3   5.7.5.171   26.3.5.396   winget\r\n"
        L"Notepad++ (64-bit)  Notepad++.Notepad++        8.1         8.7          winget\r\n"
        L".NET SDK Pack       Microsoft.DotNet.Pack      < 4.6.2     4.6.2        winget\r\n"
        L"Boese Zeile         Id&calc                    1.0         2.0          winget\r\n"
        L"3 upgrades available.\r\n"
        L"\r\n"
        L"-----------------------------------------------------------------\r\n"
        L"Pinned   Some.Pinned   1   2   winget\r\n";
    const auto p = winget::ParseUpgrades(text);
    CHECK(p.size() == 3);
    CHECK(p.size() == 3 && p[0].name == L"4K YouTube to MP3" && p[0].id == L"OpenMedia.4KYoutubetoMP3" && p[0].version == L"5.7.5.171" && p[0].available == L"26.3.5.396");
    CHECK(p.size() == 3 && p[1].id == L"Notepad++.Notepad++");
    CHECK(p.size() == 3 && p[2].name == L".NET SDK Pack" && p[2].version == L"< 4.6.2");
    CHECK(!winget::SafeId(L"a b") && !winget::SafeId(L"x\"") && !winget::SafeId(L"-h") && winget::SafeId(L"Git.Git"));
    CHECK(winget::ParseUpgrades(L"Kein installiertes Paket gefunden.\r\n").empty());
    // wie wirklich geliefert: ohne Quellen-Spalte, Zusammenfassung danach
    const auto q = winget::ParseUpgrades(L"Name        ID          Version  Verfuegbar\r\n"
                                         L"------------------------------------------\r\n"
                                         L"Anki        Anki.Anki   24.11    26.09.5\r\n"
                                         L"74 Upgrades sind verfuegbar.\r\n\r\n");
    CHECK(q.size() == 1 && q[0].id == L"Anki.Anki" && q[0].version == L"24.11" && q[0].available == L"26.09.5");
    std::printf("%d Pruefungen, %d Fehler\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
