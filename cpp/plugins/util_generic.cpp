//---------------------------------------------------------------------------
// util_generic : biscrat 系发行包里常见的小工具插件（Digest / 字节序常量）
//
// 部分游戏的 patch.tjs / utils.tjs 会用
//   Digest.sha256(str, tpdmLittleEndian)
// 再把结果当作图片名映射/校验用的键。
//
// 参考 out/upstream/krkrsdl3/plugins/util_generic.cpp（krkrsdl3 c774f5e）。
// 上游那份直接调 7zip 的 Sha256_* ，本仓库没有 SHA-256 实现，这里自带一份
// 标准实现（FIPS 180-4），不引入新依赖。
//---------------------------------------------------------------------------

#include "tp_stub.h"
#include "ncbind.hpp"

#include "util_generic.h"

#include <cstring>
#include <string>

//---------------------------------------------------------------------------
// SHA-256 (FIPS 180-4)
//---------------------------------------------------------------------------
namespace UtilGeneric {
    namespace {

        constexpr std::uint32_t K[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b,
            0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
            0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7,
            0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
            0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152,
            0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
            0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
            0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
            0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
            0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
            0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
            0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
        };

        constexpr std::uint32_t IV[8] = {
            0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
            0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
        };

        inline std::uint32_t Rotr(std::uint32_t value, int bits) {
            return (value >> bits) | (value << (32 - bits));
        }

        void Compress(std::uint32_t state[8], const std::uint8_t block[64]) {
            std::uint32_t w[64];
            for(int i = 0; i < 16; ++i) {
                w[i] = (std::uint32_t)block[i * 4] << 24 |
                    (std::uint32_t)block[i * 4 + 1] << 16 |
                    (std::uint32_t)block[i * 4 + 2] << 8 |
                    (std::uint32_t)block[i * 4 + 3];
            }
            for(int i = 16; i < 64; ++i) {
                const std::uint32_t s0 =
                    Rotr(w[i - 15], 7) ^ Rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
                const std::uint32_t s1 =
                    Rotr(w[i - 2], 17) ^ Rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
                w[i] = w[i - 16] + s0 + w[i - 7] + s1;
            }

            std::uint32_t a = state[0];
            std::uint32_t b = state[1];
            std::uint32_t c = state[2];
            std::uint32_t d = state[3];
            std::uint32_t e = state[4];
            std::uint32_t f = state[5];
            std::uint32_t g = state[6];
            std::uint32_t h = state[7];

            for(int i = 0; i < 64; ++i) {
                const std::uint32_t s1 = Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25);
                const std::uint32_t ch = (e & f) ^ (~e & g);
                const std::uint32_t t1 = h + s1 + ch + K[i] + w[i];
                const std::uint32_t s0 = Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22);
                const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
                const std::uint32_t t2 = s0 + maj;
                h = g;
                g = f;
                f = e;
                e = d + t1;
                d = c;
                c = b;
                b = a;
                a = t1 + t2;
            }

            state[0] += a;
            state[1] += b;
            state[2] += c;
            state[3] += d;
            state[4] += e;
            state[5] += f;
            state[6] += g;
            state[7] += h;
        }

        void Hash(const void *data, std::size_t length,
                  std::uint8_t digest[32]) {
            std::uint32_t state[8];
            std::memcpy(state, IV, sizeof state);

            const auto *bytes = static_cast<const std::uint8_t *>(data);
            std::size_t remaining = length;
            while(remaining >= 64) {
                Compress(state, bytes);
                bytes += 64;
                remaining -= 64;
            }

            // padding: 0x80, zeros, then the 64 bit big endian bit length
            std::uint8_t tail[128] = {};
            if(remaining)
                std::memcpy(tail, bytes, remaining);
            tail[remaining] = 0x80;
            const bool twoBlocks = remaining + 1 + 8 > 64;
            const std::size_t tailSize = twoBlocks ? 128 : 64;
            const std::uint64_t bitLength =
                static_cast<std::uint64_t>(length) * 8;
            for(int i = 0; i < 8; ++i) {
                tail[tailSize - 1 - (std::size_t)i] =
                    static_cast<std::uint8_t>(bitLength >> (i * 8));
            }
            Compress(state, tail);
            if(twoBlocks)
                Compress(state, tail + 64);

            for(int i = 0; i < 8; ++i) {
                digest[i * 4] = static_cast<std::uint8_t>(state[i] >> 24);
                digest[i * 4 + 1] = static_cast<std::uint8_t>(state[i] >> 16);
                digest[i * 4 + 2] = static_cast<std::uint8_t>(state[i] >> 8);
                digest[i * 4 + 3] = static_cast<std::uint8_t>(state[i]);
            }
        }

    } // namespace

    std::string Sha256Hex(const void *data, std::size_t length) {
        std::uint8_t digest[32];
        Hash(data, length, digest);

        static constexpr char hex[] = "0123456789abcdef";
        std::string result;
        result.reserve(sizeof digest * 2);
        for(const std::uint8_t byte : digest) {
            result.push_back(hex[byte >> 4]);
            result.push_back(hex[byte & 0xf]);
        }
        return result;
    }

    std::string Sha256HexUtf16(const char16_t *text, std::size_t length) {
        // The original plug-in hashed the UTF-16 code units as little-endian
        // bytes (see krkrsdl3 util_generic.cpp:54-58), so digests must be taken
        // over the encoded code units, not over a re-encoded UTF-8 string.
        std::string bytes;
        if(!text) {
            return Sha256Hex(nullptr, 0);
        }
        bytes.resize(length * 2);
        for(std::size_t i = 0; i < length; ++i) {
            bytes[i * 2] = static_cast<char>(text[i] & 0xffu);
            bytes[i * 2 + 1] = static_cast<char>((text[i] >> 8) & 0xffu);
        }
        return Sha256Hex(bytes.data(), bytes.size());
    }

} // namespace UtilGeneric

//---------------------------------------------------------------------------
// Digest クラス
//---------------------------------------------------------------------------
#define NCB_MODULE_NAME TJS_W("util_generic.dll")

class Digest {
public:
    /**
     * SHA-256 を計算し、64 桁の 16 進文字列で返す
     *
     * 文字列は UTF-16 のコード単位をリトルエンディアンのバイト列として、
     * octet はその中身をそのままハッシュする（元の util_generic.dll と同じ）。
     * 数値などその他の型は文字列化してから同じ経路で処理する。
     *
     * @param value  入力値（文字列 / octet / その他）
     * @param endian バイト順（tpdmLittleEndian = 0 / tpdmBigEndian = 1）。
     *               上流実装と同じく互換のため受け取るだけで結果には影響しない。
     */
    static tjs_error sha256(tTJSVariant *result, tjs_int numparams,
                            tTJSVariant **param, iTJSDispatch2 *) {
        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;

        // 上流 krkrsdl3 版も endian を無視している（util_generic.cpp:41）。
        std::string hex;
        if(param[0]->Type() == tvtOctet) {
            tTJSVariantOctet *octet = param[0]->AsOctetNoAddRef();
            hex = UtilGeneric::Sha256Hex(octet->GetData(), octet->GetLength());
        } else {
            const ttstr text(*param[0]);
            hex = UtilGeneric::Sha256HexUtf16(
                reinterpret_cast<const char16_t *>(text.c_str()),
                static_cast<std::size_t>(text.GetLen()));
        }

        if(result)
            *result = ttstr(hex);
        return TJS_S_OK;
    }
};

NCB_REGISTER_CLASS(Digest) {
    RawCallback(TJS_W("sha256"), &Class::sha256, TJS_STATICMEMBER);
}

//---------------------------------------------------------------------------
// グローバル定数：TJS 側から tpdmLittleEndian / tpdmBigEndian を直接使う
//---------------------------------------------------------------------------
static void InitPlugin_UtilGeneric() {
    iTJSDispatch2 *global = TVPGetScriptDispatch();
    if(!global)
        return;

    tTJSVariant vLittle((tjs_int)0);
    global->PropSet(TJS_MEMBERENSURE | TJS_IGNOREPROP,
                    TJS_W("tpdmLittleEndian"), nullptr, &vLittle, global);

    tTJSVariant vBig((tjs_int)1);
    global->PropSet(TJS_MEMBERENSURE | TJS_IGNOREPROP, TJS_W("tpdmBigEndian"),
                    nullptr, &vBig, global);

    global->Release();
}

NCB_PRE_REGIST_CALLBACK(InitPlugin_UtilGeneric);
