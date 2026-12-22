cmake_minimum_required(VERSION 3.16)
project(audio-tagger VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(AT_BUILD_GUI "Build the GTK 3 GUI (audio-tagger)" ON)
option(AT_BUILD_TESTS "Build unit tests" ON)
option(AT_WITH_CURL "Online tag sources (MusicBrainz, Discogs) via libcurl" ON)

include(GNUInstallDirs)
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(TAGLIB REQUIRED IMPORTED_TARGET taglib>=2.0)
pkg_check_modules(GLIB REQUIRED IMPORTED_TARGET glib-2.0 gio-2.0)
pkg_check_modules(PIXBUF REQUIRED IMPORTED_TARGET gdk-pixbuf-2.0)
find_package(nlohmann_json 3 QUIET)
if(NOT nlohmann_json_FOUND)
  find_path(NLOHMANN_JSON_INCLUDE nlohmann/json.hpp REQUIRED)
endif()

set(AT_WARN -Wall -Wextra)
set(AT_DATADIR "${CMAKE_INSTALL_FULL_DATADIR}/audio-tagger")

# Tagging engine shared by the CLI and the GUI (no GTK).
add_library(atcore STATIC
  src/core/textutil.cpp
  src/core/track.cpp
  src/core/script.cpp
  src/core/convert.cpp
  src/core/filter.cpp
  src/core/actions.cpp
  src/core/exporter.cpp
  src/core/playlist.cpp
  src/core/settings.cpp
  src/core/cover.cpp
  src/core/fetch.cpp
  src/core/tagsources.cpp
  src/core/demo.cpp
  src/core/replaygain.cpp
)
target_include_directories(atcore PUBLIC src/core)
target_link_libraries(atcore PUBLIC PkgConfig::TAGLIB PkgConfig::GLIB PkgConfig::PIXBUF Threads::Threads)
if(nlohmann_json_FOUND)
  target_link_libraries(atcore PRIVATE nlohmann_json::nlohmann_json)
else()
  target_include_directories(atcore SYSTEM PRIVATE ${NLOHMANN_JSON_INCLUDE})
endif()
target_compile_definitions(atcore PRIVATE AT_VERSION="${PROJECT_VERSION}" AT_DATADIR="${AT_DATADIR}"
                                          AT_SOURCE_DATADIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
if(AT_WITH_CURL)
  pkg_check_modules(CURL QUIET IMPORTED_TARGET libcurl)
  if(CURL_FOUND)
    target_link_libraries(atcore PRIVATE PkgConfig::CURL)
    target_compile_definitions(atcore PRIVATE AT_HAVE_CURL)
    message(STATUS "libcurl found: online tag sources enabled")
  else()
    message(STATUS "libcurl not found: online tag sources disabled")
  endif()
endif()
target_compile_options(atcore PRIVATE ${AT_WARN})

add_executable(atagctl src/cli/main.cpp)
target_link_libraries(atagctl PRIVATE atcore)
target_compile_definitions(atagctl PRIVATE AT_VERSION="${PROJECT_VERSION}")
target_compile_options(atagctl PRIVATE ${AT_WARN})
install(TARGETS atagctl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(AT_BUILD_GUI)
  pkg_check_modules(GTK3 QUIET IMPORTED_TARGET gtk+-3.0)
  if(GTK3_FOUND)
    add_executable(audio-tagger
      src/gui/main.cpp
      src/gui/widgets.cpp
      src/gui/filelist.cpp
      src/gui/tagpanel.cpp
      src/gui/operations.cpp
      src/gui/convert_dialogs.cpp
      src/gui/actions_dialog.cpp
      src/gui/exttags_dialog.cpp
      src/gui/export_dialog.cpp
      src/gui/options_dialog.cpp
      src/gui/tagsources_dialog.cpp
      src/gui/misc_dialogs.cpp
      src/gui/selftest.cpp
    )
    target_link_libraries(audio-tagger PRIVATE atcore PkgConfig::GTK3)
    target_compile_definitions(audio-tagger PRIVATE AT_VERSION="${PROJECT_VERSION}")
    target_compile_options(audio-tagger PRIVATE ${AT_WARN})
    install(TARGETS audio-tagger RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    message(STATUS "GTK 3 found: building audio-tagger")
  else()
    message(STATUS "GTK 3 not found: skipping the GUI")
  endif()
endif()

if(AT_BUILD_TESTS)
  enable_testing()
  add_executable(attests tests/test_main.cpp)
  target_link_libraries(attests PRIVATE atcore)
  target_compile_definitions(attests PRIVATE AT_TEST_TMP="${CMAKE_CURRENT_BINARY_DIR}/testdata")
  add_test(NAME attests COMMAND attests)
  if(TARGET audio-tagger)
    # Clicks through the GUI offscreen on generated demo files (skipped without a display).
    add_test(NAME audio-tagger-selftest COMMAND audio-tagger --self-test ${CMAKE_CURRENT_BINARY_DIR}/selftest)
    set_tests_properties(audio-tagger-selftest PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
  endif()
endif()

install(DIRECTORY data/export data/actions DESTINATION ${CMAKE_INSTALL_DATADIR}/audio-tagger)
install(FILES packaging/audio-tagger.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(DIRECTORY packaging/icons/ DESTINATION ${CMAKE_INSTALL_DATADIR}/icons)
install(FILES packaging/io.github.theelevatedone.audio-tagger.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES completions/atagctl.bash DESTINATION ${CMAKE_INSTALL_DATADIR}/bash-completion/completions RENAME atagctl)
install(FILES completions/audio-tagger.bash DESTINATION ${CMAKE_INSTALL_DATADIR}/bash-completion/completions RENAME audio-tagger)
install(FILES completions/_atagctl completions/_audio-tagger DESTINATION ${CMAKE_INSTALL_DATADIR}/zsh/site-functions)
install(FILES completions/atagctl.fish completions/audio-tagger.fish DESTINATION ${CMAKE_INSTALL_DATADIR}/fish/vendor_completions.d)
