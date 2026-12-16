// Tag changes for many songs at once: find and replace in a field, numbering, tidying.
// Each works as a plan first (what would change, shown before anything is written), then as an apply.
#include "Library.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace {

struct Field {
    const char *key;
    QString Track::*member;
};

const Field kFields[] = {
    {"title", &Track::title},
    {"artist", &Track::artist},
    {"albumArtist", &Track::albumArtist},
    {"album", &Track::album},
    {"genre", &Track::genre},
};

const Field *fieldFor(const QString &key)
{
    for (const Field &f : kFields)
        if (key == QLatin1String(f.key))
            return &f;
    return nullptr;
}

// "the  quick  fox " -> "the quick fox"
QString collapsed(const QString &s)
{
    return s.simplified();
}

// Capitalises lower-case words (not small ones such as "of" and "the" inside the text, and nothing
// that already has a capital in it: "DJ", "iPhone", "McCartney"). A text that is all capitals is
// first made lower case. Letters after "-", "(", "/", "[" and quotes count as word starts.
QString titleCase(QString s)
{
    static const QSet<QString> small = {
        QStringLiteral("a"), QStringLiteral("an"), QStringLiteral("and"), QStringLiteral("as"), QStringLiteral("at"),
        QStringLiteral("but"), QStringLiteral("by"), QStringLiteral("for"), QStringLiteral("in"), QStringLiteral("nor"),
        QStringLiteral("of"), QStringLiteral("on"), QStringLiteral("or"), QStringLiteral("the"), QStringLiteral("to"),
        QStringLiteral("vs"), QStringLiteral("vs."), QStringLiteral("via"), QStringLiteral("feat"), QStringLiteral("feat."),
        QStringLiteral("ft"), QStringLiteral("ft."),
    };
    if (s != s.toLower() && s == s.toUpper())
        s = s.toLower();
    QStringList words = s.split(QLatin1Char(' '));
    // the first and last word that has any letters
    int first = -1, last = -1;
    for (int i = 0; i < words.size(); ++i) {
        bool letters = false;
        for (const QChar c : words.at(i))
            letters = letters || c.isLetter();
        if (letters) {
            if (first < 0)
                first = i;
            last = i;
        }
    }
    for (int i = 0; i < words.size(); ++i) {
        QString &w = words[i];
        if (w != w.toLower())
            continue; // has a capital already: leave it
        if (small.contains(w) && i != first && i != last)
            continue;
        bool start = true;
        for (int k = 0; k < w.size(); ++k) {
            const QChar c = w.at(k);
            if (start && c.isLetter()) {
                w[k] = c.toUpper();
                start = false;
            } else if (c == QLatin1Char('-') || c == QLatin1Char('(') || c == QLatin1Char('/') || c == QLatin1Char('[')
                       || c == QLatin1Char('"') || c == QChar(0x201C)) {
                start = true;
            } else if (c.isLetterOrNumber()) {
                start = false;
            }
        }
    }
    return words.join(QLatin1Char(' '));
}

} // namespace

QVariantMap Library::bulkTagPlan(const QVariantList &trackIds, const QVariantMap &op) const
{
    QVariantMap out;
    QVariantList changes;
    QSet<qint64> songs;
    out.insert(QStringLiteral("error"), QString());

    QVector<Track> tracks;
    for (const QVariant &v : trackIds) {
        const Track t = m_byId.value(v.toLongLong());
        if (t.isValid())
            tracks.append(t);
    }
    auto add = [&](const Track &t, const QString &field, const QString &was, const QString &now) {
        if (was == now)
            return;
        changes << QVariantMap{{QStringLiteral("id"), t.id},
                               {QStringLiteral("name"), t.displayTitle()},
                               {QStringLiteral("field"), field},
                               {QStringLiteral("old"), was},
                               {QStringLiteral("new"), now}};
        songs.insert(t.id);
    };

    const QString kind = op.value(QStringLiteral("kind")).toString();
    if (kind == QLatin1String("replace")) {
        const Field *f = fieldFor(op.value(QStringLiteral("field")).toString());
        const QString find = op.value(QStringLiteral("find")).toString();
        const QString with = op.value(QStringLiteral("replace")).toString();
        if (!f) {
            out.insert(QStringLiteral("error"), tr("Choose a field."));
        } else if (find.isEmpty()) {
            // nothing typed yet: nothing would change
        } else {
            const bool matchCase = op.value(QStringLiteral("matchCase")).toBool();
            const bool regex = op.value(QStringLiteral("regex")).toBool();
            QRegularExpression re(find, matchCase ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption);
            if (regex && !re.isValid()) {
                out.insert(QStringLiteral("error"), tr("That is not a valid pattern: %1").arg(re.errorString()));
            } else {
                for (const Track &t : std::as_const(tracks)) {
                    const QString was = t.*(f->member);
                    QString now = was;
                    if (regex)
                        now.replace(re, with); // \1 ... in the replacement are the pattern's groups
                    else
                        now.replace(find, with, matchCase ? Qt::CaseSensitive : Qt::CaseInsensitive);
                    add(t, QLatin1String(f->key), was, now.trimmed());
                }
            }
        }
    } else if (kind == QLatin1String("number")) {
        // 1, 2, 3 ... in the order given, starting again for every album
        QHash<QString, int> next;
        const int start = std::max(0, op.value(QStringLiteral("start"), 1).toInt());
        for (const Track &t : std::as_const(tracks)) {
            const QString key = t.albumKey() + QLatin1Char('|') + QString::number(t.discNo);
            const int n = next.value(key, start);
            next[key] = n + 1;
            add(t, QStringLiteral("trackNo"), t.trackNo > 0 ? QString::number(t.trackNo) : QString(), QString::number(n));
        }
    } else if (kind == QLatin1String("tidy")) {
        const QVariantList fields = op.value(QStringLiteral("fields")).toList();
        const bool spaces = op.value(QStringLiteral("spaces"), true).toBool();
        const QString letters = op.value(QStringLiteral("case"), QStringLiteral("none")).toString();
        for (const Track &t : std::as_const(tracks)) {
            for (const QVariant &fv : fields) {
                const Field *f = fieldFor(fv.toString());
                if (!f)
                    continue;
                const QString was = t.*(f->member);
                // an artist list "A; B" is tidied name by name
                QStringList parts = (f->member == &Track::artist || f->member == &Track::albumArtist)
                                        ? was.split(QLatin1Char(';')) : QStringList{was};
                for (QString &p : parts) {
                    if (spaces)
                        p = collapsed(p);
                    if (letters == QLatin1String("title"))
                        p = titleCase(p);
                    else if (letters == QLatin1String("upper"))
                        p = p.toUpper();
                    else if (letters == QLatin1String("lower"))
                        p = p.toLower();
                }
                const QString now = parts.join(spaces ? QStringLiteral("; ") : QStringLiteral(";"));
                add(t, QLatin1String(f->key), was, now);
            }
        }
    } else {
        out.insert(QStringLiteral("error"), tr("Unknown change."));
    }

    out.insert(QStringLiteral("changes"), changes);
    out.insert(QStringLiteral("songs"), int(songs.size()));
    out.insert(QStringLiteral("selected"), int(tracks.size()));
    return out;
}

QVariantMap Library::bulkTagApply(const QVariantList &trackIds, const QVariantMap &op)
{
    const QVariantMap plan = bulkTagPlan(trackIds, op);
    QVariantMap result{{QStringLiteral("written"), 0}, {QStringLiteral("error"), plan.value(QStringLiteral("error"))}};
    if (!plan.value(QStringLiteral("error")).toString().isEmpty())
        return result;
    // one edit per song, with every field that changes in it
    QHash<qint64, QVariantMap> edits;
    QList<qint64> order;
    for (const QVariant &cv : plan.value(QStringLiteral("changes")).toList()) {
        const QVariantMap c = cv.toMap();
        const qint64 id = c.value(QStringLiteral("id")).toLongLong();
        if (!edits.contains(id))
            order << id;
        edits[id].insert(c.value(QStringLiteral("field")).toString(), c.value(QStringLiteral("new")));
    }
    QVariantList items;
    for (qint64 id : std::as_const(order))
        items << QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("edit"), edits.value(id)}};
    if (items.isEmpty())
        return result;
    return saveTagsEach(items, {});
}
