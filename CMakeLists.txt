cmake_minimum_required(VERSION 3.20)
project(DuncansDriverUpdater VERSION 1.5.0 LANGUAGES CXX RC)
# Programmversionen unabhaengig voneinander (project VERSION oben = Driver Updater)
set(SUITE_VER "1.1.51")
set(PDF_VER "1.9.2")
set(PHOTO_VER "0.9.0")
set(DOCS_VER "0.19.0")
set(VAULT_VER "0.7.1")
set(OFFICE_VER "0.10.0")
set(QUICKCONVERT_VER "0.5.1")
set(BOOST_VER "0.14.0")
set(CONTROL_VER "0.4.0")
set(EQUALIZER_VER "0.32.1")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Fester Ausgabeordner: release/ (der Installer liest genau von dort)
set(OUT_DIR ${CMAKE_SOURCE_DIR}/release)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${OUT_DIR})
foreach(cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${cfg} ${OUT_DIR})
endforeach()

add_executable(DuncansDriverUpdater WIN32
    src/main.cpp
    src/MainWindow.cpp
    src/HardwareScanner.cpp
    src/Icons.cpp
    src/UpdateChecker.cpp
    src/UpdateInstaller.cpp
    src/DeviceRepair.cpp
    src/DriverHistory.cpp
    src/CheckTask.cpp
    src/BackgroundCheck.cpp
    src/VendorLinks.cpp
    src/SuiteSafety.cpp
    src/VendorReleases.cpp
    src/ProgramUpdates.cpp
    src/Utils.cpp
    resources/app.rc
)

target_compile_definitions(DuncansDriverUpdater PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00
                           APP_VERSION=L\"${PROJECT_VERSION}\")

if(MSVC)
    # Quellen sind UTF-8; statische CRT, damit keine VC++-Redistributable noetig ist
    target_compile_options(DuncansDriverUpdater PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET DuncansDriverUpdater PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    # Manifest kommt aus resources/app.rc (UAC: requireAdministrator) - kein automatisches Manifest erzeugen
    target_link_options(DuncansDriverUpdater PRIVATE /MANIFEST:NO)
else()
    # MinGW-w64
    target_compile_options(DuncansDriverUpdater PRIVATE -Wall -Wextra -Os -ffunction-sections -fdata-sections)
    target_link_options(DuncansDriverUpdater PRIVATE -municode -mwindows -static -s -Wl,--gc-sections)
endif()

# Benoetigte Windows-Bibliotheken
target_link_libraries(DuncansDriverUpdater PRIVATE setupapi cfgmgr32 user32 gdi32 dwmapi advapi32 shell32 ole32 oleaut32 gdiplus comdlg32 msimg32 wininet bcrypt comctl32 uxtheme)

# Default-Hersteller-Tabelle (resources/vendor_releases.json) bei jedem Build neben die EXE kopieren.
# Dort liest sie die App; der Installer packt genau diese Kopie. Aenderungen daher in resources/ machen.
add_custom_target(copy_vendor_releases ALL
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/resources/vendor_releases.json"
            "$<TARGET_FILE_DIR:DuncansDriverUpdater>/vendor_releases.json"
    COMMENT "vendor_releases.json neben die EXE kopieren")
add_dependencies(DuncansDriverUpdater copy_vendor_releases)

# ---- Duncan's Suite: zentraler Launcher fuer Tidy + Driver Updater ----
add_executable(DuncansSuite WIN32
    suite/main.cpp
    src/SuiteSafety.cpp
    src/Icons.cpp
    resources/suite.rc
)
# Die Suite bettet changelog.txt als Ressource ein: bei Aenderungen neu uebersetzen
set_source_files_properties(resources/suite.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/changelog.txt")
target_compile_definitions(DuncansSuite PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00
                           SUITE_VERSION=L\"${SUITE_VER}\")
if(MSVC)
    target_compile_options(DuncansSuite PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET DuncansSuite PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(DuncansSuite PRIVATE /MANIFEST:NO)
else()
    target_compile_options(DuncansSuite PRIVATE -Wall -Wextra -Os -ffunction-sections -fdata-sections)
    target_link_options(DuncansSuite PRIVATE -municode -mwindows -static -s -Wl,--gc-sections)
endif()
target_link_libraries(DuncansSuite PRIVATE version psapi advapi32 user32 gdi32 shell32 shlwapi ole32 dwmapi gdiplus wininet bcrypt)

# ---- Duncan's PDF: nativer PDF-Betrachter/-Editor (PDFium wird zur Laufzeit aus pdfium.dll geladen) ----
add_executable(DuncansPdfReader WIN32
    pdf/main.cpp
    pdf/PdfDocument.cpp
    pdf/Print.cpp
    resources/pdf.rc
)
set_target_properties(DuncansPdfReader PROPERTIES OUTPUT_NAME DuncansPdf)
target_compile_definitions(DuncansPdfReader PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00
                           APP_VERSION=L\"${PDF_VER}\")
if(MSVC)
    target_compile_options(DuncansPdfReader PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET DuncansPdfReader PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(DuncansPdfReader PRIVATE /MANIFEST:NO)
else()
    target_compile_options(DuncansPdfReader PRIVATE -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type -Os -ffunction-sections -fdata-sections)
    target_link_options(DuncansPdfReader PRIVATE -municode -mwindows -static -s -Wl,--gc-sections)
endif()
target_link_libraries(DuncansPdfReader PRIVATE user32 gdi32 shell32 ole32 uuid dwmapi gdiplus comdlg32 uxtheme winspool)

# pdfium.dll (pdf/third_party/get_pdfium.ps1) neben die EXEs in release/ kopieren, damit der PDF Reader und der Installer sie finden
if(EXISTS "${CMAKE_SOURCE_DIR}/pdf/third_party/pdfium.dll")
    add_custom_target(copy_pdfium ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_SOURCE_DIR}/pdf/third_party/pdfium.dll" "${OUT_DIR}/pdfium.dll"
        COMMENT "pdfium.dll nach release/ kopieren")
endif()

# ---- Duncan's Privacy Shield: Datenschutz-/Telemetrie-Manager (Administratorrechte, Registry-Logik in privacy/PrivacyRules) ----
add_executable(DuncansPrivacyShield WIN32
    privacy/main.cpp
    privacy/PrivacyRules.cpp
    privacy/Connections.cpp
    src/SuiteSafety.cpp
    src/Icons.cpp
    resources/privacy.rc
)
set_target_properties(DuncansPrivacyShield PROPERTIES OUTPUT_NAME DuncansPrivacy)
target_compile_definitions(DuncansPrivacyShield PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00
                           APP_VERSION=L\"0.13.1\")
if(MSVC)
    target_compile_options(DuncansPrivacyShield PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET DuncansPrivacyShield PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(DuncansPrivacyShield PRIVATE /MANIFEST:NO)
else()
    target_compile_options(DuncansPrivacyShield PRIVATE -Wall -Wextra -Os -ffunction-sections -fdata-sections)
    target_link_options(DuncansPrivacyShield PRIVATE -municode -mwindows -static -s -Wl,--gc-sections)
endif()
target_link_libraries(DuncansPrivacyShield PRIVATE user32 gdi32 shell32 ole32 dwmapi gdiplus advapi32 oleaut32 taskschd iphlpapi ws2_32)

# ---- Duncan's Photo Commander: Foto-Verwaltung (Direct2D/DirectWrite/WIC), EXIF-/GPS-Cleaner ----
add_executable(DuncansPhotoCommander WIN32
    photo/main.cpp
    photo/ImageOps.cpp
    photo/ThumbnailLoader.cpp
    resources/photo.rc
)
target_compile_definitions(DuncansPhotoCommander PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00
                           APP_VERSION=L\"${PHOTO_VER}\")
if(MSVC)
    target_compile_options(DuncansPhotoCommander PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET DuncansPhotoCommander PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(DuncansPhotoCommander PRIVATE /MANIFEST:NO)
else()
    target_compile_options(DuncansPhotoCommander PRIVATE -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type -Os -ffunction-sections -fdata-sections)
    target_link_options(DuncansPhotoCommander PRIVATE -municode -mwindows -static -s -Wl,--gc-sections)
endif()
target_link_libraries(DuncansPhotoCommander PRIVATE d2d1 dwrite windowscodecs ole32 oleaut32 shell32 shlwapi uuid dwmapi user32 gdi32 propsys comctl32 gdiplus comdlg32 uxtheme)

# ---- Oggys Docs-Files: Rechnungs-Manager und Rechnungs-Generator (Direct2D/DirectWrite) ----
add_executable(OggysDocsFiles WIN32
    docs/main.cpp
    resources/docs.rc
)
target_compile_definitions(OggysDocsFiles PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00
                           APP_VERSION=L\"${DOCS_VER}\")
if(MSVC)
    target_compile_options(OggysDocsFiles PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET OggysDocsFiles PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(OggysDocsFiles PRIVATE /MANIFEST:NO)
else()
    target_compile_options(OggysDocsFiles PRIVATE -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type -Os -ffunction-sections -fdata-sections)
    target_link_options(OggysDocsFiles PRIVATE -municode -mwindows -static -s -Wl,--gc-sections)
endif()
target_link_libraries(OggysDocsFiles PRIVATE d2d1 dwrite ole32 shell32 shlwapi uuid dwmapi user32 gdi32 comdlg32 windowscodecs)

# ---- Duncan's Vault: lokaler Passwort- und Lizenz-Manager (Direct2D/DirectWrite, Verschluesselung ueber Windows CNG) ----
add_executable(DuncansVault WIN32
    vault/main.cpp
    resources/vault.rc
)
target_compile_definitions(DuncansVault PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00
                           APP_VERSION=L\"${VAULT_VER}\")
if(MSVC)
    target_compile_options(DuncansVault PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET DuncansVault PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(DuncansVault PRIVATE /MANIFEST:NO /SWAPRUN:CD)   # liegt die EXE auf einem Wechseldatentraeger (USB-Stick), wird sie in die Auslagerungsdatei kopiert und laeuft auch nach dem Abziehen sicher weiter (Auto-Lock)
else()
    target_compile_options(DuncansVault PRIVATE -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type -Os -ffunction-sections -fdata-sections)
    target_link_options(DuncansVault PRIVATE -municode -mwindows -static -s -Wl,--gc-sections)
endif()
target_link_libraries(DuncansVault PRIVATE d2d1 dwrite ole32 shell32 shlwapi uuid dwmapi user32 gdi32 bcrypt comdlg32)

# ---- Duncan's Office: Writer (Rich-Edit) und Sheets (Tabelle) in einem Programm (Win32 + GDI) ----
add_executable(DuncansOffice WIN32
    office/main.cpp
    resources/office.rc
)
target_compile_definitions(DuncansOffice PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00
                           APP_VERSION=L\"${OFFICE_VER}\")
if(MSVC)
    target_compile_options(DuncansOffice PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET DuncansOffice PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(DuncansOffice PRIVATE /MANIFEST:NO)
else()
    target_compile_options(DuncansOffice PRIVATE -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type -Os -ffunction-sections -fdata-sections)
    target_link_options(DuncansOffice PRIVATE -municode -mwindows -static -s -Wl,--gc-sections)
endif()
target_link_libraries(DuncansOffice PRIVATE gdiplus user32 gdi32 comdlg32 comctl32 shell32 dwmapi uxtheme winspool)

# ---- Duncan's QuickConvert: lokaler Medien- und Dateikonverter (Win32 + GDI, WIC fuer Bilder, Media Foundation fuer Audio/Video) ----
add_executable(DuncansQuickConvert WIN32
    quickconvert/main.cpp
    quickconvert/Convert.cpp
    quickconvert/Render.cpp
    resources/quickconvert.rc
)
target_compile_definitions(DuncansQuickConvert PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00
                           APP_VERSION=L\"${QUICKCONVERT_VER}\")
if(MSVC)
    target_compile_options(DuncansQuickConvert PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET DuncansQuickConvert PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(DuncansQuickConvert PRIVATE /MANIFEST:NO)
else()
    target_compile_options(DuncansQuickConvert PRIVATE -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type -Os -ffunction-sections -fdata-sections)
    target_link_options(DuncansQuickConvert PRIVATE -municode -mwindows -static -s -Wl,--gc-sections)
endif()
target_link_libraries(DuncansQuickConvert PRIVATE gdiplus windowscodecs mf mfplat mfreadwrite mfuuid ole32 oleaut32 shell32 uuid dwmapi user32 gdi32 propsys shlwapi d2d1 d3d11 dxgi)
if(MSVC)
    target_link_libraries(DuncansQuickConvert PRIVATE windowsapp)    # PDF-Seiten zeichnen (Windows.Data.Pdf, C++/WinRT)
endif()

# ---- Duncan's Boost: Zock-Modus (Win32 + GDI, keine Administratorrechte; Logik in boost/BoostLogic) ----
add_executable(DuncansBoost WIN32
    boost/ClipRec.cpp
    boost/ClipAudio.cpp
    boost/Screenshot.cpp
    boost/GameScan.cpp
    boost/OverlayLogic.cpp
    boost/OverlayWindow.cpp
    boost/main.cpp
    boost/BoostLogic.cpp
    boost/AudioFocus.cpp
    boost/AudioSystem.cpp
    boost/Crosshair.cpp
    boost/CrosshairWindow.cpp
    boost/Profiles.cpp
    boost/LiveStats.cpp
    src/Icons.cpp
    resources/boost.rc
)
target_compile_definitions(DuncansBoost PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00
                           APP_VERSION=L\"${BOOST_VER}\")
if(MSVC)
    target_compile_options(DuncansBoost PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET DuncansBoost PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(DuncansBoost PRIVATE /MANIFEST:NO)
else()
    target_compile_options(DuncansBoost PRIVATE -Wall -Wextra -Os -ffunction-sections -fdata-sections)
    target_link_options(DuncansBoost PRIVATE -municode -mwindows -static -s -Wl,--gc-sections)
endif()
target_link_libraries(DuncansBoost PRIVATE user32 gdi32 shell32 ole32 dwmapi gdiplus advapi32 powrprof psapi pdh d3d11 dxgi mfplat mfreadwrite mfuuid mmdevapi iphlpapi ws2_32)

# ---- Duncan's Control: Boost und Privacy Shield in einem Fenster ----
add_executable(DuncansControl WIN32
    control/main.cpp
    control/Services.cpp
    control/ServicesPage.cpp
    control/Check.cpp
    control/CheckPage.cpp
    boost/ClipRec.cpp
    boost/ClipAudio.cpp
    boost/Screenshot.cpp
    boost/GameScan.cpp
    boost/OverlayLogic.cpp
    boost/OverlayWindow.cpp
    boost/main.cpp
    boost/BoostLogic.cpp
    boost/AudioFocus.cpp
    boost/AudioSystem.cpp
    boost/Crosshair.cpp
    boost/CrosshairWindow.cpp
    boost/Profiles.cpp
    boost/LiveStats.cpp
    src/Icons.cpp
    privacy/main.cpp
    privacy/PrivacyRules.cpp
    privacy/Connections.cpp
    src/SuiteSafety.cpp
    resources/control.rc
)
target_compile_definitions(DuncansControl PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 DUNCANS_CONTROL
                           APP_VERSION=L\"${CONTROL_VER}\")
if(MSVC)
    target_compile_options(DuncansControl PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET DuncansControl PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(DuncansControl PRIVATE /MANIFEST:NO)
else()
    target_compile_options(DuncansControl PRIVATE -Os -ffunction-sections -fdata-sections)
    target_link_options(DuncansControl PRIVATE -municode -mwindows -static -s -Wl,--gc-sections)
endif()
target_link_libraries(DuncansControl PRIVATE wevtapi wbemuuid user32 gdi32 shell32 ole32 dwmapi gdiplus advapi32 oleaut32 taskschd iphlpapi ws2_32 powrprof psapi pdh d3d11 dxgi mfplat mfreadwrite mfuuid mmdevapi)

# ---- Duncan's Equalizer: Klang-Regler fuer den ganzen PC, bedient Equalizer APO (Win32 + GDI, keine Administratorrechte; Logik in equalizer/EqLogic) ----
add_executable(DuncansEqualizer WIN32
    equalizer/main.cpp
    equalizer/EqLogic.cpp
    equalizer/EqCurve.cpp
    equalizer/Soundstage.cpp
    equalizer/AppMixer.cpp
    equalizer/Spectrum.cpp
    equalizer/FilterEditor.cpp
    equalizer/AutoEqSearch.cpp
    equalizer/AutoEqDialog.cpp
    equalizer/RoomMeasure.cpp
    equalizer/RoomDialog.cpp
    equalizer/HearingDialog.cpp
    equalizer/BlindDialog.cpp
    src/Icons.cpp
    resources/equalizer.rc
)
target_compile_definitions(DuncansEqualizer PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00
                           APP_VERSION=L\"${EQUALIZER_VER}\")
if(MSVC)
    target_compile_options(DuncansEqualizer PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET DuncansEqualizer PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(DuncansEqualizer PRIVATE /MANIFEST:NO)
else()
    target_compile_options(DuncansEqualizer PRIVATE -Wall -Wextra -Os -ffunction-sections -fdata-sections)
    target_link_options(DuncansEqualizer PRIVATE -municode -mwindows -static -s -Wl,--gc-sections)
endif()
target_link_libraries(DuncansEqualizer PRIVATE user32 gdi32 shell32 ole32 dwmapi gdiplus advapi32 comdlg32 comctl32 uxtheme winmm winhttp)
add_dependencies(DuncansEqualizer DuncansComp)
set_source_files_properties(resources/equalizer.rc PROPERTIES OBJECT_DEPENDS ${OUT_DIR}/DuncansComp.dll)

# C++/WinRT (Texterkennung, PDF-Seiten rendern) braucht C++20: in C++17 zieht es <experimental/coroutine> herein,
# das neue MSVC-Versionen mit Fehler STL1011 ablehnen.
set_target_properties(DuncansPdfReader OggysDocsFiles DuncansQuickConvert PROPERTIES CXX_STANDARD 20)

# Kompressor fuer den Nachtmodus: VST2-Plugin fuer Equalizer APO (eigene Umsetzung, ohne fremdes SDK)
add_library(DuncansComp SHARED equalizer/plugin/DuncansComp.cpp)
set_target_properties(DuncansComp PROPERTIES PREFIX "")
target_compile_definitions(DuncansComp PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
if(MSVC)
    target_compile_options(DuncansComp PRIVATE /utf-8 /W4 /permissive-)
    set_property(TARGET DuncansComp PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
