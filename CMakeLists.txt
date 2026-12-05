cmake_minimum_required(VERSION 3.21)
project(Keepsake VERSION 1.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# the window without a title bar keeps Windows' frame through one of Qt's private interfaces, as Freepad's does
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui GuiPrivate Widgets Test)

set(GEN "${CMAKE_BINARY_DIR}/generated")
# Updates: only when the build is told where to look (build.ps1 -UpdateUrl). What's found there is believed only if it's
# signed with the release key, whose public half tools/update-key.ps1 writes to installer/update-key.txt.
set(EGCLIP_UPDATE_URL "" CACHE STRING "https address of the update description (update.json); empty: no updates")
# (another key's public half, for trying updates out with a key that isn't the release key)
set(EGCLIP_UPDATE_KEY_FILE "${CMAKE_SOURCE_DIR}/installer/update-key.txt" CACHE FILEPATH "the release key's public half")
set(EGCLIP_UPDATE_KEY "")
if(EGCLIP_UPDATE_URL)
  if(NOT EGCLIP_UPDATE_URL MATCHES "^https://")
    message(FATAL_ERROR "EGCLIP_UPDATE_URL must be an https address")
  endif()
  if(NOT EXISTS "${EGCLIP_UPDATE_KEY_FILE}")
    message(FATAL_ERROR "No release key: run tools/update-key.ps1 -New first")
  endif()
  file(STRINGS "${EGCLIP_UPDATE_KEY_FILE}" EGCLIP_UPDATE_KEY LIMIT_COUNT 1)
  string(STRIP "${EGCLIP_UPDATE_KEY}" EGCLIP_UPDATE_KEY)
  if(NOT EGCLIP_UPDATE_KEY MATCHES "^[A-Za-z0-9+/]+=*$")
    message(FATAL_ERROR "${EGCLIP_UPDATE_KEY_FILE} doesn't hold a key's public half")
  endif()
  message(STATUS "Updates from ${EGCLIP_UPDATE_URL}")
endif()
# where problems are reported (build.ps1 -ReportUrl): a page that takes ?title=&body=, such as a GitHub repository's
# issues/new. Empty: Keepsake keeps its crash reports, and says where they are, but has nowhere to send them
set(EGCLIP_REPORT_URL "" CACHE STRING "https address where problems are reported; empty: none")
if(EGCLIP_REPORT_URL AND NOT EGCLIP_REPORT_URL MATCHES "^https://")
  message(FATAL_ERROR "EGCLIP_REPORT_URL must be an https address")
endif()
configure_file(src/version.h.in "${GEN}/version.h" @ONLY)
configure_file(src/app.rc.in "${GEN}/app.rc" @ONLY)

# Keepsake's icons are drawn by tools/draw_icon.py and kept in assets/. windres breaks on paths with spaces in them, so
# they go next to app.rc
configure_file(assets/keepsake.ico "${GEN}/keepsake.ico" COPYONLY)
configure_file(assets/keepsake-file.ico "${GEN}/keepsake-file.ico" COPYONLY)

# the installer's pictures are made from the icon by a little program of ours; installer/Keepsake.iss takes them from
# there
add_executable(makepictures tools/makepictures.cpp)
target_link_libraries(makepictures PRIVATE Qt6::Gui)
set(WIZARD_IMAGES "")
foreach(w 202 269 336 403 430 534)
  list(APPEND WIZARD_IMAGES "${GEN}/wizard-dark-${w}.png" "${GEN}/wizard-light-${w}.png")
endforeach()
foreach(s 58 77 97 124 159)
  list(APPEND WIZARD_IMAGES "${GEN}/wizard-small-${s}.png")
endforeach()
add_custom_command(OUTPUT ${WIZARD_IMAGES}
  COMMAND makepictures "${CMAKE_SOURCE_DIR}/assets/keepsake.png" "${GEN}"
  DEPENDS makepictures "${CMAKE_SOURCE_DIR}/assets/keepsake.png" VERBATIM)
add_custom_target(installerimages ALL DEPENDS ${WIZARD_IMAGES})

# windres breaks on paths with spaces in them, so it gets relative ones
find_program(WINDRES NAMES windres REQUIRED)
add_custom_command(OUTPUT "${GEN}/app_res.o"
  COMMAND "${WINDRES}" -O coff app.rc app_res.o
  DEPENDS "${GEN}/app.rc" "${GEN}/keepsake.ico" "${GEN}/keepsake-file.ico"
  WORKING_DIRECTORY "${GEN}" VERBATIM)

# EG Tessel, the EG apps' own typeface (Regular, Italic, SemiBold, Bold; static and hinted), built into the program.
# Its files aren't part of this project: they're read from EGCLIP_FONTS, by default the EG font family folder next to
# it. Without them Keepsake uses Segoe UI.
set(EGCLIP_FONTS "${CMAKE_SOURCE_DIR}/../EG font family/fonts/EG-Tessel/TTF" CACHE PATH "Folder with EGTessel-*.ttf")
set(FONTS_QRC "")
set(fontFiles "")
foreach(style Regular Italic SemiBold Bold)
  get_filename_component(file "${EGCLIP_FONTS}/EGTessel-${style}.ttf" ABSOLUTE)
  if(EXISTS "${file}")
    string(APPEND fontFiles "    <file alias=\"EGTessel-${style}.ttf\">${file}</file>\n")
  else()
    set(fontFiles "")
    break()
  endif()
endforeach()
if(fontFiles)
  file(CONFIGURE OUTPUT "${GEN}/fonts.qrc" CONTENT "<RCC>\n  <qresource prefix=\"/fonts\">\n${fontFiles}  </qresource>\n</RCC>\n")
  set(FONTS_QRC "${GEN}/fonts.qrc")
  message(STATUS "EG Tessel built in, from ${EGCLIP_FONTS}")
else()
  message(WARNING "EG Tessel isn't in ${EGCLIP_FONTS}: Keepsake will use Segoe UI")
endif()

set(CORE
  src/i18n.cpp src/i18n.h
  src/crashreport.cpp src/crashreport.h
  src/backup.cpp src/backup.h
  src/access.cpp src/access.h
  src/crypto.cpp src/crypto.h src/chacha.cpp src/argon2.cpp
  src/vault.cpp src/vault.h
  src/entry.cpp src/entry.h
  src/search.cpp src/search.h
  src/picturereader.cpp src/picturereader.h
  src/pinkeys.cpp src/pinkeys.h
  src/whatsnew.cpp src/whatsnew.h
  src/sensitive.cpp src/sensitive.h
  src/settings.cpp src/settings.h
  src/keymap.cpp src/keymap.h
  src/textops.cpp src/textops.h
  src/rules.cpp src/rules.h
  src/qrcode.cpp src/qrcode.h
  src/history.cpp src/history.h
  src/transfer.cpp src/transfer.h
  src/winsys.cpp src/winsys.h
  src/winrt.cpp src/winrt.h
  src/snippets.cpp src/snippets.h
  src/update.cpp src/update.h
  src/watcher.cpp src/watcher.h
  src/theme.cpp src/theme.h
  src/motion.cpp src/motion.h src/motionfx.cpp src/motionfx.h
  src/widgets.cpp src/widgets.h)
set(UI
  src/historymodel.cpp src/historymodel.h
  src/rowdelegate.cpp src/rowdelegate.h
  src/detailpanel.cpp src/detailpanel.h
  src/dialogs.cpp src/dialogs.h
  src/settingsdialog.cpp src/settingsdialog.h src/settingsfind.cpp src/settingssearch.cpp src/settingssearch.h
  src/screentext.cpp src/screentext.h
  src/quicklist.cpp src/quicklist.h
  src/welcome.cpp src/welcome.h
  src/mainwindow.cpp src/mainwindow.h src/features.cpp src/itemtools.cpp src/backups.cpp)

add_library(egclipcore STATIC ${CORE} ${UI})
target_include_directories(egclipcore PUBLIC src "${GEN}")
target_link_libraries(egclipcore PUBLIC Qt6::Core Qt6::Gui Qt6::GuiPrivate Qt6::Widgets
  dwmapi user32 gdi32 ole32 shell32 advapi32 bcrypt crypt32 version wtsapi32
  runtimeobject winhttp wintrust oleacc oleaut32)
# -g1: line tables, so a crash report's offsets can be turned into lines (tools/crash-lines.ps1); the program that's
# shipped is stripped of them
target_compile_options(egclipcore PUBLIC -Wall -Wextra -Wno-dangling-reference -fstack-protector-strong -g1)
target_link_options(egclipcore PUBLIC -fstack-protector-strong)

# the translations (translations/<id>.tsv, i18n.h), built in
file(GLOB TSV_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/translations/*.tsv")
set(tsvList "")
foreach(f ${TSV_FILES})
  get_filename_component(n "${f}" NAME)
  string(APPEND tsvList "    <file alias=\"${n}\">${f}</file>\n")
endforeach()
file(CONFIGURE OUTPUT "${GEN}/translations.qrc" CONTENT "<RCC>\n  <qresource prefix=\"/translations\">\n${tsvList}  </qresource>\n</RCC>\n")
set(TRANSLATIONS_QRC "${GEN}/translations.qrc")

add_executable(Keepsake WIN32 src/main.cpp src/ui/ui.qrc ${FONTS_QRC} ${TRANSLATIONS_QRC} "${GEN}/app_res.o")
target_link_libraries(Keepsake PRIVATE egclipcore)
# hardening: the program at a random place in memory, anywhere in 64 bits, and nothing in its data ever run as code
target_link_options(Keepsake PRIVATE -Wl,--dynamicbase -Wl,--nxcompat -Wl,--high-entropy-va)

# keepsake.exe, what a terminal runs (src/cli.cpp): its own folder, as Windows doesn't tell keepsake.exe from
# Keepsake.exe; no Qt, and linked statically, as the installer puts that folder on the PATH with nothing else in it
add_executable(keepsake-cli src/cli.cpp)
set_target_properties(keepsake-cli PROPERTIES OUTPUT_NAME keepsake RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_compile_options(keepsake-cli PRIVATE -Wall -Wextra -fstack-protector-strong)
target_link_options(keepsake-cli PRIVATE -static -fstack-protector-strong -Wl,--dynamicbase -Wl,--nxcompat -Wl,--high-entropy-va)

enable_testing()
add_executable(egcliptests tests/tests.cpp src/ui/ui.qrc ${FONTS_QRC} ${TRANSLATIONS_QRC})
target_link_libraries(egcliptests PRIVATE egclipcore Qt6::Test psapi)
add_test(NAME egcliptests COMMAND egcliptests)
