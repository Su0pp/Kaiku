#pragma once

#include <QString>
#include <QVariant>

// A small YAML reader for the subset that Lyricsfile uses: block mappings and
// sequences, plain / single-quoted / double-quoted scalars, literal (|) and
// folded (>) block scalars, simple flow sequences and mappings ([a, b], {a: 1}),
// comments. No anchors, tags, multi-document streams or complex keys.
//
// Mappings come back as QVariantMap, sequences as QVariantList, integers as
// qlonglong, true/false as bool, null/~ as an invalid QVariant, everything else
// as QString. On a syntax error the result is invalid and `error` says why.
namespace Yaml {

QVariant parse(const QString &text, QString *error = nullptr);

} // namespace Yaml
