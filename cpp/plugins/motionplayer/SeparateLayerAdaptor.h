//
#pragma once

#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <vector>

#include "tjs.h"

namespace motion {

    struct NativeSLAPayload {
        tTJSVariant layerVariant;
        tjs_int type = 0;
        bool visible = true;
        ttstr key;
        tjs_int flags = 0;
        std::array<float, 8> affine{};
        std::vector<float> vertices;
        std::vector<float> uvs;
        std::array<float, 8> color{};
        std::array<float, 2> origin{};

        static NativeSLAPayload fromLayerVariant(const tTJSVariant &layer,
                                                 tjs_uint32 ordinal);
        bool compatibleWith(const NativeSLAPayload &other) const;
    };

    struct NativeSLANode {
        tjs_uint32 ordinal = 0;
        NativeSLAPayload payload;
    };

    class NativeSLAOrderedMap {
    public:
        using Map = std::map<tjs_uint32, NativeSLANode>;
        using iterator = Map::iterator;
        using const_iterator = Map::const_iterator;

        NativeSLAOrderedMap() = default;
        ~NativeSLAOrderedMap();

        NativeSLAOrderedMap(const NativeSLAOrderedMap &) = delete;
        NativeSLAOrderedMap &operator=(const NativeSLAOrderedMap &) = delete;

        iterator begin() { return _nodes.begin(); }
        iterator end() { return _nodes.end(); }
        const_iterator begin() const { return _nodes.begin(); }
        const_iterator end() const { return _nodes.end(); }
        bool empty() const { return _nodes.empty(); }

        NativeSLANode &ensure(tjs_uint32 ordinal);
        iterator find(tjs_uint32 ordinal) { return _nodes.find(ordinal); }
        const_iterator find(tjs_uint32 ordinal) const {
            return _nodes.find(ordinal);
        }
        NativeSLANode &resolve(tjs_uint32 ordinal,
                               const NativeSLAPayload &source,
                               NativeSLAOrderedMap &previous);
        void clear(bool invalidateObjects);
        void swapWith(NativeSLAOrderedMap &other);

    private:
        Map _nodes;
    };

    class SeparateLayerAdaptor {
    public:
        explicit SeparateLayerAdaptor(tTJSVariant targetLayer = {});
        ~SeparateLayerAdaptor();

        static tjs_error factory(SeparateLayerAdaptor **result,
                                 tjs_int numparams, tTJSVariant **param,
                                 iTJSDispatch2 *objthis) {
            tTJSVariant targetLayer;
            if(numparams > 0 && param[0]) {
                targetLayer = *param[0];
            }
            if(result)
                *result = new SeparateLayerAdaptor(targetLayer);
            return TJS_S_OK;
        }

        iTJSDispatch2 *getOwner() const {
            return _owner.Type() == tvtObject ? _owner.AsObjectNoAddRef()
                                              : nullptr;
        }

        const tTJSVariant &getOwnerVariant() const { return _owner; }

        // Aligned to libkrkr2.so SeparateLayerAdaptor_ncb_registerMembers
        // (0x6ABFAC)
        tjs_int getAbsolute() const { return _absolute; }
        void setAbsolute(tjs_int v) { _absolute = v; }
        tTJSVariant getTargetLayer() const { return _targetLayer; }
        void setTargetLayer(tTJSVariant v);

        tTJSVariant getPrivateRenderTarget() const;
        iTJSDispatch2 *getPrivateRenderTargetObject() const;
        void clear();
        bool beginAccurateRenderPass(const std::shared_ptr<void> &writer);
        tTJSVariant
        resolveRenderLayerNode(tjs_uint32 ordinal,
                               const NativeSLAPayload &sourcePayload,
                               iTJSDispatch2 *objthis, bool &createdOrChanged);
        void endAccurateRenderPass();
        static tjs_error assignCompat(tTJSVariant *result, tjs_int numparams,
                                      tTJSVariant **param,
                                      iTJSDispatch2 *objthis);
        static tjs_error
        getLayerTreeOwnerInterfaceCompat(tTJSVariant *result, tjs_int numparams,
                                         tTJSVariant **param,
                                         iTJSDispatch2 *objthis);

    private:
        friend iTJSDispatch2 *
        ensurePrivateMotionGLL(SeparateLayerAdaptor &sla,
                               const tTJSVariant &ownerVariant,
                               const tTJSVariant &targetLayerVariant,
                               iTJSDispatch2 *targetLayerObject,
                               int canvasWidth, int canvasHeight);

        void trackManagedTarget(const tTJSVariant &target, tjs_uint32 ordinal);
        void clearPrivateRenderState();
        void clearNativeListsForDtor();
        tjs_error assignFromAdaptor(const SeparateLayerAdaptor &source,
                                    iTJSDispatch2 *objthis);
        tTJSVariant resolveLayerNode(tjs_uint32 ordinal,
                                     const NativeSLAPayload &sourcePayload,
                                     iTJSDispatch2 *objthis,
                                     bool &createdOrChanged);

        // Native SeparateLayerAdaptor layout from libkrkr2.so:
        // +0 owner variant, +20 targetLayer variant, +40 private target
        // variant. The native "state" checked at +56 is the vt field of the
        // +40 tTJSVariant; tvtObject means the PrivateMotionGLL object exists.
        tTJSVariant _owner;
        tTJSVariant _targetLayer;
        tTJSVariant _privateTarget;
        NativeSLAOrderedMap _managedTargets;
        NativeSLAOrderedMap _assignTargets;
        tjs_int _absolute = 0;
        tjs_int _assignSequence = 0;
        std::weak_ptr<void> _lastWriter;
    };
} // namespace motion
