#pragma once

#include <QString>

#include <atomic>

// LRCLIB asks for a small proof of work before it takes an upload (so nobody can flood it): POST /request-challenge
// gives {"prefix", "target"}; the upload needs a nonce for which SHA-256(prefix + nonce written as a decimal number),
// read as a 256-bit number, is not above `target` (hex). The header X-Publish-Token is "<prefix>:<nonce>".
namespace PublishChallenge {

// Is `nonce` a solution?
bool check(const QString &prefix, qint64 nonce, const QString &targetHex);

// Looks for a nonce with `threads` threads (0 = one per core); -1 when `cancel` was set first (or the target is
// not hex). Takes seconds for LRCLIB's usual difficulty.
qint64 solve(const QString &prefix, const QString &targetHex, const std::atomic_bool *cancel, int threads = 0);

} // namespace PublishChallenge
