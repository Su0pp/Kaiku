#pragma once

#include "Track.h"

#include <QString>

namespace CoverCache {

// file:// URL of an image file holding the track's cover art, suitable for
// MPRIS' mpris:artUrl. Embedded art is written once into the user cache
// directory (named after a hash of the image, so a whole album shares one
// file). Returns an empty string if the track has no cover.
QString artUrl(const Track &track);

} // namespace CoverCache
