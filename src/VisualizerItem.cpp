#include "VisualizerItem.h"
#include "CursorHider.h"

#include "CoverProvider.h"
#include "Player.h"
#include "SpectrumAnalyzer.h"

#include "VisualizerMesh.h"

#include <QPainter>
#include <QQuickPaintedItem>
#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGRendererInterface>
#include <QSGVertexColorMaterial>
#include <QPainterPath>
#include <QtQml>

#include <algorithm>
#include <cstring>
#include <cmath>

VisualizerItem::VisualizerItem(QQuickItem *parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
    setAntialiasing(true);
    m_timer.setInterval(16);
    connect(&m_timer, &QTimer::timeout, this, &VisualizerItem::tick);
    updateStops();
}

QObject *VisualizerItem::analyzer() const { return m_analyzer; }
QObject *VisualizerItem::player() const { return m_player; }

void VisualizerItem::setAnalyzer(QObject *a)
{
    auto *s = qobject_cast<SpectrumAnalyzer *>(a);
    if (s == m_analyzer)
        return;
    m_analyzer = s;
    emit analyzerChanged();
}

void VisualizerItem::setPlayer(QObject *p)
{
    auto *pl = qobject_cast<Player *>(p);
    if (pl == m_player)
        return;
    m_player = pl;
    m_basePos = -1;
    emit playerChanged();
}

QStringList VisualizerItem::styles()
{
    return {QStringLiteral("bars"), QStringLiteral("mirror"), QStringLiteral("segments"), QStringLiteral("caps"), QStringLiteral("wave"), QStringLiteral("mountains")};
}

QStringList VisualizerItem::palettes()
{
    return {QStringLiteral("mono"), QStringLiteral("cover"), QStringLiteral("aurora"), QStringLiteral("sunset"), QStringLiteral("ocean"),
            QStringLiteral("neon"), QStringLiteral("fire"), QStringLiteral("tokyo")};
}

QList<QColor> VisualizerItem::paletteColors(const QString &palette, const QColor &mono, const QColor &cover)
{
    if (palette == QLatin1String("cover")) {
        float h, s, v, a;
        cover.getHsvF(&h, &s, &v, &a);
        auto shifted = [&](float dh) {
            float hh = h + dh;
            hh -= std::floor(hh);
            return QColor::fromHsvF(hh, std::clamp(s * 0.9f + 0.1f, 0.35f, 1.0f), std::clamp(v * 0.5f + 0.5f, 0.7f, 1.0f));
        };
        return {shifted(-0.07f), shifted(0.0f), shifted(0.09f)};
    }
    if (palette == QLatin1String("aurora"))
        return {QColor("#4ade80"), QColor("#22d3ee"), QColor("#a78bfa")};
    if (palette == QLatin1String("sunset"))
        return {QColor("#fbbf24"), QColor("#fb7185"), QColor("#a855f7")};
    if (palette == QLatin1String("ocean"))
        return {QColor("#67e8f9"), QColor("#38bdf8"), QColor("#6366f1")};
    if (palette == QLatin1String("neon"))
        return {QColor("#f472b6"), QColor("#c084fc"), QColor("#22d3ee")};
    if (palette == QLatin1String("fire"))
        return {QColor("#fde047"), QColor("#fb923c"), QColor("#ef4444")};
    if (palette == QLatin1String("tokyo"))
        return {QColor("#7aa2f7"), QColor("#bb9af7"), QColor("#f7768e")};
    return {mono, mono, mono};
}

QColor VisualizerItem::coverColour(const QImage &img)
{
    if (img.isNull())
        return QColor(122, 162, 247);
    const QImage small = img.scaled(24, 24, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    double r = 0, g = 0, b = 0, wsum = 0;
    for (int y = 0; y < small.height(); ++y)
        for (int x = 0; x < small.width(); ++x) {
            const QColor c = small.pixelColor(x, y);
            const double w = 0.05 + c.hsvSaturationF() * c.valueF() * c.valueF(); // lively and bright pixels count most
            r += c.redF() * w;
            g += c.greenF() * w;
            b += c.blueF() * w;
            wsum += w;
        }
    return wsum > 0 ? QColor::fromRgbF(r / wsum, g / wsum, b / wsum) : QColor(122, 162, 247);
}

void VisualizerItem::updateStops()
{
    m_stops = paletteColors(m_palette, m_color, m_cover);
}

QVariantList VisualizerItem::colors() const
{
    QVariantList l;
    for (const QColor &c : m_stops)
        l << c;
    return l;
}

QColor VisualizerItem::at(qreal t) const
{
    if (m_stops.size() < 3)
        return m_color;
    t = std::clamp<qreal>(t, 0, 1);
    const QColor &a = t < 0.5 ? m_stops[0] : m_stops[1];
    const QColor &b = t < 0.5 ? m_stops[1] : m_stops[2];
    const qreal k = t < 0.5 ? t * 2 : (t - 0.5) * 2;
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * k, a.greenF() + (b.greenF() - a.greenF()) * k,
                            a.blueF() + (b.blueF() - a.blueF()) * k, 1.0);
}

void VisualizerItem::setStyle(const QString &s)
{
    if (s == m_style || !styles().contains(s))
        return;
    m_style = s;
    emit styleChanged();
    touch();
}

void VisualizerItem::setPaletteName(const QString &p)
{
    if (p == m_palette || !palettes().contains(p))
        return;
    m_palette = p;
    updateStops();
    emit paletteChanged();
    touch();
}

void VisualizerItem::setCoverId(qint64 id)
{
    if (id == m_coverId)
        return;
    m_coverId = id;
    QSize size;
    CoverProvider provider;
    m_cover = coverColour(id >= 0 ? provider.requestImage(QString::number(id), &size, QSize(48, 48)) : QImage());
    updateStops();
    emit coverIdChanged();
    emit paletteChanged();
    touch();
}

void VisualizerItem::setColor(const QColor &c)
{
    if (c == m_color)
        return;
    m_color = c;
    updateStops();
    emit colorChanged();
    touch();
}

void VisualizerItem::holdLevels(const QVariantList &levels)
{
    m_frozen = true;
    for (int i = 0; i < int(m_level.size()); ++i) {
        m_level[i] = i < levels.size() ? std::clamp(levels[i].toFloat(), 0.0f, 1.0f) : 0.0f;
        m_cap[i] = std::min(1.0f, m_level[i] + 0.06f);
    }
    touch();
}

void VisualizerItem::setRunning(bool on)
{
    if (m_running == on)
        return;
    m_running = on;
    if (on)
        m_timer.start();
    else
        m_timer.stop();
    emit runningChanged();
}

qint64 VisualizerItem::playbackPosition()
{
    if (!m_player)
        return 0;
    const qint64 reported = m_player->position();
    // Player reports every 100 ms: between two reports, keep counting ourselves
    if (reported != m_basePos) {
        m_basePos = reported;
        m_sinceBase.restart();
    }
    return reported + (m_player->playing() ? std::min<qint64>(m_sinceBase.elapsed(), 150) : 0);
}

void VisualizerItem::tick()
{
    constexpr int n = Spectrum::kBands;
    if (m_frozen)
        return;
    float target[n] = {};
    if (m_analyzer && m_player && m_player->hasCurrent() && m_player->playing())
        m_analyzer->levelsAt(playbackPosition(), target);

    float peak = 0;
    for (int i = 0; i < n; ++i) {
        // a little shaping so quiet detail is visible and the loudest bars do not just sit at the top
        const float t = std::pow(target[i], 1.35f);
        const float rate = t > m_level[i] ? 0.55f : 0.12f; // quick attack, slow release
        m_level[i] += (t - m_level[i]) * rate;
        m_cap[i] = std::max(m_level[i], m_cap[i] - 0.010f); // the cap falls slowly behind a falling bar
        peak = std::max(peak, m_level[i]);
    }
    if (std::abs(peak - m_peak) > 0.001) {
        m_peak = peak;
        emit peakChanged();
    }
    touch();
}

void VisualizerItem::paintTo(QPainter *p, qreal w, qreal h)
{
    constexpr int n = Spectrum::kBands;
    if (w < 2 || h < 2)
        return;
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(Qt::NoPen);

    const bool mono = m_palette == QLatin1String("mono");
    const qreal alpha = mono ? m_color.alphaF() : 0.85;
    const qreal slot = w / n;
    const qreal bar = std::max<qreal>(2.0, slot * 0.62);
    auto colourOf = [&](int i, qreal a) {
        QColor c = mono ? m_color : at(qreal(i) / (n - 1));
        c.setAlphaF(std::clamp(a, 0.0, 1.0));
        return c;
    };
    // a bar from y0 (its base) up or down to y1, fading towards its base
    auto fillBar = [&](int i, qreal x, qreal width, qreal y0, qreal y1, qreal radius) {
        QLinearGradient g(0, y0, 0, y1);
        g.setColorAt(0.0, colourOf(i, alpha * 0.35));
        g.setColorAt(1.0, colourOf(i, alpha));
        p->setBrush(g);
        p->drawRoundedRect(QRectF(x, std::min(y0, y1), width, std::abs(y1 - y0)), radius, radius);
    };

    if (m_style == QLatin1String("bars")) {
        for (int i = 0; i < n; ++i) {
            const qreal bh = std::max<qreal>(bar, m_level[i] * h);
            const qreal x = i * slot + (slot - bar) / 2;
            // the bottom is drawn a bar-width below the edge so only the top is rounded
            QLinearGradient g(0, h, 0, h - bh);
            g.setColorAt(0.0, colourOf(i, alpha * 0.35));
            g.setColorAt(1.0, colourOf(i, alpha));
            p->setBrush(g);
            p->drawRoundedRect(QRectF(x, h - bh, bar, bh + bar), bar / 2, bar / 2);
        }
    } else if (m_style == QLatin1String("mirror")) {
        for (int i = 0; i < n; ++i) {
            const qreal half = std::max<qreal>(bar / 2, m_level[i] * h / 2);
            const qreal x = i * slot + (slot - bar) / 2;
            QLinearGradient g(0, h / 2, 0, h / 2 - half);
            g.setColorAt(0.0, colourOf(i, alpha * 0.6));
            g.setColorAt(1.0, colourOf(i, alpha));
            p->setBrush(g);
            p->drawRoundedRect(QRectF(x, h / 2 - half, bar, half), bar / 2, bar / 2);
            QLinearGradient g2(0, h / 2, 0, h / 2 + half);
            g2.setColorAt(0.0, colourOf(i, alpha * 0.6));
            g2.setColorAt(1.0, colourOf(i, alpha * 0.55));
            p->setBrush(g2);
            p->drawRoundedRect(QRectF(x, h / 2, bar, half), bar / 2, bar / 2);
        }
    } else if (m_style == QLatin1String("segments")) {
        const qreal seg = 6, gap = 3;
        for (int i = 0; i < n; ++i) {
            const qreal x = i * slot + (slot - bar) / 2;
            const int count = std::max(1, int(m_level[i] * h / (seg + gap)));
            for (int k = 0; k < count; ++k) {
                const qreal y = h - (k + 1) * (seg + gap) + gap;
                p->setBrush(colourOf(i, alpha * (0.45 + 0.55 * qreal(k) / std::max(1, count))));
                p->drawRoundedRect(QRectF(x, y, bar, seg), 1.5, 1.5);
            }
        }
    } else if (m_style == QLatin1String("caps")) {
        const qreal thin = std::max<qreal>(2.0, bar * 0.4);
        for (int i = 0; i < n; ++i) {
            const qreal x = i * slot + (slot - thin) / 2;
            const qreal bh = std::max<qreal>(thin, m_level[i] * h);
            fillBar(i, x, thin, h, h - bh, thin / 2);
            p->setBrush(colourOf(i, std::min(1.0, alpha + 0.1)));
            const qreal cy = h - std::max<qreal>(thin, m_cap[i] * h) - thin * 1.8;
            p->drawEllipse(QPointF(i * slot + slot / 2, std::max<qreal>(thin, cy)), thin * 0.9, thin * 0.9);
        }
    } else { // wave, mountains: a smooth line over the tops of the bars
        auto yAt = [&](int i, float scale) { return h - std::max<qreal>(2, std::clamp(m_level[i] * scale, 0.0f, 1.0f) * h); };
        auto curve = [&](float scale, qreal inset) {
            QPainterPath path;
            path.moveTo(0, h + inset);
            path.lineTo(0, yAt(0, scale));
            for (int i = 0; i < n - 1; ++i) {
                const QPointF a(i * slot + slot / 2, yAt(i, scale)), b((i + 1) * slot + slot / 2, yAt(i + 1, scale));
                const QPointF mid((a.x() + b.x()) / 2, (a.y() + b.y()) / 2);
                if (i == 0)
                    path.lineTo(a);
                path.quadTo(a, mid);
            }
            path.lineTo(w, yAt(n - 1, scale));
            path.lineTo(w, h + inset);
            path.closeSubpath();
            return path;
        };
        QLinearGradient across(0, 0, w, 0);
        for (int k = 0; k <= 4; ++k) {
            QColor c = mono ? m_color : at(k / 4.0);
            c.setAlphaF(mono ? std::min(1.0, m_color.alphaF() * 1.6) : 0.9);
            across.setColorAt(k / 4.0, c);
        }
        const bool filled = m_style == QLatin1String("mountains");
        if (filled) {
            // a darker, lower range behind
            QLinearGradient back(0, 0, w, 0);
            for (int k = 0; k <= 4; ++k) {
                QColor c = mono ? m_color : at(k / 4.0);
                c.setAlphaF(mono ? m_color.alphaF() * 0.5 : 0.35);
                back.setColorAt(k / 4.0, c);
            }
            p->setBrush(back);
            p->drawPath(curve(0.62f, 2));
            p->setBrush(across);
            p->drawPath(curve(1.0f, 2));
        } else {
            QLinearGradient soft(0, 0, w, 0);
            for (int k = 0; k <= 4; ++k) {
                QColor c = mono ? m_color : at(k / 4.0);
                c.setAlphaF(mono ? m_color.alphaF() * 0.35 : 0.22);
                soft.setColorAt(k / 4.0, c);
            }
            p->setBrush(soft);
            p->drawPath(curve(1.0f, 2));
            // the line itself: the same curve, drawn as an outline
            QPainterPath line;
            for (int i = 0; i < n; ++i) {
                const QPointF a(i * slot + slot / 2, yAt(i, 1.0f));
                if (i == 0) {
                    line.moveTo(0, a.y());
                    line.lineTo(a);
                } else {
                    const QPointF prev(( i - 1) * slot + slot / 2, yAt(i - 1, 1.0f));
                    line.quadTo(prev, QPointF((prev.x() + a.x()) / 2, (prev.y() + a.y()) / 2));
                }
            }
            line.lineTo(w, yAt(n - 1, 1.0f));
            p->setBrush(Qt::NoBrush);
            p->setPen(QPen(QBrush(across), 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->drawPath(line);
        }
    }
}

// The QPainter version lives in a child item that fills this one.
class VisualizerPainted : public QQuickPaintedItem
{
public:
    explicit VisualizerPainted(VisualizerItem *owner) : QQuickPaintedItem(owner), m_owner(owner)
    {
        setAntialiasing(true);
        setSize(owner->size());
    }
    void paint(QPainter *p) override { m_owner->paintTo(p, width(), height()); }

private:
    VisualizerItem *m_owner;
};

void VisualizerItem::touch()
{
    update();
    if (m_painted)
        m_painted->update();
}

void VisualizerItem::setPainted(bool on)
{
    m_wantPainted = on;
    const bool software = window() && window()->rendererInterface()
                          && window()->rendererInterface()->graphicsApi() == QSGRendererInterface::Software;
    on = on || software;
    if (on == (m_painted != nullptr))
        return;
    if (on) {
        m_painted = new VisualizerPainted(this);
    } else {
        delete m_painted;
        m_painted = nullptr;
    }
    emit paintedChanged();
    update();
}

void VisualizerItem::itemChange(ItemChange change, const ItemChangeData &value)
{
    QQuickItem::itemChange(change, value);
    if (change == ItemSceneChange && value.window)
        setPainted(m_wantPainted); // the software backend is only known once there is a window
}

void VisualizerItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (m_painted)
        m_painted->setSize(newGeometry.size());
}

QSGNode *VisualizerItem::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *node = static_cast<QSGGeometryNode *>(old);
    if (!node) {
        node = new QSGGeometryNode;
        auto *material = new QSGVertexColorMaterial;
        material->setFlag(QSGMaterial::Blending);
        node->setMaterial(material);
        node->setFlag(QSGNode::OwnsMaterial);
        auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0, 0, QSGGeometry::UnsignedShortType);
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geometry);
        node->setFlag(QSGNode::OwnsGeometry);
    }
    static thread_local VisualizerMesh mesh; // keeps its memory from frame to frame
    mesh.clear();
    if (!m_painted && width() >= 2 && height() >= 2)
        buildMesh(mesh, float(width()), float(height()));
    if (mesh.v.isEmpty()) {
        // never an empty geometry: the renderer drops such a node from its batches for good
        QSGGeometry::ColoredPoint2D nothing{};
        mesh.v.fill(nothing, 3);
        mesh.idx = {0, 1, 2};
    }
    QSGGeometry *g = node->geometry();
    g->allocate(int(mesh.v.size()), int(mesh.idx.size()));
    if (!mesh.v.isEmpty()) {
        std::memcpy(g->vertexData(), mesh.v.constData(), size_t(mesh.v.size()) * sizeof(QSGGeometry::ColoredPoint2D));
        std::memcpy(g->indexData(), mesh.idx.constData(), size_t(mesh.idx.size()) * sizeof(quint16));
    }
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

// The same drawing as paintTo(), as triangles.
void VisualizerItem::buildMesh(VisualizerMesh &mesh, float w, float h) const
{
    constexpr int n = Spectrum::kBands;
    const bool mono = m_palette == QLatin1String("mono");
    const float alpha = mono ? float(m_color.alphaF()) : 0.85f;
    const float slot = w / n;
    const float bar = std::max(2.0f, slot * 0.62f);
    auto rgba = [&](int i, float a) {
        const QColor c = mono ? m_color : at(qreal(i) / (n - 1));
        return Rgba{float(c.redF()), float(c.greenF()), float(c.blueF()), std::clamp(a, 0.0f, 1.0f)};
    };
    auto flat = [&](const Rgba &c, float y) { return VGrad{y, y + 1, c, c}; };

    if (m_style == QLatin1String("bars")) {
        for (int i = 0; i < n; ++i) {
            const float bh = std::max(bar, m_level[i] * h);
            const float x = i * slot + (slot - bar) / 2;
            mesh.roundedRect(x, h - bh, bar, bh, bar / 2, bar / 2, true, false, VGrad{h, h - bh, rgba(i, alpha * 0.35f), rgba(i, alpha)});
        }
    } else if (m_style == QLatin1String("mirror")) {
        for (int i = 0; i < n; ++i) {
            const float half = std::max(bar / 2, m_level[i] * h / 2);
            const float x = i * slot + (slot - bar) / 2;
            mesh.roundedRect(x, h / 2 - half, bar, half, bar / 2, bar / 2, true, true,
                             VGrad{h / 2, h / 2 - half, rgba(i, alpha * 0.6f), rgba(i, alpha)});
            mesh.roundedRect(x, h / 2, bar, half, bar / 2, bar / 2, true, true,
                             VGrad{h / 2, h / 2 + half, rgba(i, alpha * 0.6f), rgba(i, alpha * 0.55f)});
        }
    } else if (m_style == QLatin1String("segments")) {
        const float seg = 6, gap = 3;
        for (int i = 0; i < n; ++i) {
            const float x = i * slot + (slot - bar) / 2;
            const int count = std::max(1, int(m_level[i] * h / (seg + gap)));
            for (int k = 0; k < count; ++k) {
                const float y = h - (k + 1) * (seg + gap) + gap;
                mesh.roundedRect(x, y, bar, seg, 1.5f, 1.5f, true, true,
                                 flat(rgba(i, alpha * (0.45f + 0.55f * float(k) / std::max(1, count))), y));
            }
        }
    } else if (m_style == QLatin1String("caps")) {
        const float thin = std::max(2.0f, bar * 0.4f);
        for (int i = 0; i < n; ++i) {
            const float x = i * slot + (slot - thin) / 2;
            const float bh = std::max(thin, m_level[i] * h);
            mesh.roundedRect(x, h - bh, thin, bh, thin / 2, thin / 2, true, true, VGrad{h, h - bh, rgba(i, alpha * 0.35f), rgba(i, alpha)});
            const float cy = std::max(thin, h - std::max(thin, m_cap[i] * h) - thin * 1.8f);
            const float r = thin * 0.9f;
            mesh.roundedRect(i * slot + slot / 2 - r, cy - r, 2 * r, 2 * r, r, r, true, true, flat(rgba(i, std::min(1.0f, alpha + 0.1f)), cy));
        }
    } else { // wave, mountains
        auto yAt = [&](int i, float scale) { return h - std::max(2.0f, std::clamp(m_level[i] * scale, 0.0f, 1.0f) * h); };
        // the curve over the tops of the bars: a quadratic piece per pair of bars, sampled
        auto curve = [&](float scale) {
            QVector<QPointF> pts;
            auto quad = [&](QPointF a, QPointF c, QPointF b) {
                constexpr int steps = 6;
                for (int s = 1; s <= steps; ++s) {
                    const double t = double(s) / steps, u = 1 - t;
                    pts.append(u * u * a + 2 * u * t * c + t * t * b);
                }
            };
            auto P = [&](int i) { return QPointF(i * slot + slot / 2, yAt(i, scale)); };
            pts.append(QPointF(0, yAt(0, scale)));
            pts.append(P(0));
            QPointF cur = P(0);
            for (int i = 0; i < n - 1; ++i) {
                const QPointF a = P(i), b = P(i + 1);
                const QPointF mid((a.x() + b.x()) / 2, (a.y() + b.y()) / 2);
                quad(cur, a, mid);
                cur = mid;
            }
            pts.append(QPointF(w, yAt(n - 1, scale)));
            return pts;
        };
        auto across = [&](float alphaMono, float alphaPalette) {
            HGrad g;
            g.x0 = 0;
            g.x1 = w;
            for (int k = 0; k <= 4; ++k) {
                const QColor c = mono ? m_color : at(k / 4.0);
                g.c[k] = {float(c.redF()), float(c.greenF()), float(c.blueF()), std::clamp(mono ? alphaMono : alphaPalette, 0.0f, 1.0f)};
            }
            return g;
        };
        const float ma = float(m_color.alphaF());
        if (m_style == QLatin1String("mountains")) {
            mesh.fillUnder(curve(0.62f), h, across(ma * 0.5f, 0.35f));
            mesh.fillUnder(curve(1.0f), h, across(std::min(1.0f, ma * 1.6f), 0.9f));
        } else {
            const QVector<QPointF> top = curve(1.0f);
            mesh.fillUnder(top, h, across(ma * 0.35f, 0.22f));
            mesh.stroke(top, 3.0f, across(std::min(1.0f, ma * 1.6f), 0.9f));
        }
    }
}

void registerNativeTypes()
{
    qmlRegisterType<VisualizerItem>("Kaiku.Native", 1, 0, "Visualizer");
    qmlRegisterType<CursorHider>("Kaiku.Native", 1, 0, "CursorHider");
}
