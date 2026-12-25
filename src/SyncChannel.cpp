#include "SyncChannel.h"

#include <QCryptographicHash>
#include <QMessageAuthenticationCode>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QtEndian>
#include <algorithm>

namespace {

const char kAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"; // no I, L, O, U
constexpr int kCodeLength = 12;
constexpr int kSealSize = 32;

QByteArray hmac(const QByteArray &key, const QByteArray &data)
{
    return QMessageAuthenticationCode::hash(data, key, QCryptographicHash::Sha256);
}

QByteArray number(quint64 n)
{
    QByteArray b(8, Qt::Uninitialized);
    qToBigEndian(n, b.data());
    return b;
}

bool same(const QByteArray &a, const QByteArray &b) // takes as long whether the first or the last byte differs
{
    if (a.size() != b.size())
        return false;
    uchar diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        diff |= uchar(a.at(i)) ^ uchar(b.at(i));
    return diff == 0;
}

} // namespace

SyncChannel::SyncChannel(const QByteArray &key, const QByteArray &greetings, bool outgoing)
{
    const QByteArray session = hmac(key, "kaiku sync session" + QCryptographicHash::hash(greetings, QCryptographicHash::Sha256));
    const QByteArray outKey = hmac(session, "caller, stream"), outSeal = hmac(session, "caller, seal");
    const QByteArray inKey = hmac(session, "answerer, stream"), inSeal = hmac(session, "answerer, seal");
    m_sendKey = outgoing ? outKey : inKey;
    m_sendSeal = outgoing ? outSeal : inSeal;
    m_receiveKey = outgoing ? inKey : outKey;
    m_receiveSeal = outgoing ? inSeal : outSeal;
    const QByteArray outData = hmac(session, "caller, data"), inData = hmac(session, "answerer, data");
    m_sendData = outgoing ? outData : inData;
    m_receiveData = outgoing ? inData : outData;
}

QByteArray SyncChannel::crypt(const QByteArray &key, quint64 counter, const QByteArray &data)
{
    QByteArray out = data;
    const QByteArray message = number(counter);
    char *p = out.data();
    quint64 block = 0;
    for (qsizetype at = 0; at < out.size(); ++block) {
        const QByteArray stream = QMessageAuthenticationCode::hash(message + number(block), key, QCryptographicHash::Sha512);
        for (qsizetype i = 0; i < stream.size() && at < out.size(); ++i, ++at)
            p[at] ^= stream.at(i);
    }
    return out;
}

QByteArray SyncChannel::chacha20(const QByteArray &key, const QByteArray &nonce, quint32 counter, QByteArray data)
{
    if (key.size() != 32 || nonce.size() != 12)
        return {};
    quint32 start[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574};
    for (int i = 0; i < 8; ++i)
        start[4 + i] = qFromLittleEndian<quint32>(key.constData() + 4 * i);
    for (int i = 0; i < 3; ++i)
        start[13 + i] = qFromLittleEndian<quint32>(nonce.constData() + 4 * i);
    const auto turn = [](quint32 v, int n) { return (v << n) | (v >> (32 - n)); };
    char *p = data.data();
    for (qsizetype at = 0; at < data.size(); at += 64) {
        start[12] = counter++;
        quint32 x[16];
        std::copy(std::begin(start), std::end(start), x);
        const auto quarter = [&](int a, int b, int c, int d) {
            x[a] += x[b]; x[d] = turn(x[d] ^ x[a], 16);
            x[c] += x[d]; x[b] = turn(x[b] ^ x[c], 12);
            x[a] += x[b]; x[d] = turn(x[d] ^ x[a], 8);
            x[c] += x[d]; x[b] = turn(x[b] ^ x[c], 7);
        };
        for (int round = 0; round < 10; ++round) {
            quarter(0, 4, 8, 12); quarter(1, 5, 9, 13); quarter(2, 6, 10, 14); quarter(3, 7, 11, 15);
            quarter(0, 5, 10, 15); quarter(1, 6, 11, 12); quarter(2, 7, 8, 13); quarter(3, 4, 9, 14);
        }
        uchar stream[64];
        for (int i = 0; i < 16; ++i)
            qToLittleEndian(x[i] + start[i], stream + 4 * i);
        const qsizetype n = std::min<qsizetype>(64, data.size() - at);
        for (qsizetype i = 0; i < n; ++i)
            p[at + i] ^= char(stream[i]);
    }
    return data;
}

QByteArray SyncChannel::sealData(const QByteArray &plain)
{
    const QByteArray n = number(m_sent++);
    const QByteArray body = chacha20(m_sendData, QByteArray(4, '\0') + n, 0, plain);
    QMessageAuthenticationCode mac(QCryptographicHash::Sha256, m_sendSeal);
    mac.addData("data");
    mac.addData(n);
    mac.addData(body);
    return body + mac.result();
}

QByteArray SyncChannel::openData(const QByteArray &sealed)
{
    if (m_receiveData.isEmpty() || sealed.size() <= kSealSize)
        return {};
    const QByteArray n = number(m_received);
    const QByteArray body = sealed.left(sealed.size() - kSealSize);
    QMessageAuthenticationCode mac(QCryptographicHash::Sha256, m_receiveSeal);
    mac.addData("data");
    mac.addData(n);
    mac.addData(body);
    if (!same(mac.result(), sealed.right(kSealSize)))
        return {};
    ++m_received;
    return chacha20(m_receiveData, QByteArray(4, '\0') + n, 0, body);
}

QByteArray SyncChannel::seal(const QByteArray &plain)
{
    const quint64 n = m_sent++;
    const QByteArray body = crypt(m_sendKey, n, plain);
    return body + hmac(m_sendSeal, number(n) + body);
}

QByteArray SyncChannel::open(const QByteArray &sealed)
{
    if (m_receiveKey.isEmpty() || sealed.size() < kSealSize)
        return {};
    const QByteArray body = sealed.left(sealed.size() - kSealSize);
    if (!same(sealed.right(kSealSize), hmac(m_receiveSeal, number(m_received) + body)))
        return {};
    const QByteArray plain = crypt(m_receiveKey, m_received++, body);
    return plain.isNull() ? QByteArray("") : plain;
}

QByteArray SyncChannel::randomBytes(int n)
{
    QByteArray b(n, Qt::Uninitialized);
    QRandomGenerator *g = QRandomGenerator::system();
    for (int i = 0; i < n; ++i)
        b[i] = char(g->bounded(256));
    return b;
}

QString SyncChannel::newCode()
{
    QString s;
    for (int i = 0; i < kCodeLength; ++i)
        s += QLatin1Char(kAlphabet[QRandomGenerator::system()->bounded(32)]);
    return s;
}

QString SyncChannel::shownCode(const QString &code)
{
    QString s;
    for (int i = 0; i < code.size(); ++i) {
        if (i && i % 4 == 0)
            s += QLatin1Char('-');
        s += code.at(i);
    }
    return s;
}

QString SyncChannel::cleanCode(const QString &typed)
{
    QString s;
    for (QChar c : typed.toUpper()) {
        if (c == QLatin1Char('O'))
            c = QLatin1Char('0');
        else if (c == QLatin1Char('I') || c == QLatin1Char('L'))
            c = QLatin1Char('1');
        if (c.isSpace() || c == QLatin1Char('-'))
            continue;
        if (!QLatin1String(kAlphabet).contains(c))
            return {};
        s += c;
    }
    return s.size() == kCodeLength ? s : QString();
}

QByteArray SyncChannel::keyFromCode(const QString &code, const QByteArray &greetings)
{
    return QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, code.toLatin1(),
                                              QCryptographicHash::hash(greetings, QCryptographicHash::Sha256), 30000, kKeySize);
}

QByteArray SyncChannel::longTermKey(const QByteArray &codeKey)
{
    return hmac(codeKey, "kaiku sync long-term key");
}
