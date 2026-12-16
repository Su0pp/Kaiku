#include "Equalizer.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>

#include <algorithm>
#include <cmath>

namespace {

constexpr double kFreq[Equalizer::kBands] = {32, 64, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};

struct Builtin {
    const char *name;
    double bands[Equalizer::kBands];
    double preamp;
};

const Builtin kBuiltin[] = {
    {"Flat", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, 0},
    {"Bass boost", {6, 5, 4, 2, 0, 0, 0, 0, 0, 0}, 0},
    {"Bass cut", {-6, -5, -4, -2, 0, 0, 0, 0, 0, 0}, 0},
    {"Treble boost", {0, 0, 0, 0, 0, 1, 2, 4, 5, 6}, 0},
    {"Vocal", {-2, -2, -1, 1, 3, 4, 3, 1, 0, -1}, 0},
    {"Rock", {5, 4, 2, -1, -2, -1, 2, 4, 5, 5}, 0},
    {"Pop", {-1, 2, 4, 5, 3, 0, -1, -1, -1, -1}, 0},
    {"Jazz", {3, 2, 1, 2, -2, -2, 0, 1, 2, 3}, 0},
    {"Classical", {4, 3, 2, 2, -1, -1, 0, 2, 3, 4}, 0},
    {"Electronic", {5, 4, 1, 0, -2, 2, 1, 1, 4, 5}, 0},
    {"Loudness", {5, 3, 0, 0, -1, 0, -1, -3, 4, 2}, 0},
    {"Small speakers", {5, 5, 4, 3, 2, 0, -1, -2, -3, -3}, 0},
};

double clampDb(double v)
{
    return std::round(std::clamp(v, -Equalizer::kRange, Equalizer::kRange) * 10.0) / 10.0;
}

QJsonArray toJson(const double *b)
{
    QJsonArray a;
    for (int i = 0; i < Equalizer::kBands; ++i)
        a.append(b[i]);
    return a;
}

} // namespace

Equalizer::Equalizer(QObject *parent)
    : QObject(parent)
{
    m_settle.setSingleShot(true);
    m_settle.setInterval(60);
    connect(&m_settle, &QTimer::timeout, this, [this] { emit filterChanged(filter()); });

    QSettings s;
    m_enabled = s.value(QStringLiteral("eq/enabled"), false).toBool();
    const QStringList saved = s.value(QStringLiteral("eq/bands")).toStringList();
    for (int i = 0; i < kBands && i < saved.size(); ++i)
        m_bands[i] = clampDb(saved.at(i).toDouble());
    m_preamp = clampDb(s.value(QStringLiteral("eq/preamp"), 0.0).toDouble());
    m_preset = s.value(QStringLiteral("eq/preset"), QStringLiteral("Flat")).toString();
    loadCustom();
}

void Equalizer::loadCustom()
{
    m_custom.clear();
    const QJsonArray arr = QJsonDocument::fromJson(QSettings().value(QStringLiteral("eq/custom")).toString().toUtf8()).array();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        Preset p;
        p.name = o.value(QStringLiteral("name")).toString();
        const QJsonArray b = o.value(QStringLiteral("bands")).toArray();
        if (p.name.isEmpty() || b.size() != kBands)
            continue;
        for (int i = 0; i < kBands; ++i)
            p.bands[i] = clampDb(b.at(i).toDouble());
        p.preamp = clampDb(o.value(QStringLiteral("preamp")).toDouble());
        m_custom.append(p);
    }
}

void Equalizer::saveAll() const
{
    QSettings s;
    s.setValue(QStringLiteral("eq/enabled"), m_enabled);
    QStringList b;
    for (double v : m_bands)
        b << QString::number(v);
    s.setValue(QStringLiteral("eq/bands"), b);
    s.setValue(QStringLiteral("eq/preamp"), m_preamp);
    s.setValue(QStringLiteral("eq/preset"), m_preset);
    QJsonArray arr;
    for (const Preset &p : m_custom)
        arr.append(QJsonObject{{QStringLiteral("name"), p.name}, {QStringLiteral("bands"), toJson(p.bands)}, {QStringLiteral("preamp"), p.preamp}});
    s.setValue(QStringLiteral("eq/custom"), QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
}

void Equalizer::touch(bool byHand)
{
    if (byHand)
        m_preset.clear();
    saveAll();
    emit changed();
    m_settle.start();
}

void Equalizer::setEnabled(bool on)
{
    if (on == m_enabled)
        return;
    m_enabled = on;
    touch(false);
}

QVariantList Equalizer::bands() const
{
    QVariantList l;
    for (double v : m_bands)
        l << v;
    return l;
}

void Equalizer::setBand(int index, double db)
{
    if (index < 0 || index >= kBands)
        return;
    db = clampDb(db);
    if (db == m_bands[index])
        return;
    m_bands[index] = db;
    touch(true);
}

void Equalizer::setPreamp(double db)
{
    db = clampDb(db);
    if (db == m_preamp)
        return;
    m_preamp = db;
    touch(true);
}

QStringList Equalizer::labels() const
{
    QStringList l;
    for (double f : kFreq)
        l << (f >= 1000 ? QString::number(f / 1000, 'g', 3) + QLatin1Char('k') : QString::number(f));
    return l;
}

QVector<Equalizer::Preset> Equalizer::allPresets() const
{
    QVector<Preset> out;
    for (const Builtin &b : kBuiltin) {
        Preset p;
        p.name = QString::fromLatin1(b.name);
        p.builtin = true;
        std::copy(std::begin(b.bands), std::end(b.bands), p.bands);
        p.preamp = b.preamp;
        out.append(p);
    }
    out += m_custom;
    return out;
}

QVariantList Equalizer::presets() const
{
    QVariantList l;
    for (const Preset &p : allPresets()) {
        QVariantList b;
        for (double v : p.bands)
            b << v;
        l << QVariantMap{{QStringLiteral("name"), p.name}, {QStringLiteral("builtin"), p.builtin}, {QStringLiteral("bands"), b}, {QStringLiteral("preamp"), p.preamp}};
    }
    return l;
}

bool Equalizer::applyPreset(const QString &name)
{
    for (const Preset &p : allPresets()) {
        if (p.name.compare(name, Qt::CaseInsensitive) != 0)
            continue;
        std::copy(std::begin(p.bands), std::end(p.bands), m_bands);
        m_preamp = p.preamp;
        m_preset = p.name;
        touch(false);
        return true;
    }
    return false;
}

bool Equalizer::savePreset(const QString &name)
{
    const QString n = name.simplified();
    if (n.isEmpty() || n.size() > 40)
        return false;
    for (const Builtin &b : kBuiltin)
        if (n.compare(QString::fromLatin1(b.name), Qt::CaseInsensitive) == 0)
            return false;
    Preset p;
    p.name = n;
    std::copy(std::begin(m_bands), std::end(m_bands), p.bands);
    p.preamp = m_preamp;
    bool replaced = false;
    for (Preset &c : m_custom)
        if (c.name.compare(n, Qt::CaseInsensitive) == 0) {
            p.name = c.name; // keeps the spelling it had
            c = p;
            replaced = true;
        }
    if (!replaced)
        m_custom.append(p);
    m_preset = p.name;
    saveAll();
    emit presetsChanged();
    emit changed();
    return true;
}

bool Equalizer::deletePreset(const QString &name)
{
    for (int i = 0; i < m_custom.size(); ++i) {
        if (m_custom.at(i).name.compare(name, Qt::CaseInsensitive) != 0)
            continue;
        if (m_preset.compare(name, Qt::CaseInsensitive) == 0)
            m_preset.clear();
        m_custom.removeAt(i);
        saveAll();
        emit presetsChanged();
        emit changed();
        return true;
    }
    return false;
}

void Equalizer::reset()
{
    applyPreset(QStringLiteral("Flat"));
}

// The loudest boost is taken off the volume first, so a boosted song does not clip.
QString Equalizer::filter() const
{
    if (!m_enabled)
        return {};
    double top = 0;
    QStringList parts;
    for (int i = 0; i < kBands; ++i) {
        if (m_bands[i] == 0)
            continue;
        top = std::max(top, m_bands[i]);
        parts << QStringLiteral("equalizer=f=%1:t=o:w=1:g=%2").arg(kFreq[i]).arg(m_bands[i], 0, 'f', 1);
    }
    const double pre = m_preamp - top;
    if (pre != 0)
        parts.prepend(QStringLiteral("volume=%1dB").arg(pre, 0, 'f', 1));
    if (parts.isEmpty())
        return {};
    return QStringLiteral("lavfi=[%1]").arg(parts.join(QLatin1Char(',')));
}
