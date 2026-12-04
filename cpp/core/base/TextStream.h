#pragma once
#include "StorageIntf.h"

iTJSTextReadStream *TVPCreateTextStreamForRead(const ttstr &name,
                                               const ttstr &mode);
iTJSTextWriteStream *TVPCreateTextStreamForWrite(const ttstr &name,
                                                 const ttstr &mode);

std::string checkTextEncoding(const void *buf, size_t size,
                              std::uint8_t &bomSize);

void TVPSetDefaultReadEncoding(const ttstr &encoding);

// -readencoding=<name>: the encoding is part of the game's configuration, so
// files without a BOM must be decoded with it instead of guessing. Auto
// detection reads mostly-ASCII files (a .stand or .ks with one Japanese
// literal) as ASCII/UTF-8 and turns every Japanese string into mojibake.
void TVPForceReadEncoding(const ttstr &encoding);

const tjs_char *TVPGetDefaultReadEncoding();