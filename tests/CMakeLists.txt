find_package(Qt6 REQUIRED COMPONENTS Test)

qt_add_executable(tst_core tst_core.cpp)
target_link_libraries(tst_core PRIVATE kaiku_core Qt6::Test)

add_test(NAME core COMMAND tst_core)
set_tests_properties(core PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
    TIMEOUT 120)

# UI tests: the real Main.qml driven by synthetic mouse / wheel events.
qt_add_executable(tst_ui tst_ui.h tst_ui.cpp tst_ui_player.cpp tst_ui_lyrics.cpp tst_ui_tags.cpp tst_ui_pages.cpp tst_ui_devices.cpp
    tst_ui_phone.cpp)
target_compile_definitions(tst_ui PRIVATE FAKE_FPCALC="${CMAKE_CURRENT_SOURCE_DIR}/fake-fpcalc.sh")
target_link_libraries(tst_ui PRIVATE kaiku_core Qt6::Test Qt6::QuickControls2)
target_compile_definitions(tst_ui PRIVATE QML_SOURCE_DIR="${CMAKE_SOURCE_DIR}/qml" FAKE_YTDLP="${CMAKE_CURRENT_SOURCE_DIR}/fake-yt-dlp.sh")

# every test function in a process of its own (see run-ui-each.sh)
add_test(NAME ui COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/run-ui-each.sh $<TARGET_FILE:tst_ui>)
set_tests_properties(ui PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
    TIMEOUT 1800)

# The visualizer's GPU drawing against its QPainter drawing, in a real scene graph (Mesa's software
# OpenGL under a virtual X server). Only when xvfb-run exists.
find_program(XVFB_RUN xvfb-run)
if(XVFB_RUN)
    add_test(NAME ui-gl COMMAND ${XVFB_RUN} -a -s "-screen 0 1920x1080x24"
             $<TARGET_FILE:tst_ui> zz_visualizerGeometryLooksLikeThePainterDrawing)
    set_tests_properties(ui-gl PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=xcb;KAIKU_TEST_GL=1"
        # a QT_QUICK_BACKEND=software from the calling shell would turn the GPU scene graph this test is about off
        ENVIRONMENT_MODIFICATION "QT_QUICK_BACKEND=unset:"
        TIMEOUT 200)
endif()

# Lyrics: parser, local sources, controller against a fake LRCLIB server.
qt_add_executable(tst_lyrics tst_lyrics.cpp)
target_link_libraries(tst_lyrics PRIVATE kaiku_core Qt6::Test)
add_test(NAME lyrics COMMAND tst_lyrics)
set_tests_properties(lyrics PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
    TIMEOUT 120)

# The native FFT analysis behind the visualizer.
qt_add_executable(tst_spectrum tst_spectrum.cpp)
target_link_libraries(tst_spectrum PRIVATE kaiku_core Qt6::Test)
add_test(NAME spectrum COMMAND tst_spectrum)
set_tests_properties(spectrum PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    TIMEOUT 120)

# The yt-dlp downloader, against a fake yt-dlp script.
qt_add_executable(tst_downloads tst_downloads.cpp)
target_link_libraries(tst_downloads PRIVATE kaiku_core Qt6::Test)
target_compile_definitions(tst_downloads PRIVATE FAKE_YTDLP="${CMAKE_CURRENT_SOURCE_DIR}/fake-yt-dlp.sh")
add_test(NAME downloads COMMAND tst_downloads)
set_tests_properties(downloads PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    TIMEOUT 120)

# MusicBrainz lookups, against a fake server.
qt_add_executable(tst_musicbrainz tst_musicbrainz.cpp)
target_link_libraries(tst_musicbrainz PRIVATE kaiku_core Qt6::Test)
target_compile_definitions(tst_musicbrainz PRIVATE FAKE_FPCALC="${CMAKE_CURRENT_SOURCE_DIR}/fake-fpcalc.sh")
add_test(NAME musicbrainz COMMAND tst_musicbrainz)
set_tests_properties(musicbrainz PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    TIMEOUT 120)

# Sync between two devices: the merge, the sealed connection, two libraries over the loopback network.
qt_add_executable(tst_sync tst_sync.cpp)
target_link_libraries(tst_sync PRIVATE kaiku_core Qt6::Test)
add_test(NAME sync COMMAND tst_sync)
set_tests_properties(sync PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    TIMEOUT 180)

# Matching the whole library on MusicBrainz, against the same fake server.
qt_add_executable(tst_match tst_match.cpp)
target_link_libraries(tst_match PRIVATE kaiku_core Qt6::Test)
add_test(NAME match COMMAND tst_match)
set_tests_properties(match PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    TIMEOUT 120)

# Pictures of artists, against the same fake server.
qt_add_executable(tst_convert tst_convert.cpp)
target_link_libraries(tst_convert PRIVATE kaiku_core Qt6::Test)
add_test(NAME convert COMMAND tst_convert)
set_tests_properties(convert PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    TIMEOUT 180)

qt_add_executable(tst_artists tst_artists.cpp)
target_link_libraries(tst_artists PRIVATE kaiku_core Qt6::Test)
add_test(NAME artists COMMAND tst_artists)
set_tests_properties(artists PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    TIMEOUT 120)

# The interface against the C++ types it uses (see check-qml.py).
find_program(KAIKU_QMLLINT NAMES qmllint6 qmllint HINTS "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}" "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_LIBEXECS}" NO_DEFAULT_PATH)
if(NOT KAIKU_QMLLINT)
    find_program(KAIKU_QMLLINT NAMES qmllint6 qmllint)
endif()
find_package(Python3 QUIET COMPONENTS Interpreter)
if(KAIKU_QMLLINT AND Python3_Interpreter_FOUND)
    add_test(NAME qml COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/check-qml.py
             ${KAIKU_QMLLINT} ${KAIKU_QML_IMPORTS} ${CMAKE_BINARY_DIR}/Kaiku)
    set_tests_properties(qml PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180)
endif()
