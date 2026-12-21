//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// XP3 virtual file system support
//---------------------------------------------------------------------------
#pragma once

#include "StorageIntf.h"

#include <atomic>

/*[*/
//---------------------------------------------------------------------------
// Extraction filter related
//---------------------------------------------------------------------------
#pragma pack(push, 4)

struct tTVPXP3ExtractionFilterInfo {
    const tjs_uint SizeOfSelf; // structure size of
                               // tTVPXP3ExtractionFilterInfo itself
    const tjs_uint64 Offset; // offset of the buffer data in
                             // uncompressed stream position
    void *Buffer; // target data buffer
    const tjs_uint BufferSize; // buffer size in bytes pointed by "Buffer"
    const tjs_uint32 FileHash; // hash value of the file (since inteface v2)
    const ttstr &FileName;

    tTVPXP3ExtractionFilterInfo(tjs_uint64 offset, void *buffer,
                                tjs_uint buffersize, tjs_uint32 filehash,
                                const ttstr &filename) :
        Offset(offset), Buffer(buffer), BufferSize(buffersize),
        FileHash(filehash), FileName(filename),
        SizeOfSelf(sizeof(tTVPXP3ExtractionFilterInfo)) {
        ;
    }
};

#pragma pack(pop)

#define TVP_tTVPXP3ArchiveExtractionFilter_CONVENTION
// TVP_tTVPXP3ArchiveExtractionFilter_CONV is _stdcall on win32
// platforms, for backward application compatibility.

typedef void(TVP_tTVPXP3ArchiveExtractionFilter_CONVENTION
                 *tTVPXP3ArchiveExtractionFilter)(
    tTVPXP3ExtractionFilterInfo *info, tTJSVariant *ctx);

typedef tjs_int(
    TVP_tTVPXP3ArchiveExtractionFilter_CONVENTION *tTVPXP3ArchiveContentFilter)(
    const ttstr &filepath, const ttstr &archivename, tjs_uint64 filesize,
    tTJSVariant *ctx);

/*]*/
//---------------------------------------------------------------------------
TJS_EXP_FUNC_DEF(void, TVPSetXP3ArchiveExtractionFilter,
                 (tTVPXP3ArchiveExtractionFilter filter));

TJS_EXP_FUNC_DEF(void, TVPSetXP3ArchiveContentFilter,
                 (tTVPXP3ArchiveContentFilter filter));
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// tTVPXP3Archive  : XP3 ( TVP's native archive format ) Implmentation
//---------------------------------------------------------------------------
#define TVP_XP3_INDEX_ENCODE_METHOD_MASK 0x07
#define TVP_XP3_INDEX_ENCODE_RAW 0
#define TVP_XP3_INDEX_ENCODE_ZLIB 1

#define TVP_XP3_INDEX_CONTINUE 0x80

#define TVP_XP3_FILE_PROTECTED (1 << 31)

// 受保护条目"无解码器时被原样放行"的诊断开关：KRKR2_XP3_PROTECTED=reject|warn|silent
// （默认 warn，见 XP3Archive.cpp 的解析）。TVPAllowExtractProtectedStorage
// 默认值保持 true
// 不变：它是"建索引就整档拒绝"的旧开关，改默认会打断启动目标校验与有解码器的
// 受保护档。
#define TVP_XP3_PROTECTED_ENV "KRKR2_XP3_PROTECTED"

// 重打包（XP3 → 7z 容器）**丢弃**保护位：7z 的 File
// 条目没有对应字段，而重打包是按 "存储字节"透传内容，重标 protected
// 只会骗过读路径。这条决定同时被 XP3ArchiveRepack.cpp（static_assert）与
// tests/unit/core/archive/
// xp3_protected_test.cpp（STATIC_REQUIRE）锁住；改语义必须同时改这两处与警告文案。
inline constexpr bool TVPXP3RepackDropsProtectionBit = true;


#define TVP_XP3_SEGM_ENCODE_METHOD_MASK 0x07
#define TVP_XP3_SEGM_ENCODE_RAW 0
#define TVP_XP3_SEGM_ENCODE_ZLIB 1

//---------------------------------------------------------------------------
extern bool TVPIsXP3Archive(const ttstr &name); // check XP3 archive
extern bool TVPHasXP3Filters();
extern void TVPInitXP3SegmentCacheHook();
extern void TVPClearXP3SegmentCache(); // clear XP3 segment cache
//---------------------------------------------------------------------------
struct tTVPXP3ArchiveSegment {
    tjs_uint64 Start; // start position in archive storage
    tjs_uint64 Offset; // offset in in-archive storage (in
                       // uncompressed offset)
    tjs_uint64 OrgSize; // original segment (uncompressed) size
    tjs_uint64 ArcSize; // in-archive segment (compressed) size
    bool IsCompressed; // is compressed ?
};

//---------------------------------------------------------------------------
class tTVPXP3Archive : public tTVPArchive {
public:
    struct tArchiveItem {
        ttstr Name;
        tjs_uint32 FileHash{};
        tjs_uint64 OrgSize{}; // original ( uncompressed ) size
        tjs_uint64 ArcSize{}; // in-archive size
        std::vector<tTVPXP3ArchiveSegment> Segments;
        // TVP_XP3_FILE_PROTECTED 来自索引里该条目的 File/info flags。以前这个位
        // 只在建索引时用来（可选地）抛异常，建完就丢，读路径无法判断"拿到的
        // 存储字节到底是不是密文"。保留它是 B+ 方案可诊断性的前提。
        bool IsProtected{};

        bool operator<(const tArchiveItem &rhs) const {
            return this->Name < rhs.Name;
        }
    };

    tjs_int Count = 0;

    std::vector<tArchiveItem> ItemVector;

    // 直接构造及重打包子类沿用 Init 接管输入、成功或失败均关闭的契约。
    void Init(tTJSBinaryStream *st, tjs_int64 offset,
              bool normalizeName = true);
    // 注册器借用输入；解析失败时不能销毁调用方持有的流。
    void ReadIndex(tTJSBinaryStream *st, tjs_int64 offset, bool normalizeName);

public:
    tTVPXP3Archive(const ttstr &name, int) : tTVPArchive(name) {}

    tTVPXP3Archive(const ttstr &name, tTJSBinaryStream *st = nullptr,
                   tjs_int64 offset = -1, bool normalizeFileName = true);

    ~tTVPXP3Archive() override;

    static tTVPArchive *Create(const ttstr &name,
                               tTJSBinaryStream *st = nullptr,
                               bool normalizeFileName = true);

    tjs_uint GetCount() override { return Count; }

    [[nodiscard]] const ttstr &GetName(tjs_uint idx) const {
        return ItemVector[idx].Name;
    }

    [[nodiscard]] tjs_uint32 GetFileHash(tjs_uint idx) const {
        return ItemVector[idx].FileHash;
    }

    ttstr GetName(tjs_uint idx) override { return ItemVector[idx].Name; }

    [[nodiscard]] const ttstr &GetName() const { return ArchiveName; }

    tTJSBinaryStream *CreateStreamByIndex(tjs_uint idx) override;

    // 该归档里置了 TVP_XP3_FILE_PROTECTED 的条目数（读路径用来生成 "(+N
    // more)"）。
    [[nodiscard]] tjs_uint GetProtectedItemCount() const;

private:
    static bool FindChunk(const tjs_uint8 *data, const tjs_uint8 *name,
                          tjs_uint &start, tjs_uint &size);

    static tjs_int16 ReadI16FromMem(const tjs_uint8 *mem);

    static tjs_int32 ReadI32FromMem(const tjs_uint8 *mem);

    static tjs_int64 ReadI64FromMem(const tjs_uint8 *mem);

    // 一个归档只提示一次（解包/遍历会反复读同一条目）。用 exchange 保证多线程
    // 下也只打一行。
    std::atomic<bool> ProtectedServedWarned{ false };
    // 读路径判定受保护条目"没有解码器"时的行为。见 XP3Archive.cpp 里的
    // KRKR2_XP3_PROTECTED 解析。
    void HandleProtectedRead(const tArchiveItem &item);
};
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// tTVPXP3ArchiveStream  : XP3 In-Archive Stream Implmentation
//---------------------------------------------------------------------------
class tTVPSegmentData;

class tTVPXP3ArchiveStream : public tTJSBinaryStream {
    tTVPXP3Archive *Owner;

    tjs_int StorageIndex; // index in archive

    std::vector<tTVPXP3ArchiveSegment> *Segments;
    tTJSBinaryStream *Stream;
    tjs_uint64 OrgSize; // original storage size

    tjs_int CurSegmentNum;
    tTVPXP3ArchiveSegment *CurSegment;
    // currently opened segment ( nullptr for not opened )

    tjs_int LastOpenedSegmentNum;

    tjs_uint64 CurPos; // current position in absolute file position

    tjs_uint64 SegmentRemain; // remain bytes in current segment
    tjs_uint64 SegmentPos; // offset from current segment's start

    tTVPSegmentData *SegmentData; // uncompressed segment data

    bool SegmentOpened;
    tTJSVariant FilterContext;

public:
    tTVPXP3ArchiveStream(tTVPXP3Archive *owner, tjs_int storageindex,
                         std::vector<tTVPXP3ArchiveSegment> *segments,
                         tTJSBinaryStream *stream, tjs_uint64 orgsize);

    ~tTVPXP3ArchiveStream() override;

    tTJSVariant &GetFilterContext() { return FilterContext; }

private:
    void EnsureSegment(); // ensure accessing to current segment
    void SeekToPosition(tjs_uint64 pos); // open segment at 'pos' and seek
    bool OpenNextSegment();

public:
    tjs_uint64 Seek(tjs_int64 offset, tjs_int whence) override;

    tjs_uint Read(void *buffer, tjs_uint read_size) override;

    tjs_uint Write(const void *buffer, tjs_uint write_size) override;

    tjs_uint64 GetSize() override;
};
