#pragma once

#include <QByteArray>
#include <QString>

// The protection of a connection between two paired devices. Both know the same 32-byte key (from pairing); what
// they say to each other is unreadable to others on the network and cannot be changed, repeated or reordered.
//
// Qt for Android comes without OpenSSL, so this is not TLS. Messages use HMAC and nothing else: HMAC-SHA512 over a
// counter makes the key stream, HMAC-SHA256 over the whole message the seal (encrypt, then authenticate). Each
// connection has its own keys, made from the long-term key and the random numbers of both sides, and each
// direction has its own.
class SyncChannel
{
public:
    static constexpr int kKeySize = 32;
    static constexpr int kNonceSize = 24;

    SyncChannel() = default;
    // `greetings` = both greeting messages as they went over the wire (they hold the random numbers)
    SyncChannel(const QByteArray &key, const QByteArray &greetings, bool outgoing);

    QByteArray seal(const QByteArray &plain);
    // Null (not just empty) if it was not sealed by the other side, or not in this order.
    QByteArray open(const QByteArray &sealed);

    // The same for the pieces of a music file: ChaCha20 instead of the HMAC stream, which would keep a phone busy
    // for longer than the network does. The seal is the same kind, and so is the counter (the two kinds of messages
    // are one sequence), but one can not pass for the other.
    QByteArray sealData(const QByteArray &plain);
    QByteArray openData(const QByteArray &sealed);
    // RFC 8439, 2.4 (public for the test with the numbers from there)
    static QByteArray chacha20(const QByteArray &key, const QByteArray &nonce, quint32 counter, QByteArray data);

    static QByteArray randomBytes(int n);
    // The code typed to pair: 12 characters without look-alikes (60 random bits), shown in groups of 4.
    static QString newCode();
    static QString shownCode(const QString &code);
    // What was typed, as the code would be: case, spaces, dashes and look-alikes do not matter. Empty = not a code.
    static QString cleanCode(const QString &typed);
    // Slow on purpose, so that guessing codes from a recorded connection is hopeless.
    static QByteArray keyFromCode(const QString &code, const QByteArray &greetings);
    static QByteArray longTermKey(const QByteArray &codeKey);

private:
    static QByteArray crypt(const QByteArray &key, quint64 counter, const QByteArray &data);

    QByteArray m_sendKey, m_sendSeal, m_receiveKey, m_receiveSeal, m_sendData, m_receiveData;
    quint64 m_sent = 0;
    quint64 m_received = 0;
};
