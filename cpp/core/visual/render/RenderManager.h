#pragma once
#include "ComplexRect.h"
#include "TexturePresentation.h"
#include "TextureStorageSettings.h"
#include <optional>
#include <unordered_map>
#include <stdint.h>
#include <string>

namespace krkr::render {
    // 传输来源归因：按"这笔搬运是谁触发的"分类上传与回读，用于把常驻模型下
    // 剩余的搬运收敛到"供给数据/显式读回"。默认
    // Engine（未标注的引擎内部路径）； 调用方用 TransferSourceScope
    // 在自己的作用域里标注。
    enum class TransferSource {
        Engine = 0,
        DataSupply, // 解码/位图/插件资源供给（纹理 Update）
        GlyphAtlas, // 字形图集页增量上传
        TextCompose, // 文字位图上传与文字合成路径
        CpuPixelAccess, // getPixel/mainImageBuffer/扫描线等显式 CPU 像素访问
        FrameCapture, // 无头帧、截图、存档缩略图等整帧读取
        Present, // 窗口呈现
        Count
    };
    constexpr int kTransferSourceCount =
        static_cast<int>(TransferSource::Count);
    const char *TransferSourceName(TransferSource source);
    TransferSource CurrentTransferSource();
    // 作用域内覆盖当前传输来源（构造保存旧值、析构恢复）。
    class TransferSourceScope {
    public:
        explicit TransferSourceScope(TransferSource source,
                                     bool onlyIfUnset = false);
        ~TransferSourceScope();
        TransferSourceScope(const TransferSourceScope &) = delete;
        TransferSourceScope &operator=(const TransferSourceScope &) = delete;

    private:
        TransferSource previous;
        bool changed = false;
    };
} // namespace krkr::render

#if 0
struct _BITMAPINFO;
//---------------------------------------------------------------------------
// tTVPBitmap : internal bitmap object
//---------------------------------------------------------------------------
class tTVPBitmap
{
	tjs_int RefCount;

	void * Bits; // pointer to bitmap bits
	_BITMAPINFO *BitmapInfo; // DIB information
	tjs_int BitmapInfoSize;

	tjs_int PitchBytes; // bytes required in a line
	tjs_int PitchStep; // step bytes to next(below) line
	tjs_int Width; // actual width
	tjs_int Height; // actual height

public:
	tTVPBitmap(tjs_uint width, tjs_uint height, tjs_uint bpp);

	tTVPBitmap(const tTVPBitmap & r);

	~tTVPBitmap();

	void Allocate(tjs_uint width, tjs_uint height, tjs_uint bpp);

	void AddRef()
	{
		RefCount++;
	}

	void Release()
	{
		if (RefCount == 1)
			delete this;
		else
			RefCount--;
	}

	tjs_uint GetWidth() const { return Width; }
	tjs_uint GetHeight() const { return Height; }

	tjs_uint GetBPP() const;
	bool Is32bit() const;
	bool Is8bit() const;


	void * GetScanLine(tjs_uint l) const;

	tjs_int GetPitch() const { return PitchStep; }

	bool IsIndependent() const { return RefCount == 1; }

	const void * GetBits() const { return Bits; }
};
#else
// #include "LayerBitmapImpl.h"
#endif

struct TVPTextureFormat {
    enum e {
        None = 0,
        Gray = 1,
        RGB = 3,
        RGBA = 4,
        // for opengl compressed texture, the argument pitch =
        // block_width | (block_height << 16) or block_size
        Compressed = 0x10000,
        CompressedEnd = 0x20000,
    };
};

class iTVPTexture2D {
protected:
    int RefCount;
    // 呈现引用：宿主在"这一帧的画面来自这张纹理"期间持有，只保证对象存活，
    // 不参与 IsIndependent() 判定——宿主在下一帧绘制前会等 GPU fence，届时
    // 纹理可以原位复用，不必写时复制。
    int PresentRefs;
    tjs_int Width; // actual width
    tjs_int Height; // actual height
    // int Flags, TexWidth, TexHeight, ActualWidth, ActualHeight;
    iTVPTexture2D(tjs_int w, tjs_int h) :
        RefCount(1), PresentRefs(0), Width(w), Height(h) {}

public:
    virtual ~iTVPTexture2D() = default;
    void AddRef() { ++RefCount; }
    virtual void Release();
    void AddPresentRef() {
        if(PresentRefs == 0 && RefCount == 0)
            return; // 已交给释放队列，不能再被引用
        ++PresentRefs;
    }
    void ReleasePresentRef();
    tjs_uint GetWidth() const { return Width; }
    tjs_uint GetHeight() const { return Height; }
    virtual tjs_uint GetInternalWidth() const { return Width; }
    virtual tjs_uint GetInternalHeight() const { return Height; }
    virtual void SetSize(unsigned int w,
                         unsigned int h) { // may lost image content
        Width = w;
        Height = h;
    }

    virtual TVPTextureFormat::e GetFormat() const = 0;
    // 可选的主线程预上传。失败时保留按需上传路径。
    virtual bool PrepareForSampling() { return false; }
    // GPU 权威托管：GPU 副本是最新的时候，允许释放 CPU 像素内存，等真正需要
    // CPU 像素时再整幅物化（下载）。只有独占持有像素内存的实现返回 true。
    virtual bool DropCpuPixels() { return false; }
    virtual bool AllocCpuPixels() { return false; }
    virtual const void *GetScanLineForRead(tjs_uint l) { return nullptr; }
    virtual const void *GetPixelData() { return GetScanLineForRead(0); }
    virtual void *GetScanLineForWrite(tjs_uint l) {
        return (void *)GetScanLineForRead(l);
    }
    virtual tjs_int GetPitch() const { return 0x100000; }
    bool IsIndependent() const { return RefCount == 1; }

    // virtual tGLTexture* GetTexture() = 0;
    virtual void Update(const void *pixel, TVPTextureFormat::e format,
                        int pitch, const tTVPRect &rc) = 0;

    // 插件/扩展在 CPU 镜像上批量读写时的 staging 接口。默认无操作（非 GPU
    // 纹理直接走 GetScanLineForWrite/Read）；HybridTexture 用它把一次批量
    // 落笔收敛成"按矩形物化 + 按矩形标脏"，纯覆写时不必先整层回读。
    virtual void *BeginCpuWriteBase(const tTVPRect &rc, bool materialize) {
        (void)rc;
        (void)materialize;
        return nullptr;
    }
    virtual void EndCpuWriteBase() {}
    virtual void MaterializeCpuReadRect(const tTVPRect &rc) { (void)rc; }
    virtual const void *CpuReadBase() { return nullptr; }
    virtual uint32_t GetPoint(int x, int y) = 0;
    virtual void SetPoint(int x, int y, uint32_t clr) = 0;
    virtual bool IsStatic() = 0; // aka. is readonly
    virtual bool IsOpaque() = 0;
    // virtual void RefreshBitmap() = 0;
    virtual krkr::render::TextureFrame GetPresentationFrame() = 0;
    // 强制走软件帧。需要 CPU 像素的消费者（无头宿主做帧哈希、截图）用它，
    // 免得拿到 GPU 帧后自己再想办法物化。
    virtual krkr::render::TextureFrame GetSoftwarePresentationFrame() {
        return GetPresentationFrame();
    }
    virtual bool GetScale(float &x, float &y) {
        x = 1.f;
        y = 1.f;
        return true;
    }

    static void RecycleProcess();
};

class iTVPRenderMethod {
protected:
    virtual ~iTVPRenderMethod() = default; // undeletable
    std::string Name;

public:
    // the parameter id should not change in whole lifecycle, valid id
    // >= 0
    virtual int EnumParameterID(const char *name) { return -1; };
    virtual void SetParameterUInt(int id, unsigned int Value) {};
    virtual void SetParameterInt(int id, int Value) {};
    virtual void SetParameterPtr(int id, const void *Value) {};
    virtual void SetParameterFloat(int id, float Value) {};
    virtual void SetParameterColor4B(int id, unsigned int clr) {};
    virtual void SetParameterOpa(int id, int Value) {};
    // 只读回最近一次设置的参数。GPU 后端要把 fill / 淡入淡出搬到 GPU 上，
    // 必须知道当前颜色与不透明度；默认不支持，由软件方法类实现。
    virtual bool QueryParameterColor4B(int id, unsigned int &clr) {
        return false;
    }
    virtual bool QueryParameterOpa(int id, int &value) { return false; }
    // 读回 SetParameterInt / SetParameterPtr 设过的值（AdjustGamma 的
    // gammaAdjustData、BoxBlur 的 area_*）。GPU 后端据此在 GPU 上执行同一
    // 算子；默认不支持，由需要的方法类实现。
    virtual bool QueryParameterInt(int id, int &value) { return false; }
    virtual bool QueryParameterPtr(int id, const void *&value) { return false; }

    virtual void SetParameterFloatArray(int id, float *Value, int nElem) {};
    virtual iTVPRenderMethod *SetBlendFuncSeparate(int func, int srcRGB,
                                                   int dstRGB, int srcAlpha,
                                                   int dstAlpha) {
        return this;
    }
    virtual bool IsBlendTarget() { return true; }
    void SetName(const std::string &name) { Name = name; }
    const std::string &GetName() { return Name; }
};

template <typename TElem>
class tRenderTextureArray {
    const std::pair<iTVPTexture2D *, TElem> *pElem;
    size_t nCount;

public:
    typedef std::pair<iTVPTexture2D *, TElem> Element;
    tRenderTextureArray() : pElem(nullptr), nCount(0) {}
    tRenderTextureArray(std::pair<iTVPTexture2D *, TElem> *p, size_t n) :
        pElem(p), nCount(n) {}

    template <typename T>
    tRenderTextureArray(const T &arr) {
        pElem = arr;
        nCount = sizeof(arr) / sizeof(arr[0]);
    }

    const std::pair<iTVPTexture2D *, TElem> &operator[](size_t i) const {
        return pElem[i];
    }

    size_t size() const { return nCount; }
};

typedef tRenderTextureArray<tTVPRect> tRenderTexRectArray;
typedef tRenderTextureArray<const tTVPPointD *> tRenderTexQuadArray;

class tTVPBitmap;
namespace TJS {
    class tTJSBinaryStream;
}
class iTVPRenderManager {
protected:
    virtual ~iTVPRenderManager() = default; // undeletable
    void RegisterRenderMethod(const char *name, iTVPRenderMethod *method);
    virtual iTVPRenderMethod *GetRenderMethodFromScript(const char *script,
                                                        int nTex,
                                                        unsigned int flags) {
        return nullptr;
    }
    std::unordered_map<uint32_t, iTVPRenderMethod *> AllMethods;

public:
    void Initialize();

public:
#define RENDER_CREATE_TEXTURE_FLAG_ANY 0
#define RENDER_CREATE_TEXTURE_FLAG_STATIC 1
#define RENDER_CREATE_TEXTURE_FLAG_NO_COMPRESS 2
// 需要反复增量更新和重排的纹理在上传后仍保留 CPU 像素。
#define RENDER_CREATE_TEXTURE_FLAG_KEEP_CPU 4
    virtual iTVPTexture2D *
    CreateTexture2D(const void *pixel, int pitch, unsigned int w,
                    unsigned int h, TVPTextureFormat::e format,
                    int flags = RENDER_CREATE_TEXTURE_FLAG_ANY) = 0;
    virtual iTVPTexture2D *
    CreateTexture2D(tTVPBitmap *bmp) = 0; // for province image
    virtual iTVPTexture2D *CreateTexture2D(
        TJS::tTJSBinaryStream *s) = 0; // for compressed or special image format
    virtual iTVPTexture2D *
    CreateTexture2D( // create and copy content from exist texture
        unsigned int neww, unsigned int newh, iTVPTexture2D *tex) = 0;

    // each method is singleton in whole lifecycle
    virtual iTVPRenderMethod *GetRenderMethod(const char *name,
                                              uint32_t *hint = nullptr);
#define RENDER_METHOD_FLAG_NONE 0
#define RENDER_METHOD_FLAG_TARGET_AS_INPUT 1
    iTVPRenderMethod *CompileRenderMethod(const char *name,
                                          const char *glsl_script, int nTex,
                                          unsigned int flags = 0);
    iTVPRenderMethod *GetOrCompileRenderMethod(const char *name, uint32_t *hint,
                                               const char *glsl_script,
                                               int nTex,
                                               unsigned int flags = 0);

    // ------------------------------------------------------------------
    // 三个刻意分开的查询（G7，见 archived/architecture 下的
    // 2026-12-09-issoftware-forwarding.md「2026-12-12 全量复核」）：
    // 以前这三件事挤在一个 IsSoftware() 里，hardware 后端报「我是软件」既能
    // 挡住 GPU 权威完成路径，又让人误以为它不能合成、也不能读像素。现在：
    //
    //   IsGpuComposited()    这一笔合成能不能交给 GPU（回答"算在哪"）
    //   IsSoftware()         CPU 读是否同步且权威（回答"像素权威在哪"）
    // t19 起软件渲染管理器已删除，只有 GPU 管理器一个后端；
    // IsSoftwareBackend()（"是不是软件光栅器"）随之移除。
    // ------------------------------------------------------------------

    //! CPU 读是否同步且权威：getPixel / saveLayerImage / 存档缩略图 / 插件直写
    //! 扫描线读到的都是这份权威像素。GPU 管理器（唯一后端）如实报 true：它的
    //! CPU 镜像是权威副本（按需物化），**不要**为了"看起来接管了"翻成 false。
    virtual bool IsSoftware() { return false; }

    //! 这一笔合成能不能交给后端自己算在 GPU 上（例如文字预乘色快路径要的
    //! AlphaBlend_a）。默认 **false**：能力必须各后端自报，不能从 IsSoftware()
    //! 反推（否则 IsSoftware() 一改语义，所有未覆写后端的"能否 GPU
    //! 合成"跟着变）。
    virtual bool IsGpuComposited() { return false; }

    //! 图层/纹理的 CPU 像素缓冲能不能直接拿去批量写（插件直写扫描线，例如
    //! layerExRaster / layerExDraw 的 `mainImageBufferForWrite`）。hardware
    //! 后端 的 CPU 镜像是按需物化的权威副本，**仍然可写**，所以默认
    //! true；只有"像素 权威完全搬去 GPU 且不提供物化"的后端才该报
    //! false（今天没有这种后端）。纯查询，声明为 const。
    virtual bool CanAccessLayerPixels() const { return true; }
    virtual const char *GetName() = 0;
    virtual krkr::render::TextureStorage GetTextureStorage() const = 0;
    virtual unsigned GetTextureSizeLimit() const { return 0; }

    virtual bool GetRenderStat(unsigned int &drawCount, uint64_t &vmemsize) = 0;
    virtual bool GetTextureStat(iTVPTexture2D *texture, uint64_t &vmemsize) {
        return false;
    }

    virtual void BeginStencil(iTVPTexture2D *reftex) {}
    virtual void EndStencil() {}

    virtual void SetRenderTarget(iTVPTexture2D *target) {
    } // for manual rendering

    // interface to access custom parameter
    virtual int EnumParameterID(const char *name) { return -1; }
    virtual void SetParameterUInt(int id, unsigned int Value) {};
    virtual void SetParameterInt(int id, int Value) {};
    virtual void SetParameterPtr(int id, const void *Value) {};
    virtual void SetParameterFloat(int id, float Value) {};
    // 读回管理器级参数（当前只有软件的 StretchType）；GPU 后端据此判断能否
    // 接管缩放：只有最近邻与 GPU 的固定采样器一致。
    virtual bool QueryParameterInt(int id, int &Value) { return false; }

    // -------------- operations ----------------
    // dst x Tex1 x ... x TexN -> dst
    // referenced target texture would be used if target texture is
    // required as source
    virtual void OperateRect(iTVPRenderMethod *method, iTVPTexture2D *tar,
                             iTVPTexture2D *reftar, const tTVPRect &rctar,
                             const tRenderTexRectArray &textures) = 0;

    // 9-patch：按已解析出的可拉伸区域 scale 把 src 拉伸/拷贝到 dst。
    // 返回 false 表示这一笔没有被 GPU 接管（没有 CPU 合成回退）。
    virtual bool Copy9Patch(iTVPTexture2D *dst, iTVPTexture2D *src,
                            tjs_int srcWidth, tjs_int srcHeight,
                            tjs_int dstWidth, tjs_int dstHeight,
                            const tTVPRect &scale) {
        (void)dst;
        (void)src;
        (void)srcWidth;
        (void)srcHeight;
        (void)dstWidth;
        (void)dstHeight;
        (void)scale;
        return false;
    }

    // Layer.light / Layer.gaussianBlur 的 GPU 实现。table 是 256 项亮度/对比度
    // 查表（B/G/R 共用），weights 是 2*radius+1 个归一化高斯系数。
    virtual bool ApplyLightContrast(iTVPTexture2D *target,
                                    const uint8_t table[256]) {
        (void)target;
        (void)table;
        return false;
    }
    virtual bool ApplyGaussianBlur(iTVPTexture2D *target, int radius,
                                   const float *weights) {
        (void)target;
        (void)radius;
        (void)weights;
        return false;
    }

    // motionplayer/emoteplayer 的逐像素遮罩 alpha 合成（原 CPU 实现见
    // PlayerRenderInternal.cpp 的 applyMotionAlphaMaskLike）。只改 dst alpha。
    virtual bool MaskAlpha(iTVPTexture2D *dst, iTVPTexture2D *src,
                           const tTVPRect &dstRect, const tTVPRect &srcRect,
                           int threshold, int flags, int stencilType) {
        (void)dst;
        (void)src;
        (void)dstRect;
        (void)srcRect;
        (void)threshold;
        (void)flags;
        (void)stencilType;
        return false;
    }

    // MeshCopy 的 GPU 三角形网格拷贝（motionplayer/emoteplayer 网格）。
    // points 为目标纹理本地坐标的 divX*divY 网格。clearColor 要求先用
    // FillARGB 的纹理颜色整幅清屏，无法合并时返回 false 由调用方分步执行。
    virtual bool MeshCopy(iTVPTexture2D *dst, iTVPTexture2D *src,
                          const tTVPRect &dstClip, const tTVPRect &srcRect,
                          const tTVPPointD *points, int divX, int divY,
                          bool linear,
                          std::optional<uint32_t> clearColor = {}) {
        (void)dst;
        (void)src;
        (void)dstClip;
        (void)srcRect;
        (void)points;
        (void)divX;
        (void)divY;
        (void)linear;
        (void)clearColor;
        return false;
    }

    // src x dst -> tar
    virtual void OperateTriangles(iTVPRenderMethod *method, int nTriangles,
                                  iTVPTexture2D *target, iTVPTexture2D *reftar,
                                  const tTVPRect &rcclip,
                                  const tTVPPointD *pttar,
                                  const tRenderTexQuadArray &textures) = 0;

    // src -> tar
    virtual void
    OperatePerspective(iTVPRenderMethod *method, int nQuads,
                       iTVPTexture2D *target, iTVPTexture2D *reftar,
                       const tTVPRect &rcclip,
                       const tTVPPointD *pttar /*quad{lt,rt,lb,rb}*/,
                       const tRenderTexQuadArray &textures) = 0;

public:
    // utility function
    iTVPRenderMethod *GetRenderMethod(tjs_int opa, bool hda,
                                      int /*tTVPBBBltMethod*/ method);
    struct tRenderMethodCache *RenderMethodCache = nullptr;
};

void TVPRegisterRenderManager(const char *name, iTVPRenderManager *(*func)());

#define REGISTER_RENDERMANAGER(MGR, NAME)                                      \
    static iTVPRenderManager *__##MGR##Factory() { return new MGR(); }         \
    static class __##MGR##AutoReigster {                                       \
    public:                                                                    \
        __##MGR##AutoReigster() {                                              \
            TVPRegisterRenderManager(#NAME, __##MGR##Factory);                 \
        }                                                                      \
    } __##MGR##AutoReigster_instance;

iTVPRenderManager *TVPGetRenderManager();
namespace TJS {
    class tTJSString;
}
iTVPRenderManager *TVPGetRenderManager(const TJS::tTJSString &name);

// 软件渲染管理器单例。GPU 后端在接管某个操作之前，用它作为回退实现。
