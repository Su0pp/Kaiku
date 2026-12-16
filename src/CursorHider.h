#pragma once

#include <QObject>

// Hides the mouse cursor while `hidden` is true (the full-screen player does this when the
// mouse has been still for a while). It uses the application-wide override cursor, so it does not
// matter which button, link or lyric line is under the pointer; the cursor comes back as soon as
// `hidden` goes false, and when this object goes away.
class CursorHider : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool hidden READ hidden WRITE setHidden NOTIFY hiddenChanged)

public:
    explicit CursorHider(QObject *parent = nullptr) : QObject(parent) {}
    ~CursorHider() override { setHidden(false); }

    bool hidden() const { return m_hidden; }
    void setHidden(bool hidden);

signals:
    void hiddenChanged();

private:
    bool m_hidden = false;
};
