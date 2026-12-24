#include "UpdateChecker.h"

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QVersionNumber>

#ifndef KAIKU_VERSION
#define KAIKU_VERSION "dev"
#endif
#ifndef KAIKU_CHANNEL
#define KAIKU_CHANNEL ""
#endif
#ifndef KAIKU_COMMIT
#define KAIKU_COMMIT ""
#endif

namespace {
constexpr qint64 kEverySecs = 24 * 3600;

QVersionNumber number(QString v)
{
    if (v.startsWith(QLatin1Char('v'), Qt::CaseInsensitive))
        v.remove(0, 1);
    return QVersionNumber::fromString(v).normalized();
}
} // namespace

UpdateChecker::Build UpdateChecker::thisBuild()
{
    return {QStringLiteral(KAIKU_VERSION), QStringLiteral(KAIKU_CHANNEL), QStringLiteral(KAIKU_COMMIT), QFile::exists(QStringLiteral("/.flatpak-info"))};
}

UpdateChecker::UpdateChecker(const Build &build, QObject *parent) : QObject(parent), m_build(build)
{
    m_enabled = QSettings().value(QStringLiteral("updates/enabled"), true).toBool();
    connect(&m_timer, &QTimer::timeout, this, &UpdateChecker::checkIfDue);
    m_timer.start(60 * 60 * 1000);
}

bool UpdateChecker::newer(const QString &a, const QString &b)
{
    const QVersionNumber x = number(a), y = number(b);
    return !x.isNull() && !y.isNull() && x > y;
}

QString UpdateChecker::hint() const
{
    return m_build.flatpak ? tr("Run “flatpak update” to get it.") : QString();
}

QString UpdateChecker::current() const
{
    return m_build.channel.isEmpty() ? m_build.version
                                     : QStringLiteral("%1 (%2 %3)").arg(m_build.version, m_build.channel, m_build.commit.left(7));
}

void UpdateChecker::setEnabled(bool on)
{
    if (on == m_enabled)
        return;
    m_enabled = on;
    QSettings().setValue(QStringLiteral("updates/enabled"), on);
    if (!on) {
        if (m_reply)
            m_reply->abort();
        m_available = false;
        m_message.clear();
    }
    emit enabledChanged();
    emit changed();
    if (on)
        checkNow();
}

void UpdateChecker::checkIfDue()
{
    const qint64 last = QSettings().value(QStringLiteral("updates/checkedAt"), 0).toLongLong();
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (m_enabled && !m_available && (now - last >= kEverySecs || last > now))
        checkNow();
}

void UpdateChecker::checkNow()
{
    if (m_reply)
        return;
    QNetworkRequest req(QUrl(m_base + (m_build.channel == QLatin1String("nightly") ? QStringLiteral("/tags/nightly") : QStringLiteral("/latest"))));
    req.setRawHeader("User-Agent", "Kaiku/" KAIKU_VERSION " (https://github.com/Su0pp/Kaiku)");
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setTransferTimeout(15000);
    m_reply = m_net.get(req);
    connect(m_reply, &QNetworkReply::finished, this, &UpdateChecker::finished);
    m_message.clear();
    emit changed();
}

void UpdateChecker::finished()
{
    QNetworkReply *r = m_reply;
    m_reply = nullptr;
    r->deleteLater();
    const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (r->error() == QNetworkReply::OperationCanceledError && !m_enabled) {
        emit changed();
        return;
    }
    // 404: nothing has been released yet
    if (r->error() != QNetworkReply::NoError && status != 404) {
        m_message = tr("Couldn't reach GitHub.");
        emit changed();
        return; // tried again within the hour
    }
    QSettings s;
    s.setValue(QStringLiteral("updates/checkedAt"), QDateTime::currentSecsSinceEpoch());

    const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
    const bool nightly = m_build.channel == QLatin1String("nightly");
    const QString tag = o.value(QStringLiteral("tag_name")).toString();
    const QUrl page(o.value(QStringLiteral("html_url")).toString());
    // the workflow makes the nightly release from a commit and also names it in the text
    const QString commit = o.value(QStringLiteral("target_commitish")).toString();
    const bool isThis = commit == m_build.commit || o.value(QStringLiteral("body")).toString().contains(m_build.commit);
    const bool isNew = status == 200 && page.scheme() == QLatin1String("https") && page.host() == QLatin1String("github.com")
                       && (nightly ? !tag.isEmpty() && !m_build.commit.isEmpty() && !isThis : newer(tag, m_build.version));
    if (!isNew) {
        m_available = false;
        m_message = tr("This is the newest version.");
        emit changed();
        return;
    }
    m_id = nightly ? commit : tag;
    m_name = nightly ? tr("a new nightly build") : (tag.startsWith(QLatin1Char('v')) ? tag.mid(1) : tag);
    m_page = page;
    m_message = nightly ? tr("There is a new nightly build.") : tr("Kaiku %1 is out.").arg(m_name);
    m_available = s.value(QStringLiteral("updates/dismissed")).toString() != m_id;
    emit changed();
    if (m_available && s.value(QStringLiteral("updates/announced")).toString() != m_id) {
        s.setValue(QStringLiteral("updates/announced"), m_id);
        emit found(m_name);
    }
}

void UpdateChecker::dismiss()
{
    if (!m_available)
        return;
    QSettings().setValue(QStringLiteral("updates/dismissed"), m_id);
    m_available = false;
    emit changed();
}
