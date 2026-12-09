#pragma once
// Fenster "Programme aktualisieren": zeigt, welche installierten Programme winget neuer anbietet, und aktualisiert die angehakten.
#include <windows.h>

void RunProgramUpdates(HWND owner, HFONT font, UINT dpi);
