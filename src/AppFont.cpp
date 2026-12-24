#include "AppFont.h"

#include <QFontDatabase>
#include <QString>

void AppFont::ensure()
{
    if (QFontDatabase::hasFamily(QStringLiteral("Google Sans")))
        return;
    for (const char *style : {"Regular", "Medium", "Bold"})
        if (QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/GoogleSans-%1.ttf").arg(QLatin1String(style))) < 0)
            qWarning("kaiku: the %s font could not be loaded", style);
}
