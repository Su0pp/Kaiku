#pragma once

#include <QByteArray>
#include <QSslConfiguration>
#include <QString>

class QSslSocket;

// The keys of two paired devices, and how a connection between them is protected: TLS 1.2 with a shared key and without
// certificates (ECDHE-PSK-CHACHA20-POLY1305). Both sides prove in the handshake that they have the key from pairing, and the
// traffic is encrypted with keys made for that one connection and then thrown away: who records it cannot read it later,
// not even with the key from pairing.
//
// The handshake comes after two greetings in the open (who is calling, what for, and a random number each). They go into
// the key of the connection, so that a changed greeting makes the handshake fail.
class SyncKeys
{
public:
    static constexpr int kKeySize = 32;
    static constexpr int kNonceSize = 24;

    static bool usable(); // false = this system's OpenSSL is missing or was built without shared keys
    static QSslConfiguration tls();
    // Is the handshake done, in the one way that proves that the other side has the key?
    static bool proven(const QSslSocket &socket);
    // `greetings` = both greeting messages as they went over the wire
    static QByteArray connectionKey(const QByteArray &key, const QByteArray &greetings);

    static QByteArray randomBytes(int n);
    // The code typed to pair: 12 characters without look-alikes (60 random bits), shown in groups of 4.
    static QString newCode();
    static QString shownCode(const QString &code);
    // What was typed, as the code would be: case, spaces, dashes and look-alikes do not matter. Empty = not a code.
    static QString cleanCode(const QString &typed);
    // Slow on purpose: guessing codes has to be hopeless.
    static QByteArray keyFromCode(const QString &code, const QByteArray &greetings);
    static QByteArray longTermKey(const QByteArray &codeKey);
};
