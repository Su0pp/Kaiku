#include "Autoplay.h"

#include "AppSettings.h"
#include "Library.h"
#include "Player.h"

#include <QRandomGenerator>
#include <QTimer>

#include <algorithm>

namespace {
constexpr int kSeeds = 5;             // how many of the last songs decide what fits
constexpr int kChoices = 12;          // one of the best ones, not always the same
constexpr qint64 kTogether = 30 * 60; // songs heard within half an hour of each other belong together
} // namespace

Autoplay::Autoplay(Player *player, Library *library, AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_player(player)
    , m_library(library)
    , m_settings(settings)
{
    connect(m_player, &Player::currentChanged, this, &Autoplay::schedule);
    connect(m_player, &Player::queueChanged, this, &Autoplay::schedule);
    connect(m_player, &Player::modesChanged, this, &Autoplay::schedule);
    connect(m_player, &Player::stateChanged, this, &Autoplay::schedule);
    connect(m_settings, &AppSettings::changed, this, &Autoplay::schedule);
}

void Autoplay::schedule()
{
    // not from inside the player's own signals: they come in the middle of a change to the queue
    if (m_pending)
        return;
    m_pending = true;
    QTimer::singleShot(0, this, [this] {
        m_pending = false;
        topUp();
    });
}

void Autoplay::topUp()
{
    if (!m_settings->autoplay() || !m_player->playing() || m_player->repeatMode() != Player::RepeatOff
        || m_player->queuePosition() < 0 || m_player->queuePosition() + 1 < m_player->queueLength())
        return;
    const Track next = m_library->trackById(pick());
    if (!next.isValid())
        return; // everything has been played: the queue ends
    m_added.append(next.id);
    if (m_added.size() > 100)
        m_added.removeFirst();
    m_player->enqueue({next});
}

QHash<qint64, double> Autoplay::scores(const QVector<Track> &library, const QVector<Track> &seeds,
                                       const QVector<Heard> &heard, const QSet<qint64> &skip)
{
    QHash<qint64, double> out;
    if (seeds.isEmpty())
        return out;

    // what the seeds are; the newest one counts most
    QHash<QString, double> artists, albums, genres;
    QHash<qint64, double> seedWeight;
    double years = 0, yearWeight = 0;
    for (int i = 0; i < seeds.size(); ++i) {
        const Track &t = seeds.at(i);
        const double w = double(i + 1) / double(seeds.size());
        for (const QString &a : t.artistNames())
            if (!a.isEmpty())
                artists[a] = std::max(artists.value(a), w);
        albums[t.albumKey()] = std::max(albums.value(t.albumKey()), w);
        const QString g = t.genre.trimmed().toCaseFolded();
        if (!g.isEmpty())
            genres[g] = std::max(genres.value(g), w);
        if (t.year > 0) {
            years += t.year * w;
            yearWeight += w;
        }
        seedWeight[t.id] = std::max(seedWeight.value(t.id), w);
    }

    // heard close to one of the seeds, how often
    QVector<Heard> order = heard;
    std::sort(order.begin(), order.end(), [](const Heard &a, const Heard &b) { return a.at < b.at; });
    QHash<qint64, double> together;
    for (int i = 0; i < order.size(); ++i) {
        const double w = seedWeight.value(order.at(i).trackId);
        if (w <= 0)
            continue;
        for (int step : {-1, 1})
            for (int k = i + step; k >= 0 && k < order.size() && std::abs(order.at(k).at - order.at(i).at) <= kTogether; k += step)
                together[order.at(k).trackId] += w;
    }

    for (const Track &t : library) {
        if (skip.contains(t.id))
            continue;
        double s = 0;
        double artist = 0;
        for (const QString &a : t.artistNames())
            artist = std::max(artist, artists.value(a));
        s += 3.0 * artist;
        s += 1.0 * albums.value(t.albumKey());
        s += 2.0 * genres.value(t.genre.trimmed().toCaseFolded());
        const double n = together.value(t.id);
        s += 4.0 * n / (n + 3.0); // a few times is a hint, often is a habit
        if (s <= 0)
            continue;
        if (yearWeight > 0 && t.year > 0 && std::abs(t.year - years / yearWeight) <= 3)
            s += 0.5;
        out.insert(t.id, s);
    }
    return out;
}

qint64 Autoplay::pick() const
{
    const QVector<Track> queue = m_player->queueInPlayOrder();
    QSet<qint64> skip(m_added.cbegin(), m_added.cend());
    for (const Track &t : queue)
        skip.insert(t.id);

    const QVector<Track> &all = m_library->tracks()->allTracks();
    QVector<Heard> heard;
    const auto plays = m_library->plays();
    heard.reserve(plays.size());
    for (const Database::Play &p : plays)
        heard.append({p.trackId, p.playedAt});

    const QHash<qint64, double> found = scores(all, queue.mid(std::max(0, int(queue.size()) - kSeeds)), heard, skip);
    QVector<QPair<double, qint64>> best;
    for (auto it = found.cbegin(); it != found.cend(); ++it)
        best.append({it.value() + (m_library->isFavorite(it.key()) ? 0.5 : 0.0) + QRandomGenerator::global()->generateDouble() * 0.5, it.key()});
    auto *rng = QRandomGenerator::global();
    if (best.isEmpty()) {
        // nothing goes with it (no tags, never played): any song that has not been on yet
        QVector<qint64> rest;
        for (const Track &t : all)
            if (!skip.contains(t.id))
                rest.append(t.id);
        return rest.isEmpty() ? 0 : rest.at(rng->bounded(int(rest.size())));
    }
    const int n = std::min(kChoices, int(best.size()));
    std::partial_sort(best.begin(), best.begin() + n, best.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    // one of the best, the better the likelier
    double sum = 0;
    for (int i = 0; i < n; ++i)
        sum += best.at(i).first;
    double at = rng->generateDouble() * sum;
    for (int i = 0; i < n; ++i) {
        at -= best.at(i).first;
        if (at <= 0)
            return best.at(i).second;
    }
    return best.at(0).second;
}
