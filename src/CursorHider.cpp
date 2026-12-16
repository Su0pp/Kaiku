#include "CursorHider.h"

#include <QCursor>
#include <QGuiApplication>

void CursorHider::setHidden(bool hidden)
{
    if (hidden == m_hidden)
        return;
    m_hidden = hidden;
    if (hidden)
        QGuiApplication::setOverrideCursor(QCursor(Qt::BlankCursor));
    else
        QGuiApplication::restoreOverrideCursor();
    emit hiddenChanged();
}
