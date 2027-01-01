#pragma once

// What the interface can use of the C++ side, as types of the QML module "Kaiku.Native": one object each (Player, Library ...)
// that main.cpp, or a test, has made and given to QmlObjects::set(). Because they are types and not just names, qmllint and
// the QML compiler know every property, signal and function of them.
//
// A new one: a struct here, QmlObjects::set() in main.cpp and in the tests (tst_ui).

#include "AppSettings.h"
#include "ArtistPictures.h"
#include "BulkMatcher.h"
#include "Converter.h"
#include "CoverFetcher.h"
#include "CoverTheme.h"
#include "CursorHider.h"
#include "DeviceRemote.h"
#include "Downloader.h"
#include "Equalizer.h"
#include "FileOpener.h"
#include "FilePortal.h"
#include "Library.h"
#include "LibraryCompare.h"
#include "LibraryModels.h"
#include "LyricsController.h"
#include "LyricsFetcher.h"
#include "LyricsIndex.h"
#include "MusicBrainz.h"
#include "Platform.h"
#include "Player.h"
#include "ReplayGain.h"
#include "Shortcuts.h"
#include "SpectrumAnalyzer.h"
#include "SyncService.h"
#include "TrackModel.h"
#include "UpdateChecker.h"
#include "VisualizerItem.h"
#include "WordSync.h"

#include <QHash>
#include <QJSEngine>
#include <QtQml/qqmlregistration.h>

namespace QmlObjects {
// Registers the module. Call it before the engine loads anything.
void init();

void put(const QMetaObject *type, QObject *object);
QObject *find(const QMetaObject *type);

template<class T>
void set(T *object) { put(&T::staticMetaObject, object); }

template<class T>
T *get()
{
    QObject *o = find(&T::staticMetaObject);
    if (o)
        QJSEngine::setObjectOwnership(o, QJSEngine::CppOwnership);
    return static_cast<T *>(o);
}
} // namespace QmlObjects

// (moc does not look into macros of one's own, so these are written out)
struct LibraryQml {
    Q_GADGET
    QML_FOREIGN(Library)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Library)
public:
    static Library *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<Library>(); }
};
struct PlayerQml {
    Q_GADGET
    QML_FOREIGN(Player)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Player)
public:
    static Player *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<Player>(); }
};
struct FileOpenerQml {
    Q_GADGET
    QML_FOREIGN(FileOpener)
    QML_SINGLETON
    QML_NAMED_ELEMENT(FileOpener)
public:
    static FileOpener *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<FileOpener>(); }
};
struct LyricsQml {
    Q_GADGET
    QML_FOREIGN(LyricsController)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Lyrics)
public:
    static LyricsController *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<LyricsController>(); }
};
struct MusicBrainzQml {
    Q_GADGET
    QML_FOREIGN(MusicBrainz)
    QML_SINGLETON
    QML_NAMED_ELEMENT(MusicBrainz)
public:
    static MusicBrainz *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<MusicBrainz>(); }
};
struct GainScannerQml {
    Q_GADGET
    QML_FOREIGN(ReplayGainScanner)
    QML_SINGLETON
    QML_NAMED_ELEMENT(GainScanner)
public:
    static ReplayGainScanner *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<ReplayGainScanner>(); }
};
struct LyricsFetcherQml {
    Q_GADGET
    QML_FOREIGN(LyricsFetcher)
    QML_SINGLETON
    QML_NAMED_ELEMENT(LyricsFetcher)
public:
    static LyricsFetcher *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<LyricsFetcher>(); }
};
struct LyricsIndexQml {
    Q_GADGET
    QML_FOREIGN(LyricsIndex)
    QML_SINGLETON
    QML_NAMED_ELEMENT(LyricsIndex)
public:
    static LyricsIndex *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<LyricsIndex>(); }
};
struct UpdatesQml {
    Q_GADGET
    QML_FOREIGN(UpdateChecker)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Updates)
public:
    static UpdateChecker *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<UpdateChecker>(); }
};
struct DeviceSyncQml {
    Q_GADGET
    QML_FOREIGN(SyncService)
    QML_SINGLETON
    QML_NAMED_ELEMENT(DeviceSync)
public:
    static SyncService *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<SyncService>(); }
};
struct LibraryCompareQml {
    Q_GADGET
    QML_FOREIGN(LibraryCompare)
    QML_SINGLETON
    QML_NAMED_ELEMENT(LibraryCompare)
public:
    static LibraryCompare *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<LibraryCompare>(); }
};
struct FilePortalQml {
    Q_GADGET
    QML_FOREIGN(FilePortal)
    QML_SINGLETON
    QML_NAMED_ELEMENT(FilePortal)
public:
    static FilePortal *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<FilePortal>(); }
};
struct DeviceRemoteQml {
    Q_GADGET
    QML_FOREIGN(DeviceRemote)
    QML_SINGLETON
    QML_NAMED_ELEMENT(DeviceRemote)
public:
    static DeviceRemote *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<DeviceRemote>(); }
};
struct ConverterQml {
    Q_GADGET
    QML_FOREIGN(Converter)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Converter)
public:
    static Converter *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<Converter>(); }
};
struct BulkMatcherQml {
    Q_GADGET
    QML_FOREIGN(BulkMatcher)
    QML_SINGLETON
    QML_NAMED_ELEMENT(BulkMatcher)
public:
    static BulkMatcher *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<BulkMatcher>(); }
};
struct ArtistPicturesQml {
    Q_GADGET
    QML_FOREIGN(ArtistPictures)
    QML_SINGLETON
    QML_NAMED_ELEMENT(ArtistPictures)
public:
    static ArtistPictures *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<ArtistPictures>(); }
};
struct CoverFetcherQml {
    Q_GADGET
    QML_FOREIGN(CoverFetcher)
    QML_SINGLETON
    QML_NAMED_ELEMENT(CoverFetcher)
public:
    static CoverFetcher *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<CoverFetcher>(); }
};
struct EqualizerQml {
    Q_GADGET
    QML_FOREIGN(Equalizer)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Equalizer)
public:
    static Equalizer *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<Equalizer>(); }
};
struct ShortcutsQml {
    Q_GADGET
    QML_FOREIGN(Shortcuts)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Shortcuts)
public:
    static Shortcuts *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<Shortcuts>(); }
};
struct SpectrumQml {
    Q_GADGET
    QML_FOREIGN(SpectrumAnalyzer)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Spectrum)
public:
    static SpectrumAnalyzer *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<SpectrumAnalyzer>(); }
};
struct DownloaderQml {
    Q_GADGET
    QML_FOREIGN(Downloader)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Downloader)
public:
    static Downloader *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<Downloader>(); }
};
struct CoverThemeQml {
    Q_GADGET
    QML_FOREIGN(CoverTheme)
    QML_SINGLETON
    QML_NAMED_ELEMENT(CoverTheme)
public:
    static CoverTheme *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<CoverTheme>(); }
};
struct AppSettingsQml {
    Q_GADGET
    QML_FOREIGN(AppSettings)
    QML_SINGLETON
    QML_NAMED_ELEMENT(AppSettings)
public:
    static AppSettings *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<AppSettings>(); }
};
struct PlatformQml {
    Q_GADGET
    QML_FOREIGN(Platform)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Platform)
public:
    static Platform *create(QQmlEngine *, QJSEngine *) { return QmlObjects::get<Platform>(); }
};

// what they hand out
struct TrackModelQml {
    Q_GADGET
    QML_FOREIGN(TrackModel)
    QML_ANONYMOUS
};
struct AlbumModelQml {
    Q_GADGET
    QML_FOREIGN(AlbumModel)
    QML_ANONYMOUS
};
struct ArtistModelQml {
    Q_GADGET
    QML_FOREIGN(ArtistModel)
    QML_ANONYMOUS
};
struct PlaylistModelQml {
    Q_GADGET
    QML_FOREIGN(PlaylistModel)
    QML_ANONYMOUS
};
struct LyricsModelQml {
    Q_GADGET
    QML_FOREIGN(LyricsModel)
    QML_ANONYMOUS
};
struct WordSyncQml {
    Q_GADGET
    QML_FOREIGN(WordSync)
    QML_ANONYMOUS
};

// items
struct VisualizerQml {
    Q_GADGET
    QML_FOREIGN(VisualizerItem)
    QML_NAMED_ELEMENT(Visualizer)
};
struct CursorHiderQml {
    Q_GADGET
    QML_FOREIGN(CursorHider)
    QML_NAMED_ELEMENT(CursorHider)
};
