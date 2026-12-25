#include "Library.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUuid>

namespace {
const QStringList kFields = {QStringLiteral("title"),  QStringLiteral("artist"), QStringLiteral("album"),     QStringLiteral("genre"),
                             QStringLiteral("year"),   QStringLiteral("minutes"), QStringLiteral("plays"),    QStringLiteral("added"),
                             QStringLiteral("lastPlayed"), QStringLiteral("favorite")};

bool validRule(const SmartRule &r)
{
    if (!kFields.contains(r.field))
        return false;
    if (r.field == QLatin1String("favorite"))
        return r.op == QLatin1String("yes") || r.op == QLatin1String("no");
    if (SmartPlaylist::isTextField(r.field))
        return (r.op == QLatin1String("contains") || r.op == QLatin1String("notContains") || r.op == QLatin1String("is")
                || r.op == QLatin1String("startsWith"))
               && !r.value.trimmed().isEmpty();
    bool ok = false;
    r.value.trimmed().replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok);
    if (!ok)
        return false;
    if (SmartPlaylist::isNumberField(r.field))
        return r.op == QLatin1String("is") || r.op == QLatin1String("isNot") || r.op == QLatin1String("greater") || r.op == QLatin1String("less");
    return r.op == QLatin1String("within") || r.op == QLatin1String("before"); // dates
}
} // namespace

void Library::loadSmart()
{
    QFile f(m_dataDir + QStringLiteral("/smart-playlists.json"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    m_smartKnown = doc.isArray();
    for (const QJsonValue &v : doc.array()) {
        SmartPlaylist p = SmartPlaylist::fromJson(v.toObject());
        if (!p.id.isEmpty() && !p.name.isEmpty())
            m_smart.append(p);
    }
}

void Library::saveSmart()
{
    QJsonArray arr;
    for (const SmartPlaylist &p : m_smart)
        arr.append(p.toJson());
    QSaveFile f(m_dataDir + QStringLiteral("/smart-playlists.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
        m_smartKnown = f.commit() || m_smartKnown;
    }
}

QVector<SmartPlaylist> Library::allSmart() const
{
    return m_builtinSmart + m_smart;
}

const SmartPlaylist *Library::findSmart(const QString &id) const
{
    for (const SmartPlaylist &p : m_builtinSmart)
        if (p.id == id)
            return &p;
    for (const SmartPlaylist &p : m_smart)
        if (p.id == id)
            return &p;
    return nullptr;
}

QVector<Track> Library::tracksOfSmart(const QString &id) const
{
    const SmartPlaylist *p = findSmart(id);
    return p ? selectSmart(*p) : QVector<Track>();
}

QVector<Track> Library::selectSmart(const SmartPlaylist &playlist) const
{
    const SmartPlaylist *p = &playlist;
    QHash<qint64, TrackFacts> facts;
    for (const Database::Play &pl : m_plays) {
        TrackFacts &f = facts[pl.trackId];
        ++f.plays;
        f.lastPlayed = std::max(f.lastPlayed, pl.playedAt);
    }
    return p->select(
        m_model->allTracks(),
        [&](qint64 trackId) {
            TrackFacts f = facts.value(trackId);
            f.favorite = m_favoriteSet.contains(trackId);
            return f;
        },
        QDateTime::currentSecsSinceEpoch());
}

QVariantList Library::smartPlaylistCards() const
{
    QVariantList out;
    for (const SmartPlaylist &p : allSmart()) {
        const QVector<Track> tracks = tracksOfSmart(p.id);
        qint64 duration = 0;
        qint64 cover = 0;
        for (const Track &t : tracks) {
            duration += t.durationMs;
            if (cover == 0 && t.hasCover)
                cover = t.id;
        }
        out.append(QVariantMap{{QStringLiteral("key"), p.id},
                               {QStringLiteral("title"), p.name},
                               {QStringLiteral("subtitle"), (tracks.size() == 1 ? tr("1 song") : tr("%1 songs").arg(tracks.size()))},
                               {QStringLiteral("builtin"), p.builtin},
                               {QStringLiteral("trackCount"), int(tracks.size())},
                               {QStringLiteral("duration"), duration},
                               {QStringLiteral("coverTrackId"), cover}});
    }
    return out;
}

QVariantMap Library::smartInfo(const QString &id) const
{
    QVariantMap m{{QStringLiteral("found"), false}};
    const SmartPlaylist *p = findSmart(id);
    if (!p)
        return m;
    const QVector<Track> tracks = tracksOfSmart(id);
    qint64 duration = 0;
    qint64 cover = 0;
    for (const Track &t : tracks) {
        duration += t.durationMs;
        if (cover == 0 && t.hasCover)
            cover = t.id;
    }
    m = p->toVariant();
    m.insert(QStringLiteral("found"), true);
    m.insert(QStringLiteral("trackCount"), int(tracks.size()));
    m.insert(QStringLiteral("duration"), duration);
    m.insert(QStringLiteral("coverTrackId"), cover);
    return m;
}

void Library::openSmart(const QString &id)
{
    m_detailKind = DetailKind::Smart;
    m_detailKey = id;
    m_detail->setFilter(QString());
    refreshDetail();
}

QString Library::saveSmartPlaylist(const QVariantMap &definition)
{
    SmartPlaylist p = SmartPlaylist::fromVariant(definition);
    if (p.name.isEmpty() || p.rules.isEmpty())
        return {};
    for (const SmartRule &r : std::as_const(p.rules))
        if (!validRule(r))
            return {};
    if (p.id.startsWith(QLatin1String("builtin:")))
        return {}; // the ones that come with Kaiku are not editable
    bool replaced = false;
    for (SmartPlaylist &existing : m_smart) {
        if (existing.id == p.id) {
            existing = p;
            replaced = true;
        }
    }
    if (!replaced) {
        p.id = QStringLiteral("smart:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        m_smart.append(p);
    }
    saveSmart();
    ++m_smartRevision;
    if (m_detailKind == DetailKind::Smart && m_detailKey == p.id)
        refreshDetail();
    emit smartChanged();
    return p.id;
}

bool Library::deleteSmartPlaylist(const QString &id)
{
    for (int i = 0; i < m_smart.size(); ++i) {
        if (m_smart.at(i).id != id)
            continue;
        m_smart.removeAt(i);
        saveSmart();
        ++m_smartRevision;
        if (m_detailKind == DetailKind::Smart && m_detailKey == id)
            refreshDetail(); // says detailGone
        emit smartChanged();
        return true;
    }
    return false;
}

QVariantMap Library::previewSmartPlaylist(const QVariantMap &definition) const
{
    const SmartPlaylist p = SmartPlaylist::fromVariant(definition);
    bool valid = !p.rules.isEmpty();
    for (const SmartRule &r : p.rules)
        valid = valid && validRule(r);
    return {{QStringLiteral("valid"), valid}, {QStringLiteral("count"), valid ? int(selectSmart(p).size()) : 0}};
}
