#pragma once

#include <QColor>
#include <QImage>
#include <QVariantList>
#include <QElapsedTimer>
#include <QPointer>
#include <QQuickItem>
#include <QQuickPaintedItem>
#include <QTimer>

#include <array>

class Player;
class SpectrumAnalyzer;

// Spectrum bars for the full-screen player. Reads the analysis frame for the
// current playback position (extrapolated between Player's 100 ms updates) and
// smooths it: bars jump up quickly and fall back slowly.
//
// Drawn as scene graph geometry (the GPU does the work, nothing is rasterised or uploaded each
// frame). Where the scene graph has no GPU (the software backend, the tests) or `painted` is
// set, a QPainter version of the same drawing is used instead.
class VisualizerMesh;
class VisualizerPainted;

class VisualizerItem : public QQuickItem
{
    Q_OBJECT
    Q_PROPERTY(QObject *analyzer READ analyzer WRITE setAnalyzer NOTIFY analyzerChanged)
    Q_PROPERTY(QObject *playback READ player WRITE setPlayer NOTIFY playerChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)
    // How the bars are drawn: bars, mirror, segments, caps, wave or mountains.
    Q_PROPERTY(QString style READ style WRITE setStyle NOTIFY styleChanged)
    // The colours: mono (the plain `color`), cover (from the song's cover), aurora, sunset, ocean, neon, fire or tokyo.
    Q_PROPERTY(QString paletteName READ paletteName WRITE setPaletteName NOTIFY paletteChanged)
    // The song whose cover gives the "cover" palette.
    Q_PROPERTY(qint64 coverId READ coverId WRITE setCoverId NOTIFY coverIdChanged)
    // The colour at the left, middle and right of the bars (for tests and the preview chips).
    Q_PROPERTY(QVariantList colors READ colors NOTIFY paletteChanged)
    // Redraw only while true (the full-screen player is open and playing).
    Q_PROPERTY(bool running READ running WRITE setRunning NOTIFY runningChanged)
    // Current bar heights 0..1, for tests.
    Q_PROPERTY(qreal peak READ peak NOTIFY peakChanged)
    // Draw with QPainter instead of geometry (always so on the software backend).
    Q_PROPERTY(bool painted READ painted WRITE setPainted NOTIFY paintedChanged)
    // Keep the bars exactly as they are (tests compare two ways of drawing them).
    Q_PROPERTY(bool frozen MEMBER m_frozen)

public:
    explicit VisualizerItem(QQuickItem *parent = nullptr);

    QObject *analyzer() const;
    void setAnalyzer(QObject *a);
    QObject *player() const;
    void setPlayer(QObject *p);
    QColor color() const { return m_color; }
    void setColor(const QColor &c);
    QString style() const { return m_style; }
    void setStyle(const QString &s);
    QString paletteName() const { return m_palette; }
    void setPaletteName(const QString &p);
    qint64 coverId() const { return m_coverId; }
    void setCoverId(qint64 id);
    QVariantList colors() const;
    static QStringList styles();
    static QStringList palettes();
    // The three colours of a palette ("cover" and "mono" need the arguments).
    static QList<QColor> paletteColors(const QString &palette, const QColor &mono, const QColor &cover);
    // The colour a cover is mostly known by: the average of its livelier pixels.
    static QColor coverColour(const QImage &img);
    bool running() const { return m_running; }
    void setRunning(bool on);
    qreal peak() const { return m_peak; }

    // Holds the bars at these heights (0..1, one per band; missing ones are 0) -- for tests.
    Q_INVOKABLE void holdLevels(const QVariantList &levels);
    bool painted() const { return m_painted != nullptr; }
    void setPainted(bool on);

    // The QPainter drawing of the current state.
    void paintTo(QPainter *painter, qreal w, qreal h);

signals:
    void analyzerChanged();
    void playerChanged();
    void colorChanged();
    void styleChanged();
    void paletteChanged();
    void coverIdChanged();
    void runningChanged();
    void peakChanged();
    void paintedChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    void tick();
    void touch(); // ask for a new frame, whichever way it is drawn
    void buildMesh(VisualizerMesh &mesh, float w, float h) const;
    QColor at(qreal t) const; // the palette at 0..1 across the bars
    void updateStops();
    qint64 playbackPosition();

    QPointer<SpectrumAnalyzer> m_analyzer;
    QPointer<Player> m_player;
    QColor m_color{255, 255, 255, 80};
    bool m_running = false;
    QTimer m_timer;
    std::array<float, 64> m_level{};
    qreal m_peak = 0;
    QString m_style = QStringLiteral("bars");
    QString m_palette = QStringLiteral("mono");
    qint64 m_coverId = -1;
    QColor m_cover{122, 162, 247};
    QList<QColor> m_stops;
    std::array<float, 64> m_cap{};

    VisualizerPainted *m_painted = nullptr;
    bool m_wantPainted = false;
    bool m_frozen = false;

    qint64 m_basePos = -1;
    QElapsedTimer m_sinceBase;
};

// Makes the item available as `import Kaiku.Native` -> Visualizer {}.
void registerNativeTypes();
