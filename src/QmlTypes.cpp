#include "QmlTypes.h"

extern void qml_register_types_Kaiku_Native(); // made by the build from QmlTypes.h

namespace {
QHash<const QMetaObject *, QObject *> &objects()
{
    static QHash<const QMetaObject *, QObject *> all;
    return all;
}
} // namespace

void QmlObjects::init()
{
    // (kaiku_core is a static library: without somebody calling it the linker would leave the registration out)
    qml_register_types_Kaiku_Native();
}

void QmlObjects::put(const QMetaObject *type, QObject *object)
{
    objects().insert(type, object);
}

QObject *QmlObjects::find(const QMetaObject *type)
{
    QObject *o = objects().value(type);
    if (!o)
        qWarning("QML asks for %s, which nobody has set (QmlObjects::set)", type->className());
    return o;
}
