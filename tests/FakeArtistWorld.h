#pragma once
// What MusicBrainz, Wikidata, Commons and fanart.tv answer about two artists, all from one fake server.
// (Not in tst_artists.cpp: moc gets lost in raw strings with links in them.)
#include "FakeMusicBrainz.h"

#include <QColor>

inline FakeMusicBrainz::Reply fakeArtistWorld(const FakeMusicBrainz::Request &r, const QByteArray &root, bool down, bool badKey, bool sameName, const std::function<QByteArray(const QColor &)> &picture)
{
    if (down)
        return {500, "{}"};
    const QString q = r.query.toString(QUrl::FullyDecoded);
    if (r.path.endsWith(QLatin1String("/artist"))) {
        const QByteArray twin = sameName ? R"(,{"id":"mb-other","name":"Aurora Kite","disambiguation":"a choir"})" : "";
        if (q.contains(QLatin1String("Aurora Kite")))
            return {200, R"({"artists":[{"id":"mb-kite","name":"Aurora Kite"})" + twin + R"(,{"id":"x","name":"Aurora Kitesurfers"}]})"};
        if (q.contains(QLatin1String("Hollow Pines")))
            return {200, R"({"artists":[{"id":"mb-pines","name":"Forest People","aliases":[{"name":"hollow pines"}]}]})"};
        return {200, R"({"artists":[{"id":"y","name":"Somebody Else"}]})"};
    }
    if (r.path.endsWith(QLatin1String("/release/rel-1")))
        return {200, R"({"artist-credit":[{"name":"AURORA KITE","artist":{"id":"mb-kite","name":"Aurora Kite"}}]})"};
    if (r.path.endsWith(QLatin1String("/artist/mb-kite")) || r.path.endsWith(QLatin1String("/artist/mb-pines")))
        return {200, R"({"relations":[{"type":"official homepage","url":{"resource":"https://x"}},{"type":"wikidata","url":{"resource":"https://www.wikidata.org/wiki/Q42"}}]})"};
    if (r.path == QLatin1String("/wikidata/w/api.php"))
        return {200, R"({"claims":{"P18":[{"rank":"normal","mainsnak":{"datavalue":{"value":"Kite.jpg"}}}]}})"};
    if (r.path == QLatin1String("/commons/w/api.php"))
        return {200, R"({"query":{"pages":{"77":{"imageinfo":[{"thumburl":")" + root + R"(/thumb.png","descriptionurl":"https://commons.wikimedia.org/wiki/File:Kite.jpg",
            "extmetadata":{"Artist":{"value":"<a href=\"//x\">Jane Doe</a>"},"LicenseShortName":{"value":"CC BY-SA 4.0"}}}]}}}})"};
    if (r.path == QLatin1String("/thumb.png"))
        return {200, picture(Qt::red), "image/png"};
    if (r.path.startsWith(QLatin1String("/fanart/music/"))) {
        if (badKey || r.query.queryItemValue("api_key") != QLatin1String("key1"))
            return {401, "{}"};
        return {200, R"({"name":"x","artistthumb":[{"id":"1","url":")" + root + R"(/few.png","likes":"2"},{"id":"2","url":")" + root + R"(/many.png","likes":"11"}]})"};
    }
    if (r.path == QLatin1String("/many.png"))
        return {200, picture(Qt::green), "image/png"};
    return {404, "{}"};
}
