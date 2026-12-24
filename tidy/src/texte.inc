// texte.inc - ausfuehrliche Seitentexte (Klick auf das Info-Symbol), nur Deutsch.
// Seiten: 0 Downloads, 1 Temp, 2 Systemdateien, 3 Browser, 4 Laufwerke, 5 Autostart, 6 Programme
static const wchar_t* const kInfoTexts[7] = {
    // Seite 0
    L"Dein Downloads-Ordner.\n"
    L"\n"
    L"• Die Einträge sind in Kacheln nach Dateityp gruppiert (Dokumente, Bilder, Videos …). Schalter an = wird aufgeräumt, Schalter aus = bleibt erhalten.\n"
    L"• Ein Klick auf eine Kachel klappt ihre Dateien auf. Dort kannst du einzelne Dateien ab- oder anwählen.\n"
    L"• „Neue Downloads“ sind frisch geladen oder noch nicht fertig. Sie bleiben liegen, solange du sie hier nicht selbst einschaltest. Wie viele Tage das gilt, stellst du in den Einstellungen ein (Standard: 7).\n"
    L"• Gelöschtes landet im Papierkorb und lässt sich wiederherstellen.\n"
    L"• „Alle / Keine“ wählt alles an oder ab; neue Downloads schaltet „Alle“ nicht mit ein.\n"
    L"• Die Auswahl gilt für „Jetzt aufräumen“ auf dieser Seite. Dauerhaft und auch beim „Optimieren“ schützt die „Schutzliste“.\n"
    L"• „Schutzliste“: Dateinamen oder Muster (z. B. *.pdf), die nie gelöscht werden. Systemdateien wie desktop.ini sind immer geschützt.\n"
    L"• „Auto-Clean“ fragt im eingestellten Intervall nach und räumt den Ordner dann auf. Intervall und Größengrenze stellst du in den Einstellungen ein.",
    // Seite 1
    L"Temporäre Dateien deines Benutzerkontos (AppData\\Local\\Temp).\n"
    L"\n"
    L"• Die Einträge sind in Kacheln nach Art gruppiert (Programm-Ordner, .tmp-Dateien, Protokolle …). Ein Klick auf eine Kachel klappt ihre Dateien auf; dort kannst du einzelne abwählen.\n"
    L"• Schalter an = wird mit „Jetzt aufräumen“ gelöscht, Schalter aus = bleibt erhalten.\n"
    L"• Das sind Zwischendateien von Programmen. Windows legt sie bei Bedarf neu an.\n"
    L"• Sie werden endgültig gelöscht, nicht in den Papierkorb verschoben.\n"
    L"• Dateien, die gerade ein Programm benutzt, bleiben automatisch erhalten.\n"
    L"• Einzelne Dateien schützt du dauerhaft mit der „Schutzliste“.",
    // Seite 2
    L"Aufräumbares von Windows in deinem Benutzerkonto.\n"
    L"\n"
    L"• Die Einträge sind in Kacheln nach Art gruppiert. Schalter an = wird mit „Jetzt aufräumen“ gelöscht. Ein Klick auf eine Kachel klappt ihre Dateien auf; dort kannst du einzelne abwählen.\n"
    L"• Vorschaubild- und Symbol-Cache (thumbcache, iconcache): Der Explorer baut ihn neu auf.\n"
    L"• Absturzberichte und Fehlerprotokolle (CrashDumps, Windows-Fehlerberichte).\n"
    L"• Wird endgültig gelöscht. Benutzte Dateien bleiben erhalten.\n"
    L"• „Standard“ räumt nur in deinem Benutzerordner auf.\n"
    L"• „Ultra“ räumt auch außerhalb auf: Windows-Temp, Reste von Updates und Treiber-Installern, Berichte und Protokolle von Windows. Vorher kommt eine Vorschau. Eingriffe wie DISM oder das Löschen alter Schattenkopien fragen jeweils einzeln nach.",
    // Seite 3
    L"Hier siehst du jeden Browser mit der Größe seines Caches.\n"
    L"\n"
    L"• Der Cache besteht aus zwischengespeicherten Daten (Bilder, Skripte, Webseiten-Teile). Er baut sich beim Surfen neu auf; Seiten laden danach nur einmal etwas langsamer.\n"
    L"• „Verlauf“ und „Cookies“ haben eigene Schalter, die zu Beginn aus sind. Solange sie aus sind, bleibt beides erhalten.\n"
    L"• Löschst du Cookies, musst du dich bei Webseiten neu anmelden.\n"
    L"• Passwörter und Lesezeichen bleiben immer erhalten.\n"
    L"• Chrome, Edge, Brave, Opera GX: die Ordner „Cache“, „Code Cache“ und „GPUCache“ jedes Profils. Firefox: „cache2“.\n"
    L"• Schalter an = wird mit „Jetzt aufräumen“ endgültig gelöscht.\n"
    L"• Läuft ein Browser, bleiben benutzte Dateien erhalten. Am besten vorher schließen.\n"
    L"• Fährst du mit der Maus über eine Zeile, siehst du die genauen Ordner.",
    // Seite 4
    L"Hier siehst du alle Laufwerke mit Belegung und Zustand.\n"
    L"\n"
    L"• Der Balken zeigt, wie voll das Laufwerk ist (blau, ab 75 % gelb, ab 90 % rot).\n"
    L"• Gesundheit: der Status, den Windows für die Platte meldet (Gesund, Warnung, Fehlerhaft). Dazu, wenn verfügbar: Temperatur, Abnutzung bei SSDs, Betriebsstunden sowie Lese- und Schreibfehler.\n"
    L"• „Nicht verfügbar“ heißt nur, dass das Laufwerk diese Werte nicht herausgibt (typisch bei USB-Sticks und vielen externen Platten). Es bedeutet nicht, dass es defekt ist.\n"
    L"• Einzelne SMART-Werte und defekte Sensoren lassen sich so nicht prüfen. Bei einer Warnung bitte Daten sichern und ein Spezialprogramm wie CrystalDiskInfo nutzen.\n"
    L"• Hier wird nur gelesen, nichts verändert oder gelöscht.\n"
    L"• Fährst du mit der Maus über eine Karte, siehst du alle Einzelheiten.",
    // Seite 5
    L"Ein Programm im Autostart startet automatisch mit Windows.\n"
    L"\n"
    L"• Schalter aus = startet nicht mehr mit Windows. Es wird nichts gelöscht.\n"
    L"• Du kannst es jederzeit wieder einschalten, auch im Task-Manager unter „Autostart“.\n"
    L"• Mit „Änderungen übernehmen“ speichern; es gilt ab dem nächsten Start von Windows.\n"
    L"• Ein Klick auf eine Kachel zeigt Pfad und Herausgeber des Programms.\n"
    L"• Die Startauswirkung (Niedrig, Mittel, Hoch) ist eine grobe Schätzung nach Programmgröße, keine Messung.",
    // Seite 6
    L"Alle installierten Programme mit Herausgeber und Größe.\n"
    L"\n"
    L"• „Deinstallieren“ startet das Deinstallationsprogramm des Programms selbst. Dort kannst du noch abbrechen.\n"
    L"• Die Größe stammt aus den Angaben des Programms und kann fehlen oder abweichen.\n"
    L"• Microsoft-Store-Apps und Windows-Komponenten werden hier nicht angezeigt.\n"
    L"• Reste in der Registry oder auf der Festplatte werden nicht angefasst, damit nichts kaputtgeht.\n"
    L"• Die Liste aktualisiert sich, wenn du zum Fenster zurückkehrst.",
};
