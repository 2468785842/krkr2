#pragma once
#include "ComplexRect.h"
#include "TexturePresentation.h"
#include "RenderSettings.h"
#include <unordered_map>
#include <stdint.h>
#include <string>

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

    virtual bool IsSoftware() { return false; }

    // 独立的能力查询：本后端能否自己把一笔合成算在 GPU 上（例如文字预乘色
    // 快路径要的 AlphaBlend_a）。它与 IsSoftware() 刻意分开——
    // IsSoftware() 回答“像素权威在 CPU 吗”，hardware 后端因为 CPU 镜像是权威
    // 副本而如实报 true；这个查询只回答“这一笔能不能交给 GPU 合成”，报 true
    // **不**意味着 getPixel / 存档缩略图 / 插件直写扫描线可以改走 GPU 回读。
    // 默认等价于 !IsSoftware()，既有后端行为不变。
    virtual bool IsGpuComposited() { return !IsSoftware(); }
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
bool TVPIsSoftwareRenderManager();

// 软件渲染管理器单例。GPU 后端在接管某个操作之前，用它作为回退实现。
iTVPRenderManager *TVPGetSoftwareRenderManager();