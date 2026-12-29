//
// Reverse-engineered from libkrkr2.so motionplayer.dll
// Stub classes for TJS API compatibility
//
// Aligned to libkrkr2.so Motion_namespace_ncb_register (0x6D9B08):
// Includes Point, Circle, Rect, Quad, LayerGetter stubs +
// SourceCache/ObjSource.
//
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>

#include "tjs.h"

class iTVPBaseBitmap;
class iTVPTexture2D;
class tTVPBaseBitmap;
class tTVPBaseTexture;

namespace motion {

    class ResourceManager;

    namespace detail {
        struct PlayerRuntime;
    }

    // Aligned to libkrkr2.so SourceCache:
    //   0x6A78F4 constructor stores owner/primaryLayer/bufLayer/list state.
    //   0x6A7BA8 loadSource scans a list cache before materializing a Layer.
    //   0x6A8438 clearCache releases cached layer image entries.
    //   0x6A84FC bufLayer returns the cached bufLayer variant.
    class SourceCache {
    public:
        struct Entry {
            std::string key;
            std::string resolvedKey;
            int blendMode = 0;
            std::array<std::uint32_t, 4> packedColors{ 0xFF808080u, 0xFF808080u,
                                                       0xFF808080u,
                                                       0xFF808080u };
            tTJSVariant rawSource;
            tTJSVariant sourceObject;
            std::shared_ptr<tTVPBaseBitmap> backingBitmap;
            iTVPTexture2D *sourceTexture = nullptr;
            std::shared_ptr<tTVPBaseTexture> observedPixels;
        };

        SourceCache();
        SourceCache(tTJSVariant owner, tjs_int layerType);
        SourceCache(const SourceCache &) = delete;
        SourceCache &operator=(const SourceCache &) = delete;
        ~SourceCache();

        void bindRuntime(detail::PlayerRuntime *runtime,
                         ResourceManager *resourceManager);
        void setLayerOwner(tTJSVariant owner, tjs_int layerType);

        tTJSVariant loadSource(tTJSVariant keyOrSource,
                               tTJSVariant currentSource);
        tTJSVariant loadSourceByName(const ttstr &name,
                                     const tTJSVariant &currentSource);
        tTJSVariant
        loadRenderSourceByName(const ttstr &name,
                               const tTJSVariant &currentSource, int blendMode,
                               const std::array<std::uint32_t, 4> &packedColors,
                               iTJSDispatch2 *layerTreeOwnerObject,
                               iTJSDispatch2 *parentLayerObject);
        iTVPTexture2D *loadRenderSourceTextureByName(
            const ttstr &name, const tTJSVariant &currentSource, int blendMode,
            const std::array<std::uint32_t, 4> &packedColors);
        tTJSVariant loadPreparedRenderSource(
            const std::string &key, const tTJSVariant &currentSource,
            int blendMode, const std::array<std::uint32_t, 4> &packedColors,
            iTJSDispatch2 *layerTreeOwnerObject,
            iTJSDispatch2 *parentLayerObject);
        iTVPTexture2D *loadPreparedRenderTexture(
            const std::string &key, const tTJSVariant &currentSource,
            int blendMode, const std::array<std::uint32_t, 4> &packedColors);
        tTJSVariant findSource(ttstr name);
        tTJSVariant findPreparedSource(const std::string &key);
        void clearCache();
        void eraseSource(ttstr name);
        void refreshLayerRevisions();
        tTJSVariant getBufLayer() const;
        std::size_t size() const;
        // 内容/条目修订号：新建条目、重装源对象、擦除或清空缓存都会递增。
        // 供逐帧 SLA 复制缓存验证“源未变”，避免复用已失效的源。
        std::uint64_t revision() const { return _revision; }

        const Entry *
        findEntry(const std::string &key, int blendMode,
                  const std::array<std::uint32_t, 4> &packedColors) const;

    private:
        Entry *promoteIndexedMaterial(
            const std::string &key, int blendMode,
            const std::array<std::uint32_t, 4> &packedColors);
        Entry *findEntry(const std::string &key, int blendMode,
                         const std::array<std::uint32_t, 4> &packedColors);
        Entry *findEntryByKey(const std::string &key);
        void indexFront();
        Entry &ensureEntry(const std::string &key,
                           const std::string &resolvedKey, int blendMode,
                           const std::array<std::uint32_t, 4> &packedColors);
        bool ensureEntryBackingBitmap(
            Entry &entry, const std::string &key, int blendMode,
            const std::array<std::uint32_t, 4> &packedColors,
            std::shared_ptr<tTVPBaseBitmap> *layerImage = nullptr);
        void releaseEntryTexture(Entry &entry);
        void releaseEntries(std::list<Entry> entries);
        tTJSVariant loadRawSourceVariant(const ttstr &name,
                                         std::string &resolvedKey) const;

        tTJSVariant _owner;
        tTJSVariant _primaryLayer;
        tTJSVariant _bufLayer;
        tjs_int _layerType = 0;
        detail::PlayerRuntime *_runtime = nullptr;
        ResourceManager *_resourceManager = nullptr;
        std::list<Entry> _entries;
        // 每个名字仅指向链表中第一个匹配项，不持有额外的 TJS 引用。
        std::unordered_map<std::string, std::list<Entry>::iterator>
            _firstByName;
        std::uint64_t _revision = 0;
    };

    class ObjSource {
    public:
        ObjSource() = default;
        ObjSource(ttstr key, ttstr src, tjs_int blendMode, tTJSVariant color) :
            _key(std::move(key)), _src(std::move(src)), _blendMode(blendMode),
            _color(std::move(color)) {}

        const ttstr &key() const { return _key; }
        const ttstr &src() const { return _src; }
        const ttstr &sourceName() const { return _src; }
        tjs_int blendMode() const { return _blendMode; }
        tTJSVariant color() const { return _color; }

        // The retail Motion.ObjSource registers originX/originY/width/height/
        // clip/drawLayer on top of the constructor. Measured on a fresh
        // instance (out/impl-vol1/probe_surface7.jsonl):
        //   originX 16, originY 16, width 32, height 32,
        //   typeof clip === "void",  typeof drawLayer === "Object",
        // and typeof originX/width is Integer, so they are ints, not reals.
        // The four numbers describe a 32x32 box centred by a 16px origin.
        void setOriginX(double v) { _originX = toInt(v); }
        tjs_int getOriginX() const { return _originX; }
        void setOriginY(double v) { _originY = toInt(v); }
        tjs_int getOriginY() const { return _originY; }
        void setWidth(double v) { _width = toInt(v); }
        tjs_int getWidth() const { return _width; }
        void setHeight(double v) { _height = toInt(v); }
        tjs_int getHeight() const { return _height; }
        void setClip(tTJSVariant v) { _clip = std::move(v); }
        tTJSVariant getClip() const { return _clip; }
        // drawLayer(dest) blits this source's layer content into the given
        // target. The retail implementation forwards to the adaptor's copy
        // path; the local equivalent forwards to the target's own copy member
        // so the entry point exists without inventing a second blit.
        void drawLayer(tTJSVariant target);

    private:
        static tjs_int toInt(double v) { return static_cast<tjs_int>(v); }

        ttstr _key;
        ttstr _src;
        tjs_int _blendMode = 0;
        tTJSVariant _color;
        tjs_int _originX = 16;
        tjs_int _originY = 16;
        tjs_int _width = 32;
        tjs_int _height = 32;
        tTJSVariant _clip;
    };

    // Aligned to libkrkr2.so Motion.Point (0x690FBC)
    struct Point {
        int type = 0;
        double x = 0, y = 0;

        int getType() const { return type; }
        double getX() const { return x; }
        double getY() const { return y; }
        bool contains(double, double) { return false; }
    };

    // Aligned to libkrkr2.so Motion.Circle (0x691300)
    struct Circle {
        int type = 1;
        double x = 0, y = 0, r = 0;

        int getType() const { return type; }
        double getX() const { return x; }
        double getY() const { return y; }
        double getR() const { return r; }
        bool contains(double px, double py) {
            double dx = px - x, dy = py - y;
            return dx * dx + dy * dy <= r * r;
        }
    };

    // Aligned to libkrkr2.so Motion.Rect (0x6916A4)
    struct Rect {
        int type = 2;
        double l = 0, t = 0, w = 0, h = 0;

        int getType() const { return type; }
        double getL() const { return l; }
        double getT() const { return t; }
        double getW() const { return w; }
        double getH() const { return h; }
        bool contains(double px, double py) {
            return px >= l && px < l + w && py >= t && py < t + h;
        }
    };

    // Aligned to libkrkr2.so Motion.Quad (0x691AD0)
    struct Quad {
        int type = 3;
        // 4 corners × 2 floats = 8 values
        double verts[8] = {};

        int getType() const { return type; }
        tTJSVariant getP() const { return tTJSVariant(); } // stub
        bool contains(double x, double y) const;
    };

    // Aligned to libkrkr2.so Motion.LayerGetter (0x69B350)
    // 28 read-only properties from node state
    class LayerGetter {
    public:
        LayerGetter() = default;

        void setType(int v) { _type = v; }
        void setLabel(ttstr v) { _label = v; }
        void setVisible(bool v) { _visible = v; }
        void setBranchVisible(bool v) { _branchVisible = v; }
        void setLayerVisible(bool v) { _layerVisible = v; }
        void setX(double v) { _x = v; }
        void setY(double v) { _y = v; }
        void setFlipX(bool v) { _flipX = v; }
        void setFlipY(bool v) { _flipY = v; }
        void setZoomX(double v) { _zoomX = v; }
        void setZoomY(double v) { _zoomY = v; }
        void setAngleDeg(double v) { _angleDeg = v; }
        void setAngleRad(double v) { _angleRad = v; }
        void setSlantX(double v) { _slantX = v; }
        void setSlantY(double v) { _slantY = v; }
        void setOriginX(double v) { _originX = v; }
        void setOriginY(double v) { _originY = v; }
        void setOpacity(int v) { _opacity = v; }
        void setMtx(tTJSVariant v) { _mtx = v; }
        void setVtx(tTJSVariant v) { _vtx = v; }
        void setColor(tTJSVariant v) { _color = v; }
        void setBezierPatch(tTJSVariant v) { _bezierPatch = v; }
        void setShape(tTJSVariant v) { _shape = v; }
        void setMotion(tTJSVariant v) { _motion = v; }
        void setParticle(tTJSVariant v) { _particle = v; }
        // The retail LayerGetter also exposes `coord` (the node's coordinate
        // mode) and `src` (the layer's current source name). Both fault with
        // access violation 0x4d8 / 0x458 on a bare instance because the retail
        // getter reads them straight off its node pointer, so the value domain
        // is taken from MotionNode: coordinateMode (node+24) and the active
        // frame source string.
        void setCoord(int v) { _coord = v; }
        void setSrc(ttstr v) { _src = std::move(v); }

        int getType() const { return _type; }
        ttstr getLabel() const { return _label; }
        bool getVisible() const { return _visible; }
        bool getBranchVisible() const { return _branchVisible; }
        bool getLayerVisible() const { return _layerVisible; }
        double getX() const { return _x; }
        double getY() const { return _y; }
        double getLeft() const { return _x; }
        double getTop() const { return _y; }
        bool getFlipX() const { return _flipX; }
        bool getFlipY() const { return _flipY; }
        double getZoomX() const { return _zoomX; }
        double getZoomY() const { return _zoomY; }
        double getAngleDeg() const { return _angleDeg; }
        double getAngleRad() const { return _angleRad; }
        double getSlantX() const { return _slantX; }
        double getSlantY() const { return _slantY; }
        double getOriginX() const { return _originX; }
        double getOriginY() const { return _originY; }
        int getOpacity() const { return _opacity; }
        tTJSVariant getMtx() const { return _mtx; }
        tTJSVariant getVtx() const { return _vtx; }
        tTJSVariant getColor() const { return _color; }
        tTJSVariant getBezierPatch() const { return _bezierPatch; }
        tTJSVariant getShape() const { return _shape; }
        tTJSVariant getMotion() const { return _motion; }
        tTJSVariant getParticle() const { return _particle; }
        int getCoord() const { return _coord; }
        ttstr getSrc() const { return _src; }

    private:
        int _type = 0;
        ttstr _label;
        bool _visible = true, _branchVisible = true, _layerVisible = true;
        double _x = 0, _y = 0;
        bool _flipX = false, _flipY = false;
        double _zoomX = 1.0, _zoomY = 1.0;
        double _angleDeg = 0, _angleRad = 0;
        double _slantX = 0, _slantY = 0;
        double _originX = 0, _originY = 0;
        int _opacity = 255;
        tTJSVariant _mtx;
        tTJSVariant _vtx;
        tTJSVariant _color;
        tTJSVariant _bezierPatch;
        tTJSVariant _shape;
        tTJSVariant _motion;
        tTJSVariant _particle;
        int _coord = 0;
        ttstr _src;
    };

} // namespace motion
