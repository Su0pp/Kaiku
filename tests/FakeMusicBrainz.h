#pragma once
// A tiny HTTP server that plays MusicBrainz and the Cover Art Archive for the tests.
#include <QByteArray>
#include <QHostAddress>
#include <QMap>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>
#include <functional>

class FakeMusicBrainz : public QObject
{
public:
    struct Request { QString path; QUrlQuery query; };
    QList<Request> requests;
    // path (without the query) -> {status, body}
    struct Reply { int status = 200; QByteArray body; QByteArray type = "application/json"; };
    QMap<QString, Reply> replies;
    // instead of the map, when the answer depends on the question
    std::function<Reply(const Request &)> handler;

    FakeMusicBrainz()
    {
        m_ok = m_server.listen(QHostAddress::LocalHost);
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = m_server.nextPendingConnection()) {
                connect(s, &QTcpSocket::readyRead, this, [this, s] {
                    const QList<QByteArray> first = s->readAll().split('\n').value(0).split(' ');
                    const QUrl u(QString::fromLatin1(first.value(1)));
                    requests.append({u.path(), QUrlQuery(u)});
                    Reply r = handler ? handler(requests.last()) : replies.value(u.path(), Reply{404, "{}", "application/json"});
                    s->write("HTTP/1.1 " + QByteArray::number(r.status) + " X\r\nContent-Type: " + r.type + "\r\nContent-Length: "
                             + QByteArray::number(r.body.size()) + "\r\nConnection: close\r\n\r\n" + r.body);
                    s->disconnectFromHost();
                });
            }
        });
    }
    bool ok() const { return m_ok; }
    QString api() const { return QStringLiteral("http://127.0.0.1:%1/ws/2").arg(m_server.serverPort()); }
    QString acoustid() const { return QStringLiteral("http://127.0.0.1:%1/acoustid").arg(m_server.serverPort()); }
    QString cover() const { return QStringLiteral("http://127.0.0.1:%1/cover").arg(m_server.serverPort()); }
    int count(const QString &pathPart) const
    {
        int n = 0;
        for (const Request &r : requests)
            n += r.path.contains(pathPart);
        return n;
    }

private:
    QTcpServer m_server;
    bool m_ok = false;
};

inline QByteArray fakeAcoustid()
{
    return R"J({"status":"ok","results":[
      {"id":"x","score":0.97,"recordings":[{"id":"r1","title":"Neon Rain","artists":[{"name":"Aurora Kite","joinphrase":""}],
        "releases":[{"id":"aaaa-1111","title":"Night Drive","country":"FI","date":{"year":2019},"track_count":3,"artists":[{"name":"Aurora Kite"}]},
                    {"id":"cccc-3333","title":"Singles","track_count":1}]}]},
      {"id":"y","score":0.3,"recordings":[{"id":"r9","releases":[{"id":"low-1","title":"Low score"}]}]}]})J";
}
// what the fake serves
inline QByteArray fakeReleaseSearch()
{
    return R"J({"releases":[
      {"id":"aaaa-1111","score":100,"title":"Night Drive","date":"2019-05-03","country":"FI","track-count":3,
       "artist-credit":[{"name":"Aurora Kite","joinphrase":""}]},
      {"id":"bbbb-2222","score":96,"title":"Night Drive (Deluxe)","date":"2020","country":"XW","track-count":5,
       "artist-credit":[{"name":"Aurora Kite","joinphrase":""}]}]})J";
}
inline QByteArray fakeRelease()
{
    return R"J({"id":"aaaa-1111","title":"Night Drive","date":"2019-05-03",
      "artist-credit":[{"name":"Aurora Kite","joinphrase":""}],
      "cover-art-archive":{"front":true},"release-group":{"id":"rg-1"},
      "genres":[{"name":"synth-pop","count":2},{"name":"electronic","count":5}],
      "media":[{"position":1,"track-count":3,"tracks":[
        {"position":1,"title":"Öinen ajo","length":2500,"artist-credit":[{"name":"Aurora Kite","joinphrase":" feat. "},{"name":"Vee","joinphrase":""}],
         "recording":{"id":"r1","length":2500}},
        {"position":2,"title":"Neon Rain","length":2600,"recording":{"id":"r2","title":"Neon Rain","artist-credit":[{"name":"Aurora Kite","joinphrase":""}]}},
        {"position":3,"title":"Afterglow","length":180000,"recording":{"id":"r3"}}]}]})J";
}
