#include "SyncKeys.h"

#include <QCryptographicHash>
#include <QMessageAuthenticationCode>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QSslCipher>
#include <QSslSocket>

namespace {

const char kAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"; // no I, L, O, U
constexpr int kCodeLength = 12;
const char kCipher[] = "ECDHE-PSK-CHACHA20-POLY1305";

QByteArray hmac(const QByteArray &key, const QByteArray &data)
{
    return QMessageAuthenticationCode::hash(data, key, QCryptographicHash::Sha256);
}

} // namespace

bool SyncKeys::usable()
{
    return QSslSocket::supportsSsl() && !QSslCipher(QLatin1String(kCipher)).isNull();
}

QSslConfiguration SyncKeys::tls()
{
    QSslConfiguration c;
    c.setProtocol(QSsl::TlsV1_2); // (Qt knows shared keys with the versions up to this one)
    // This one kind of connection and no other: only who has the key gets through the handshake, so there is no
    // certificate that could be checked.
    c.setCiphers(QList<QSslCipher>{QSslCipher(QLatin1String(kCipher))});
    c.setPeerVerifyMode(QSslSocket::VerifyNone);
    // every connection makes its own keys; nothing of them is kept for the next one
    c.setSslOption(QSsl::SslOptionDisableSessionTickets, true);
    c.setSslOption(QSsl::SslOptionDisableSessionSharing, true);
    c.setSslOption(QSsl::SslOptionDisableSessionPersistence, true);
    return c;
}

bool SyncKeys::proven(const QSslSocket &socket)
{
    return socket.isEncrypted() && socket.sessionCipher().name() == QLatin1String(kCipher) && socket.sessionProtocol() == QSsl::TlsV1_2;
}

QByteArray SyncKeys::connectionKey(const QByteArray &key, const QByteArray &greetings)
{
    return hmac(key, "kaiku sync tls" + QCryptographicHash::hash(greetings, QCryptographicHash::Sha256));
}

QByteArray SyncKeys::randomBytes(int n)
{
    QByteArray b(n, Qt::Uninitialized);
    QRandomGenerator *g = QRandomGenerator::system();
    for (int i = 0; i < n; ++i)
        b[i] = char(g->bounded(256));
    return b;
}

QString SyncKeys::newCode()
{
    QString s;
    for (int i = 0; i < kCodeLength; ++i)
        s += QLatin1Char(kAlphabet[QRandomGenerator::system()->bounded(32)]);
    return s;
}

QString SyncKeys::shownCode(const QString &code)
{
    QString s;
    for (int i = 0; i < code.size(); ++i) {
        if (i && i % 4 == 0)
            s += QLatin1Char('-');
        s += code.at(i);
    }
    return s;
}

QString SyncKeys::cleanCode(const QString &typed)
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

QByteArray SyncKeys::keyFromCode(const QString &code, const QByteArray &greetings)
{
    return QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, code.toLatin1(),
                                              QCryptographicHash::hash(greetings, QCryptographicHash::Sha256), 30000, kKeySize);
}

QByteArray SyncKeys::longTermKey(const QByteArray &codeKey)
{
    return hmac(codeKey, "kaiku sync long-term key");
}
