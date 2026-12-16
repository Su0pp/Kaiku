#include "PublishChallenge.h"

#include <QByteArray>
#include <QCryptographicHash>

#include <cstring>
#include <thread>
#include <vector>

namespace {

// the target as 32 bytes, big-endian (shorter values count as numbers: zeros in front); empty when not hex
QByteArray targetBytes(const QString &hex)
{
    QString h = hex.trimmed();
    if (h.isEmpty() || h.size() > 64)
        return {};
    if (h.size() % 2)
        h.prepend(QLatin1Char('0'));
    const QByteArray raw = QByteArray::fromHex(h.toLatin1());
    if (raw.size() * 2 != h.size())
        return {};
    return QByteArray(32 - raw.size(), '\0') + raw;
}

bool belowOrEqual(const QByteArray &digest, const QByteArray &target)
{
    return std::memcmp(digest.constData(), target.constData(), 32) <= 0;
}

} // namespace

bool PublishChallenge::check(const QString &prefix, qint64 nonce, const QString &targetHex)
{
    const QByteArray target = targetBytes(targetHex);
    if (target.isEmpty() || nonce < 0)
        return false;
    const QByteArray digest = QCryptographicHash::hash(prefix.toUtf8() + QByteArray::number(nonce), QCryptographicHash::Sha256);
    return belowOrEqual(digest, target);
}

qint64 PublishChallenge::solve(const QString &prefix, const QString &targetHex, const std::atomic_bool *cancel, int threads)
{
    const QByteArray target = targetBytes(targetHex);
    if (target.isEmpty())
        return -1;
    if (threads <= 0)
        threads = int(std::thread::hardware_concurrency());
    threads = qBound(1, threads, 16);

    const QByteArray head = prefix.toUtf8();
    std::atomic<qint64> found{-1};
    auto work = [&](int first) {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        for (qint64 nonce = first, n = 0; found.load(std::memory_order_relaxed) < 0; nonce += threads, ++n) {
            if ((n & 0x3FFF) == 0 && cancel && cancel->load())
                return;
            hash.reset();
            hash.addData(head);
            hash.addData(QByteArray::number(nonce));
            if (belowOrEqual(hash.result(), target)) {
                qint64 none = -1;
                found.compare_exchange_strong(none, nonce);
                return;
            }
        }
    };
    std::vector<std::thread> pool;
    for (int t = 1; t < threads; ++t)
        pool.emplace_back(work, t);
    work(0);
    for (std::thread &t : pool)
        t.join();
    return found.load();
}
