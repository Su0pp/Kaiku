#include "SmartPlaylist.h"

#include "TrackModel.h"

#include <QCollator>
#include <QCoreApplication>
#include <QJsonArray>

#include <algorithm>
#include <functional>

namespace {
QString tr(const char *s)
{
    return QCoreApplication::translate("SmartPlaylist", s);
}

SmartRule rule(const char *field, const char *op, const char *value = "")
{
    return {QString::fromLatin1(field), QString::fromLatin1(op), QString::fromLatin1(value)};
}
} // namespace

bool SmartPlaylist::isTextField(const QString &f)
{
    return f == QLatin1String("title") || f == QLatin1String("artist") || f == QLatin1String("album") || f == QLatin1String("genre");
}
bool SmartPlaylist::isNumberField(const QString &f)
{
    return f == QLatin1String("year") || f == QLatin1String("minutes") || f == QLatin1String("plays");
}
bool SmartPlaylist::isDateField(const QString &f)
{
    return f == QLatin1String("added") || f == QLatin1String("lastPlayed");
}

const QStringList &SmartPlaylist::sortKeys()
{
    static const QStringList keys = {QStringLiteral("default"),   QStringLiteral("title"),          QStringLiteral("artist"),
                                     QStringLiteral("album"),     QStringLiteral("mostPlayed"),     QStringLiteral("leastPlayed"),
                                     QStringLiteral("newest"),    QStringLiteral("oldest"),         QStringLiteral("recentlyPlayed"),
                                     QStringLiteral("longest"),   QStringLiteral("shortest")};
    return keys;
}

bool SmartPlaylist::matches(const Track &t, const TrackFacts &facts, qint64 now) const
{
    auto one = [&](const SmartRule &r) -> bool {
        const QString &f = r.field;
        const QString &op = r.op;
        if (f == QLatin1String("favorite"))
            return op == QLatin1String("yes") ? facts.favorite : !facts.favorite;

        if (isTextField(f)) {
            QStringList candidates;
            if (f == QLatin1String("title"))
                candidates << t.displayTitle();
            else if (f == QLatin1String("album"))
                candidates << t.displayAlbum();
            else if (f == QLatin1String("genre"))
                candidates << t.genre;
            else {
                candidates = t.artistNames();
                candidates << t.artist << t.albumArtist;
            }
            const QString needle = TrackModel::normalize(r.value.trimmed());
            auto test = [&](const QString &c) {
                const QString h = TrackModel::normalize(c);
                if (op == QLatin1String("is"))
                    return h == needle;
                if (op == QLatin1String("startsWith"))
                    return h.startsWith(needle);
                return h.contains(needle); // contains, notContains
            };
            bool any = false;
            for (const QString &c : std::as_const(candidates))
                any = any || test(c);
            return op == QLatin1String("notContains") ? !any : any;
        }

        if (isNumberField(f)) {
            bool ok = false;
            const double v = r.value.trimmed().replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok);
            if (!ok)
                return false;
            const double have = f == QLatin1String("year")      ? t.year
                                : f == QLatin1String("minutes") ? double(t.durationMs) / 60000.0
                                                                : facts.plays;
            if (op == QLatin1String("is"))
                return qAbs(have - v) < (f == QLatin1String("minutes") ? 0.5 : 0.0001); // "5 minutes" = 4.5 to 5.5
            if (op == QLatin1String("isNot"))
                return qAbs(have - v) >= (f == QLatin1String("minutes") ? 0.5 : 0.0001);
            if (op == QLatin1String("greater"))
                return have > v;
            return have < v; // less
        }

        if (isDateField(f)) {
            bool ok = false;
            const double days = r.value.trimmed().toDouble(&ok);
            if (!ok)
                return false;
            const qint64 when = f == QLatin1String("added") ? (t.addedAt > 0 ? t.addedAt : t.mtime) : facts.lastPlayed;
            const qint64 limit = now - qint64(days * 86400.0);
            if (op == QLatin1String("within"))
                return when > 0 && when >= limit;
            return when <= 0 || when < limit; // before; never played / unknown date: long ago
        }
        return false;
    };

    if (rules.isEmpty())
        return true;
    for (const SmartRule &r : rules) {
        const bool m = one(r);
        if (matchAll && !m)
            return false;
        if (!matchAll && m)
            return true;
    }
    return matchAll;
}

QVector<Track> SmartPlaylist::select(const QVector<Track> &all, const std::function<TrackFacts(qint64)> &facts, qint64 now) const
{
    struct Item {
        Track t;
        TrackFacts f;
    };
    QVector<Item> items;
    for (const Track &t : all) {
        const TrackFacts f = facts(t.id);
        if (matches(t, f, now))
            items.append({t, f});
    }

    if (sort != QLatin1String("default")) {
        QCollator coll;
        coll.setNumericMode(true);
        coll.setCaseSensitivity(Qt::CaseInsensitive);
        auto added = [](const Item &i) { return i.t.addedAt > 0 ? i.t.addedAt : i.t.mtime; };
        std::stable_sort(items.begin(), items.end(), [&](const Item &a, const Item &b) {
            if (sort == QLatin1String("title"))
                return coll.compare(a.t.displayTitle(), b.t.displayTitle()) < 0;
            if (sort == QLatin1String("artist"))
                return coll.compare(a.t.displayArtist(), b.t.displayArtist()) < 0;
            if (sort == QLatin1String("album"))
                return coll.compare(a.t.displayAlbum(), b.t.displayAlbum()) < 0;
            if (sort == QLatin1String("mostPlayed"))
                return a.f.plays > b.f.plays;
            if (sort == QLatin1String("leastPlayed"))
                return a.f.plays < b.f.plays;
            if (sort == QLatin1String("newest"))
                return added(a) > added(b);
            if (sort == QLatin1String("oldest"))
                return added(a) < added(b);
            if (sort == QLatin1String("recentlyPlayed"))
                return a.f.lastPlayed > b.f.lastPlayed;
            if (sort == QLatin1String("longest"))
                return a.t.durationMs > b.t.durationMs;
            if (sort == QLatin1String("shortest"))
                return a.t.durationMs < b.t.durationMs;
            return false;
        });
    }

    QVector<Track> out;
    out.reserve(items.size());
    for (const Item &i : std::as_const(items)) {
        if (limit > 0 && out.size() >= limit)
            break;
        out.append(i.t);
    }
    return out;
}

QJsonObject SmartPlaylist::toJson() const
{
    QJsonArray arr;
    for (const SmartRule &r : rules)
        arr.append(QJsonObject{{QStringLiteral("field"), r.field}, {QStringLiteral("op"), r.op}, {QStringLiteral("value"), r.value}});
    return {{QStringLiteral("id"), id},
            {QStringLiteral("name"), name},
            {QStringLiteral("matchAll"), matchAll},
            {QStringLiteral("rules"), arr},
            {QStringLiteral("sort"), sort},
            {QStringLiteral("limit"), limit}};
}

SmartPlaylist SmartPlaylist::fromJson(const QJsonObject &o)
{
    SmartPlaylist p;
    p.id = o.value(QStringLiteral("id")).toString();
    p.name = o.value(QStringLiteral("name")).toString();
    p.matchAll = o.value(QStringLiteral("matchAll")).toBool(true);
    p.sort = o.value(QStringLiteral("sort")).toString(QStringLiteral("default"));
    if (!sortKeys().contains(p.sort))
        p.sort = QStringLiteral("default");
    p.limit = std::max(0, o.value(QStringLiteral("limit")).toInt());
    for (const QJsonValue &v : o.value(QStringLiteral("rules")).toArray()) {
        const QJsonObject r = v.toObject();
        p.rules.append({r.value(QStringLiteral("field")).toString(), r.value(QStringLiteral("op")).toString(),
                        r.value(QStringLiteral("value")).toString()});
    }
    return p;
}

QVariantMap SmartPlaylist::toVariant() const
{
    QVariantList list;
    for (const SmartRule &r : rules)
        list.append(QVariantMap{{QStringLiteral("field"), r.field}, {QStringLiteral("op"), r.op}, {QStringLiteral("value"), r.value}});
    return {{QStringLiteral("id"), id},       {QStringLiteral("name"), name},   {QStringLiteral("description"), description},
            {QStringLiteral("builtin"), builtin}, {QStringLiteral("matchAll"), matchAll}, {QStringLiteral("rules"), list},
            {QStringLiteral("sort"), sort},   {QStringLiteral("limit"), limit}};
}

SmartPlaylist SmartPlaylist::fromVariant(const QVariantMap &m)
{
    QJsonArray rules;
    for (const QVariant &v : m.value(QStringLiteral("rules")).toList()) {
        const QVariantMap r = v.toMap();
        rules.append(QJsonObject{{QStringLiteral("field"), r.value(QStringLiteral("field")).toString()},
                                 {QStringLiteral("op"), r.value(QStringLiteral("op")).toString()},
                                 {QStringLiteral("value"), r.value(QStringLiteral("value")).toString()}});
    }
    return fromJson({{QStringLiteral("id"), m.value(QStringLiteral("id")).toString()},
                     {QStringLiteral("name"), m.value(QStringLiteral("name")).toString().trimmed()},
                     {QStringLiteral("matchAll"), m.value(QStringLiteral("matchAll"), true).toBool()},
                     {QStringLiteral("rules"), rules},
                     {QStringLiteral("sort"), m.value(QStringLiteral("sort"), QStringLiteral("default")).toString()},
                     {QStringLiteral("limit"), m.value(QStringLiteral("limit")).toInt()}});
}

QVector<SmartPlaylist> SmartPlaylist::builtins()
{
    QVector<SmartPlaylist> out;
    auto add = [&](const char *id, const QString &name, const QString &desc, bool all, QVector<SmartRule> rules, const char *sort, int limit) {
        SmartPlaylist p;
        p.id = QStringLiteral("builtin:") + QLatin1String(id);
        p.name = name;
        p.description = desc;
        p.builtin = true;
        p.matchAll = all;
        p.rules = std::move(rules);
        p.sort = QLatin1String(sort);
        p.limit = limit;
        out.append(p);
    };
    add("most-played", tr("Most played"), tr("The 50 songs you listened to most"), true, {rule("plays", "greater", "0")}, "mostPlayed", 50);
    add("never-played", tr("Never played"), tr("Songs you have not listened to yet"), true, {rule("plays", "is", "0")}, "default", 0);
    add("recently-added", tr("Recently added"), tr("What came into the library in the last 30 days, newest first"), true,
        {rule("added", "within", "30")}, "newest", 100);
    add("played-this-week", tr("Played this week"), tr("Everything you listened to in the last 7 days"), true,
        {rule("lastPlayed", "within", "7")}, "recentlyPlayed", 0);
    add("forgotten-favorites", tr("Forgotten favorites"), tr("Favorites you have not listened to for 2 months"), true,
        {rule("favorite", "yes"), rule("lastPlayed", "before", "60")}, "default", 0);
    return out;
}
