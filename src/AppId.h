#pragma once

#include <QString>

// The name the desktop knows Kaiku by (desktop file, icon, Wayland app id, MPRIS DesktopEntry, notifications):
// "kaiku" normally, the Flatpak's application id (io.github.su0pp.Kaiku) when running as a Flatpak.
inline QString kaikuDesktopId()
{
    const QString flatpak = qEnvironmentVariable("FLATPAK_ID");
    return flatpak.isEmpty() ? QStringLiteral("kaiku") : flatpak;
}
