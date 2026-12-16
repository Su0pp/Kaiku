#include "CoverTheme.h"

#include "CoverProvider.h"
#include "Player.h"
#include "VisualizerItem.h"

#include <algorithm>

CoverTheme::CoverTheme(Player *player, QObject *parent) : QObject(parent), m_player(player)
{
    connect(m_player, &Player::currentChanged, this, &CoverTheme::update);
    update();
}

bool CoverTheme::tones(const QColor &cover, QColor *primary, QColor *container, QColor *tertiary)
{
    *primary = QColor("#7aa2f7");
    *container = QColor("#33467c");
    *tertiary = QColor("#bb9af7");
    float h, s, v, a;
    cover.getHsvF(&h, &s, &v, &a);
    if (!cover.isValid() || s < 0.12f || v < 0.12f || h < 0)
        return false; // grey, black or nothing: no colour to take
    const float sat = std::clamp(s, 0.38f, 0.75f);
    *primary = QColor::fromHsvF(h, sat, 0.97f);
    *container = QColor::fromHsvF(h, std::clamp(s * 0.75f, 0.30f, 0.60f), 0.46f);
    float t = h + 0.10f;
    t -= std::floor(t);
    *tertiary = QColor::fromHsvF(t, std::clamp(s, 0.35f, 0.60f), 0.97f);
    return true;
}

void CoverTheme::update()
{
    const qint64 id = m_player->currentHasCover() ? m_player->currentId() : -1;
    if (id == m_id)
        return;
    m_id = id;
    QColor primary, container, tertiary;
    bool fromCover = false;
    if (id >= 0) {
        QSize size;
        CoverProvider provider;
        const QImage img = provider.requestImage(QString::number(id), &size, QSize(48, 48));
        if (!img.isNull())
            fromCover = tones(VisualizerItem::coverColour(img), &primary, &container, &tertiary);
    }
    if (!fromCover)
        tones(QColor(), &primary, &container, &tertiary); // the standard colours
    if (primary == m_primary && container == m_container && tertiary == m_tertiary && fromCover == m_fromCover)
        return;
    m_primary = primary;
    m_container = container;
    m_tertiary = tertiary;
    m_fromCover = fromCover;
    emit changed();
}
