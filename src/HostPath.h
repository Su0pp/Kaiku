#pragma once

#include <QString>

// In the Flatpak, a folder picked in the file dialog arrives as /run/flatpak/doc/<id>/<name>, a stand-in made by the
// document portal. The same folder may be visible under its real path as well (inside ~/Music, say), and then the two
// do not look related. These tell what is behind a stand-in; every other path is returned as it is.
namespace HostPath {

// Where the folder or file really is, for showing and comparing. It may not be readable under that name in here.
QString real(const QString &path);

// The path to work with: the real one if this app can use it just as well, otherwise the stand-in.
QString usable(const QString &path);

// Is `path` the folder `folder` or something in it? Follows stand-ins and symbolic links.
bool isInside(const QString &path, const QString &folder);

} // namespace HostPath
