// PlayerLayerQuery.cpp — viewport, layer query, hit-test, selector, misc
// Split out for maintainability.
//
#include "PlayerInternal.h"
#include "HitTestInternal.h"
#include "LayerSetter.h"
#include "SourceCache.h"
#include "ncbind.hpp"

using namespace motion::internal;

namespace {
    bool pointInSurfaceMesh(const std::vector<float> &points,
                            const std::vector<std::uint32_t> &indices, double x,
                            double y) {
        if(!std::isfinite(x) || !std::isfinite(y)) {
            return false;
        }
        const auto edge = [](double ax, double ay, double bx, double by,
                             double px, double py) {
            return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
        };
        for(size_t i = 0; i + 2 < indices.size(); i += 3) {
            const size_t ia = indices[i];
            const size_t ib = indices[i + 1];
            const size_t ic = indices[i + 2];
            if(ia >= points.size() / 2 || ib >= points.size() / 2 ||
               ic >= points.size() / 2) {
                continue;
            }
            const double ax = points[ia * 2u];
            const double ay = points[ia * 2u + 1u];
            const double bx = points[ib * 2u];
            const double by = points[ib * 2u + 1u];
            const double cx = points[ic * 2u];
            const double cy = points[ic * 2u + 1u];
            const double area = edge(ax, ay, bx, by, cx, cy);
            if(!std::isfinite(area) || area == 0.0 ||
               x < std::min({ ax, bx, cx }) || x > std::max({ ax, bx, cx }) ||
               y < std::min({ ay, by, cy }) || y > std::max({ ay, by, cy })) {
                continue;
            }
            const double ab = edge(ax, ay, bx, by, x, y);
            const double bc = edge(bx, by, cx, cy, x, y);
            const double ca = edge(cx, cy, ax, ay, x, y);
            if((ab >= 0.0 && bc >= 0.0 && ca >= 0.0) ||
               (ab <= 0.0 && bc <= 0.0 && ca <= 0.0)) {
                return true;
            }
        }
        return false;
    }

    bool hitTestMotionNodeShape(const motion::detail::MotionNode &node,
                                double x, double y) {
        if(node.surfaceShapeValid) {
            return pointInSurfaceMesh(node.surfaceShapePoints,
                                      node.surfaceShapeIndices, x, y);
        }
        motion::detail::HitData hit{};
        hit.type = node.shapeGeomType;
        for(size_t i = 0;
            i < std::size(node.shapeVertices) && i < hit.values.size(); ++i) {
            hit.values[i] = node.shapeVertices[i];
        }
        return motion::detail::hitTestHitData(hit, x, y);
    }

    tTJSVariant
    buildLayerGetterVariant(motion::Player &player,
                            const motion::detail::MotionNode &node) {
        using LayerGetterAdaptor = ncbInstanceAdaptor<motion::LayerGetter>;

        auto *getter = new motion::LayerGetter();
        getter->setType(node.nodeType);
        getter->setLabel(motion::detail::widen(node.layerName));
        getter->setVisible(node.accumulated.visible);
        getter->setBranchVisible(node.accumulated.active);
        getter->setLayerVisible(node.drawFlag);
        getter->setX(node.accumulated.posX);
        getter->setY(node.accumulated.posY);
        getter->setFlipX(node.accumulated.flipX);
        getter->setFlipY(node.accumulated.flipY);
        getter->setZoomX(node.accumulated.scaleX);
        getter->setZoomY(node.accumulated.scaleY);
        getter->setAngleRad(node.accumulated.angle);
        getter->setAngleDeg(node.accumulated.angle * 180.0 /
                            3.14159265358979323846);
        getter->setSlantX(node.accumulated.slantX);
        getter->setSlantY(node.accumulated.slantY);
        getter->setOriginX(node.originX);
        getter->setOriginY(node.originY);
        getter->setOpacity(node.accumulated.opacity);
        // src/coord were registered but never populated (review R-04). Both
        // have a real per-node source, so fill them instead of leaving the
        // members at their defaults:
        //   src   <- interpolatedCache.src, the per-frame source string that
        //            PlayerUpdateLayerEval.cpp writes each evaluation (falling
        //            back to lastActiveSrc, the most recent non-empty one, for
        //            nodes whose current frame carries no source of its own)
        //   coord <- coordinateMode (node+24), the same field
        //            Player::getCoordinate() publishes for the root node
        // Neither is invented: a node without a source genuinely reports "" and
        // a node in the default coordinate space genuinely reports 0.
        getter->setSrc(motion::detail::widen(!node.interpolatedCache.src.empty()
                                                 ? node.interpolatedCache.src
                                                 : node.lastActiveSrc));
        getter->setCoord(node.coordinateMode);
        getter->setMtx(motion::detail::makeArray({
            tTJSVariant(node.accumulated.m11),
            tTJSVariant(node.accumulated.m12),
            tTJSVariant(node.accumulated.m21),
            tTJSVariant(node.accumulated.m22),
            tTJSVariant(node.accumulated.posX),
            tTJSVariant(node.accumulated.posY),
        }));
        getter->setVtx(motion::detail::makeArray({
            tTJSVariant(node.vertices[0]),
            tTJSVariant(node.vertices[1]),
            tTJSVariant(node.vertices[2]),
            tTJSVariant(node.vertices[3]),
            tTJSVariant(node.vertices[4]),
            tTJSVariant(node.vertices[5]),
            tTJSVariant(node.vertices[6]),
            tTJSVariant(node.vertices[7]),
        }));
        getter->setColor(motion::detail::makeArray({
            tTJSVariant(static_cast<tjs_int>(node.colorBytes[0])),
            tTJSVariant(static_cast<tjs_int>(node.colorBytes[1])),
            tTJSVariant(static_cast<tjs_int>(node.colorBytes[2])),
            tTJSVariant(static_cast<tjs_int>(node.colorBytes[3])),
        }));
        if(node.nodeType == 3) {
            getter->setMotion(node.childPlayerVar);
        } else if(node.nodeType == 4) {
            getter->setParticle(node.particleArrayVar);
        }

        if(auto *dispatch = LayerGetterAdaptor::CreateAdaptor(getter)) {
            tTJSVariant result(dispatch, dispatch);
            dispatch->Release();
            return result;
        }
        delete getter;
        return {};
    }

} // anonymous namespace

namespace motion {
    // --- Viewport/display ---
    void Player::setFlip(bool v) {
        if(_runtime->flip != v) {
            _runtime->flip = v;
            noteEvaluationInput(detail::EvaluationInputKind::Visibility);
        }
    }

    void Player::setOpacity(double v) {
        if(_runtime->opacity != v) {
            _runtime->opacity = v;
            noteEvaluationInput(detail::EvaluationInputKind::Visibility);
        }
    }

    void Player::setVisible(bool v) {
        if(_runtime->visible != v) {
            _runtime->visible = v;
            noteEvaluationInput(detail::EvaluationInputKind::Visibility);
        }
    }

    void Player::setSlant(double v) {
        if(_runtime->slant != v) {
            _runtime->slant = v;
            noteEvaluationInput(detail::EvaluationInputKind::Geometry);
        }
    }

    void Player::setZoom(double v) {
        if(_runtime->zoom != v) {
            _runtime->zoom = v;
            noteEvaluationInput(detail::EvaluationInputKind::Geometry);
        }
    }

    // --- members the retail Player registers and this class did not ----------

    tTJSVariant Player::getBounds() {
        // Aligned to Player_calcBounds (0x6C3D04): the AABB at player+152..176.
        // Recompute first so a script that reads bounds right after changing
        // the transform sees the current box, as the retail getter does when
        // the cached box is stale (it checks the dirty flag).
        calcBounds();
        return detail::makeDictionary({
            { "left", tTJSVariant(_boundsMinX) },
            { "top", tTJSVariant(_boundsMinY) },
            { "right", tTJSVariant(_boundsMaxX) },
            { "bottom", tTJSVariant(_boundsMaxY) },
        });
    }

    // _rotateAngle is stored in RADIANS. Evidence: setRotate() receives radians
    // from the scripts (system/MotionAffineSourceLayer.tjs computes
    // -angle*PI*2/360), buildLayerGetterVariant() above converts the same
    // node.accumulated.angle to degrees for LayerGetter.angleDeg, and
    // PlayerFrameProgress.cpp feeds _rotateAngle straight into
    // _physics.rotation. So the Deg accessors must convert; returning
    // _rotateAngle directly would report radians as degrees (off by 57.3x) and
    // the Rad accessors must not convert at all.
    double Player::getAngleDeg() const {
        return _rotateAngle * 180.0 / 3.14159265358979323846;
    }

    double Player::getAngleRad() const { return _rotateAngle; }

    void Player::setOpacityValue(double v) {
        // The view opacity published by calcViewParam() is _runtime->opacity
        // (0..1 semantics, default 1.0); keep this property on that single
        // source of truth instead of the packed colour-weight alpha at
        // player+1156, which is 0..255 and is reachable via `colorWeight`.
        setOpacity(v);
    }

    void Player::setVisibleValue(bool v) { setVisible(v); }

    void Player::setFlipX(bool v) { setFlip(v); }
    void Player::setFlipY(bool v) { setFlip(v); }
    void Player::setZoomX(double v) { setZoom(v); }
    void Player::setZoomY(double v) { setZoom(v); }
    void Player::setSlantX(double v) { setSlant(v); }
    void Player::setSlantY(double v) { setSlant(v); }
    void Player::setAngleDeg(double v) {
        _rotateAngle = v * 3.14159265358979323846 / 180.0;
        noteEvaluationInput(detail::EvaluationInputKind::Transform);
        noteEvaluationInput(detail::EvaluationInputKind::Physics);
    }

    void Player::setAngleRad(double v) {
        _rotateAngle = v;
        noteEvaluationInput(detail::EvaluationInputKind::Transform);
        noteEvaluationInput(detail::EvaluationInputKind::Physics);
    }

    tTJSVariant Player::getTransformOrder() const {
        if(!_runtime || _runtime->nodes.empty()) {
            return detail::makeArray({});
        }
        const auto &order = _runtime->nodes.front().transformOrder;
        return detail::makeArray({
            tTJSVariant(static_cast<tjs_int>(order[0])),
            tTJSVariant(static_cast<tjs_int>(order[1])),
            tTJSVariant(static_cast<tjs_int>(order[2])),
            tTJSVariant(static_cast<tjs_int>(order[3])),
        });
    }

    void Player::setTransformOrder(tTJSVariant v) {
        if(!_runtime || _runtime->nodes.empty() || v.Type() != tvtObject) {
            return;
        }
        iTJSDispatch2 *obj = v.AsObjectNoAddRef();
        if(!obj) {
            return;
        }
        auto &order = _runtime->nodes.front().transformOrder;
        bool changed = false;
        for(int i = 0; i < 4; ++i) {
            tTJSVariant item;
            if(TJS_FAILED(obj->PropGetByNum(0, i, &item, obj))) {
                return;
            }
            const int value = static_cast<int>(item);
            if(order[i] != value) {
                order[i] = value;
                changed = true;
            }
        }
        if(changed) {
            noteEvaluationInput(detail::EvaluationInputKind::Transform);
        }
    }

    int Player::getCoordinate() const {
        if(!_runtime || _runtime->nodes.empty()) {
            return 0;
        }
        return _runtime->nodes.front().coordinateMode;
    }

    void Player::setCoordinate(int v) {
        if(!_runtime || _runtime->nodes.empty()) {
            return;
        }
        _runtime->nodes.front().coordinateMode = v;
        noteEvaluationInput(detail::EvaluationInputKind::Transform);
    }

    tjs_error Player::getDefaultTransformOrderStatic(tTJSVariant *result,
                                                     tjs_int, tTJSVariant **,
                                                     iTJSDispatch2 *) {
        // Measured: Motion.Player.defaultTransformOrder is the Array
        // [0, 3, 2, 1] (out/impl-vol1/probe_surface7.jsonl), not the per-node
        // default {0, 1, 2, 3}.
        if(result) {
            *result = detail::makeArray({
                tTJSVariant(static_cast<tjs_int>(0)),
                tTJSVariant(static_cast<tjs_int>(3)),
                tTJSVariant(static_cast<tjs_int>(2)),
                tTJSVariant(static_cast<tjs_int>(1)),
            });
        }
        return TJS_S_OK;
    }

    tjs_error Player::getDefaultSyncActiveStatic(tTJSVariant *result, tjs_int,
                                                 tTJSVariant **,
                                                 iTJSDispatch2 *) {
        // Measured: Motion.Player.defaultSyncActive === 1.
        if(result) {
            *result = static_cast<tjs_int>(1);
        }
        return TJS_S_OK;
    }

    tTJSVariant Player::getLayerSetter(ttstr name) {
        // The retail returns the writable proxy for one layer. Build it from
        // the same node lookup getLayerGetter uses and bind it to the layer's
        // TJS object so writes reach it.
        ensureMotionLoaded();
        if(!_runtime) {
            return {};
        }
        const auto key = detail::narrow(name);
        const auto it = _runtime->nodeLabelMap.find(key);
        if(it == _runtime->nodeLabelMap.end()) {
            return {};
        }
        const auto nodeIndex = it->second;
        if(nodeIndex < 0 ||
           nodeIndex >= static_cast<int>(_runtime->nodes.size())) {
            return {};
        }
        using SetterAdaptor = ncbInstanceAdaptor<LayerSetter>;
        auto *setter = new LayerSetter();
        const auto &node = _runtime->nodes[nodeIndex];
        setter->setVisible(node.accumulated.visible);
        setter->setBranchVisible(node.accumulated.active);
        setter->setX(node.accumulated.posX);
        setter->setY(node.accumulated.posY);
        setter->setFlipX(node.accumulated.flipX);
        setter->setFlipY(node.accumulated.flipY);
        setter->setZoomX(node.accumulated.scaleX);
        setter->setZoomY(node.accumulated.scaleY);
        setter->setAngleRad(node.accumulated.angle);
        setter->setSlantX(node.accumulated.slantX);
        setter->setSlantY(node.accumulated.slantY);
        setter->setOpacity(node.accumulated.opacity);
        setter->bindTargetLayer(
            node.tjsLayerObject
                ? tTJSVariant(static_cast<iTJSDispatch2 *>(node.tjsLayerObject))
                : tTJSVariant());
        if(auto *dispatch = SetterAdaptor::CreateAdaptor(setter)) {
            tTJSVariant result(dispatch, dispatch);
            dispatch->Release();
            return result;
        }
        delete setter;
        return {};
    }

    void Player::onAction(ttstr param1, ttstr param2) {
        // The engine dispatches onAction(param1, param2) to the TJS object;
        // when a script calls the registered method itself there is nothing to
        // do beyond recording it, so log at trace level.
        G_PluginLog.debug("Player::onAction({}, {})", detail::narrow(param1),
                          detail::narrow(param2));
    }

    void Player::onSync() { G_PluginLog.debug("Player::onSync()"); }

    void Player::onGroundCorrection(tTJSVariant parent, tTJSVariant child) {
        // sub_6BAA10 calls the TJS member and writes the returned Array back
        // into the node position. A direct script call has no node to update.
        (void)parent;
        (void)child;
    }

    void Player::drawNitro2D(tTJSVariant target) {
        // One renderer in this build: forward to the existing draw path.
        draw(target);
    }

    void Player::drawToIrrlicht(tTJSVariant target) { draw(target); }

    // --- script-assignable callback / legacy back-end wrappers ---------------

    tjs_error Player::onActionCompat(tTJSVariant *, tjs_int numparams,
                                     tTJSVariant **param,
                                     iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        ttstr p1;
        ttstr p2;
        if(numparams >= 1 && param[0]) {
            p1 = *param[0];
        }
        if(numparams >= 2 && param[1]) {
            p2 = *param[1];
        }
        self->onAction(p1, p2);
        return TJS_S_OK;
    }

    tjs_error Player::onSyncCompat(tTJSVariant *, tjs_int, tTJSVariant **,
                                   iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        self->onSync();
        return TJS_S_OK;
    }

    tjs_error Player::onGroundCorrectionCompat(tTJSVariant *, tjs_int numparams,
                                               tTJSVariant **param,
                                               iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        tTJSVariant parent;
        tTJSVariant child;
        if(numparams >= 1 && param[0]) {
            parent = *param[0];
        }
        if(numparams >= 2 && param[1]) {
            child = *param[1];
        }
        self->onGroundCorrection(parent, child);
        return TJS_S_OK;
    }

    tjs_error Player::drawNitro2DCompat(tTJSVariant *, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        tTJSVariant target;
        if(numparams >= 1 && param[0]) {
            target = *param[0];
        }
        self->drawNitro2D(target);
        return TJS_S_OK;
    }

    tjs_error Player::drawToIrrlichtCompat(tTJSVariant *, tjs_int numparams,
                                           tTJSVariant **param,
                                           iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        tTJSVariant target;
        if(numparams >= 1 && param[0]) {
            target = *param[0];
        }
        self->drawToIrrlicht(target);
        return TJS_S_OK;
    }

    bool Player::hitTest(ttstr label, double x, double y) {
        if(!_runtime || !_runtime->visible) {
            return false;
        }
        if(!label.IsEmpty()) {
            return hitTestLayer(label, x, y);
        }
        return false;
    }

    bool Player::hitTest(double x, double y) {
        if(!_runtime || !_runtime->visible) {
            return false;
        }

        const double width = getActiveMotionWidth();
        const double height = getActiveMotionHeight();
        if(width <= 0.0 || height <= 0.0) {
            return false;
        }

        double left = _pendingRootX;
        double top = _pendingRootY;
        double scaleX = 1.0;
        double scaleY = 1.0;
        if(!_runtime->nodes.empty()) {
            const auto &root = _runtime->nodes[0].delta;
            left = root.posX;
            top = root.posY;
            scaleX = root.scaleX;
            scaleY = root.scaleY;
        }
        return detail::pointInsideScaledRect(x, y, left, top, width * scaleX,
                                             height * scaleY);
    }

    tjs_error Player::hitTestCompat(tTJSVariant *result, tjs_int numparams,
                                    tTJSVariant **param,
                                    iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(!result) {
            return TJS_E_INVALIDPARAM;
        }
        if(numparams != 2 && numparams != 3) {
            return TJS_E_BADPARAMCOUNT;
        }

        if(numparams == 3 && param[0] && param[1] && param[2]) {
            *result = tTJSVariant(self->hitTest(
                ttstr(*param[0]), param[1]->AsReal(), param[2]->AsReal()));
            return TJS_S_OK;
        }
        if(numparams == 2 && param[0] && param[1]) {
            *result = tTJSVariant(
                self->hitTest(param[0]->AsReal(), param[1]->AsReal()));
            return TJS_S_OK;
        }
        return TJS_E_INVALIDPARAM;
    }

    tTJSVariant Player::getLayerNames() {
        // Aligned to libkrkr2.so sub_6D1018 (getLayerNames NCB callback):
        // iterates Player+24 labelMap (std::map<ttstr,int>) and emits its keys.
        // That map is populated at 0x6B4CE4 during buildNodeTree_recursive with
        // operator[] — duplicates naturally collapse to one key per label.
        ensureMotionLoaded();
        if(!_runtime || !_runtime->activeMotion) {
            return detail::makeArray({});
        }
        std::vector<std::string> labels;
        labels.reserve(_runtime->nodeLabelMap.size());
        for(const auto &[label, _] : _runtime->nodeLabelMap) {
            labels.push_back(label);
        }
        return detail::makeArray(detail::stringsToVariants(labels));
    }

    void Player::releaseSyncWait() {
        _syncWaiting = false;
        _syncActive = false;
    }

    void Player::calcViewParam() {
        _runtime->lastViewParam = detail::makeDictionary({
            { "flip", _runtime->flip },
            { "opacity", _runtime->opacity },
            { "visible", _runtime->visible },
            { "slant", _runtime->slant },
            { "zoom", _runtime->zoom },
            { "zFactor", _zFactor },
            { "colorWeight", getColorWeight() },
        });
    }

    tTJSVariant Player::getLayerMotion(ttstr name) {
        // Aligned to libkrkr2.so sub_6D38F4 → sub_6B5AD8 (getLayerMotion):
        // queries Player+24 labelMap (last-wins) and returns the PSB dict of
        // the resolved node. For duplicate labels this yields the last layer
        // that wrote the key during buildNodeTree_recursive.
        ensureMotionLoaded();
        if(!_runtime) {
            return {};
        }

        const auto key = detail::narrow(name);
        const auto it = _runtime->nodeLabelMap.find(key);
        if(it == _runtime->nodeLabelMap.end()) {
            return {};
        }
        const auto nodeIndex = it->second;
        if(nodeIndex < 0 ||
           nodeIndex >= static_cast<int>(_runtime->nodes.size())) {
            return {};
        }
        const auto &psb = _runtime->nodes[nodeIndex].psbNode;
        return psb ? psb->toTJSVal() : tTJSVariant{};
    }

    tTJSVariant Player::getLayerGetter(ttstr name) {
        ensureMotionLoaded();
        if(!_runtime) {
            return {};
        }
        const auto key = detail::narrow(name);
        const auto it = _runtime->nodeLabelMap.find(key);
        if(it == _runtime->nodeLabelMap.end()) {
            return {};
        }
        const auto nodeIndex = it->second;
        if(nodeIndex < 0 ||
           nodeIndex >= static_cast<int>(_runtime->nodes.size())) {
            return {};
        }
        return buildLayerGetterVariant(*this, _runtime->nodes[nodeIndex]);
    }

    tTJSVariant Player::getLayerGetterList() {
        // Aligned to libkrkr2.so sub_6D4F88 (getLayerGetterList): walks the
        // flat node container (Player+200 deque) in nodeIndex order and emits
        // a getter per non-root node. Duplicates are NOT collapsed — every
        // node maps to its own getter, unlike getLayerNames.
        ensureMotionLoaded();
        if(!_runtime || !_runtime->activeMotion) {
            return detail::makeArray({});
        }

        std::vector<tTJSVariant> items;
        items.reserve(_runtime->nodes.size());
        for(size_t i = 1; i < _runtime->nodes.size(); ++i) {
            const auto &node = _runtime->nodes[i];
            auto getter = buildLayerGetterVariant(*this, node);
            if(getter.Type() != tvtVoid) {
                items.push_back(std::move(getter));
            }
        }
        return detail::makeArray(items);
    }


    void Player::setStereovisionCameraPosition(double x, double y, double z) {
        iTJSDispatch2 *array = TJSCreateArrayObject();
        tTJSVariant vx = x;
        tTJSVariant vy = y;
        tTJSVariant vz = z;
        static tjs_uint addHint = 0;
        tTJSVariant *argsX[] = { &vx };
        tTJSVariant *argsY[] = { &vy };
        tTJSVariant *argsZ[] = { &vz };
        array->FuncCall(0, TJS_W("add"), &addHint, nullptr, 1, argsX, array);
        array->FuncCall(0, TJS_W("add"), &addHint, nullptr, 1, argsY, array);
        array->FuncCall(0, TJS_W("add"), &addHint, nullptr, 1, argsZ, array);
        _cameraPosition = tTJSVariant(array, array);
        array->Release();
    }


    bool Player::hitTestLayer(ttstr name, double x, double y) {
        krkr::frame_stats::MotionCallGuard recursionGuard(
            krkr::frame_stats::MotionCallKind::HitTestLayer, this);
        ensureMotionLoaded();
        if(!_runtime || !_runtime->activeMotion) {
            return false;
        }

        if(!_runtime->nodes.empty()) {
            updateLayers();
            calcBounds();
        }

        const auto key = detail::narrow(name);
        if(key.empty()) {
            return false;
        }

        std::vector<const Player *> pendingPlayers;
        std::unordered_set<const Player *> visited;
        pendingPlayers.push_back(this);
        while(!pendingPlayers.empty()) {
            const Player *player = pendingPlayers.back();
            pendingPlayers.pop_back();
            if(!player || !player->_runtime || !visited.insert(player).second) {
                continue;
            }
            if(const auto it = player->_runtime->nodeLabelMap.find(key);
               it != player->_runtime->nodeLabelMap.end()) {
                const auto index = it->second;
                if(index >= 0 &&
                   index < static_cast<int>(player->_runtime->nodes.size())) {
                    return hitTestMotionNodeShape(
                        player->_runtime->nodes[static_cast<size_t>(index)], x,
                        y);
                }
            }
            std::vector<const Player *> children;
            for(const auto &node : player->_runtime->nodes) {
                if(node.nodeType == 3) {
                    if(auto *child = node.getChildPlayer()) {
                        children.push_back(child);
                    }
                } else if(node.nodeType == 4) {
                    const int particleCount = node.getParticleCount();
                    for(int i = 0; i < particleCount; ++i) {
                        if(auto *child = node.getParticleChild(i)) {
                            children.push_back(child);
                        }
                    }
                }
            }
            for(auto it = children.rbegin(); it != children.rend(); ++it) {
                pendingPlayers.push_back(*it);
            }
        }
        return false;
    }


    // --- Selector ---
    bool Player::isSelectorTarget(ttstr name) {
        // Aligned to libkrkr2.so sub_6823FC (EmotePlayer-level selector
        // target): checks membership in the "selectorControl" registry
        // parsed at PSB load time, NOT the layer list. Our snapshot already
        // populates selectorControls (RuntimeSupport.cpp:681) from the same
        // PSB "selectorControl" array. The previous implementation incorrectly
        // checked layer existence via layersByName, which conflated layer
        // tree membership with selector-target registration.
        if(!_runtime->activeMotion) {
            return false;
        }
        const auto key = detail::narrow(name);
        const auto &selectors = _runtime->activeMotion->selectorControls;
        return selectors.find(key) != selectors.end() &&
            _runtime->disabledSelectorTargets.find(key) ==
            _runtime->disabledSelectorTargets.end();
    }

    void Player::deactivateSelectorTarget(ttstr name) {
        _runtime->disabledSelectorTargets[detail::narrow(name)] = true;
    }

    // --- Misc ---
    tTJSVariant Player::getCommandList() {
        if(!_runtime->activeMotion) {
            return detail::makeArray({});
        }
        return detail::makeArray(
            detail::stringsToVariants(activeSourceCandidates()));
    }

    bool Player::getD3DAvailable() { return true; }

    void Player::doAlphaMaskOperation() {}

    // Motion.doAlphaMaskOperation is a class-level member (retail flags
    // 0x10000). Calling it without a player instance raises "system error" in
    // the retail runtime, so report a parameter error for the same reason.
    tjs_error Player::doAlphaMaskOperationStatic(tTJSVariant *, tjs_int,
                                                 tTJSVariant **,
                                                 iTJSDispatch2 *) {
        return TJS_E_INVALIDPARAM;
    }

    tTJSVariant Player::motionList() {
        std::vector<std::string> paths;
        std::unordered_set<std::string> seen;
        for(const auto &[_, snapshot] : _runtime->motionsByKey) {
            if(snapshot && seen.insert(snapshot->path).second) {
                paths.push_back(snapshot->path);
            }
        }
        return detail::makeArray(detail::stringsToVariants(paths));
    }

    void Player::emoteEdit(tTJSVariant args) {
        _directEdit = true;
        _tags = args;
    }

} // namespace motion
