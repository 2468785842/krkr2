#include "TVPPlatform.h"
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "RenderManager.h"
#include "RenderCleanup.h"

#include "MsgIntf.h"
#include "MsgIntf.h"
#include "Krkr2Profile.h"
#include "LayerBitmapIntf.h"
#include "SysInitIntf.h"
#include "tvpgl.h"
#include <cassert>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include "ThreadIntf.h"
// 布尔开关的统一解析（KRKR2_GPU_STATS 等）；只用头文件里的 inline。
#include "EnvSwitch.h"
#include "argb.h"
extern "C" {
#include <stdint.h>
#ifndef UINT64_C
#define UINT64_C(x) (x##ULL)
#endif
#ifndef __STDC_CONSTANT_MACROS
#define __STDC_CONSTANT_MACROS
#endif
#include "libswscale/swscale.h"
};
#include "imageops/ImageOps.h"
#include "RenderHost.h"
// Keep the software renderer hash implementation local to this translation
// unit.
#define XXH_INLINE_ALL
#include <xxhash.h>
#include "tjsHashSearch.h"
#include "EventIntf.h"
#include "lz4.h"

// #define USE_SWSCALE
#define USE_IMAGEOPS_AFFINE

//---------------------------------------------------------------------------
// heap allocation functions for bitmap bits
//---------------------------------------------------------------------------
typedef uint32_t tTJSPointerSizedInteger;
// this must be a integer type that has the same size with the normal
// pointer ( void *)
//---------------------------------------------------------------------------
#pragma pack(push, 1)
struct tTVPLayerBitmapMemoryRecord {
    void *alloc_ptr; // allocated pointer
    tjs_uint size; // original bmp bits size, in bytes
    tjs_uint32 sentinel_backup1; // sentinel value 1
    tjs_uint32 sentinel_backup2; // sentinel value 2
};
#pragma pack(pop)

#if defined(TVP_PLATFORM_WINDOWS)
// #define CHECK_MEM_OVERRUN
#define PAGE_NOACCESS 0x01
#define PAGE_READWRITE 0x04
#endif


//---------------------------------------------------------------------------
static void *TVPAllocBitmapBits(tjs_uint size, tjs_uint width,
                                tjs_uint height) {
    if(size == 0)
        return nullptr;

#if defined(TVP_PLATFORM_WINDOWS) && defined(CHECK_MEM_OVERRUN)
    {
        tjs_uint8 *ptr;
        size += sizeof(tTVPLayerBitmapMemoryRecord);
        uint32_t pagesize = (size + 4095) & ~4095;
        ptr = (tjs_uint8 *)malloc(pagesize + 8192);
        uint8_t *p = (uint8_t *)(((intptr_t)ptr + 4095) & ~4095);
        tTVPLayerBitmapMemoryRecord *hdr =
            (tTVPLayerBitmapMemoryRecord *)(p + pagesize - size);
        DWORD old;
        VirtualProtect(p + pagesize, 4096, PAGE_NOACCESS, &old);
        hdr->alloc_ptr = ptr;
        hdr->size = size;
        return hdr + 1;
    }
#endif

    tjs_uint8 *ptrorg, *ptr;
    tjs_uint allocbytes = 16 + size + sizeof(tTVPLayerBitmapMemoryRecord) +
        sizeof(tjs_uint32) * 2;
    krkr::render::CheckMemory();
    ptr = ptrorg = (tjs_uint8 *)malloc(allocbytes);
    if(!ptr)
        TVPThrowExceptionMessage(
            TVPCannotAllocateBitmapBits, TJS_W("at TVPAllocBitmapBits"),
            ttstr((tjs_int)allocbytes) + TJS_W("(") + ttstr((int)width) +
                TJS_W("x") + ttstr((int)height) + TJS_W(")"));
    // align to a paragraph ( 16-bytes )
    ptr += 16 + sizeof(tTVPLayerBitmapMemoryRecord);
    *reinterpret_cast<tTJSPointerSizedInteger *>(&ptr) >>= 4;
    *reinterpret_cast<tTJSPointerSizedInteger *>(&ptr) <<= 4;

    tTVPLayerBitmapMemoryRecord *record =
        (tTVPLayerBitmapMemoryRecord *)(ptr -
                                        sizeof(tTVPLayerBitmapMemoryRecord) -
                                        sizeof(tjs_uint32));

    // fill memory allocation record
    record->alloc_ptr = (void *)ptrorg;
    record->size = size;
    record->sentinel_backup1 = rand() + (rand() << 16);
    record->sentinel_backup2 = rand() + (rand() << 16);

    // set sentinel
    *(tjs_uint32 *)(ptr - sizeof(tjs_uint32)) = ~record->sentinel_backup1;
    *(tjs_uint32 *)(ptr + size) = ~record->sentinel_backup2;
    // Stored sentinels are nagated, to avoid that the sentinel
    // backups in tTVPLayerBitmapMemoryRecord becomes the same value
    // as the sentinels. This trick will make the detection of the
    // memory corruption easier. Because on some occasions, running
    // memory writing will write the same values at first sentinel and
    // the tTVPLayerBitmapMemoryRecord.

    // return buffer pointer
    return ptr;
}
//---------------------------------------------------------------------------
static void TVPFreeBitmapBits(void *ptr) {
    if(ptr) {
#if defined(TVP_PLATFORM_WINDOWS) && defined(CHECK_MEM_OVERRUN)
        tjs_uint8 *p = ((tjs_uint8 *)ptr) - sizeof(tTVPLayerBitmapMemoryRecord);
        tTVPLayerBitmapMemoryRecord *hdr = (tTVPLayerBitmapMemoryRecord *)p;
        DWORD old;
        VirtualProtect(p + hdr->size, 4096, PAGE_READWRITE, &old);
        free(hdr->alloc_ptr);
        return;
#endif
        // get memory allocation record pointer
        tjs_uint8 *bptr = (tjs_uint8 *)ptr;
        tTVPLayerBitmapMemoryRecord *record =
            (tTVPLayerBitmapMemoryRecord *)(bptr -
                                            sizeof(
                                                tTVPLayerBitmapMemoryRecord) -
                                            sizeof(tjs_uint32));

        // check sentinel
        if(~(*(tjs_uint32 *)(bptr - sizeof(tjs_uint32))) !=
           record->sentinel_backup1)
            TVPThrowExceptionMessage(
                TJS_W("Layer bitmap: Buffer underrun detected. Check your "
                      "drawing code!"));
        if(~(*(tjs_uint32 *)(bptr + record->size)) != record->sentinel_backup2)
            TVPThrowExceptionMessage(
                TJS_W("Layer bitmap: Buffer overrun detected. Check your "
                      "drawing code!"));

        free(record->alloc_ptr);
    }
}
//---------------------------------------------------------------------------

#if 0
//---------------------------------------------------------------------------
// tTVPBitmap : internal bitmap object
//---------------------------------------------------------------------------
/*
important:
Note that each lines must be started at tjs_uint32 ( 4bytes ) aligned address.
This is the default Windows bitmap allocate behavior.
*/
tTVPBitmap::tTVPBitmap(tjs_uint width, tjs_uint height, tjs_uint bpp)
{
	// tTVPBitmap constructor

	TVPInitWindowOptions(); // ensure window/bitmap usage options are initialized

	RefCount = 1;

	Allocate(width, height, bpp); // allocate initial bitmap
}
//---------------------------------------------------------------------------
tTVPBitmap::~tTVPBitmap()
{
	TVPFreeBitmapBits(Bits);
	free(BitmapInfo);
}
//---------------------------------------------------------------------------
tTVPBitmap::tTVPBitmap(const tTVPBitmap & r)
{
	// constructor for cloning bitmap
	TVPInitWindowOptions(); // ensure window/bitmap usage options are initialized

	RefCount = 1;

	// allocate bitmap which has the same metrics to r
	Allocate(r.GetWidth(), r.GetHeight(), r.GetBPP());

	// copy BitmapInfo
	memcpy(BitmapInfo, r.BitmapInfo, BitmapInfoSize);

	// copy Bits
	if (r.Bits) memcpy(Bits, r.Bits, r.BitmapInfo->bmiHeader.biSizeImage);

	// copy pitch
	PitchBytes = r.PitchBytes;
	PitchStep = r.PitchStep;
}
//---------------------------------------------------------------------------
void tTVPBitmap::Allocate(tjs_uint width, tjs_uint height, tjs_uint bpp)
{
	// allocate bitmap bits
	// bpp must be 8 or 32

	// create BITMAPINFO
	BitmapInfoSize = sizeof(BITMAPINFOHEADER)+
		((bpp == 8) ? sizeof(RGBQUAD)* 256 : 0);
	BitmapInfo = (_BITMAPINFO*)calloc(1, BitmapInfoSize);
	//GlobalAlloc(GPTR, BitmapInfoSize);
	if (!BitmapInfo) TVPThrowExceptionMessage(TVPCannotAllocateBitmapBits,
		TJS_W("allocating BITMAPINFOHEADER"), ttstr((tjs_int)BitmapInfoSize));

	Width = width;
	Height = height;

	tjs_uint bitmap_width = width;
	// note that the allocated bitmap size can be bigger than the
	// original size because the horizontal pitch of the bitmap
	// is aligned to a paragraph (16bytes)

	if (bpp == 8)
	{
		bitmap_width = (((bitmap_width - 1) / 16) + 1) * 16; // align to a paragraph
		PitchBytes = (((bitmap_width - 1) >> 2) + 1) << 2;
	} else
	{
		bitmap_width = (((bitmap_width - 1) / 4) + 1) * 4; // align to a paragraph
		PitchBytes = bitmap_width * 4;
	}

	PitchStep = /*-*/PitchBytes;


	BitmapInfo->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	BitmapInfo->bmiHeader.biWidth = bitmap_width;
	BitmapInfo->bmiHeader.biHeight = height;
	BitmapInfo->bmiHeader.biPlanes = 1;
	BitmapInfo->bmiHeader.biBitCount = bpp;
	BitmapInfo->bmiHeader.biCompression = 0/*BI_RGB*/;
	BitmapInfo->bmiHeader.biSizeImage = PitchBytes * height;
	BitmapInfo->bmiHeader.biXPelsPerMeter = 0;
	BitmapInfo->bmiHeader.biYPelsPerMeter = 0;
	BitmapInfo->bmiHeader.biClrUsed = 0;
	BitmapInfo->bmiHeader.biClrImportant = 0;

	// create grayscale palette
	if (bpp == 8)
	{
		RGBQUAD *pal = (RGBQUAD*)((tjs_uint8*)BitmapInfo + sizeof(BITMAPINFOHEADER));

		for (tjs_int i = 0; i<256; i++)
		{
			pal[i].rgbBlue = pal[i].rgbGreen = pal[i].rgbRed = (BYTE)i;
			pal[i].rgbReserved = 0;
		}
	}

	// allocate bitmap bits
	try
	{
		Bits = TVPAllocBitmapBits(BitmapInfo->bmiHeader.biSizeImage,
			width, height);
	} catch (...)
	{
		free(BitmapInfo), BitmapInfo = nullptr;
		throw;
	}
}
//---------------------------------------------------------------------------
void * tTVPBitmap::GetScanLine(tjs_uint l) const
{
	if ((tjs_int)l >= BitmapInfo->bmiHeader.biHeight)
	{
		TVPThrowExceptionMessage(TVPScanLineRangeOver, ttstr((tjs_int)l),
			ttstr((tjs_int)BitmapInfo->bmiHeader.biHeight - 1));
	}

	return /*(BitmapInfo->bmiHeader.biHeight - l -1 )*/l * PitchBytes + (tjs_uint8*)Bits;
}

tjs_uint tTVPBitmap::GetBPP() const {
	return BitmapInfo->bmiHeader.biBitCount;
}

bool tTVPBitmap::Is32bit() const {
	return BitmapInfo->bmiHeader.biBitCount == 32;
}

bool tTVPBitmap::Is8bit() const {
	return BitmapInfo->bmiHeader.biBitCount == 8;
}
#endif
//---------------------------------------------------------------------------

namespace {
    // 待删除纹理队列。
    //
    // 除了 pending 还要一个 queued 集合，因为同一张纹理可能被**重复入队**：
    // `Release()` 与 `ReleasePresentRef()` 各自在"引用计数归零"时 push，而
    // `TextureLease::AddPresentRef()` 对"已经交给释放队列"的纹理直接返回
    // （`PresentRefs == 0 && RefCount == 0`），租约却仍记下了 owner、并在
    // Reset 时照样调用 `ReleasePresentRef()` → 同一个指针进队两次，随后被
    // `delete` 两次。第二次落在已释放内存上，表现为随机像素漂移或堆破坏。
    struct TextureDeleteQueue {
        std::vector<iTVPTexture2D *> pending;
        std::unordered_set<const iTVPTexture2D *> queued; // 与 pending 同步
    };
    // 永不析构：atexit 的 RecycleProcess 会读它，而静态析构顺序不可控。
    TextureDeleteQueue &DeleteQueue() {
        static TextureDeleteQueue *queue = new TextureDeleteQueue;
        return *queue;
    }

    // 入队（幂等）：同一张纹理在队列里只会有一条。
    void QueueTextureForDelete(iTVPTexture2D *tex) {
        if(!tex)
            return;
        TextureDeleteQueue &queue = DeleteQueue();
        if(queue.queued.insert(tex).second)
            queue.pending.push_back(tex);
    }
} // namespace

void iTVPTexture2D::RecycleProcess() {
    TextureDeleteQueue &queue = DeleteQueue();
    // 先把当前这一代取走再删：`delete tex` 会沿着析构链释放这张纹理持有的其它
    // 纹理（双驻留纹理释放软件纹理等），那些 Release() 会往队列里入队。直接
    // 遍历原 vector 时，一次 push_back 就可能触发重新分配、让 range-for 的迭代
    // 器悬垂——macOS 实测 EXC_BAD_ACCESS @ RecycleProcess。取走之后新入队的
    // 条目落到下一轮处理：语义上只是"晚一帧回收"，既不再漏删也不会二次释放。
    std::vector<iTVPTexture2D *> pending;
    pending.swap(queue.pending);
    for(iTVPTexture2D *tex : pending) {
        queue.queued.erase(tex);
        // 期间被重新引用（AddRef / AddPresentRef 复活）：不能删，挂回队列等
        // 下一次；否则会在仍被使用时释放。
        if(tex->RefCount > 0 || tex->PresentRefs > 0) {
            QueueTextureForDelete(tex);
            continue;
        }
        delete tex;
    }
}

void iTVPTexture2D::ReleasePresentRef() {
    if(PresentRefs > 0)
        --PresentRefs;
    // 引擎已经释放、呈现引用也放掉，这时才真正进入删除队列。
    if(PresentRefs == 0 && RefCount == 0)
        QueueTextureForDelete(this);
}
static tTVPAtExit TVPReleaseTexture2D(TVP_ATEXIT_PRI_RELEASE + 500,
                                      iTVPTexture2D::RecycleProcess);

void iTVPTexture2D::Release() {
    if(RefCount == 0)
        return;
    if(RefCount == 1) {
        RefCount = 0;
        // 宿主还持有呈现引用时先不删：画面可能仍在本帧/上一帧使用它，
        // ReleasePresentRef 会补上删除。
        if(PresentRefs == 0)
            QueueTextureForDelete(this);
    } else {
        --RefCount;
    }
}

iTVPRenderMethod *iTVPRenderManager::GetRenderMethod(const char *name,
                                                     tjs_uint32 *hint) {
    tjs_uint32 hash;
    if(hint && *hint) {
        hash = *hint;
    } else {
        hash = tTJSHashFunc<tjs_nchar *>::Make(name);
        if(hint)
            *hint = hash;
    }
    auto it = AllMethods.find(hash);
    if(it != AllMethods.end())
        return it->second;
    krkr::render::ReportUnsupportedOperation(name, GetName());
    return nullptr;
}

struct tRenderMethodCache {
    struct MethodInfo {
        iTVPRenderMethod *Normal = nullptr;
        iTVPRenderMethod *HDA = nullptr;
        iTVPRenderMethod *WithOpa = nullptr;
        iTVPRenderMethod *WithOpaHDA = nullptr;
        int NormalOpaID, HDAOpaID;

        void Init(iTVPRenderManager *mgr, const char *nameNormal,
                  const char *nameHDA, const char *nameOpa,
                  const char *nameHDAOpa) {
            if(nameNormal)
                Normal = mgr->GetRenderMethod(nameNormal);
            if(nameHDA)
                HDA = mgr->GetRenderMethod(nameHDA);
            if(nameOpa) {
                WithOpa = mgr->GetRenderMethod(nameOpa);
                NormalOpaID = WithOpa->EnumParameterID("opacity");
            }
            if(nameHDAOpa) {
                WithOpaHDA = mgr->GetRenderMethod(nameHDAOpa);
                HDAOpaID = WithOpaHDA->EnumParameterID("opacity");
            }
        }

        iTVPRenderMethod *GetMethodWithOpa(tjs_int opa, bool hda) {
            iTVPRenderMethod *ret = hda ? WithOpaHDA : WithOpa;
            ret->SetParameterOpa(hda ? HDAOpaID : NormalOpaID, opa);
            return ret;
        }
    };

    MethodInfo Info[bmPsExclusion + 1];

    tRenderMethodCache(iTVPRenderManager *mgr) {
        Info[bmCopy].Init(mgr, "Copy", "CopyColor", "ConstAlphaBlend",
                          "ConstAlphaBlend");
        Info[bmCopyOnAlpha].Init(mgr, "CopyOpaqueImage", "CopyColor",
                                 "ConstAlphaBlend_d", "ConstAlphaBlend_d");
        Info[bmAlpha].Init(mgr, nullptr, nullptr, "AlphaBlend", "AlphaBlend");
        Info[bmAlphaOnAlpha].Init(mgr, nullptr, nullptr, "AlphaBlend_d",
                                  "AlphaBlend_d");
        Info[bmAdd].Init(mgr, nullptr, nullptr, "AddBlend", "AddBlend");
        Info[bmSub].Init(mgr, nullptr, nullptr, "SubBlend", "SubBlend");
        Info[bmMul].Init(mgr, nullptr, nullptr, "MulBlend", "MulBlend_HDA");
        Info[bmDodge].Init(mgr, nullptr, nullptr, "ColorDodgeBlend",
                           "ColorDodgeBlend");
        Info[bmDarken].Init(mgr, nullptr, nullptr, "DarkenBlend",
                            "DarkenBlend");
        Info[bmLighten].Init(mgr, nullptr, nullptr, "LightenBlend",
                             "LightenBlend");
        Info[bmScreen].Init(mgr, nullptr, nullptr, "ScreenBlend",
                            "ScreenBlend");
        Info[bmAddAlpha].Init(mgr, nullptr, nullptr, "AdditiveAlphaBlend",
                              "AdditiveAlphaBlend");
        Info[bmAddAlphaOnAddAlpha].Init(mgr, nullptr, nullptr,
                                        "AdditiveAlphaBlend_a",
                                        "AdditiveAlphaBlend_a");
        // Info[bmAddAlphaOnAlpha].Init(mgr, nullptr, nullptr,
        // nullptr, nullptr);
        Info[bmAlphaOnAddAlpha].Init(mgr, nullptr, nullptr, "AlphaBlend_a",
                                     "AlphaBlend_a");
        Info[bmCopyOnAddAlpha].Init(mgr, "CopyOpaqueImage", nullptr,
                                    "ConstAlphaBlend_a", "ConstAlphaBlend_a");
        Info[bmPsNormal].Init(mgr, nullptr, nullptr, "PsAlphaBlend",
                              "PsAlphaBlend");
        Info[bmPsAdditive].Init(mgr, nullptr, nullptr, "PsAddBlend",
                                "PsAddBlend");
        Info[bmPsSubtractive].Init(mgr, nullptr, nullptr, "PsSubBlend",
                                   "PsSubBlend");
        Info[bmPsMultiplicative].Init(mgr, nullptr, nullptr, "PsMulBlend",
                                      "PsMulBlend");
        Info[bmPsScreen].Init(mgr, nullptr, nullptr, "PsScreenBlend",
                              "PsScreenBlend");
        Info[bmPsOverlay].Init(mgr, nullptr, nullptr, "PsOverlayBlend",
                               "PsOverlayBlend");
        Info[bmPsHardLight].Init(mgr, nullptr, nullptr, "PsHardLightBlend",
                                 "PsHardLightBlend");
        Info[bmPsSoftLight].Init(mgr, nullptr, nullptr, "PsSoftLightBlend",
                                 "PsSoftLightBlend");
        Info[bmPsColorDodge].Init(mgr, nullptr, nullptr, "PsColorDodgeBlend",
                                  "PsColorDodgeBlend");
        Info[bmPsColorDodge5].Init(mgr, nullptr, nullptr, "PsColorDodge5Blend",
                                   "PsColorDodge5Blend");
        Info[bmPsColorBurn].Init(mgr, nullptr, nullptr, "PsColorBurnBlend",
                                 "PsColorBurnBlend");
        Info[bmPsLighten].Init(mgr, nullptr, nullptr, "PsLightenBlend",
                               "PsLightenBlend");
        Info[bmPsDarken].Init(mgr, nullptr, nullptr, "PsDarkenBlend",
                              "PsDarkenBlend");
        Info[bmPsDifference].Init(mgr, nullptr, nullptr, "PsDiffBlend",
                                  "PsDiffBlend");
        Info[bmPsDifference5].Init(mgr, nullptr, nullptr, "PsDiff5Blend",
                                   "PsDiff5Blend");
        Info[bmPsExclusion].Init(mgr, nullptr, nullptr, "PsExclusionBlend",
                                 "PsExclusionBlend");
    }

    iTVPRenderMethod *GetRenderMethod(const char *name, bool hda) {
        if(hda) {
            ;
        } else {
            ;
        }
        return nullptr;
    }
};

iTVPRenderMethod *
iTVPRenderManager::GetRenderMethod(tjs_int opa, bool hda,
                                   int /*tTVPBBBltMethod*/ method) {
    switch(method) {
        case bmCopy:
            // constant ratio alpha blendng
        case bmCopyOnAlpha:
            // constant ratio alpha blending (assuming source is
            // opaque) with consideration of destination alpha
        case bmCopyOnAddAlpha:
            // constant ratio alpha blending (assuming source is
            // opaque) with consideration of destination additive
            // alpha
            if(opa == 255) {
                return hda ? RenderMethodCache->Info[method].HDA
                           : RenderMethodCache->Info[method].Normal;
            } else {
                return RenderMethodCache->Info[method].GetMethodWithOpa(opa,
                                                                        hda);
            }
            break;
        case bmAlpha:
            // alpha blending, ignoring destination alpha
        case bmAlphaOnAlpha:
            // alpha blending, with consideration of destination alpha
        case bmAdd:
            // additive blending ( this does not consider distination
            // alpha )
        case bmSub:
            // subtractive blending ( this does not consider
            // distination alpha )
        case bmDodge:
            // color dodge mode ( this does not consider distination
            // alpha )
        case bmDarken:
            // darken mode ( this does not consider distination alpha
            // )
        case bmLighten:
            // lighten mode ( this does not consider distination alpha
            // )
        case bmScreen:
            // screen multiplicative mode ( this does not consider
            // distination alpha
            // )
        case bmAddAlpha:
            // Additive Alpha
        case bmAddAlphaOnAddAlpha:
            // Additive Alpha on Additive Alpha
        case bmAlphaOnAddAlpha:
            // simple alpha on additive alpha
        case bmPsNormal:
            // Photoshop compatible normal blend
            // (may take the same effect as bmAlpha)
        case bmPsAdditive:
            // Photoshop compatible additive blend
        case bmPsSubtractive:
            // Photoshop compatible subtractive blend
        case bmPsMultiplicative:
            // Photoshop compatible multiplicative blend
        case bmPsScreen:
            // Photoshop compatible screen blend
        case bmPsOverlay:
            // Photoshop compatible overlay blend
        case bmPsHardLight:
            // Photoshop compatible hard light blend
        case bmPsSoftLight:
            // Photoshop compatible soft light blend
        case bmPsColorDodge:
            // Photoshop compatible color dodge blend
        case bmPsColorDodge5:
            // Photoshop 5.x compatible color dodge blend
        case bmPsColorBurn:
            // Photoshop compatible color burn blend
        case bmPsLighten:
            // Photoshop compatible compare (lighten) blend
        case bmPsDarken:
            // Photoshop compatible compare (darken) blend
        case bmPsDifference:
            // Photoshop compatible difference blend
        case bmPsDifference5:
            // Photoshop 5.x compatible difference blend
        case bmPsExclusion:
            // Photoshop compatible exclusion blend
        case bmMul:
            // multiplicative blending ( this does not consider
            // distination alpha )
            return RenderMethodCache->Info[method].GetMethodWithOpa(opa, hda);
            break;
        case bmAddAlphaOnAlpha:
            // additive alpha on simple alpha
            // Not yet implemented
            return nullptr;
        default:
            return nullptr;
    }
    return nullptr;
}

void iTVPRenderManager::Initialize() {
    RenderMethodCache = new tRenderMethodCache(this);
}

void iTVPRenderManager::RegisterRenderMethod(const char *name,
                                             iTVPRenderMethod *method) {
    tjs_uint32 hash = tTJSHashFunc<tjs_nchar *>::Make(name);
    assert(method && AllMethods.find(hash) == AllMethods.end());
    AllMethods[hash] = method;
    method->SetName(name);
}

iTVPRenderMethod *iTVPRenderManager::CompileRenderMethod(const char *name,
                                                         const char *script,
                                                         int nTex,
                                                         unsigned int flags) {
    auto it = AllMethods.find(tTJSHashFunc<tjs_nchar *>::Make(name));
    assert(it == AllMethods.end());
    iTVPRenderMethod *method = GetRenderMethodFromScript(script, nTex, flags);
    RegisterRenderMethod(name, method);
    return method;
}

iTVPRenderMethod *
iTVPRenderManager::GetOrCompileRenderMethod(const char *name, uint32_t *hint,
                                            const char *glsl_script, int nTex,
                                            unsigned int flags /*= 0*/) {
    tjs_uint32 hash;
    if(hint && *hint) {
        hash = *hint;
    } else {
        hash = tTJSHashFunc<tjs_nchar *>::Make(name);
        if(hint)
            *hint = hash;
    }

    auto it = AllMethods.find(hash);
    if(it != AllMethods.end())
        return it->second;
    return CompileRenderMethod(name, glsl_script, nTex, flags);
}

static double tTVPPointD_distQ(const tTVPPointD &p0, const tTVPPointD &p1) {
    double dx = p0.x - p1.x, dy = p0.y - p1.y;
    return dx * dx + dy * dy;
}

static bool isDoubleEqual(double a, double b) {
    a -= b;
    if(a < 0)
        a = -a;
    return a < 0.001;
}

static bool checkQuadSquared(const tTVPPointD *p) {
    double d01 = tTVPPointD_distQ(p[0], p[1]);
    double d23 = tTVPPointD_distQ(p[2], p[3]);
    double d12 = tTVPPointD_distQ(p[1], p[2]);
    double d03 = tTVPPointD_distQ(p[0], p[3]);
    return isDoubleEqual(d01, d23) && isDoubleEqual(d12, d03);
}

static std::map<ttstr, std::pair<iTVPRenderManager *(*)(), iTVPRenderManager *>>
    *_RenderManagerFactory;


void TVPRegisterRenderManager(const char *name, iTVPRenderManager *(*func)()) {
    if(!_RenderManagerFactory)
        _RenderManagerFactory = new std::map<
            ttstr, std::pair<iTVPRenderManager *(*)(), iTVPRenderManager *>>;
    _RenderManagerFactory->emplace(name, std::make_pair(func, nullptr));
}

iTVPRenderManager *TVPGetRenderManager(const ttstr &name) {
    auto it = _RenderManagerFactory->find(name);
    if(it == _RenderManagerFactory->end()) {
        TVPThrowExceptionMessage(TJS_W("unsupported renderer %1"), name);
    }
    if(it->second.second) {
        return it->second.second;
    }
    iTVPRenderManager *mgr = it->second.first();
    mgr->Initialize();
    it->second.second = mgr;
    return mgr;
}

namespace krkr::render {
    namespace {
        thread_local TransferSource gTransferSource = TransferSource::Engine;
    }

    const char *TransferSourceName(TransferSource source) {
        switch(source) {
            case TransferSource::Engine:
                return "engine";
            case TransferSource::DataSupply:
                return "supply";
            case TransferSource::GlyphAtlas:
                return "glyphAtlas";
            case TransferSource::TextCompose:
                return "text";
            case TransferSource::CpuPixelAccess:
                return "cpuPixel";
            case TransferSource::FrameCapture:
                return "frameCapture";
            case TransferSource::Present:
                return "present";
            default:
                return "unknown";
        }
    }

    TransferSource CurrentTransferSource() { return gTransferSource; }

    TransferSourceScope::TransferSourceScope(TransferSource source,
                                             bool onlyIfUnset) :
        previous(gTransferSource) {
        if(onlyIfUnset && previous != TransferSource::Engine)
            return;
        gTransferSource = source;
        changed = true;
    }

    TransferSourceScope::~TransferSourceScope() {
        if(changed)
            gTransferSource = previous;
    }
} // namespace krkr::render

iTVPRenderManager *TVPGetRenderManager() {
    static iTVPRenderManager *_RenderManager;
    if(!_RenderManager) {
        ttstr str = krkr::render::RendererName();
        _RenderManager = TVPGetRenderManager(str);
    }
    return _RenderManager;
}

void TVPRecycleRenderTexturesOnExit() {
    if(!_RenderManagerFactory)
        return;
    for(const auto &entry : *_RenderManagerFactory) {
        auto *manager = entry.second.second;
        if(manager && !manager->IsSoftware()) {
            iTVPTexture2D::RecycleProcess();
            return;
        }
    }
}
