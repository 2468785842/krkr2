#pragma once
// Digest utilities shared by the util_generic plug-in and its unit tests.
// The declarations below are engine independent so the digest layer can be
// tested without initializing TJS.

#include <cstddef>
#include <cstdint>
#include <string>

namespace UtilGeneric {

    // Lowercase hex SHA-256 of an arbitrary byte range.
    std::string Sha256Hex(const void *data, std::size_t length);

    // Lowercase hex SHA-256 of the UTF-16 code units encoded as little-endian
    // bytes. This is what the original util_generic.dll digested, so string
    // digests stay byte-compatible with scripts that derived resource names
    // from Digest.sha256.
    std::string Sha256HexUtf16(const char16_t *text, std::size_t length);

} // namespace UtilGeneric
