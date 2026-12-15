// AlphaMovie: .amv (AJPM) video with an alpha channel, decoded on the CPU
// and written frame by frame into a Layer.
//
// Ported from krkrsdl3 plugins/AlphaMovie.cpp (commit c774f5e; original
// AlphaMovie.dll by kaede-software, http://kaede-software.com/, whose
// bitstream format was reverse engineered in krkrsdl3). The entropy decoder
// and the 8x8 IDCT below are derived from the Independent JPEG Group's
// reference code (IJG); the IJG notice is kept in this file. zlib inflates
// the alpha_decode_attr == 2 container. Only the layer/stream access
// (LayerIntf.h) and the module binding (ncbind, TJS_W) were adapted.
// Upstream is distributed under the Kirikiri Z license, see
// docs/reference/plugins.md.
//
/*
 * jfdctint.c / jidctint.c / jdhuff.c notice (Independent JPEG Group)
 *
 * Copyright (C) 1991-1998, Thomas G. Lane.
 * This file is part of the Independent JPEG Group's software.
 * For conditions of distribution and use, see the accompanying README file.
 *
 * Permission is hereby granted to use, copy, modify, and distribute this
 * software and its documentation for any purpose and without fee or royalty,
 * provided that the above copyright notice and the following two paragraphs
 * appear in all copies of this software and that this copyright notice and
 * the following two paragraphs appear in all supporting documentation.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF THIRD PARTY
 * RIGHTS. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS INCLUDED IN THIS
 * NOTICE BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT OR CONSEQUENTIAL
 * DAMAGES, OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR
 * PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS
 * ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF
 * THIS SOFTWARE.
 */
#include "LayerIntf.h"
#include "MsgIntf.h"
#include "ncbind.hpp"
#include "RenderManager.h"
#include "StorageIntf.h"
#include "SysInitIntf.h"
#include "ScriptMgnIntf.h"
#include "tjsCommHead.h"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

typedef long JLONG;
typedef short JCOEF;
typedef JCOEF *JCOEFPTR;
typedef unsigned char JSAMPLE;
typedef JSAMPLE *JSAMPROW;
#define DCTSIZE 8
#define DCTSIZE2 64
const int jpeg_natural_order[DCTSIZE2 + 16] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
    63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63
};

struct BufferManager {
    uint32_t *buffer = nullptr;
    uint32_t bufferLen;

    int32_t bits_available;
    uint32_t bit_buffer;
    uint32_t *current_ptr;
    uint32_t *end_ptr;

    int32_t decodeUVStatus;
    int32_t decodeYStatus;

    BufferManager(tjs_uint8 *indata, tjs_uint32 inLen) {
        bufferLen = inLen / 4 + 1;

        buffer = new uint32_t[bufferLen];
        memcpy(buffer, indata, inLen);

        bit_buffer = ((uint32_t)buffer[0] << 24) | ((uint32_t)indata[1] << 16) |
            ((uint32_t)indata[2] << 8) | (uint32_t)indata[3];
        bits_available = 32;

        current_ptr = buffer;
        end_ptr = buffer + bufferLen;

        decodeUVStatus = 0;
        decodeYStatus = 0;
    }
    ~BufferManager() {
        if(buffer) {
            delete[] buffer;
        }
    }
};
const uint32_t BIT_MASKS[33] = {
    0x00000000, 0x00000001, 0x00000003, 0x00000007, // 0-3位
    0x0000000F, 0x0000001F, 0x0000003F, 0x0000007F, // 4-7位
    0x000000FF, 0x000001FF, 0x000003FF, 0x000007FF, // 8-11位
    0x00000FFF, 0x00001FFF, 0x00003FFF, 0x00007FFF, // 12-15位
    0x0000FFFF, 0x0001FFFF, 0x0003FFFF, 0x0007FFFF, // 16-19位
    0x000FFFFF, 0x001FFFFF, 0x003FFFFF, 0x007FFFFF, // 20-23位
    0x00FFFFFF, 0x01FFFFFF, 0x03FFFFFF, 0x07FFFFFF, // 24-27位
    0x0FFFFFFF, 0x1FFFFFFF, 0x3FFFFFFF, 0x7FFFFFFF, // 28-31位
    0xFFFFFFFF // 32位
};
struct _ExtHuffmanTable {
    int32_t extended_limits[20];
    int32_t extended_offsets[20];
    uint8_t extended_symbols[512];
} HuffmanTableEx[4];
struct _HuffmanTable {
    uint8_t base_symbols[512];
    uint16_t extended_values[512];
    uint8_t run_lengths[512];
    _ExtHuffmanTable *_ext;
} HuffmanTable[4];

// These compact specs are the authoritative GoldenTime-compatible Huffman
// sources. The runtime tables above are rebuilt from them in
// EnsureAlphaMovieTablesInitialized(), matching the original AlphaMovie.dll
// builder chain.
struct _CompactHuffmanSpec {
    uint8_t bits[16];
    uint8_t values[256];
    size_t value_count;
};

static const _CompactHuffmanSpec kJpegLumaAcSpec = {
    { 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05, 0x05, 0x04, 0x04,
      0x00, 0x00, 0x01, 0x7D },
    { 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06,
      0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xA1, 0x08,
      0x23, 0x42, 0xB1, 0xC1, 0x15, 0x52, 0xD1, 0xF0, 0x24, 0x33, 0x62, 0x72,
      0x82, 0x09, 0x0A, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28,
      0x29, 0x2A, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45,
      0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
      0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75,
      0x76, 0x77, 0x78, 0x79, 0x7A, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
      0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3,
      0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6,
      0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9,
      0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE1, 0xE2,
      0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF1, 0xF2, 0xF3, 0xF4,
      0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA },
    162
};

static const _CompactHuffmanSpec kJpegLumaDcSpec = {
    { 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00 },
    { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B },
    12
};

static const _CompactHuffmanSpec kJpegChromaAcSpec = {
    { 0x00, 0x02, 0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04, 0x04,
      0x00, 0x01, 0x02, 0x77 },
    { 0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41,
      0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91,
      0xA1, 0xB1, 0xC1, 0x09, 0x23, 0x33, 0x52, 0xF0, 0x15, 0x62, 0x72, 0xD1,
      0x0A, 0x16, 0x24, 0x34, 0xE1, 0x25, 0xF1, 0x17, 0x18, 0x19, 0x1A, 0x26,
      0x27, 0x28, 0x29, 0x2A, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44,
      0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,
      0x59, 0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74,
      0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
      0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A,
      0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4,
      0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7,
      0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA,
      0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF2, 0xF3, 0xF4,
      0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA },
    162
};

static const _CompactHuffmanSpec kJpegChromaDcSpec = {
    { 0x00, 0x03, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00 },
    { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B },
    11
};

static int16_t SignExtendJpegValue(int value, int bit_count) {
    if(bit_count == 0)
        return 0;

    int sign_bit = 1 << (bit_count - 1);
    if(value < sign_bit)
        return static_cast<int16_t>(value - ((1 << bit_count) - 1));

    return static_cast<int16_t>(value);
}

static size_t BuildHuffmanCodeLengths(const _CompactHuffmanSpec &spec,
                                      uint32_t *code_lengths) {
    size_t symbol_count = 0;
    for(int bit_length = 1; bit_length <= 16; ++bit_length) {
        uint8_t count = spec.bits[bit_length - 1];
        for(uint8_t index = 0; index < count && symbol_count < 256; ++index)
            code_lengths[symbol_count++] = static_cast<uint32_t>(bit_length);
    }
    return symbol_count;
}

static void BuildCanonicalHuffmanCodes(const _CompactHuffmanSpec &spec,
                                       size_t symbol_count, uint32_t *codes) {
    uint32_t code = 0;
    size_t value_index = 0;
    for(int bit_length = 1; bit_length <= 16 && value_index < symbol_count;
        ++bit_length) {
        uint8_t count = spec.bits[bit_length - 1];
        for(uint8_t code_index = 0;
            code_index < count && value_index < symbol_count; ++code_index) {
            codes[value_index++] = code++;
        }
        code <<= 1;
    }
}

static void BuildExtendedHuffmanTable(const _CompactHuffmanSpec &spec,
                                      size_t symbol_count,
                                      const uint32_t *codes,
                                      _ExtHuffmanTable &table) {
    for(int index = 0; index < 20; ++index) {
        table.extended_limits[index] = static_cast<int32_t>(0xBAADF00D);
        table.extended_offsets[index] = static_cast<int32_t>(0xBAADF00D);
    }

    memset(table.extended_symbols, 0, sizeof(table.extended_symbols));
    if(symbol_count > 0)
        memcpy(table.extended_symbols, spec.values, symbol_count);

    size_t value_index = 0;
    for(int bit_length = 1; bit_length <= 16; ++bit_length) {
        int count = spec.bits[bit_length - 1];
        if(count == 0) {
            table.extended_limits[bit_length] =
                static_cast<int32_t>(0xFFFFFFFF);
            continue;
        }

        if(value_index >= symbol_count)
            break;

        table.extended_offsets[bit_length] = static_cast<int32_t>(value_index) -
            static_cast<int32_t>(codes[value_index]);

        size_t next_value_index = value_index + static_cast<size_t>(count);
        if(next_value_index > symbol_count)
            next_value_index = symbol_count;

        table.extended_limits[bit_length] =
            static_cast<int32_t>(codes[next_value_index - 1]);
        value_index = next_value_index;
    }

    table.extended_limits[17] = 0x000FFFFF;
}

static void BuildFastHuffmanTable(const _CompactHuffmanSpec &spec,
                                  size_t symbol_count,
                                  const uint32_t *code_lengths,
                                  const uint32_t *codes, _HuffmanTable &table,
                                  _ExtHuffmanTable &ext_table) {
    memset(table.base_symbols, 0, sizeof(table.base_symbols));
    memset(table.extended_values, 0, sizeof(table.extended_values));
    memset(table.run_lengths, 0, sizeof(table.run_lengths));

    BuildExtendedHuffmanTable(spec, symbol_count, codes, ext_table);
    table._ext = &ext_table;

    for(size_t value_index = 0; value_index < symbol_count; ++value_index) {
        int bit_length = static_cast<int>(code_lengths[value_index]);
        if(bit_length < 1 || bit_length > 8)
            continue;

        uint32_t symbol = spec.values[value_index];
        uint32_t prefix = codes[value_index] << (9 - bit_length);
        uint32_t prefix_end = prefix + (1u << (9 - bit_length));
        int extra_bits = static_cast<int>(symbol & 0x0F);
        int filler_bits = 9 - bit_length - extra_bits;

        while(prefix < prefix_end && prefix < 512) {
            uint32_t fill_count = 1;
            int16_t base_value = 0;

            if(extra_bits != 0) {
                uint32_t amplitude_mask = (1u << extra_bits) - 1u;
                uint32_t amplitude_bits = 0;
                if(filler_bits >= 0) {
                    amplitude_bits = (prefix >> filler_bits) & amplitude_mask;
                    fill_count = 1u << filler_bits;
                } else {
                    amplitude_bits =
                        (prefix << (-filler_bits)) & amplitude_mask;
                }

                base_value = SignExtendJpegValue(
                    static_cast<int>(amplitude_bits), extra_bits);
            }

            uint8_t total_bits = static_cast<uint8_t>(bit_length + extra_bits);
            uint16_t stored_value = static_cast<uint16_t>(base_value);
            for(uint32_t fill_index = 0;
                fill_index < fill_count && prefix < 512;
                ++fill_index, ++prefix) {
                table.base_symbols[prefix] = total_bits;
                table.extended_values[prefix] = stored_value;
                table.run_lengths[prefix] = static_cast<uint8_t>(symbol);
            }
        }
    }
}

static void InitializeHuffmanTable(const _CompactHuffmanSpec &spec,
                                   _HuffmanTable &table,
                                   _ExtHuffmanTable &ext_table) {
    uint32_t code_lengths[256] = {};
    uint32_t codes[256] = {};

    size_t symbol_count = BuildHuffmanCodeLengths(spec, code_lengths);
    if(symbol_count > spec.value_count)
        symbol_count = spec.value_count;

    BuildCanonicalHuffmanCodes(spec, symbol_count, codes);
    BuildFastHuffmanTable(spec, symbol_count, code_lengths, codes, table,
                          ext_table);
}

static void EnsureAlphaMovieTablesInitialized() {
    static bool initialized = false;
    if(initialized)
        return;

    InitializeHuffmanTable(kJpegChromaDcSpec, HuffmanTable[0],
                           HuffmanTableEx[0]);
    InitializeHuffmanTable(kJpegChromaAcSpec, HuffmanTable[1],
                           HuffmanTableEx[1]);
    InitializeHuffmanTable(kJpegLumaDcSpec, HuffmanTable[2], HuffmanTableEx[2]);
    InitializeHuffmanTable(kJpegLumaAcSpec, HuffmanTable[3], HuffmanTableEx[3]);
    initialized = true;
}
static uint8_t decode_extended_huffman(_HuffmanTable *tbl,
                                       BufferManager *stream) {
    uint32_t code = 0; // uVar7
    int bits_to_read = 9; // iVar8
    uint32_t *current_ptr = stream->current_ptr; // puVar6

    // 第一阶段：读取基础编码
    while(current_ptr < stream->end_ptr) {
        int available_bits = stream->bits_available; // iVar1
        int bits_remaining = available_bits - bits_to_read; // uVar10

        if(bits_remaining >= 0) {
            // 有足够比特直接读取
            uint32_t mask = BIT_MASKS[bits_to_read]; // DAT_015bd470
            code =
                mask & (stream->bit_buffer >> (bits_remaining & 0x1f)) | code;
            stream->bits_available = bits_remaining;

            if(bits_remaining == 0) {
                // 缓冲区耗尽，重新填充
                stream->current_ptr = current_ptr + 1;
                stream->bits_available = 32;
                uint32_t new_word = current_ptr[1];
                new_word = ((new_word & 0xFF00FF00) >> 8) |
                    ((new_word & 0x00FF00FF) << 8);
                new_word = (new_word >> 16) | (new_word << 16);
                stream->bit_buffer = new_word;
                current_ptr = stream->current_ptr;
            }
            break;
        }

        // 需要读取新数据
        uint32_t mask = BIT_MASKS[available_bits];
        uint32_t current_bits = mask & stream->bit_buffer;
        stream->current_ptr = current_ptr + 1;
        stream->bits_available = 32;
        uint32_t new_word = current_ptr[1];
        new_word =
            ((new_word & 0xFF00FF00) >> 8) | ((new_word & 0x00FF00FF) << 8);
        new_word = (new_word >> 16) | (new_word << 16);
        stream->bit_buffer = new_word;
        bits_to_read -= available_bits;
        code = current_bits << ((-bits_remaining) & 0x1f) | code;
        current_ptr = stream->current_ptr;

        if(bits_to_read < 1)
            break;
    }

    // 第二阶段：扩展解码
    int total_bits = 9;
    if((int32_t)code > tbl->_ext->extended_limits[9]) {
        do {
            uint32_t extra_bit = 0; // uVar10
            int bits_needed = 1; // iVar8

            // 读取单个扩展比特
            while(current_ptr < stream->end_ptr) {
                int available_bits = stream->bits_available; // iVar1
                int bits_remaining = available_bits - bits_needed; // uVar2

                if(bits_remaining >= 0) {
                    uint32_t mask = BIT_MASKS[bits_needed];
                    extra_bit =
                        mask & (stream->bit_buffer >> (bits_remaining & 0x1f));
                    stream->bits_available = bits_remaining;

                    if(bits_remaining == 0) {
                        stream->current_ptr = current_ptr + 1;
                        stream->bits_available = 32;
                        uint32_t new_word = current_ptr[1];
                        new_word = ((new_word & 0xFF00FF00) >> 8) |
                            ((new_word & 0x00FF00FF) << 8);
                        new_word = (new_word >> 16) | (new_word << 16);
                        stream->bit_buffer = new_word;
                        current_ptr = stream->current_ptr;
                    }
                    break;
                }

                uint32_t mask = BIT_MASKS[available_bits];
                extra_bit = (mask & stream->bit_buffer)
                    << ((-bits_remaining) & 0x1f);
                stream->current_ptr = current_ptr + 1;
                stream->bits_available = 32;
                uint32_t new_word = current_ptr[1];
                new_word = ((new_word & 0xFF00FF00) >> 8) |
                    ((new_word & 0x00FF00FF) << 8);
                new_word = (new_word >> 16) | (new_word << 16);
                stream->bit_buffer = new_word;
                bits_needed -= available_bits;
                current_ptr = stream->current_ptr;

                if(bits_needed < 1)
                    break;
            }

            total_bits++;
            code = (code << 1) | extra_bit;

        } while((int32_t)code >
                tbl->_ext->extended_limits[total_bits]); // param_1 + 0x808
    } else {
        total_bits = 9; // lVar9 = 9
    }
    // 返回解码符号
    return tbl->_ext
        ->extended_symbols[tbl->_ext->extended_offsets[total_bits] + // param_1
                                                                     // + 0x850
                           code // uVar7
    ];
}
static void decode_dc_run_length(_HuffmanTable *tbl, BufferManager *stream,
                                 int16_t *block, int32_t &lastStatus) {
    int32_t available_bits = stream->bits_available; // iVar11
    uint32_t bit_buffer = stream->bit_buffer; // uVar6
    uint32_t *current_ptr = stream->current_ptr; // puVar8

    uint32_t code = 0; // uVar5
    int32_t code_length = 9; // iVar10
    uint32_t *current = current_ptr; // puVar7
    uint32_t buffer = bit_buffer; // uVar9
    int32_t available = available_bits; // iVar12

    // Huffman解码循环
    do {
        if(current >= stream->end_ptr)
            break;

        int32_t bits_remaining = available - code_length; // uVar3
        if(bits_remaining >= 0) {
            // 直接读取编码
            uint32_t mask = BIT_MASKS[code_length];
            code = mask & (buffer >> (bits_remaining & 0x1f)) | code;
            break;
        }

        // 读取新数据
        current++;
        code_length -= available;
        uint32_t mask = BIT_MASKS[available];
        uint32_t current_bits = mask & buffer;
        uint32_t new_word = *current;
        new_word =
            ((new_word & 0xFF00FF00) >> 8) | ((new_word & 0x00FF00FF) << 8);
        new_word = (new_word >> 16) | (new_word << 16);
        buffer = new_word;
        code = current_bits << ((-bits_remaining) & 0x1f) | code;
        available = 32;

    } while(code_length > 0);

    // 查找符号
    uint8_t symbol = tbl->base_symbols[code]; // bVar4
    int16_t value = 0;
    if(symbol == 0) {
        // 扩展编码
        symbol = decode_extended_huffman(tbl, stream);
        int extra_bits = symbol & 0x0F;
        if(extra_bits != 0) {
            int bits_remaining = extra_bits; // uVar6
            uint32_t *current = stream->current_ptr; // puVar8

            while(current < stream->end_ptr) {
                int available_bits = stream->bits_available; // iVar11
                int remaining = available_bits - bits_remaining; // uVar9

                if(remaining >= 0) {
                    uint32_t mask = BIT_MASKS[bits_remaining];
                    value = mask & (stream->bit_buffer >> (remaining & 0x1f)) |
                        value;
                    stream->bits_available = remaining;

                    if(remaining == 0) {
                        stream->current_ptr = current + 1;
                        stream->bits_available = 32;
                        uint32_t new_word = current[1];
                        new_word = ((new_word & 0xFF00FF00) >> 8) |
                            ((new_word & 0x00FF00FF) << 8);
                        new_word = (new_word >> 16) | (new_word << 16);
                        stream->bit_buffer = new_word;
                    }
                    break;
                }

                uint32_t mask = BIT_MASKS[available_bits];
                value = (mask & stream->bit_buffer) << ((-remaining) & 0x1f) |
                    value;
                stream->current_ptr = current + 1;
                stream->bits_available = 32;
                uint32_t new_word = current[1];
                new_word = ((new_word & 0xFF00FF00) >> 8) |
                    ((new_word & 0x00FF00FF) << 8);
                new_word = (new_word >> 16) | (new_word << 16);
                stream->bit_buffer = new_word;
                bits_remaining -= available_bits;
                current = stream->current_ptr;

                if(bits_remaining < 1)
                    break;
            }
        }

        // 符号扩展
        if((int)value < (1 << (extra_bits - 1))) {
            value = ((-1 << extra_bits) + value + 1);
        }
    } else {
        // 直接编码
        value = tbl->extended_values[code]; // uVar5

        if(symbol < 10) {
            // 短编码
            stream->bits_available -= (symbol & 0x1F);
            stream->current_ptr += (symbol >> 3) & 0x1C;
            if(stream->bits_available <= 0) {
                stream->current_ptr++;
                stream->bits_available += 32;
                uint32_t new_word = *(uint32_t *)(stream->current_ptr);
                new_word = ((new_word & 0xFF00FF00) >> 8) |
                    ((new_word & 0x00FF00FF) << 8);
                new_word = (new_word >> 16) | (new_word << 16);
                stream->bit_buffer = new_word;
            }
        } else {
            // 长编码
            int extra_bits = symbol - 9; // iVar11
            if(current != current_ptr) {
                stream->current_ptr = current;
                stream->bits_available = available - code_length;
                stream->bit_buffer = *stream->current_ptr;
                stream->bit_buffer = ((stream->bit_buffer & 0xFF00FF00) >> 8) |
                    ((stream->bit_buffer & 0x00FF00FF) << 8);
                stream->bit_buffer =
                    (stream->bit_buffer >> 16) | (stream->bit_buffer << 16);
            } else
                stream->bits_available = available - 9;
            int extra_value = 0; // uVar9

            do {
                if(stream->current_ptr >= stream->end_ptr)
                    break;

                int available_bits = stream->bits_available; // iVar10
                int bits_remaining = available_bits - extra_bits; // uVar3

                if(bits_remaining >= 0) {
                    uint32_t mask = BIT_MASKS[extra_bits];
                    extra_value =
                        mask & (stream->bit_buffer >> (bits_remaining & 0x1f)) |
                        extra_value;
                    stream->bits_available = bits_remaining;

                    if(bits_remaining == 0) {
                        stream->current_ptr++;
                        stream->bits_available = 32;
                        stream->bit_buffer = *stream->current_ptr;
                        stream->bit_buffer =
                            ((stream->bit_buffer & 0xFF00FF00) >> 8) |
                            ((stream->bit_buffer & 0x00FF00FF) << 8);
                        stream->bit_buffer = (stream->bit_buffer >> 16) |
                            (stream->bit_buffer << 16);
                    }
                    break;
                }

                uint32_t mask = BIT_MASKS[available_bits];
                extra_value = (mask & stream->bit_buffer)
                        << ((-bits_remaining) & 0x1f) |
                    extra_value;
                stream->current_ptr++;
                stream->bits_available = 32;
                stream->bit_buffer = *stream->current_ptr;
                stream->bit_buffer = ((stream->bit_buffer & 0xFF00FF00) >> 8) |
                    ((stream->bit_buffer & 0x00FF00FF) << 8);
                stream->bit_buffer =
                    (stream->bit_buffer >> 16) | (stream->bit_buffer << 16);
                extra_bits -= available_bits;

            } while(extra_bits > 0);

            value += extra_value;
        }
    }

    // 赋值
    lastStatus += value;
    block[0] = lastStatus;
}
static int decode_ac_run_length(_HuffmanTable *tbl, BufferManager *stream,
                                int16_t *block) {
    int coeff_index = 1; // iVar16 - 当前系数索引

    do {
        int32_t available_bits = stream->bits_available; // iVar14
        uint32_t bit_buffer = stream->bit_buffer; // uVar10
        uint32_t *current_ptr = stream->current_ptr; // puVar12

        uint32_t code = 0; // uVar9
        int32_t code_length = 9; // iVar8
        uint32_t *current = current_ptr; // puVar11
        uint32_t buffer = bit_buffer; // uVar6
        int32_t available = available_bits; // iVar15
        do {
            if(current >= stream->end_ptr)
                break;

            int32_t bits_remaining = available - code_length; // uVar13
            if(bits_remaining >= 0) {
                uint32_t mask = BIT_MASKS[code_length];
                code = mask & (buffer >> (bits_remaining & 0x1f)) | code;
                break;
            }
            current++;
            code_length -= available;
            uint32_t mask = BIT_MASKS[available];
            uint32_t current_bits = mask & buffer;
            uint32_t new_word = *current;
            new_word =
                ((new_word & 0xFF00FF00) >> 8) | ((new_word & 0x00FF00FF) << 8);
            new_word = (new_word >> 16) | (new_word << 16);
            buffer = new_word;
            code = current_bits << ((-bits_remaining) & 0x1f) | code;
            available = 32;
        } while(code_length > 0);

        // 查找符号
        uint32_t lookup_addr = (uint32_t)code; // uVar7
        uint8_t symbol = tbl->base_symbols[lookup_addr]; // bVar5
        int run_length = 0;

        if(symbol == 0) {
            // 扩展编码
            symbol = decode_extended_huffman(tbl, stream);
            int extra_bits = symbol & 0x0F; // uVar10
            run_length = symbol >> 4; // uVar6
            int coefficient = 0; // uVar9

            if(extra_bits != 0) {
                int bits_remaining = extra_bits; // uVar13
                uint32_t *current = stream->current_ptr; // puVar12

                while(current < stream->end_ptr) {
                    int available_bits = stream->bits_available; // iVar14
                    int remaining = available_bits - bits_remaining; // uVar2

                    if(remaining >= 0) {
                        uint32_t mask = BIT_MASKS[bits_remaining];
                        coefficient =
                            mask & (stream->bit_buffer >> (remaining & 0x1f)) |
                            coefficient;
                        stream->bits_available = remaining;

                        if(remaining == 0) {
                            stream->current_ptr = current + 1;
                            stream->bits_available = 32;
                            uint32_t new_word = current[1];
                            new_word = ((new_word & 0xFF00FF00) >> 8) |
                                ((new_word & 0x00FF00FF) << 8);
                            new_word = (new_word >> 16) | (new_word << 16);
                            stream->bit_buffer = new_word;
                        }
                        break;
                    }

                    uint32_t mask = BIT_MASKS[available_bits];
                    coefficient = (mask & stream->bit_buffer)
                            << ((-remaining) & 0x1f) |
                        coefficient;
                    stream->current_ptr = current + 1;
                    stream->bits_available = 32;
                    uint32_t new_word = current[1];
                    new_word = ((new_word & 0xFF00FF00) >> 8) |
                        ((new_word & 0x00FF00FF) << 8);
                    new_word = (new_word >> 16) | (new_word << 16);
                    stream->bit_buffer = new_word;
                    bits_remaining -= available_bits;
                    current = stream->current_ptr;

                    if(bits_remaining < 1)
                        break;
                }
            }

            // 符号扩展
            if((int)coefficient < (1 << (extra_bits - 1))) {
                coefficient = ((-1 << extra_bits) + coefficient + 1);
            }

            // 写入系数
            if(coefficient != 0) {
                int zigzag_index = run_length + coeff_index; // iVar14
                coeff_index = zigzag_index;
                block[jpeg_natural_order[zigzag_index]] = (int16_t)coefficient;
            } else {
                // 检查运行长度
                if(run_length != 0x0F) {
                    return coeff_index;
                }
                coeff_index += 0x0F;
            }
        } else {
            // 直接编码
            uint16_t value = tbl->extended_values[lookup_addr]; // uVar9
            int run_length = tbl->run_lengths[lookup_addr] >> 4; // uVar6

            if(symbol < 10) {
                // 短编码
                stream->bits_available -= (symbol & 0x1F);
                stream->current_ptr += (symbol >> 3) & 0x1C;
                if(stream->bits_available <= 0) {
                    stream->current_ptr += 1;
                    stream->bits_available += 32;
                    uint32_t new_word = *(uint32_t *)(stream->current_ptr);
                    new_word = ((new_word & 0xFF00FF00) >> 8) |
                        ((new_word & 0x00FF00FF) << 8);
                    new_word = (new_word >> 16) | (new_word << 16);
                    stream->bit_buffer = new_word;
                }
            } else {
                // 长编码
                int extra_bits = symbol - 9; // iVar14
                if(current != current_ptr) {
                    stream->current_ptr = current;
                    stream->bits_available = available - code_length;
                    stream->bit_buffer = *stream->current_ptr;
                    stream->bit_buffer =
                        ((stream->bit_buffer & 0xFF00FF00) >> 8) |
                        ((stream->bit_buffer & 0x00FF00FF) << 8);
                    stream->bit_buffer =
                        (stream->bit_buffer >> 16) | (stream->bit_buffer << 16);
                } else
                    stream->bits_available = available - 9;
                int extra_value = 0; // uVar13

                do {
                    if(stream->current_ptr >= stream->end_ptr)
                        break;

                    int available_bits = stream->bits_available; // iVar8
                    int bits_remaining = available_bits - extra_bits; // uVar2

                    if(bits_remaining >= 0) {
                        uint32_t mask = BIT_MASKS[extra_bits];
                        extra_value = mask &
                                (stream->bit_buffer >>
                                 (bits_remaining & 0x1f)) |
                            extra_value;
                        stream->bits_available = bits_remaining;

                        if(bits_remaining == 0) {
                            stream->current_ptr++;
                            stream->bits_available = 32;
                            stream->bit_buffer = *stream->current_ptr;
                            stream->bit_buffer =
                                ((stream->bit_buffer & 0xFF00FF00) >> 8) |
                                ((stream->bit_buffer & 0x00FF00FF) << 8);
                            stream->bit_buffer = (stream->bit_buffer >> 16) |
                                (stream->bit_buffer << 16);
                        }
                        break;
                    }

                    uint32_t mask = BIT_MASKS[available_bits];
                    extra_value = (mask & stream->bit_buffer)
                            << ((-bits_remaining) & 0x1f) |
                        extra_value;
                    stream->current_ptr++;
                    stream->bits_available = 32;
                    stream->bit_buffer = *stream->current_ptr;
                    stream->bit_buffer =
                        ((stream->bit_buffer & 0xFF00FF00) >> 8) |
                        ((stream->bit_buffer & 0x00FF00FF) << 8);
                    stream->bit_buffer =
                        (stream->bit_buffer >> 16) | (stream->bit_buffer << 16);
                    extra_bits -= available_bits;

                } while(extra_bits > 0);

                value += extra_value;
            }

            // 写入系数
            if(value != 0) {
                int zigzag_index = run_length + coeff_index;
                coeff_index = zigzag_index;
                block[jpeg_natural_order[zigzag_index]] = (int16_t)value;
            } else {
                // 检查运行长度
                if(run_length != 0x0F) {
                    return coeff_index;
                }
                coeff_index += 0x0F;
            }
        }

        coeff_index++;

        // 边界检查
        if(coeff_index > 0x3F) {
            return coeff_index;
        }
    } while(true);
}
#define LEFT_SHIFT(a, b) ((JLONG)((unsigned long)(a) << (b)))
#define RIGHT_SHIFT(x, shft) ((x) >> (shft))
#define DEQUANTIZE(coef, quantval) (((int)(coef)) * (quantval))
#define PASS1_BITS 1
#define CONST_BITS 13
#define MULTIPLY(var, const) ((var) * (const))
#define ONE ((JLONG)1)
#define FIX_0_298631336 ((JLONG)2446) /* FIX(0.298631336) */
#define FIX_0_390180644 ((JLONG)3196) /* FIX(0.390180644) */
#define FIX_0_541196100 ((JLONG)4433) /* FIX(0.541196100) */
#define FIX_0_765366865 ((JLONG)6270) /* FIX(0.765366865) */
#define FIX_0_899976223 ((JLONG)7373) /* FIX(0.899976223) */
#define FIX_1_175875602 ((JLONG)9633) /* FIX(1.175875602) */
#define FIX_1_501321110 ((JLONG)12299) /* FIX(1.501321110) */
#define FIX_1_847759065 ((JLONG)15137) /* FIX(1.847759065) */
#define FIX_1_961570560 ((JLONG)16069) /* FIX(1.961570560) */
#define FIX_2_053119869 ((JLONG)16819) /* FIX(2.053119869) */
#define FIX_2_562915447 ((JLONG)20995) /* FIX(2.562915447) */
#define FIX_3_072711026 ((JLONG)25172) /* FIX(3.072711026) */
#define DESCALE(x, n) RIGHT_SHIFT((x) + (ONE << ((n) - 1)), n)
#define MAXJSAMPLE 255
#define CENTERJSAMPLE 128
#define RANGE_MASK (MAXJSAMPLE * 4 + 3)
static JSAMPLE *sample_range_limit = nullptr;
void jpeg_idct_data(int16_t *block, uint8_t *qtbl, uint8_t *retBlock,
                    uint32_t retBlockPitch) {
    JLONG tmp0, tmp1, tmp2, tmp3;
    JLONG tmp10, tmp11, tmp12, tmp13;
    JLONG z1, z2, z3, z4, z5;
    JCOEFPTR inptr;
    int *quantptr;
    int *wsptr;
    JSAMPROW outptr;
    if(sample_range_limit == nullptr) {
        JSAMPLE *tmp_tbl = new JSAMPLE[5 * (MAXJSAMPLE + 1) + CENTERJSAMPLE];
        tmp_tbl += (MAXJSAMPLE + 1);
        sample_range_limit = tmp_tbl;
        memset(tmp_tbl - (MAXJSAMPLE + 1), 0, (MAXJSAMPLE + 1));
        for(int i = 0; i < 256; i++)
            tmp_tbl[i] = (JSAMPLE)i;
        tmp_tbl += CENTERJSAMPLE;
        for(int i = 128; i < 512; i++)
            tmp_tbl[i] = MAXJSAMPLE;
        memset(tmp_tbl + (2 * (MAXJSAMPLE + 1)), 0,
               2 * (MAXJSAMPLE + 1) - CENTERJSAMPLE);
        memcpy(tmp_tbl + (4 * (MAXJSAMPLE + 1) - CENTERJSAMPLE),
               sample_range_limit, CENTERJSAMPLE * sizeof(JSAMPLE));
    }
    JSAMPLE *range_limit = ((JSAMPLE *)sample_range_limit + CENTERJSAMPLE);
    int ctr;
    int workspace[DCTSIZE2]; /* buffers data between passes */

    /* Pass 1: process columns from input, store into work array. */
    /* Note results are scaled up by sqrt(8) compared to a true IDCT; */
    /* furthermore, we scale the results by 2**PASS1_BITS. */

    inptr = block;
    int _quantptrData[64];
    for(size_t i = 0; i < 64; i++)
        _quantptrData[i] = (int)qtbl[i];
    quantptr = _quantptrData;
    wsptr = workspace;
    for(ctr = DCTSIZE; ctr > 0; ctr--) {
        /* Due to quantization, we will usually find that many of the input
         * coefficients are zero, especially the AC terms.  We can exploit this
         * by short-circuiting the IDCT calculation for any column in which all
         * the AC terms are zero.  In that case each output is equal to the
         * DC coefficient (with scale factor as needed).
         * With typical images and quantization tables, half or more of the
         * column DCT calculations can be simplified this way.
         */

        if(inptr[DCTSIZE * 1] == 0 && inptr[DCTSIZE * 2] == 0 &&
           inptr[DCTSIZE * 3] == 0 && inptr[DCTSIZE * 4] == 0 &&
           inptr[DCTSIZE * 5] == 0 && inptr[DCTSIZE * 6] == 0 &&
           inptr[DCTSIZE * 7] == 0) {
            /* AC terms all zero */
            int dcval = LEFT_SHIFT(
                DEQUANTIZE(inptr[DCTSIZE * 0], quantptr[DCTSIZE * 0]),
                PASS1_BITS);

            wsptr[DCTSIZE * 0] = dcval;
            wsptr[DCTSIZE * 1] = dcval;
            wsptr[DCTSIZE * 2] = dcval;
            wsptr[DCTSIZE * 3] = dcval;
            wsptr[DCTSIZE * 4] = dcval;
            wsptr[DCTSIZE * 5] = dcval;
            wsptr[DCTSIZE * 6] = dcval;
            wsptr[DCTSIZE * 7] = dcval;

            inptr++; /* advance pointers to next column */
            quantptr++;
            wsptr++;
            continue;
        }

        /* Even part: reverse the even part of the forward DCT. */
        /* The rotator is sqrt(2)*c(-6). */

        z2 = DEQUANTIZE(inptr[DCTSIZE * 2], quantptr[DCTSIZE * 2]);
        z3 = DEQUANTIZE(inptr[DCTSIZE * 6], quantptr[DCTSIZE * 6]);

        z1 = MULTIPLY(z2 + z3, FIX_0_541196100);
        tmp2 = z1 + MULTIPLY(z3, -FIX_1_847759065);
        tmp3 = z1 + MULTIPLY(z2, FIX_0_765366865);

        z2 = DEQUANTIZE(inptr[DCTSIZE * 0], quantptr[DCTSIZE * 0]);
        z3 = DEQUANTIZE(inptr[DCTSIZE * 4], quantptr[DCTSIZE * 4]);

        tmp0 = LEFT_SHIFT(z2 + z3, CONST_BITS);
        tmp1 = LEFT_SHIFT(z2 - z3, CONST_BITS);

        tmp10 = tmp0 + tmp3;
        tmp13 = tmp0 - tmp3;
        tmp11 = tmp1 + tmp2;
        tmp12 = tmp1 - tmp2;

        /* Odd part per figure 8; the matrix is unitary and hence its
         * transpose is its inverse.  i0..i3 are y7,y5,y3,y1 respectively.
         */

        tmp0 = DEQUANTIZE(inptr[DCTSIZE * 7], quantptr[DCTSIZE * 7]);
        tmp1 = DEQUANTIZE(inptr[DCTSIZE * 5], quantptr[DCTSIZE * 5]);
        tmp2 = DEQUANTIZE(inptr[DCTSIZE * 3], quantptr[DCTSIZE * 3]);
        tmp3 = DEQUANTIZE(inptr[DCTSIZE * 1], quantptr[DCTSIZE * 1]);

        z1 = tmp0 + tmp3;
        z2 = tmp1 + tmp2;
        z3 = tmp0 + tmp2;
        z4 = tmp1 + tmp3;
        z5 = MULTIPLY(z3 + z4, FIX_1_175875602); /* sqrt(2) * c3 */

        tmp0 = MULTIPLY(tmp0, FIX_0_298631336); /* sqrt(2) * (-c1+c3+c5-c7) */
        tmp1 = MULTIPLY(tmp1, FIX_2_053119869); /* sqrt(2) * ( c1+c3-c5+c7) */
        tmp2 = MULTIPLY(tmp2, FIX_3_072711026); /* sqrt(2) * ( c1+c3+c5-c7) */
        tmp3 = MULTIPLY(tmp3, FIX_1_501321110); /* sqrt(2) * ( c1+c3-c5-c7) */
        z1 = MULTIPLY(z1, -FIX_0_899976223); /* sqrt(2) * ( c7-c3) */
        z2 = MULTIPLY(z2, -FIX_2_562915447); /* sqrt(2) * (-c1-c3) */
        z3 = MULTIPLY(z3, -FIX_1_961570560); /* sqrt(2) * (-c3-c5) */
        z4 = MULTIPLY(z4, -FIX_0_390180644); /* sqrt(2) * ( c5-c3) */

        z3 += z5;
        z4 += z5;

        tmp0 += z1 + z3;
        tmp1 += z2 + z4;
        tmp2 += z2 + z3;
        tmp3 += z1 + z4;

        /* Final output stage: inputs are tmp10..tmp13, tmp0..tmp3 */

        wsptr[DCTSIZE * 0] =
            (int)DESCALE(tmp10 + tmp3, CONST_BITS - PASS1_BITS);
        wsptr[DCTSIZE * 7] =
            (int)DESCALE(tmp10 - tmp3, CONST_BITS - PASS1_BITS);
        wsptr[DCTSIZE * 1] =
            (int)DESCALE(tmp11 + tmp2, CONST_BITS - PASS1_BITS);
        wsptr[DCTSIZE * 6] =
            (int)DESCALE(tmp11 - tmp2, CONST_BITS - PASS1_BITS);
        wsptr[DCTSIZE * 2] =
            (int)DESCALE(tmp12 + tmp1, CONST_BITS - PASS1_BITS);
        wsptr[DCTSIZE * 5] =
            (int)DESCALE(tmp12 - tmp1, CONST_BITS - PASS1_BITS);
        wsptr[DCTSIZE * 3] =
            (int)DESCALE(tmp13 + tmp0, CONST_BITS - PASS1_BITS);
        wsptr[DCTSIZE * 4] =
            (int)DESCALE(tmp13 - tmp0, CONST_BITS - PASS1_BITS);

        inptr++; /* advance pointers to next column */
        quantptr++;
        wsptr++;
    }

    /* Pass 2: process rows from work array, store into output array. */
    /* Note that we must descale the results by a factor of 8 == 2**3, */
    /* and also undo the PASS1_BITS scaling. */

    wsptr = workspace;
    for(ctr = 0; ctr < DCTSIZE; ctr++) {
        outptr = retBlock + retBlockPitch * ctr;
        /* Rows of zeroes can be exploited in the same way as we did with
         * columns. However, the column calculation has created many nonzero AC
         * terms, so the simplification applies less often (typically 5% to 10%
         * of the time). On machines with very fast multiplication, it's
         * possible that the test takes more time than it's worth.  In that case
         * this section may be commented out.
         */

        if(wsptr[1] == 0 && wsptr[2] == 0 && wsptr[3] == 0 && wsptr[4] == 0 &&
           wsptr[5] == 0 && wsptr[6] == 0 && wsptr[7] == 0) {
            /* AC terms all zero */
            JSAMPLE dcval =
                range_limit[(int)DESCALE((JLONG)wsptr[0], PASS1_BITS + 3) &
                            RANGE_MASK];

            outptr[0] = dcval;
            outptr[1] = dcval;
            outptr[2] = dcval;
            outptr[3] = dcval;
            outptr[4] = dcval;
            outptr[5] = dcval;
            outptr[6] = dcval;
            outptr[7] = dcval;

            wsptr += DCTSIZE; /* advance pointer to next row */
            continue;
        }

        /* Even part: reverse the even part of the forward DCT. */
        /* The rotator is sqrt(2)*c(-6). */

        z2 = (JLONG)wsptr[2];
        z3 = (JLONG)wsptr[6];

        z1 = MULTIPLY(z2 + z3, FIX_0_541196100);
        tmp2 = z1 + MULTIPLY(z3, -FIX_1_847759065);
        tmp3 = z1 + MULTIPLY(z2, FIX_0_765366865);

        tmp0 = LEFT_SHIFT((JLONG)wsptr[0] + (JLONG)wsptr[4], CONST_BITS);
        tmp1 = LEFT_SHIFT((JLONG)wsptr[0] - (JLONG)wsptr[4], CONST_BITS);

        tmp10 = tmp0 + tmp3;
        tmp13 = tmp0 - tmp3;
        tmp11 = tmp1 + tmp2;
        tmp12 = tmp1 - tmp2;

        /* Odd part per figure 8; the matrix is unitary and hence its
         * transpose is its inverse.  i0..i3 are y7,y5,y3,y1 respectively.
         */

        tmp0 = (JLONG)wsptr[7];
        tmp1 = (JLONG)wsptr[5];
        tmp2 = (JLONG)wsptr[3];
        tmp3 = (JLONG)wsptr[1];

        z1 = tmp0 + tmp3;
        z2 = tmp1 + tmp2;
        z3 = tmp0 + tmp2;
        z4 = tmp1 + tmp3;
        z5 = MULTIPLY(z3 + z4, FIX_1_175875602); /* sqrt(2) * c3 */

        tmp0 = MULTIPLY(tmp0, FIX_0_298631336); /* sqrt(2) * (-c1+c3+c5-c7) */
        tmp1 = MULTIPLY(tmp1, FIX_2_053119869); /* sqrt(2) * ( c1+c3-c5+c7) */
        tmp2 = MULTIPLY(tmp2, FIX_3_072711026); /* sqrt(2) * ( c1+c3+c5-c7) */
        tmp3 = MULTIPLY(tmp3, FIX_1_501321110); /* sqrt(2) * ( c1+c3-c5-c7) */
        z1 = MULTIPLY(z1, -FIX_0_899976223); /* sqrt(2) * ( c7-c3) */
        z2 = MULTIPLY(z2, -FIX_2_562915447); /* sqrt(2) * (-c1-c3) */
        z3 = MULTIPLY(z3, -FIX_1_961570560); /* sqrt(2) * (-c3-c5) */
        z4 = MULTIPLY(z4, -FIX_0_390180644); /* sqrt(2) * ( c5-c3) */

        z3 += z5;
        z4 += z5;

        tmp0 += z1 + z3;
        tmp1 += z2 + z4;
        tmp2 += z2 + z3;
        tmp3 += z1 + z4;

        /* Final output stage: inputs are tmp10..tmp13, tmp0..tmp3 */

        outptr[0] = range_limit[(int)DESCALE(tmp10 + tmp3,
                                             CONST_BITS + PASS1_BITS + 3) &
                                RANGE_MASK];
        outptr[7] = range_limit[(int)DESCALE(tmp10 - tmp3,
                                             CONST_BITS + PASS1_BITS + 3) &
                                RANGE_MASK];
        outptr[1] = range_limit[(int)DESCALE(tmp11 + tmp2,
                                             CONST_BITS + PASS1_BITS + 3) &
                                RANGE_MASK];
        outptr[6] = range_limit[(int)DESCALE(tmp11 - tmp2,
                                             CONST_BITS + PASS1_BITS + 3) &
                                RANGE_MASK];
        outptr[2] = range_limit[(int)DESCALE(tmp12 + tmp1,
                                             CONST_BITS + PASS1_BITS + 3) &
                                RANGE_MASK];
        outptr[5] = range_limit[(int)DESCALE(tmp12 - tmp1,
                                             CONST_BITS + PASS1_BITS + 3) &
                                RANGE_MASK];
        outptr[3] = range_limit[(int)DESCALE(tmp13 + tmp0,
                                             CONST_BITS + PASS1_BITS + 3) &
                                RANGE_MASK];
        outptr[4] = range_limit[(int)DESCALE(tmp13 - tmp0,
                                             CONST_BITS + PASS1_BITS + 3) &
                                RANGE_MASK];

        wsptr += DCTSIZE; /* advance pointer to next row */
    }
}

//---------------------------------------------------------------------------
// 16x16块 YUV420/YUVA420 转 RGBA (直接转换，减少中间数据)
//---------------------------------------------------------------------------
static inline uint8_t clamp_val(int val) {
    if(val < 0)
        return 0;
    if(val > 255)
        return 255;
    return (uint8_t)val;
}
static inline void fill_8x8_block(uint8_t *dst, int row, int col,
                                  int row_stride, int value) {
    uint64_t pattern = (uint64_t)(uint8_t)value * 0x0101010101010101;
    uint8_t *start = dst + row * row_stride + col;
    for(int i = 0; i < 8; i++) {
        *((uint64_t *)(start + i * row_stride)) = pattern;
    }
}
static inline void fill_8x8_block(uint8_t *block, int row, int col, int value) {
    // 用于8x8块（stride=8）
    uint64_t pattern = (uint64_t)(uint8_t)value * 0x0101010101010101ULL;
    uint8_t *start = block + row * 8 + col;
    for(int i = 0; i < 8; i++) {
        *((uint64_t *)(start + i * 8)) = pattern;
    }
}
static void
Convert16x16BlockToRGBA(const uint8_t *y_block, const uint8_t *u_block,
                        const uint8_t *v_block, const uint8_t *alpha_block,
                        int alpha_stride, uint8_t *rgb_output,
                        int output_stride, int block_x, int block_y) {
    for(int y = 0; y < 16; y++) {
        for(int x = 0; x < 16; x++) {
            int uv_x = x >> 1;
            int uv_y = y >> 1;

            int Y = y_block[y * 16 + x];
            int U = u_block[uv_y * 8 + uv_x];
            int V = v_block[uv_y * 8 + uv_x];

            int R = clamp_val(Y + ((359 * (V - 128)) >> 8));
            int G = clamp_val(Y - ((88 * (U - 128) + 183 * (V - 128)) >> 8));
            int B = clamp_val(Y + ((454 * (U - 128)) >> 8));

            int out_x = block_x + x;
            int out_y = block_y + y;
            uint8_t *pixel = rgb_output + (out_y * output_stride + out_x * 4);

            pixel[0] = R;
            pixel[1] = G;
            pixel[2] = B;
            pixel[3] = alpha_block ? alpha_block[y * alpha_stride + x] : 255;
        }
    }
}
//---------------------------------------------------------------------------
// 解码并直接转换为RGBA
//---------------------------------------------------------------------------
static void DecodeAndConvertToRGBA(struct BufferManager *stream,
                                   uint8_t qtbl[3][64], uint8_t *rgb_output,
                                   int width, int height,
                                   const uint8_t *alpha_data, bool has_alpha) {
    int16_t idcBuff[64] = { 0 };
    int decoded;

    // 8*8分块处理, U/V单独算一个小块，2*2Y算一个小块
    for(size_t i = 0; i < height / 16; i++) {
        for(size_t j = 0; j < width / 16; j++) {
            // 临时存储当前16x16块的YUV数据
            uint8_t y_block[256]; // 16x16 Y
            uint8_t u_block[64]; // 8x8 U
            uint8_t v_block[64]; // 8x8 V
            uint8_t a_block[256]; // 16x16 A

            // --- 1. 解码U块 (1个8x8) ---
            memset(idcBuff, 0, 128);
            decode_dc_run_length(&HuffmanTable[0], stream, idcBuff,
                                 stream->decodeUVStatus);
            decoded = decode_ac_run_length(&HuffmanTable[1], stream, idcBuff);
            if(decoded == 1) {
                int dequantized = idcBuff[0] * qtbl[1][0];
                int rounded = (dequantized < 0) ? dequantized + 7 : dequantized;
                int pixel = clamp_val((rounded >> 3) + 128);
                fill_8x8_block(u_block, 0, 0, 8, pixel);
            } else {
                jpeg_idct_data(idcBuff, qtbl[1], u_block, 8);
            }

            // --- 2. 解码V块 (1个8x8) ---
            memset(idcBuff, 0, 128);
            decode_dc_run_length(&HuffmanTable[0], stream, idcBuff,
                                 stream->decodeUVStatus);
            decoded = decode_ac_run_length(&HuffmanTable[1], stream, idcBuff);
            if(decoded == 1) {
                int dequantized = idcBuff[0] * qtbl[1][0];
                int rounded = (dequantized < 0) ? dequantized + 7 : dequantized;
                int pixel = clamp_val((rounded >> 3) + 128);
                fill_8x8_block(v_block, 0, 0, 8, pixel);
            } else {
                jpeg_idct_data(idcBuff, qtbl[1], v_block, 8);
            }

            // --- 3. 解码4个Y块 (每个8x8) ---
            // Y块1 (左上)
            memset(idcBuff, 0, 128);
            decode_dc_run_length(&HuffmanTable[2], stream, idcBuff,
                                 stream->decodeYStatus);
            decoded = decode_ac_run_length(&HuffmanTable[3], stream, idcBuff);
            if(decoded == 1) {
                int dequantized = idcBuff[0] * qtbl[0][0];
                int rounded = (dequantized < 0) ? dequantized + 7 : dequantized;
                int pixel = clamp_val((rounded >> 3) + 128);
                fill_8x8_block(y_block, 0, 0, 16, pixel);
            } else {
                jpeg_idct_data(idcBuff, qtbl[0], y_block, 16);
            }

            // Y块2 (右上)
            memset(idcBuff, 0, 128);
            decode_dc_run_length(&HuffmanTable[2], stream, idcBuff,
                                 stream->decodeYStatus);
            decoded = decode_ac_run_length(&HuffmanTable[3], stream, idcBuff);
            if(decoded == 1) {
                int dequantized = idcBuff[0] * qtbl[0][0];
                int rounded = (dequantized < 0) ? dequantized + 7 : dequantized;
                int pixel = clamp_val((rounded >> 3) + 128);
                fill_8x8_block(y_block, 0, 8, 16, pixel);
            } else {
                jpeg_idct_data(idcBuff, qtbl[0], y_block + 8, 16);
            }

            // Y块3 (左下)
            memset(idcBuff, 0, 128);
            decode_dc_run_length(&HuffmanTable[2], stream, idcBuff,
                                 stream->decodeYStatus);
            decoded = decode_ac_run_length(&HuffmanTable[3], stream, idcBuff);
            if(decoded == 1) {
                int dequantized = idcBuff[0] * qtbl[0][0];
                int rounded = (dequantized < 0) ? dequantized + 7 : dequantized;
                int pixel = clamp_val((rounded >> 3) + 128);
                fill_8x8_block(y_block, 8, 0, 16, pixel);
            } else {
                jpeg_idct_data(idcBuff, qtbl[0], y_block + 8 * 16, 16);
            }

            // Y块4 (右下)
            memset(idcBuff, 0, 128);
            decode_dc_run_length(&HuffmanTable[2], stream, idcBuff,
                                 stream->decodeYStatus);
            decoded = decode_ac_run_length(&HuffmanTable[3], stream, idcBuff);
            if(decoded == 1) {
                int dequantized = idcBuff[0] * qtbl[0][0];
                int rounded = (dequantized < 0) ? dequantized + 7 : dequantized;
                int pixel = clamp_val((rounded >> 3) + 128);
                fill_8x8_block(y_block, 8, 8, 16, pixel);
            } else {
                jpeg_idct_data(idcBuff, qtbl[0], y_block + 8 * 16 + 8, 16);
            }

            // yuva420p时增加alpha解码
            if(has_alpha) {
                memset(idcBuff, 0, 128);
                decode_dc_run_length(&HuffmanTable[2], stream, idcBuff,
                                     stream->decodeYStatus);
                decoded =
                    decode_ac_run_length(&HuffmanTable[3], stream, idcBuff);
                if(decoded == 1) {
                    int dequantized = idcBuff[0] * qtbl[0][0];
                    int rounded =
                        (dequantized < 0) ? dequantized + 7 : dequantized;
                    int pixel = clamp_val((rounded >> 3) + 128);
                    fill_8x8_block(a_block, 0, 0, 16, pixel);
                } else {
                    jpeg_idct_data(idcBuff, qtbl[0], a_block, 16);
                }

                memset(idcBuff, 0, 128);
                decode_dc_run_length(&HuffmanTable[2], stream, idcBuff,
                                     stream->decodeYStatus);
                decoded =
                    decode_ac_run_length(&HuffmanTable[3], stream, idcBuff);
                if(decoded == 1) {
                    int dequantized = idcBuff[0] * qtbl[0][0];
                    int rounded =
                        (dequantized < 0) ? dequantized + 7 : dequantized;
                    int pixel = clamp_val((rounded >> 3) + 128);
                    fill_8x8_block(a_block, 0, 8, 16, pixel);
                } else {
                    jpeg_idct_data(idcBuff, qtbl[0], a_block + 8, 16);
                }

                memset(idcBuff, 0, 128);
                decode_dc_run_length(&HuffmanTable[2], stream, idcBuff,
                                     stream->decodeYStatus);
                decoded =
                    decode_ac_run_length(&HuffmanTable[3], stream, idcBuff);
                if(decoded == 1) {
                    int dequantized = idcBuff[0] * qtbl[0][0];
                    int rounded =
                        (dequantized < 0) ? dequantized + 7 : dequantized;
                    int pixel = clamp_val((rounded >> 3) + 128);
                    fill_8x8_block(a_block, 8, 0, 16, pixel);
                } else {
                    jpeg_idct_data(idcBuff, qtbl[0], a_block + 8 * 16, 16);
                }

                memset(idcBuff, 0, 128);
                decode_dc_run_length(&HuffmanTable[2], stream, idcBuff,
                                     stream->decodeYStatus);
                decoded =
                    decode_ac_run_length(&HuffmanTable[3], stream, idcBuff);
                if(decoded == 1) {
                    int dequantized = idcBuff[0] * qtbl[0][0];
                    int rounded =
                        (dequantized < 0) ? dequantized + 7 : dequantized;
                    int pixel = clamp_val((rounded >> 3) + 128);
                    fill_8x8_block(a_block, 8, 8, 16, pixel);
                } else {
                    jpeg_idct_data(idcBuff, qtbl[0], a_block + 8 * 16 + 8, 16);
                }
            }

            // --- 4. 直接转换为RGBA ---
            // yuva420p/yuv420p通过has_alpha=true/false区分
            int block_x = j * 16;
            int block_y = i * 16;
            const uint8_t *alpha_block = has_alpha
                ? a_block
                : (alpha_data ? alpha_data + (block_y * width + block_x)
                              : nullptr);

            Convert16x16BlockToRGBA(y_block, u_block, v_block, alpha_block,
                                    has_alpha ? 16 : width, rgb_output,
                                    width * 4, block_x, block_y);
        }
    }
}

#define NCB_MODULE_NAME TJS_W("AlphaMovie.dll")

namespace alpha_movie {

    /** The decoded movie, independent of TJS so tests can open a fixture. */
    struct Movie {
        tjs_uint32 frameCount = 0;
        tjs_uint32 frameRate = 0;
        tjs_uint16 width = 0, height = 0;
        tjs_uint32 alphaDecodeAttr = 0;

        struct Frame {
            // Common frame header
            tjs_uint32 sizeOfFrame = 0;
            tjs_uint32 indexOfCurFrame = 0;
            tjs_uint16 alphaChannelWidth = 0, alphaChannelHeight = 0;
            tjs_uint16 frameWidth = 0, frameHeight = 0;
            std::vector<tjs_uint8> rgba; // BGRA, frameWidth * 4 pitch
        };
        std::vector<Frame> frames;
    };

    // tTJSBinaryStream::ReadBuffer returns void, so short reads are detected
    // through Read(), which reports the byte count actually transferred.
    static bool ReadExact(tTJSBinaryStream *stream, void *buf, tjs_uint size) {
        return size == 0 || stream->Read(buf, size) == size;
    }

    /**
     * Decode one frame's JPEG (optionally zlib-alpha) payload into BGRA.
     * alpha == nullptr means "no alpha plane" (alphaDecodeAttr != 2 or
     * yuv420p frame). This is the pure core of tTJSNI_AlphaMovie::open.
     */
    bool DecodeFrame(const tjs_uint8 *payload, tjs_uint32 payloadLen,
                     const tjs_uint8 alpha[], bool hasAlpha,
                     tjs_uint16 frameWidth, tjs_uint16 frameHeight,
                     uint8_t qtbl[3][64], std::vector<tjs_uint8> &rgba) {
        EnsureAlphaMovieTablesInitialized();
        rgba.assign(static_cast<size_t>(frameWidth) * frameHeight * 4, 0);
        BufferManager stream(const_cast<tjs_uint8 *>(payload), payloadLen);
        // hasAlpha follows the container (upstream: true for the plain JPEG
        // path, false for the zlib-alpha path where alpha comes separately).
        DecodeAndConvertToRGBA(&stream, qtbl, rgba.data(), frameWidth,
                               frameHeight, alpha, hasAlpha);
        return true;
    }

    /**
     * Parse the whole file into memory (upstream also loads eagerly).
     * Returns false when the file is not an .amv or is truncated.
     */
    bool LoadMovie(tTJSBinaryStream *filePtr, Movie &movie) {
        EnsureAlphaMovieTablesInitialized();
        if(!filePtr)
            return false;
        const tjs_uint64 fileSize = filePtr->GetSize();
        if(fileSize < 40)
            return false;

        filePtr->SetPosition(0);
        char magic[4] = { 0 };
        tjs_uint32 sizeOfFile = 0, revision = 0, quantSizePlusHdr = 0;
        tjs_uint32 unk = 0, unk2 = 0;
        if(!ReadExact(filePtr, magic, 4) ||
           !ReadExact(filePtr, &sizeOfFile, 4) ||
           !ReadExact(filePtr, &revision, 4) ||
           !ReadExact(filePtr, &quantSizePlusHdr, 4) ||
           !ReadExact(filePtr, &unk, 4) ||
           !ReadExact(filePtr, &movie.frameCount, 4) ||
           !ReadExact(filePtr, &unk2, 4) ||
           !ReadExact(filePtr, &movie.frameRate, 4) ||
           !ReadExact(filePtr, &movie.width, 2) ||
           !ReadExact(filePtr, &movie.height, 2) ||
           !ReadExact(filePtr, &movie.alphaDecodeAttr, 4))
            return false;
        if(std::memcmp(magic, "AJPM", 4) != 0)
            return false;

        uint8_t qtbl[3][64] = { { 0 } };
        const bool isZlib = movie.alphaDecodeAttr == 2;
        if(isZlib) { // qtbl = 64 * 2
            if(quantSizePlusHdr - 40 != 64 * 2)
                return false;
            for(int i = 0; i < 2; i++)
                if(!ReadExact(filePtr, qtbl[i], 64))
                    return false;
        } else { // qtbl = 64 * 3
            if(quantSizePlusHdr - 40 != 64 * 3)
                return false;
            for(int i = 0; i < 3; i++)
                if(!ReadExact(filePtr, qtbl[i], 64))
                    return false;
        }

        // 不做优化，直接全量载入 (upstream loads every frame eagerly too)
        movie.frames.reserve(movie.frameCount);
        filePtr->SetPosition(quantSizePlusHdr);
        for(tjs_uint32 currF = 0; currF < movie.frameCount; currF++) {
            Movie::Frame frame;
            if(!ReadExact(filePtr, magic, 4) ||
               !ReadExact(filePtr, &frame.sizeOfFrame, 4) ||
               !ReadExact(filePtr, &frame.indexOfCurFrame, 4) ||
               !ReadExact(filePtr, &frame.alphaChannelWidth, 2) ||
               !ReadExact(filePtr, &frame.alphaChannelHeight, 2) ||
               !ReadExact(filePtr, &frame.frameWidth, 2) ||
               !ReadExact(filePtr, &frame.frameHeight, 2))
                return false;
            frame.sizeOfFrame -= (isZlib ? 16 : 12);
            tjs_uint32 zlibBufferSize = 0;
            if(isZlib && !ReadExact(filePtr, &zlibBufferSize, 4))
                return false;

            // filter
            if(frame.frameWidth == 0 || frame.frameHeight == 0) {
                movie.frames.push_back(std::move(frame));
                continue;
            }

            if(isZlib) { // zlib alpha + JPEG YUV
                std::vector<tjs_uint8> cache(zlibBufferSize);
                if(!ReadExact(filePtr, cache.data(), zlibBufferSize))
                    return false;
                uLongf alphaSize =
                    static_cast<uLongf>(frame.frameWidth) * frame.frameHeight;
                std::vector<tjs_uint8> alphaBuffer(alphaSize);
                if(uncompress(alphaBuffer.data(), &alphaSize, cache.data(),
                              zlibBufferSize) != Z_OK)
                    return false;
                const tjs_uint32 yuvLen = frame.sizeOfFrame - zlibBufferSize;
                cache.resize(yuvLen);
                if(!ReadExact(filePtr, cache.data(), yuvLen))
                    return false;
                if(!DecodeFrame(cache.data(), yuvLen, alphaBuffer.data(), false,
                                frame.frameWidth, frame.frameHeight, qtbl,
                                frame.rgba))
                    return false;
            } else { // JPEG with built-in alpha (yuva420p)
                std::vector<tjs_uint8> cache(frame.sizeOfFrame);
                if(!ReadExact(filePtr, cache.data(), frame.sizeOfFrame))
                    return false;
                if(!DecodeFrame(cache.data(), frame.sizeOfFrame, nullptr, true,
                                frame.frameWidth, frame.frameHeight, qtbl,
                                frame.rgba))
                    return false;
            }
            movie.frames.push_back(std::move(frame));
        }
        return true;
    }

    /**
     * Resolve a Layer from a TJS variant (showNextImage's argument).
     * Throws the engine's "specify a Layer" message otherwise.
     */
    tTJSNI_Layer *RequireLayer(const tTJSVariant &layer) {
        tTJSVariantClosure clo = layer.AsObjectClosureNoAddRef();
        tTJSNI_Layer *src = nullptr;
        if(clo.Object &&
           TJS_SUCCEEDED(clo.Object->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
               reinterpret_cast<iTJSNativeInstance **>(&src))) &&
           src)
            return src;
        TVPThrowExceptionMessage(
            TJS_W("AlphaMovie: the argument must be a Layer"));
        return nullptr;
    }

} // namespace alpha_movie

/**
 * AlphaMovie 用ネイティブインスタンス（TJS クラス "AlphaMovie"）
 */
class AlphaMovie {
    typedef alpha_movie::Movie Movie;

public:
    AlphaMovie() = default;
    ~AlphaMovie() { clear(); }

    void open(ttstr fileName) {
        clear();
        std::unique_ptr<tTJSBinaryStream> filePtr(
            TVPCreateStream(fileName, TJS_BS_READ));
        auto loaded = std::unique_ptr<Movie>(new Movie());
        if(!alpha_movie::LoadMovie(filePtr.get(), *loaded))
            return;

        movie = std::move(loaded);
        numOfFrame = static_cast<tjs_int>(movie->frameCount);
        FPSRate = movie->frameRate;
        screenWidth = movie->width;
        screenHeight = movie->height;
        frame = 0;
    }

    void clear() {
        movie.reset();
        numOfFrame = 0;
        frame = 0;
    }

    tjs_int showNextImage(tTJSVariant layer) {
        tTJSNI_Layer *src = alpha_movie::RequireLayer(layer);
        if(!movie)
            TVPThrowExceptionMessage(TJS_W("AlphaMovie: no movie is open"));
        if(movie->frames.empty())
            TVPThrowExceptionMessage(TJS_W("AlphaMovie: movie has no frames"));

        if(static_cast<long>(src->GetImageWidth()) != screenWidth ||
           static_cast<long>(src->GetImageHeight()) != screenHeight)
            src->SetImageSize(screenWidth, screenHeight);
        if(static_cast<long>(src->GetWidth()) != screenWidth ||
           static_cast<long>(src->GetHeight()) != screenHeight)
            src->SetSize(screenWidth, screenHeight);

        frame++;
        if(frame > static_cast<tjs_int>(movie->frames.size()))
            frame = 1;
        const Movie::Frame &currentFrame = movie->frames[frame - 1];
        if(currentFrame.rgba.empty())
            return frame;

        const long left = std::max(0L, static_cast<long>(left_));
        const long top = std::max(0L, static_cast<long>(top_));
        const long copyWidth =
            std::min(static_cast<long>(screenWidth) - left,
                     static_cast<long>(currentFrame.frameWidth));
        const long copyHeight =
            std::min(static_cast<long>(screenHeight) - top,
                     static_cast<long>(currentFrame.frameHeight));
        if(copyWidth <= 0 || copyHeight <= 0)
            return frame;
        // 解码帧整块覆盖目标矩形：staging 只按这块矩形标脏，不必回读旧帧。
        tTVPMainImageWriteScope scope(
            src,
            tTVPRect(static_cast<tjs_int>(left), static_cast<tjs_int>(top),
                     static_cast<tjs_int>(left + copyWidth),
                     static_cast<tjs_int>(top + copyHeight)),
            false);
        auto *pixels = static_cast<tjs_uint8 *>(scope.Buffer);
        const tjs_int pitch = src->GetMainImagePixelBufferPitch();
        if(!pixels || pitch == 0)
            TVPThrowExceptionMessage(
                TJS_W("AlphaMovie cannot access the layer image buffer"));
        for(long y = 0; y < copyHeight; y++) {
            std::memcpy(pixels + (top + y) * pitch + left * 4,
                        currentFrame.rgba.data() +
                            static_cast<size_t>(y) * currentFrame.frameWidth *
                                4,
                        static_cast<size_t>(copyWidth) * 4);
        }
        src->SetImageModified(true);
        src->Update(tTVPRect(static_cast<tjs_int>(left),
                             static_cast<tjs_int>(top),
                             static_cast<tjs_int>(left + copyWidth),
                             static_cast<tjs_int>(top + copyHeight)));
        return frame;
    }

    bool isPlaying() const { return isPlaying_; }
    void play() { isPlaying_ = true; }

    void stop() {
        clear();
        isPlaying_ = false;
    }

    void setPosition(tjs_int x, tjs_int y) {
        left_ = x;
        top_ = y;
    }

    void setNextMovieFile(ttstr) {
        // nothing to do (upstream stub)
    }

    // ---- properties (same set as the upstream native class) ----
    tjs_int GetNumOfFrame() const { return numOfFrame; }
    void SetNumOfFrame(tjs_int v) { numOfFrame = v; }
    tjs_int GetFrame() const { return frame; }
    void SetFrame(tjs_int v) { frame = v; }
    bool GetLoop() const { return loop; }
    void SetLoop(bool v) { loop = v; }
    bool GetNextLoop() const { return nextLoop; }
    void SetNextLoop(bool v) { nextLoop = v; }
    tjs_int GetPreloadSamples() const { return preloadSamples; }
    void SetPreloadSamples(tjs_int v) { preloadSamples = v; }
    tjs_int GetLeft() const { return left_; }
    void SetLeft(tjs_int v) { left_ = v; }
    tjs_int GetTop() const { return top_; }
    void SetTop(tjs_int v) { top_ = v; }
    tjs_int GetScreenWidth() const { return screenWidth; }
    void SetScreenWidth(tjs_int v) { screenWidth = v; }
    tjs_int GetScreenHeight() const { return screenHeight; }
    void SetScreenHeight(tjs_int v) { screenHeight = v; }
    tjs_real GetFPSScale() const { return FPSScale; }
    void SetFPSScale(tjs_real v) { FPSScale = v; }
    tjs_real GetFPSRate() const { return FPSRate; }
    void SetFPSRate(tjs_real v) { FPSRate = v; }

private:
    std::unique_ptr<Movie> movie;

    bool isPlaying_ = false;
    tjs_int numOfFrame = 0;
    tjs_int frame = 0;
    bool loop = false;
    bool nextLoop = false;
    tjs_int preloadSamples = 0;
    tjs_int left_ = 0;
    tjs_int top_ = 0;
    tjs_int screenWidth = 0;
    tjs_int screenHeight = 0;
    tjs_real FPSScale = 1.0;
    tjs_real FPSRate = 1.0;
};

// ----------------------------------- クラスの登録

// AlphaMovie is a stand-alone TJS class registered on the global object
// ("new AlphaMovie()"), not a Layer member, so NCB_REGISTER_CLASS is used.
NCB_REGISTER_CLASS(AlphaMovie) {
    Constructor();
    NCB_METHOD(open);
    NCB_METHOD(clear);
    NCB_METHOD(showNextImage);
    NCB_METHOD(isPlaying);
    NCB_METHOD(play);
    NCB_METHOD(stop);
    NCB_METHOD(setPosition);
    NCB_METHOD(setNextMovieFile);
    NCB_PROPERTY(numOfFrame, AlphaMovie::GetNumOfFrame,
                 AlphaMovie::SetNumOfFrame);
    NCB_PROPERTY(frame, AlphaMovie::GetFrame, AlphaMovie::SetFrame);
    NCB_PROPERTY(loop, AlphaMovie::GetLoop, AlphaMovie::SetLoop);
    NCB_PROPERTY(nextLoop, AlphaMovie::GetNextLoop, AlphaMovie::SetNextLoop);
    NCB_PROPERTY(preloadSamples, AlphaMovie::GetPreloadSamples,
                 AlphaMovie::SetPreloadSamples);
    NCB_PROPERTY(left, AlphaMovie::GetLeft, AlphaMovie::SetLeft);
    NCB_PROPERTY(top, AlphaMovie::GetTop, AlphaMovie::SetTop);
    NCB_PROPERTY(screenWidth, AlphaMovie::GetScreenWidth,
                 AlphaMovie::SetScreenWidth);
    NCB_PROPERTY(screenHeight, AlphaMovie::GetScreenHeight,
                 AlphaMovie::SetScreenHeight);
    NCB_PROPERTY(FPSScale, AlphaMovie::GetFPSScale, AlphaMovie::SetFPSScale);
    NCB_PROPERTY(FPSRate, AlphaMovie::GetFPSRate, AlphaMovie::SetFPSRate);
}
