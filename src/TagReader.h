#pragma once

#include "Track.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

// Thin wrapper around TagLib. Everything here is safe to call from any thread.
namespace TagReader {

// File extensions (lower case, no dot) that the scanner picks up.
const QStringList &supportedExtensions();

// Fills the metadata fields of `out` (not the id). Returns false if TagLib
// cannot open the file as audio.
bool read(const QString &path, Track &out);

// Raw bytes of the embedded front cover (Opus/Vorbis/FLAC pictures, MP4 covr,
// ID3 APIC). Empty if the file has none.
QByteArray embeddedCover(const QString &path);

// Path of a cover.jpg / folder.png style image next to the file, or empty.
QString folderCover(const QString &path);

} // namespace TagReader
