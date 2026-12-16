#pragma once

#include <QObject>
#include <QTimer>
#include <QVariantList>

// A ten-band equalizer with a preamp. It only keeps the settings (and the saved presets) and turns them
// into an mpv audio filter string; Player applies that string to its mpv handles.
class Equalizer : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(QVariantList bands READ bands NOTIFY changed)      // dB per band, -12..12
    Q_PROPERTY(double preamp READ preamp WRITE setPreamp NOTIFY changed)
    Q_PROPERTY(QString preset READ preset NOTIFY changed)         // name of the preset in use, "" when changed by hand
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetsChanged) // [{name, builtin, bands, preamp}]
    Q_PROPERTY(QStringList labels READ labels CONSTANT)           // "32", "64" ... "16k"
    Q_PROPERTY(QString filter READ filter NOTIFY changed)         // what mpv gets; "" when nothing would change

public:
    static constexpr int kBands = 10;
    static constexpr double kRange = 12.0;

    explicit Equalizer(QObject *parent = nullptr);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    QVariantList bands() const;
    double preamp() const { return m_preamp; }
    void setPreamp(double db);
    QString preset() const { return m_preset; }
    QVariantList presets() const;
    QStringList labels() const;
    QString filter() const;

    Q_INVOKABLE void setBand(int index, double db);
    Q_INVOKABLE bool applyPreset(const QString &name);
    // Keeps the present settings under that name (a built-in name is not taken). False when the name is unusable.
    Q_INVOKABLE bool savePreset(const QString &name);
    Q_INVOKABLE bool deletePreset(const QString &name);
    Q_INVOKABLE void reset();

signals:
    void changed();
    void presetsChanged();
    // The filter to give mpv, a moment after the last change (a slider being dragged sends many).
    void filterChanged(const QString &filter);

private:
    struct Preset {
        QString name;
        bool builtin = false;
        double bands[kBands] = {};
        double preamp = 0;
    };
    void touch(bool byHand);
    void loadCustom();
    void saveAll() const;
    QVector<Preset> allPresets() const;

    bool m_enabled = false;
    double m_bands[kBands] = {};
    double m_preamp = 0;
    QString m_preset = QStringLiteral("Flat");
    QVector<Preset> m_custom;
    QTimer m_settle;
};
