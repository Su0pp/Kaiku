#pragma once

#include "Track.h"

#include <QJsonObject>
#include <functional>
#include <QString>
#include <QVariantMap>
#include <QVector>

// A playlist that fills itself: songs that match some rules, in some order.
//
// A rule is {field, op, value}:
//   text fields   title artist album genre   contains | notContains | is | startsWith   value: text
//   number fields year minutes plays         is | isNot | greater | less                value: number
//                 (minutes = length of the song, plays = how often it was listened to)
//   date fields   added lastPlayed           within | before                            value: days
//                 ("within 7": in the last 7 days; "before 60": more than 60 days ago, never
//                  played counts as "before" for lastPlayed and not as "within")
//   favorite      yes | no
struct SmartRule {
    QString field;
    QString op;
    QString value;
};

// What the library knows about a song besides its tags.
struct TrackFacts {
    int plays = 0;
    qint64 lastPlayed = 0; // seconds since epoch, 0 = never
    bool favorite = false;
};

struct SmartPlaylist {
    QString id;
    QString name;
    QString description; // a line under the title (built-in ones)
    bool builtin = false;
    bool matchAll = true; // every rule has to match, or any one of them
    QVector<SmartRule> rules;
    // default (library order) | title | artist | album | mostPlayed | leastPlayed | newest | oldest |
    // recentlyPlayed | longest | shortest
    QString sort = QStringLiteral("default");
    int limit = 0; // 0 = no limit

    bool matches(const Track &t, const TrackFacts &facts, qint64 now) const;
    // The songs of `all` (library order) that match, sorted and cut to the limit.
    QVector<Track> select(const QVector<Track> &all, const std::function<TrackFacts(qint64)> &facts, qint64 now) const;

    QJsonObject toJson() const;
    static SmartPlaylist fromJson(const QJsonObject &o);
    QVariantMap toVariant() const;
    static SmartPlaylist fromVariant(const QVariantMap &m);

    static bool isTextField(const QString &f);
    static bool isNumberField(const QString &f);
    static bool isDateField(const QString &f);
    static const QStringList &sortKeys();
    // The ones that come with Kaiku.
    static QVector<SmartPlaylist> builtins();
};
