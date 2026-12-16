#pragma once

#include <QColor>
#include <QObject>

class Player;

// The app's accent colours taken from the cover of the song that plays: a bright tone for text and buttons, a dark
// one for the highlighted rows and a neighbouring hue for the second accent. Covers without colour (black and white,
// none) leave the Tokyo Night blue and purple. The surfaces stay as they are.
class CoverTheme : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QColor primary READ primary NOTIFY changed)
    Q_PROPERTY(QColor container READ container NOTIFY changed)
    Q_PROPERTY(QColor tertiary READ tertiary NOTIFY changed)
    Q_PROPERTY(bool fromCover READ fromCover NOTIFY changed) // false: the standard colours
public:
    explicit CoverTheme(Player *player, QObject *parent = nullptr);

    QColor primary() const { return m_primary; }
    QColor container() const { return m_container; }
    QColor tertiary() const { return m_tertiary; }
    bool fromCover() const { return m_fromCover; }

    // The three tones for a cover's average colour; false (and the standard colours) when it has too little colour.
    static bool tones(const QColor &cover, QColor *primary, QColor *container, QColor *tertiary);

signals:
    void changed();

private:
    void update();

    Player *m_player;
    qint64 m_id = -1;
    QColor m_primary{"#7aa2f7"}, m_container{"#33467c"}, m_tertiary{"#bb9af7"};
    bool m_fromCover = false;
};
