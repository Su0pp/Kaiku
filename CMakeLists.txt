cmake_minimum_required(VERSION 3.21)
project(Kaiku VERSION 0.1.0 LANGUAGES CXX)

# What the update notice compares with the releases on GitHub (src/UpdateChecker.h). The GitHub workflow writes
# build-info.cmake: KAIKU_VERSION from a version tag, or KAIKU_CHANNEL "nightly" with KAIKU_COMMIT.
set(KAIKU_VERSION "${PROJECT_VERSION}")
set(KAIKU_CHANNEL "")
set(KAIKU_COMMIT "")
include("${CMAKE_CURRENT_SOURCE_DIR}/build-info.cmake" OPTIONAL)

# Without a build type CMake compiles with no optimisation at all, which makes the spectrum
# analysis, the library scan and the drawing several times slower. Release unless told otherwise.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(KAIKU_STUB_MPV "Build without libmpv: the app runs but cannot play (the first Android builds)" OFF)
option(KAIKU_BUNDLED_TAGLIB "Build TagLib from source instead of using the system one (always so on Android)" OFF)
set(KAIKU_MPV_LIBRARY "" CACHE FILEPATH "libmpv for this platform (Android: the one for the same processor); empty = the system one, or the stub on Android")
set(KAIKU_MPV_LIBS_DIR "" CACHE PATH "Android: the folder that holds libmpv.so and the ffmpeg libraries beside it (jni/<processor> in libmpv's .aar)")
set(KAIKU_ANDROID_LIBS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android/libs" CACHE PATH "Android: .aar / .jar files that go into the APK (the youtubedl-android library for yt-dlp; see tools/android-fetch-ytdlp.sh)")
set(KAIKU_MPV_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/mpv" CACHE PATH "Folder that holds mpv/client.h, for builds without a system libmpv")

set(_kaiku_qt_components Core Gui Qml Quick QuickControls2 Sql Network Concurrent)
if(NOT ANDROID)
    list(APPEND _kaiku_qt_components DBus Widgets)
endif()
find_package(Qt6 6.4 REQUIRED COMPONENTS ${_kaiku_qt_components})
qt_standard_project_setup()

# TagLib ---------------------------------------------------------------------
if(ANDROID OR KAIKU_BUNDLED_TAGLIB)
    include(FetchContent)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_BINDINGS OFF CACHE BOOL "" FORCE)
    set(WITH_ZLIB OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(taglib GIT_REPOSITORY https://github.com/taglib/taglib.git GIT_TAG v2.0.2)
    FetchContent_MakeAvailable(taglib)
    add_library(kaiku_taglib INTERFACE)
    target_link_libraries(kaiku_taglib INTERFACE tag)
    # The code includes <taglib/fileref.h> the way an installed TagLib has it: every header in one
    # folder. TagLib's source tree keeps them in sub-folders, so lay them out like that once here.
    set(_taglib_flat "${CMAKE_CURRENT_BINARY_DIR}/taglib-include")
    file(GLOB_RECURSE _taglib_headers "${taglib_SOURCE_DIR}/taglib/*.h" "${taglib_SOURCE_DIR}/taglib/*.tcc")
    foreach(_h IN LISTS _taglib_headers)
        file(COPY "${_h}" DESTINATION "${_taglib_flat}/taglib")
    endforeach()
    file(GLOB _taglib_generated "${taglib_BINARY_DIR}/taglib/*.h")
    foreach(_h IN LISTS _taglib_generated)
        file(COPY "${_h}" DESTINATION "${_taglib_flat}/taglib")
    endforeach()
    target_include_directories(kaiku_taglib BEFORE INTERFACE "${_taglib_flat}")
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(TAGLIB REQUIRED IMPORTED_TARGET taglib)
    add_library(kaiku_taglib INTERFACE)
    target_link_libraries(kaiku_taglib INTERFACE PkgConfig::TAGLIB)
    # pkg-config names the folder with TagLib's headers; the code says <taglib/...>, which is found from the one above.
    # That is /usr/include on most systems, but not where every package has a folder of its own (Nix).
    foreach(_dir IN LISTS TAGLIB_INCLUDE_DIRS)
        if(_dir MATCHES "/taglib/?$")
            get_filename_component(_dir "${_dir}" DIRECTORY)
            if(NOT _dir STREQUAL "/usr/include")
                target_include_directories(kaiku_taglib SYSTEM INTERFACE "${_dir}")
            endif()
        endif()
    endforeach()
endif()

# libmpv ---------------------------------------------------------------------
add_library(kaiku_mpv INTERFACE)
if(ANDROID AND KAIKU_MPV_LIBS_DIR AND NOT KAIKU_MPV_LIBRARY)
    set(KAIKU_MPV_LIBRARY "${KAIKU_MPV_LIBS_DIR}/libmpv.so")
endif()
set(KAIKU_ANDROID_EXTRA_LIBS "")
if(KAIKU_MPV_LIBRARY)
    if(NOT EXISTS "${KAIKU_MPV_LIBRARY}")
        message(FATAL_ERROR "Kaiku: KAIKU_MPV_LIBRARY / KAIKU_MPV_LIBS_DIR does not point at a libmpv.so: ${KAIKU_MPV_LIBRARY}")
    endif()
    target_include_directories(kaiku_mpv INTERFACE ${KAIKU_MPV_INCLUDE_DIR})
    target_link_libraries(kaiku_mpv INTERFACE ${KAIKU_MPV_LIBRARY})
    if(ANDROID)
        # libmpv.so needs the ffmpeg libraries next to it, at link time and inside the APK.
        # (Not libplayer.so, a wrapper for Java apps, and not libc++_shared.so, which Qt brings.)
        get_filename_component(_mpv_dir "${KAIKU_MPV_LIBRARY}" DIRECTORY)
        target_link_options(kaiku_mpv INTERFACE "-Wl,-rpath-link,${_mpv_dir}")
        file(GLOB _mpv_so "${_mpv_dir}/*.so")
        foreach(_so IN LISTS _mpv_so)
            get_filename_component(_name "${_so}" NAME)
            if(NOT _name STREQUAL "libplayer.so" AND NOT _name STREQUAL "libc++_shared.so")
                list(APPEND KAIKU_ANDROID_EXTRA_LIBS "${_so}")
            endif()
        endforeach()
        message(STATUS "Kaiku: libmpv for Android from ${_mpv_dir}")
    endif()
elseif(KAIKU_STUB_MPV OR ANDROID)
    message(STATUS "Kaiku: no libmpv given, building with the stub (the app will not play anything)")
    add_library(kaiku_mpv_stub STATIC third_party/mpv/mpv_stub.cpp)
    target_include_directories(kaiku_mpv_stub PUBLIC ${KAIKU_MPV_INCLUDE_DIR})
    target_link_libraries(kaiku_mpv INTERFACE kaiku_mpv_stub)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
    target_link_libraries(kaiku_mpv INTERFACE PkgConfig::MPV)
endif()

# ---------------------------------------------------------------------------
# kaiku_core: everything that is not UI glue. The app and the tests link it.
# ---------------------------------------------------------------------------
add_library(kaiku_core STATIC
    src/Track.cpp
    src/TagReader.cpp
    src/TagWriter.cpp
    src/CoverCache.cpp
    src/CoverProvider.cpp
    src/Database.cpp
    src/Scanner.cpp
    src/TrackModel.cpp
    src/LibraryModels.cpp
    src/Library.cpp
    src/LibraryStats.cpp
    src/LibraryHome.cpp
    src/Downloader.cpp src/DownloadRunner.h
    src/AppSettings.cpp
    src/SmartPlaylist.cpp
    src/LibrarySmart.cpp
    src/LibraryHealth.cpp
    src/LibraryLyricsCheck.cpp
    src/LyricsFetcher.cpp
    src/CoverFetcher.cpp
    src/Equalizer.cpp
    src/LibraryBulkTags.cpp
    src/LibraryPortable.cpp
    src/LibraryFolders.cpp
    src/PlayTracker.cpp
    src/Autoplay.cpp
    src/QmlTypes.h src/QmlTypes.cpp
    src/Player.cpp
    src/Lyrics.cpp
    src/Romanizer.cpp
    src/WordSync.cpp
    src/SyncMerge.cpp
    src/SyncKeys.cpp
    src/SyncService.cpp
    src/SyncTransfer.cpp
    src/DeviceRemote.cpp
    src/FilePortal.cpp
    src/AudioConvert.cpp
    src/Converter.cpp
    src/SyncCompare.cpp
    src/LibraryCompare.cpp
    src/LibrarySync.cpp
    src/AppFont.cpp
    src/HostPath.cpp
    src/UpdateChecker.cpp
    src/LyricsIndex.cpp
    src/PublishChallenge.cpp
    src/Yaml.cpp
    src/SpectrumAnalyzer.cpp
    src/VisualizerItem.cpp
    src/CoverTheme.cpp
    src/CursorHider.cpp
    src/LyricsController.cpp
    src/MusicBrainz.cpp
    src/BulkMatcher.cpp
    src/ArtistPictures.cpp
    src/ReplayGain.cpp
    src/Shortcuts.cpp
    src/LibraryRename.cpp
    src/LibraryDuplicates.cpp
    src/LibrarySearch.cpp
    src/MpvPlatform.cpp
    src/MediaControls.cpp
    src/Platform.cpp
    src/FileOpener.cpp
    src/ExternalOpen.cpp
    src/WidgetLyrics.cpp
    src/AutoRescan.cpp
)
if(NOT ANDROID)
    target_sources(kaiku_core PRIVATE src/Mpris.cpp src/TrackNotifier.cpp src/SingleInstance.cpp src/RemoteControl.cpp src/DiscordPresence.cpp) # the desktop media-keys / playerctl interface (D-Bus) and more
    # Kaiku's own Discord application (its name is what "Listening to ..." shows). Public, not a secret; a fork can
    # give its own here, and users can still pick another in Settings.
    set(KAIKU_DISCORD_APP_ID "1577482056504574116" CACHE STRING "Discord Application ID used for Rich Presence by default")
    set_property(SOURCE src/DiscordPresence.cpp APPEND PROPERTY COMPILE_DEFINITIONS "KAIKU_DISCORD_APP_ID=\"${KAIKU_DISCORD_APP_ID}\"")
endif()
target_include_directories(kaiku_core PUBLIC src)
# What QML sees of it (src/QmlTypes.h). Its description goes where qmllint and the QML compiler look for "Kaiku.Native".
set(KAIKU_QML_IMPORTS "${CMAKE_CURRENT_BINARY_DIR}/qmlimports")
qt_add_qml_module(kaiku_core
    URI Kaiku.Native
    VERSION 1.0
    NO_PLUGIN
    DEPENDENCIES QtQuick QtQml.Models
    OUTPUT_DIRECTORY "${KAIKU_QML_IMPORTS}/Kaiku/Native"
)
target_link_libraries(kaiku_core PUBLIC
    Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Sql Qt6::Network Qt6::Concurrent
    kaiku_taglib kaiku_mpv)
if(NOT ANDROID)
    target_link_libraries(kaiku_core PUBLIC Qt6::DBus)
    target_compile_definitions(kaiku_core PUBLIC KAIKU_FILE_PORTAL)
endif()
target_compile_options(kaiku_core PRIVATE -Wall -Wextra)
# the interface's font, for where it is not installed (made by tools/make-fonts.py)
qt_add_resources(kaiku_core "fonts"
    PREFIX "/fonts"
    BASE data/fonts
    FILES data/fonts/GoogleSans-Regular.ttf data/fonts/GoogleSans-Medium.ttf data/fonts/GoogleSans-Bold.ttf
)
# tables for writing lyrics in Latin letters (made by tools/make-romanize-data.py)
qt_add_resources(kaiku_core "romanize"
    PREFIX "/romanize"
    BASE data/romanize
    FILES data/romanize/ja-words.qz data/romanize/ja-matrix.qz data/romanize/ja-joins.qz data/romanize/ja-chars.qz data/romanize/ja-itaiji.qz data/romanize/zh-pinyin.qz)

# ---------------------------------------------------------------------------
# The application (QML module "Kaiku")
# ---------------------------------------------------------------------------
qt_add_executable(kaiku src/main.cpp)
if(NOT ANDROID)
    target_sources(kaiku PRIVATE src/Tray.cpp) # system tray icon
else()
    target_sources(kaiku PRIVATE src/AndroidMedia.cpp src/YtDlpAndroid.cpp) # media notification / headphone buttons (JNI)
    target_link_libraries(kaiku PRIVATE log)
endif()

set(KAIKU_QML
    GlobalSearch.qml RenamePopup.qml Toast.qml AppShortcut.qml ShortcutsPage.qml DuplicatesPopup.qml LyricsEditor.qml RomanEditor.qml WaveSlider.qml OutputPopup.qml BulkTagsPopup.qml EqualizerPopup.qml VisualizerChoices.qml MiniPlayer.qml SpeedPopup.qml
    StoragePrompt.qml
    SyncSettings.qml SendPopup.qml ConvertPopup.qml ConvertChoices.qml ComparePage.qml DevicePage.qml DeviceControls.qml FilePicker.qml BottomNav.qml Main.qml HeaderBar.qml PageStack.qml AppWindows.qml AppShortcuts.qml DataFiles.qml FileDropArea.qml Notices.qml Theme.qml Icon.qml IconButton.qml PlayButton.qml PillButton.qml
    Sidebar.qml TrackRow.qml PlayerBar.qml EmptyState.qml
    WheelScroll.qml CoverImage.qml MenuEntry.qml AppDialog.qml SheetPopup.qml YearPage.qml AlphaScroller.qml AppLogo.qml AppToolTip.qml SelectionBar.qml TrackMenu.qml PlaylistPicker.qml TagEditor.qml
    TrackList.qml AlbumCard.qml CardGrid.qml
    SongsPage.qml AlbumsPage.qml ArtistsPage.qml PlaylistsPage.qml QueuePanel.qml DetailPage.qml LyricsPanel.qml FavoritesPage.qml ArtistLinks.qml MarqueeShift.qml PillSlider.qml LyricsList.qml FullPlayer.qml QueueTabs.qml FolderRow.qml FolderTree.qml SortMenu.qml FullQueue.qml StatsRow.qml TopCard.qml TopListPage.qml StatsPage.qml HomeRow.qml HomePage.qml ToggleSwitch.qml DownloadOptions.qml DownloadRow.qml DownloadsPage.qml SettingsSection.qml SettingsRow.qml SettingsPage.qml Picker.qml SmartEditor.qml DragLayer.qml ArtistPicturePopup.qml ShareCard.qml SharePopup.qml MatchPopup.qml MatchPage.qml HealthPage.qml
)

# Every file in qml/ must be in the list above: a type that is missing from it works in the UI tests
# (they read the source folder) but makes the installed app fail with "... is not a type".
file(GLOB _kaiku_qml_files RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/qml" "${CMAKE_CURRENT_SOURCE_DIR}/qml/*.qml")
foreach(_f IN LISTS _kaiku_qml_files)
    if(NOT _f IN_LIST KAIKU_QML)
        message(FATAL_ERROR "qml/${_f} is not in the KAIKU_QML list in CMakeLists.txt")
    endif()
endforeach()

set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set(KAIKU_QML_PATHS)
foreach(f ${KAIKU_QML})
    set_source_files_properties(qml/${f} PROPERTIES QT_RESOURCE_ALIAS ${f})
    list(APPEND KAIKU_QML_PATHS qml/${f})
endforeach()

# The QML is compiled to C++ ahead of time by the HOST Qt's qmlcachegen. When the host Qt (say Arch's qt6-declarative,
# used as QT_HOST_PATH for the Android build) is a different version than the Qt the app is built against, that
# generated C++ does not compile ("no viable conversion from 'QTypeRevision' to 'IsComposite'"). With
# -DKAIKU_QML_CACHEGEN=OFF the QML is packed as it is and compiled when the app starts instead: it always builds,
# at the price of a slightly slower first start.
option(KAIKU_QML_CACHEGEN "Compile the QML ahead of time (needs a host Qt of exactly the same version)" ON)
set(KAIKU_QML_CACHEGEN_ARG)
if(NOT KAIKU_QML_CACHEGEN)
    set(KAIKU_QML_CACHEGEN_ARG NO_CACHEGEN)
    message(STATUS "Kaiku: QML is not compiled ahead of time (KAIKU_QML_CACHEGEN=OFF)")
endif()

qt_add_qml_module(kaiku
    URI Kaiku
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    ${KAIKU_QML_CACHEGEN_ARG}
    IMPORT_PATH "${KAIKU_QML_IMPORTS}"
    QML_FILES ${KAIKU_QML_PATHS}
)
target_link_libraries(kaiku PRIVATE kaiku_core Qt6::QuickControls2)
if(NOT ANDROID)
    target_link_libraries(kaiku PRIVATE Qt6::Widgets)
endif()
target_compile_options(kaiku PRIVATE -Wall -Wextra)
foreach(_target kaiku kaiku_core)
    target_compile_definitions(${_target} PRIVATE KAIKU_VERSION="${KAIKU_VERSION}" KAIKU_CHANNEL="${KAIKU_CHANNEL}" KAIKU_COMMIT="${KAIKU_COMMIT}")
endforeach()

# ---------------------------------------------------------------------------
# Android (Qt for Android kit: arm64 for phones, x86_64 for the emulator): see the README for the exact commands
# ---------------------------------------------------------------------------
if(ANDROID)
    set_property(TARGET kaiku PROPERTY QT_ANDROID_ABIS ${CMAKE_ANDROID_ARCH_ABI})
    set_property(TARGET kaiku PROPERTY QT_ANDROID_MIN_SDK_VERSION 30) # Environment.isExternalStorageManager()
    set_property(TARGET kaiku PROPERTY QT_ANDROID_VERSION_NAME ${KAIKU_VERSION})
    set_property(TARGET kaiku PROPERTY QT_ANDROID_VERSION_CODE 1)
    # Qt for Android has no OpenSSL of its own, and without it nothing can be fetched over https (lyrics, MusicBrainz,
    # covers, the update check). These are the prebuilt libraries Qt's documentation points to, fixed to one version.
    set(KAIKU_ANDROID_OPENSSL_DIR "" CACHE PATH "Folder with your own libcrypto_3.so and libssl_3.so (for the same processor) instead of the downloaded ones")
    set(_ssl_dir "${KAIKU_ANDROID_OPENSSL_DIR}")
    if(NOT _ssl_dir)
        set(_ssl_dir "${CMAKE_CURRENT_BINARY_DIR}/openssl")
        set(_ssl_url "https://raw.githubusercontent.com/KDAB/android_openssl/b71f1470962019bd89534a2919f5925f93bc5779/ssl_3/${CMAKE_ANDROID_ARCH_ABI}")
        if(CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
            set(_ssl_crypto_hash 1e6c12ae0c2dadfe9d178d7f80f0ab248a1877a234066098bf5594e5205e5740)
            set(_ssl_ssl_hash 01d2bd0baac626efd3309f35f99c4b826dd9b885a7e4d14d5b12b3603d3a407f)
        elseif(CMAKE_ANDROID_ARCH_ABI STREQUAL "x86_64")
            set(_ssl_crypto_hash bc4bdd31835659e639c2dc8f0a722342f51230074c23ee3dd6d1fa2353d72db1)
            set(_ssl_ssl_hash 2af32571317adf90fb7a007756a17dd15cd2469da9ebbd4e973883f8753369c1)
        else()
            message(FATAL_ERROR "Kaiku: no OpenSSL known for ${CMAKE_ANDROID_ARCH_ABI}; give your own with -DKAIKU_ANDROID_OPENSSL_DIR")
        endif()
        foreach(_l crypto ssl)
            file(DOWNLOAD "${_ssl_url}/lib${_l}_3.so" "${_ssl_dir}/lib${_l}_3.so"
                 EXPECTED_HASH SHA256=${_ssl_${_l}_hash} TLS_VERIFY ON) # (skipped when it is already there)
        endforeach()
    endif()
    foreach(_l crypto ssl)
        if(NOT EXISTS "${_ssl_dir}/lib${_l}_3.so")
            message(FATAL_ERROR "Kaiku: no lib${_l}_3.so in ${_ssl_dir}")
        endif()
        list(APPEND KAIKU_ANDROID_EXTRA_LIBS "${_ssl_dir}/lib${_l}_3.so")
    endforeach()
    if(KAIKU_ANDROID_EXTRA_LIBS)
        set_property(TARGET kaiku PROPERTY QT_ANDROID_EXTRA_LIBS ${KAIKU_ANDROID_EXTRA_LIBS})
    endif()

    # Qt's own manifest template with the permissions Kaiku needs added, and the app icon.
    set(_kaiku_manifest_template "${QT6_INSTALL_PREFIX}/src/android/templates/AndroidManifest.xml")
    if(EXISTS "${_kaiku_manifest_template}")
        file(READ "${_kaiku_manifest_template}" _manifest)
        set(_permissions
"    <uses-permission android:name=\"android.permission.MANAGE_EXTERNAL_STORAGE\"/>
    <uses-permission android:name=\"android.permission.READ_EXTERNAL_STORAGE\"/>
    <uses-permission android:name=\"android.permission.WRITE_EXTERNAL_STORAGE\"/>
    <uses-permission android:name=\"android.permission.FOREGROUND_SERVICE\"/>
    <uses-permission android:name=\"android.permission.FOREGROUND_SERVICE_MEDIA_PLAYBACK\"/>
    <uses-permission android:name=\"android.permission.POST_NOTIFICATIONS\"/>
    <uses-permission android:name=\"android.permission.WAKE_LOCK\"/>
")
        if(_manifest MATCHES "<!-- %%INSERT_PERMISSIONS -->")
            string(REPLACE "<!-- %%INSERT_PERMISSIONS -->" "<!-- %%INSERT_PERMISSIONS -->\n${_permissions}" _manifest "${_manifest}")
        else()
            string(REPLACE "<application" "${_permissions}    <application" _manifest "${_manifest}")
        endif()
        set(_kaiku_pkg "${CMAKE_CURRENT_BINARY_DIR}/android-package")
        file(MAKE_DIRECTORY "${_kaiku_pkg}")
        # Qt stops its event loop when the activity is stopped, unless this is "true": the music has to go on
        # (next song, the notification's buttons, audio focus) while Kaiku is in the background.
        if(_manifest MATCHES "android.app.background_running")
            string(REGEX REPLACE "(android.app.background_running\"[ \t\r\n]*android:value=\")false" "\\1true"
                   _manifest "${_manifest}")
        else()
            string(REPLACE "</activity>"
                   "    <meta-data android:name=\"android.app.background_running\" android:value=\"true\"/>\n        </activity>"
                   _manifest "${_manifest}")
        endif()
        # One Kaiku, whoever opens it. With Qt's "singleTop" a file manager ("Open with Kaiku") starts a second activity in its
        # own task, and Qt answers a second activity by restarting the whole app, without the song it was given.
        string(REGEX REPLACE "android:launchMode=\"[^\"]*\"" "android:launchMode=\"singleTask\"" _manifest "${_manifest}")
        if(NOT _manifest MATCHES "android:launchMode=\"singleTask\"")
            message(WARNING "Kaiku: could not set the launch mode in the Android manifest (\"Open with\" while Kaiku is open needs it)")
        endif()
        # the name under the icon (androiddeployqt would fill in the target name, "kaiku")
        string(REGEX REPLACE "android:label=\"[^\"]*\"" "android:label=\"Kaiku\"" _manifest "${_manifest}")
        # the app icon (an adaptive one: android/res/mipmap-anydpi). Any icon the template has is replaced.
        string(REGEX REPLACE "android:(icon|roundIcon)=\"[^\"]*\"" "" _manifest "${_manifest}")
        string(REPLACE "<application"
               "<application android:icon=\"@mipmap/ic_launcher\" android:roundIcon=\"@mipmap/ic_launcher\""
               _manifest "${_manifest}")
        if(NOT _manifest MATCHES "android:icon=\"@mipmap/ic_launcher\"")
            message(WARNING "Kaiku: could not put the app icon into the Android manifest")
        endif()
        # the window's own colour and the system bars (android/res/values/themes.xml): no black flash when the screen
        # turns, and a status bar in the app's colour on Android 14
        string(REGEX REPLACE "android:theme=\"[^\"]*\"" "" _manifest "${_manifest}")
        string(REPLACE "<application" "<application android:theme=\"@style/KaikuTheme\"" _manifest "${_manifest}")
        if(NOT _manifest MATCHES "android:theme=\"@style/KaikuTheme\"")
            message(WARNING "Kaiku: could not put the theme into the Android manifest")
        endif()
        # yt-dlp's Python and ffmpeg come as native libraries that must be unpacked to disk when the app is
        # installed. That is Gradle's useLegacyPackaging, which Qt sets from this property (not
        # android:extractNativeLibs in the manifest: the Android Gradle plugin refuses it).
        set_property(TARGET kaiku PROPERTY QT_ANDROID_LEGACY_PACKAGING ON)
        set(_service "    <service android:name=\"org.kaiku.MediaService\" android:exported=\"false\" android:stopWithTask=\"false\"
             android:foregroundServiceType=\"mediaPlayback\"/>
")
        # "Open with Kaiku": audio files from a file manager or another app (content:// or file:// links)
        set(_open_with "        <intent-filter>
                <action android:name=\"android.intent.action.VIEW\"/>
                <category android:name=\"android.intent.category.DEFAULT\"/>
                <category android:name=\"android.intent.category.BROWSABLE\"/>
                <data android:scheme=\"content\"/>
                <data android:scheme=\"file\"/>
                <data android:mimeType=\"audio/*\"/>
                <data android:mimeType=\"application/ogg\"/>
            </intent-filter>
        ")
        string(REPLACE "</activity>" "${_open_with}</activity>" _manifest "${_manifest}")
        # the share sheet's way to let the other app read one song (org/kaiku/ShareProvider.java)
        set(_provider "    <provider android:name=\"org.kaiku.ShareProvider\" android:authorities=\"org.kaiku.share\"
             android:exported=\"false\" android:grantUriPermissions=\"true\"/>
")
        # the home-screen widget (org/kaiku/KaikuWidget.java, res/layout/kaiku_widget.xml)
        set(_widget "    <receiver android:name=\"org.kaiku.KaikuWidget\" android:exported=\"true\" android:label=\"Kaiku\">
            <intent-filter>
                <action android:name=\"android.appwidget.action.APPWIDGET_UPDATE\"/>
            </intent-filter>
            <meta-data android:name=\"android.appwidget.provider\" android:resource=\"@xml/kaiku_widget_info\"/>
        </receiver>
")
        # the larger queue widget (org/kaiku/QueueWidget.java, res/layout/kaiku_queue_widget.xml)
        set(_queuewidget "    <receiver android:name=\"org.kaiku.QueueWidget\" android:exported=\"true\" android:label=\"Kaiku queue\">
            <intent-filter>
                <action android:name=\"android.appwidget.action.APPWIDGET_UPDATE\"/>
            </intent-filter>
            <meta-data android:name=\"android.appwidget.provider\" android:resource=\"@xml/kaiku_queue_widget_info\"/>
        </receiver>
")
        # the scrolling list inside it (the system binds it, hence the permission)
        set(_queuelist "    <service android:name=\"org.kaiku.QueueWidgetService\" android:exported=\"false\" android:permission=\"android.permission.BIND_REMOTEVIEWS\"/>
")
        string(REPLACE "</application>" "${_service}${_provider}${_widget}${_queuewidget}${_queuelist}    </application>" _manifest "${_manifest}")
        file(WRITE "${_kaiku_pkg}/AndroidManifest.xml" "${_manifest}")
        file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/android/res" DESTINATION "${_kaiku_pkg}")
        # the Java half of the media controls (androiddeployqt compiles <package dir>/src)
        file(GLOB_RECURSE _kaiku_java RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/android/src"
             "${CMAKE_CURRENT_SOURCE_DIR}/android/src/*.java")
        foreach(_j ${_kaiku_java})
            configure_file("${CMAKE_CURRENT_SOURCE_DIR}/android/src/${_j}" "${_kaiku_pkg}/src/${_j}" COPYONLY)
        endforeach()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/android/src)
        # the youtubedl-android library and what it needs (.aar / .jar): tools/android-fetch-ytdlp.sh puts them in
        # android/libs, and androiddeployqt's Gradle picks up everything in <package dir>/libs
        file(GLOB _kaiku_libs "${KAIKU_ANDROID_LIBS_DIR}/*.aar" "${KAIKU_ANDROID_LIBS_DIR}/*.jar")
        # Not there yet: fetch the library from Maven Central now (the same as running tools/android-fetch-ytdlp.py).
        # It is fetched into a scratch folder and only moved over when everything arrived, so a failed download
        # never leaves a half-filled libs folder behind. -DKAIKU_FETCH_YTDLP=OFF turns this off.
        option(KAIKU_FETCH_YTDLP "Android: download the yt-dlp library when ${KAIKU_ANDROID_LIBS_DIR} is empty" ON)
        if(NOT _kaiku_libs AND KAIKU_FETCH_YTDLP)
            find_package(Python3 QUIET COMPONENTS Interpreter)
            set(_kaiku_fetch_tmp "${CMAKE_BINARY_DIR}/ytdlp-fetch")
            if(Python3_Interpreter_FOUND)
                message(STATUS "Kaiku: fetching the yt-dlp library into ${KAIKU_ANDROID_LIBS_DIR} (once; 40-60 MB) ...")
                file(REMOVE_RECURSE "${_kaiku_fetch_tmp}")
                execute_process(
                    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/android-fetch-ytdlp.py" --out "${_kaiku_fetch_tmp}"
                    RESULT_VARIABLE _kaiku_fetch_rc
                    OUTPUT_VARIABLE _kaiku_fetch_out
                    ERROR_VARIABLE _kaiku_fetch_err
                    TIMEOUT 600)
                file(GLOB _kaiku_fetched "${_kaiku_fetch_tmp}/*.aar" "${_kaiku_fetch_tmp}/*.jar")
                if(_kaiku_fetch_rc EQUAL 0 AND _kaiku_fetched)
                    file(MAKE_DIRECTORY "${KAIKU_ANDROID_LIBS_DIR}")
                    file(COPY ${_kaiku_fetched} DESTINATION "${KAIKU_ANDROID_LIBS_DIR}")
                    file(GLOB _kaiku_libs "${KAIKU_ANDROID_LIBS_DIR}/*.aar" "${KAIKU_ANDROID_LIBS_DIR}/*.jar")
                else()
                    message(WARNING "Kaiku: could not fetch the yt-dlp library (exit code ${_kaiku_fetch_rc}): ${_kaiku_fetch_err}\n"
                                    "The app will build without yt-dlp. Run tools/android-fetch-ytdlp.py when you are online, then configure again.")
                endif()
                file(REMOVE_RECURSE "${_kaiku_fetch_tmp}")
            else()
                message(WARNING "Kaiku: Python 3 was not found, so the yt-dlp library cannot be fetched. The app will build without yt-dlp; "
                                "run tools/android-fetch-ytdlp.py yourself.")
            endif()
        endif()
        if(_kaiku_libs)
            file(COPY ${_kaiku_libs} DESTINATION "${_kaiku_pkg}/libs")
            list(LENGTH _kaiku_libs _n)
            message(STATUS "Kaiku: ${_n} library file(s) from ${KAIKU_ANDROID_LIBS_DIR} go into the APK")
        else()
            message(WARNING "Kaiku: no .aar/.jar in ${KAIKU_ANDROID_LIBS_DIR}: the build has no yt-dlp (Downloads says so). Run tools/android-fetch-ytdlp.py")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${KAIKU_ANDROID_LIBS_DIR})
        set_property(TARGET kaiku PROPERTY QT_ANDROID_PACKAGE_SOURCE_DIR "${_kaiku_pkg}")
    else()
        message(WARNING "Kaiku: ${_kaiku_manifest_template} not found; building with Qt's default manifest (no storage permission)")
    endif()
endif()

if(NOT ANDROID) # the APK is made by androiddeployqt, not by `install`
    install(TARGETS kaiku RUNTIME DESTINATION bin)
    install(FILES data/kaiku.desktop DESTINATION share/applications)
    install(FILES data/icons/kaiku.svg DESTINATION share/icons/hicolor/scalable/apps)
    install(FILES data/kaiku.metainfo.xml DESTINATION share/metainfo)
    install(FILES README.md DESTINATION share/doc/kaiku)
endif()

# ---------------------------------------------------------------------------
# Packages: `cpack -G TGZ` (any distro) or `cpack -G DEB` (built against the libraries of the machine it is made on: Ubuntu 24.04 / Debian 13 or newer)
# ---------------------------------------------------------------------------
set(CPACK_PACKAGE_NAME kaiku)
set(CPACK_PACKAGE_VENDOR kaiku)
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "A music player for your local library")
set(CPACK_PACKAGE_CONTACT "kaiku")
set(CPACK_PACKAGE_FILE_NAME "kaiku-${PROJECT_VERSION}-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_DEBIAN_PACKAGE_SECTION sound)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-layouts, qml6-module-qtquick-dialogs, qml6-module-qtquick-shapes, qml6-module-qtquick-window, qml6-module-qtquick-templates, libqt6sql6-sqlite")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "yt-dlp, ffmpeg")
include(CPack)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(ANDROID)
    set(_kaiku_tests_default OFF)
else()
    set(_kaiku_tests_default ON)
endif()
option(KAIKU_BUILD_TESTS "Build the test suite" ${_kaiku_tests_default})
if(KAIKU_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
