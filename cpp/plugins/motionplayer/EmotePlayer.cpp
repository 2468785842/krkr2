//
// Aligned to libkrkr2.so D3DEmotePlayer architecture:
// EmotePlayer is a thin shell delegating all animation logic to an owned
// Player. Binary: D3DEmotePlayerNativeInstance(24b) → EmoteObject(40b) →
// Player(1496b)
//

#include "FrameDiagnostics.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <stdexcept>

#include "EmotePlayer.h"
#include "Krkr2Profile.h"
#include "RuntimeSupport.h"
#include "ncbind.hpp"
#include "psbfile/PSBFile.h"

#include "log/TVPLog.h"

namespace {

    // Opt-in wall-clock split between timeline evaluation and rasterization.
    // Debug builds are far too slow for ETW sampling here, so a plain chrono
    // accumulator behind KRKR2_MOTION_PROFILE answers "where do the per-frame
    // milliseconds go" without affecting normal runs.
    struct MotionProfile {
        double pendingProgressMs = 0.0;
        double progressMs = 0.0;
        double drawMs = 0.0;
        unsigned frames = 0;
    };

    MotionProfile *motionProfile() {
        static const bool enabled =
            std::getenv("KRKR2_MOTION_PROFILE") != nullptr;
        static MotionProfile profile;
        return enabled ? &profile : nullptr;
    }

    void addProgressProfile(double progressMs) {
        if(auto *profile = motionProfile()) {
            profile->pendingProgressMs += progressMs;
        }
    }

    void recordDrawProfile(double drawMs) {
        auto *profile = motionProfile();
        if(!profile) {
            return;
        }
        profile->progressMs += profile->pendingProgressMs;
        profile->pendingProgressMs = 0.0;
        profile->drawMs += drawMs;
        if(++profile->frames >= 120) {
            G_PluginLog.warn(
                "motion profile: frames={} progress_ms={:.2f} draw_ms={:.2f} "
                "avg_progress={:.2f} avg_draw={:.2f}",
                profile->frames, profile->progressMs, profile->drawMs,
                profile->progressMs / profile->frames,
                profile->drawMs / profile->frames);
            profile->progressMs = 0.0;
            profile->drawMs = 0.0;
            profile->frames = 0;
        }
    }

    template <typename Fn>
    double timeMs(Fn &&fn) {
        const auto start = std::chrono::steady_clock::now();
        fn();
        return std::chrono::duration<double, std::milli>(
                   std::chrono::steady_clock::now() - start)
            .count();
    }

    enum class EmotePlayMode {
        None,
        MotionKey, // _currentfile != nullptr
        SingleCache, // cache.size()==1 && isMotion
        MultiCache // composite cache
    };

    ttstr readMetadataBaseField(const tTJSVariant &module, const ttstr &field) {
        if(module.Type() != tvtObject) {
            return {};
        }
        iTJSDispatch2 *root = module.AsObjectNoAddRef();
        if(!root) {
            return {};
        }

        tTJSVariant metadata;
        if(TJS_FAILED(
               root->PropGet(0, TJS_W("metadata"), nullptr, &metadata, root))) {
            return {};
        }
        if(metadata.Type() != tvtObject) {
            return {};
        }
        iTJSDispatch2 *metaObj = metadata.AsObjectNoAddRef();
        if(!metaObj) {
            return {};
        }

        tTJSVariant base;
        if(TJS_FAILED(
               metaObj->PropGet(0, TJS_W("base"), nullptr, &base, metaObj))) {
            return {};
        }
        if(base.Type() != tvtObject) {
            return {};
        }
        iTJSDispatch2 *baseObj = base.AsObjectNoAddRef();
        if(!baseObj) {
            return {};
        }

        tTJSVariant value;
        if(TJS_FAILED(
               baseObj->PropGet(0, field.c_str(), nullptr, &value, baseObj))) {
            return {};
        }
        if(value.Type() == tvtVoid) {
            return {};
        }
        return ttstr(value);
    }

    bool isMotionModule(const tTJSVariant &module) {
        // 参考 sdl3/（不编译）: emotefile::isMotion — false=emote, true=motion.
        // libkrkr2.so PSB root type: 0=motion, 1=emote.
        const auto snapshot = motion::detail::lookupModuleSnapshot(module);
        if(!snapshot || !snapshot->root) {
            return false;
        }
        const auto typeVal = (*snapshot->root)["type"];
        if(const auto num =
               std::dynamic_pointer_cast<const PSB::PSBNumber>(typeVal)) {
            return num->getValue<int>() == 0;
        }
        return false;
    }

    tTJSVariant boundModuleVariant(const motion::EmotePlayer &self) {
        const tTJSVariant module = self.getModule();
        if(module.Type() == tvtObject) {
            return module;
        }
        return self.getPlayer().getProject();
    }

} // namespace

namespace motion {

    EmotePlayer::EmotePlayer(ResourceManager rm) : _player(std::move(rm)) {
        // Retail non-D3D EmotePlayer runs the z→Y coefficient (player+0x268)
        // at 0: the runtime oracle on emoteplayer.dll read 0 in every vertex
        // pass (geo1/geo3), and no code in the binary writes 0 — the measured
        // objects never take the 1.0 ctor path. Motion.Player keeps its
        // historical 1.0 because it is a separate public class used by
        // non-emote titles; D3DEmotePlayer restores 1.0 until measured.
        _player.setZFactor(0.0);
    }

    EmotePlayer::~EmotePlayer() = default;

    // --- Properties ---

    void EmotePlayer::setUseD3D(bool v) {
        _useD3D = v;
        _player.setUseD3D(v);
    }

    void EmotePlayer::setVisible(bool v) {
        _visible = v;
        _player.setVisible(v);
    }

    void EmotePlayer::setMeshDivisionRatio(double v) {
        _meshDivisionRatio = v;
        _player.setEmoteMeshDivisionRatio(v);
    }

    void EmotePlayer::setHairScale(double v) {
        _hairScale = v;
        _player.setHairScale(v);
        _modified = true;
    }

    void EmotePlayer::setPartsScale(double v) {
        _partsScale = v;
        _player.setPartsScale(v);
        _modified = true;
    }

    void EmotePlayer::setBustScale(double v) {
        _bustScale = v;
        _player.setBustScale(v);
        _modified = true;
    }

    bool EmotePlayer::getAnimating() const {
        // Reference (emoteplayerclass.cpp:821-833): _playing, coord/rotation/
        // scale tweens, controlsAnimating and *main* timelines keep the player
        // animating; difference timelines (flags & 2) do not. Treating a
        // looping difference timeline as animating stalled the KAG message
        // wait (canSync) at 01_01.ks line 581.
        return _player.isAnimationActive();
    }


    void EmotePlayer::setModule(tTJSVariant v) {
        _module = v;
        // Bridge loaded PSB snapshot into Player's animation pipeline.
        // Aligned to libkrkr2.so EmoteObject_init (sub_67DBAC):
        // After loading PSBs, the EmoteObject initializes its internal Player
        // with the loaded motion data.
        _player.loadFromSnapshot(detail::lookupModuleSnapshot(_module));
    }

    tTJSVariant EmotePlayer::getModule() const { return _module; }

    void EmotePlayer::setMotionKey(ttstr v) {
        // 参考 sdl3/emoteplayerclass.cpp（不编译）: set_motionKey()
        _storageKey = v;
        _player.bindMotionModuleKey(v);
        const auto loaded = _player.getProject();
        if(loaded.Type() == tvtObject) {
            _module = loaded;
        }
        _modified = true;
    }

    void EmotePlayer::setMotion(ttstr v) {
        // motion 属性仅存 clip 名；play() 启动播放
        _clipLabel = v;
        _modified = true;
    }

    ttstr EmotePlayer::getMotion() const {
        if(!_clipLabel.IsEmpty()) {
            return _clipLabel;
        }
        return _player.getMotion();
    }

    // --- Methods ---

    // Aligned to libkrkr2.so sub_52FD84: create() is actually "destroy/reset"
    void EmotePlayer::create() {
        _module.Clear();
        _player.loadFromSnapshot(nullptr);
        _modified = true;
    }

    void EmotePlayer::load(tTJSVariant data) {
        _module = data;
        _player.loadFromSnapshot(detail::lookupModuleSnapshot(_module));
        _modified = true;
    }

    std::unique_ptr<EmotePlayer> EmotePlayer::createDetachedCopy() const {
        auto copy = std::make_unique<EmotePlayer>(ResourceManager{});
        // Copy EmotePlayer-specific state
        copy->_module = _module;
        copy->_storageKey = _storageKey;
        copy->_clipLabel = _clipLabel;
        copy->_useD3D = _useD3D;
        copy->_smoothing = _smoothing;
        copy->_meshDivisionRatio = _meshDivisionRatio;
        copy->_queuing = _queuing;
        copy->_hairScale = _hairScale;
        copy->_partsScale = _partsScale;
        copy->_bustScale = _bustScale;
        copy->_bodyScale = _bodyScale;
        copy->_speedRatio = _speedRatio;
        copy->_progress = _progress;
        copy->_modified = _modified;
        copy->_drawVisible = _drawVisible;
        copy->_drawOpacity = _drawOpacity;
        copy->_opengl = _opengl;
        copy->_visible = _visible;
        copy->_playCallback = _playCallback;
        copy->_isSelfClear = _isSelfClear;
        copy->_baseScale = _baseScale;
        copy->_userScale = _userScale;
        copy->_rot = _rot;
        copy->_coordX = _coordX;
        copy->_coordY = _coordY;
        copy->_mirrorBase = _mirrorBase;
        copy->_mirrorRequested = _mirrorRequested;
        copy->_mirrorChanged = _mirrorChanged;
        copy->_color = _color;

        // Load the same snapshot into the cloned Player
        auto snapshot = detail::lookupModuleSnapshot(_module);
        if(snapshot) {
            auto current = _player.activeSnapshot();
            if(current && current->primarySnapshot == snapshot)
                snapshot = std::move(current);
            copy->_player.loadFromSnapshot(snapshot);
        }
        copy->_player.setUseD3D(copy->_useD3D);
        copy->_player.setHairScale(copy->_hairScale);
        copy->_player.setPartsScale(copy->_partsScale);
        copy->_player.setBustScale(copy->_bustScale);
        copy->_player.setEmoteMeshDivisionRatio(copy->_meshDivisionRatio);
        copy->_player.setVisible(copy->_visible);
        // The copy is always a base EmotePlayer, whose inner player starts at
        // the non-D3D coefficient 0. D3DEmotePlayer inherits clone() and runs
        // its inner player at 1.0, so carry the effective value over instead of
        // letting the copy fall back to 0.
        copy->_player.setZFactor(_player.getZFactor());
        return copy;
    }

    tTJSVariant EmotePlayer::clone() {
        typedef ncbInstanceAdaptor<EmotePlayer> AdaptorT;

        EmotePlayer *copy = createDetachedCopy().release();

        tTJSVariant result;
        if(iTJSDispatch2 *adaptor = AdaptorT::CreateAdaptor(copy)) {
            result = tTJSVariant(adaptor, adaptor);
            adaptor->Release();
        } else {
            delete copy;
        }
        return result;
    }

    void EmotePlayer::show() {
        _visible = true;
        _player.setVisible(true);
    }

    void EmotePlayer::hide() {
        _visible = false;
        _player.setVisible(false);
    }

    void EmotePlayer::assignState() {
        _player.setVisible(_visible && _drawVisible);
        _player.setUseD3D(_useD3D);
        _player.setHairScale(_hairScale);
        _player.setPartsScale(_partsScale);
        _player.setBustScale(_bustScale);
        _player.setEmoteMeshDivisionRatio(_meshDivisionRatio);
        _player.setEmoteCoord(_coordX, _coordY, 0.0, 0.0);
        const double finalScale =
            static_cast<double>(_baseScale) * static_cast<double>(_userScale);
        _player.setEmoteScale(finalScale, 0.0, 0.0);
        _player.setRotate(_rot, 0.0, 0.0);
        _modified = false;
    }

    void EmotePlayer::initPhysics(tTJSVariant rule) {
        if(rule.Type() != tvtVoid) {
            _player.setMetadata(rule);
        }
        _player.initPhysics(rule);
        _modified = true;
    }

    tTJSVariant EmotePlayer::serialize() {
        auto data = _player.serialize();
        auto *dictionary = data.AsObjectNoAddRef();
        const tTJSVariant speed(_speedRatio);
        dictionary->PropSet(TJS_MEMBERENSURE, TJS_W("speedRatio"), nullptr,
                            &speed, dictionary);
        return data;
    }

    void EmotePlayer::unserialize(tTJSVariant data) {
        _player.unserialize(data);
        if(data.Type() == tvtObject) {
            auto *dictionary = data.AsObjectNoAddRef();
            tTJSVariant speed;
            if(dictionary &&
               TJS_SUCCEEDED(dictionary->PropGet(TJS_MEMBERMUSTEXIST,
                                                 TJS_W("speedRatio"), nullptr,
                                                 &speed, dictionary)) &&
               speed.Type() != tvtVoid) {
                _speedRatio = speed.AsReal();
            }
        }
        _modified = true;
    }

    // Aligned to libkrkr2.so sub_5302E4: delegates to Player's rotAnimator
    void EmotePlayer::setRot(double rot, double transition, double ease) {
        _rot = rot;
        _player.setRotate(rot, transition, ease);
        _modified = true;
    }

    void EmotePlayer::setRotate(double rot, double transition, double ease) {
        setRot(rot, transition, ease);
    }

    tjs_error EmotePlayer::setRotCompat(tTJSVariant *, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 1 || !param[0]) {
            return TJS_E_INVALIDPARAM;
        }

        const double transition =
            (numparams >= 2 && param[1]) ? param[1]->AsReal() : 0.0;
        const double ease =
            (numparams >= 3 && param[2]) ? param[2]->AsReal() : 0.0;
        self->setRot(param[0]->AsReal(), transition, ease);
        return TJS_S_OK;
    }

    // Aligned to libkrkr2.so sub_53030C: binary returns hardcoded 0.0
    double EmotePlayer::getRot() { return 0.0; }

    // Aligned to libkrkr2.so sub_5301EC: delegates to Player's coordAnimator
    void EmotePlayer::setCoord(double x, double y, double transition,
                               double ease) {
        _coordX = x;
        _coordY = y;
        _player.setEmoteCoord(x, y, transition, ease);
        _modified = true;
    }

    tjs_error EmotePlayer::setCoordCompat(tTJSVariant *, tjs_int numparams,
                                          tTJSVariant **param,
                                          iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 2 || !param[0] || !param[1]) {
            return TJS_E_INVALIDPARAM;
        }

        const double transition =
            (numparams >= 3 && param[2]) ? param[2]->AsReal() : 0.0;
        const double ease =
            (numparams >= 4 && param[3]) ? param[3]->AsReal() : 0.0;
        self->setCoord(param[0]->AsReal(), param[1]->AsReal(), transition,
                       ease);
        return TJS_S_OK;
    }

    // Aligned to libkrkr2.so sub_530260: finalScale = baseScale * userScale
    void EmotePlayer::setScale(double s, double transition, double ease) {
        _userScale = static_cast<float>(s);
        const double finalScale =
            static_cast<double>(_baseScale) * static_cast<double>(_userScale);
        _player.setEmoteScale(finalScale, transition, ease);
        _modified = true;
    }

    tjs_error EmotePlayer::setScaleCompat(tTJSVariant *, tjs_int numparams,
                                          tTJSVariant **param,
                                          iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 1 || !param[0]) {
            return TJS_E_INVALIDPARAM;
        }

        const double transition =
            (numparams >= 2 && param[1]) ? param[1]->AsReal() : 0.0;
        const double ease =
            (numparams >= 3 && param[2]) ? param[2]->AsReal() : 0.0;
        self->setScale(param[0]->AsReal(), transition, ease);
        return TJS_S_OK;
    }

    // Aligned to libkrkr2.so sub_5302DC: binary returns hardcoded 1.0
    double EmotePlayer::getScale() { return 1.0; }

    void EmotePlayer::setMirror(bool mirror) {
        // Aligned to libkrkr2.so sub_671DB0:
        // wrapper stores requested mirror, derives a root-flip delta against a
        // baseline bit, forwards that effective flip to Player_setRootFlipX,
        // then triggers the large controller reset path.
        _mirrorRequested = mirror;
        _mirrorChanged = (_mirrorRequested != _mirrorBase);
        _player.setMirror(_mirrorChanged);
        _modified = true;
    }

    void EmotePlayer::setColor(tjs_int color, double transition, double ease) {
        _color = color;
        _player.setEmoteColor(static_cast<tjs_uint32>(color), transition, ease);
        _modified = true;
    }

    tjs_error EmotePlayer::setColorCompat(tTJSVariant *, tjs_int numparams,
                                          tTJSVariant **param,
                                          iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 1 || !param[0]) {
            return TJS_E_INVALIDPARAM;
        }

        const double transition =
            (numparams >= 2 && param[1]) ? param[1]->AsReal() : 0.0;
        const double ease =
            (numparams >= 3 && param[2]) ? param[2]->AsReal() : 0.0;
        self->setColor(param[0]->AsInteger(), transition, ease);
        return TJS_S_OK;
    }
    // Aligned to libkrkr2.so sub_530320: binary returns hardcoded 0
    tjs_int EmotePlayer::getColor() { return 0; }

    // --- Variable system: delegates to Player ---
    // Aligned to libkrkr2.so sub_5305C8 → sub_671228:
    // wrapper forwards label/value/transition/ease into Player_setVariable.
    void EmotePlayer::setVariable(ttstr label, double value, double transition,
                                  double ease) {
        _player.setVariable(label, value, transition, ease);
        _modified = true;
    }

    tjs_error EmotePlayer::setVariableCompat(tTJSVariant *, tjs_int numparams,
                                             tTJSVariant **param,
                                             iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 2 || !param[0] || !param[1]) {
            return TJS_E_INVALIDPARAM;
        }

        const double transition =
            (numparams >= 3 && param[2]) ? param[2]->AsReal() : 0.0;
        const double ease =
            (numparams >= 4 && param[3]) ? param[3]->AsReal() : 0.0;
        self->setVariable(ttstr(*param[0]), param[1]->AsReal(), transition,
                          ease);
        return TJS_S_OK;
    }

    double EmotePlayer::getVariable(ttstr label) {
        return _player.getVariable(label);
    }

    tTJSVariant EmotePlayer::getVariableFrameList(ttstr label) {
        return _player.getVariableFrameList(label);
    }

    tjs_int EmotePlayer::countVariables() { return _player.countVariables(); }

    // Emote mode reads the correctly spelled member; the motion branch of
    // system/MotionAffineSourceLayer.tjs uses the plugin's misspelled alias.
    tTJSVariant EmotePlayer::getVariableKeys() {
        return _player.getVariableKeys();
    }

    ttstr EmotePlayer::getVariableLabelAt(tjs_int idx) {
        return _player.getVariableLabelAt(idx);
    }

    tjs_int EmotePlayer::countVariableFrameAt(tjs_int idx) {
        return _player.countVariableFrameAt(idx);
    }

    ttstr EmotePlayer::getVariableFrameLabelAt(tjs_int idx, tjs_int frameIdx) {
        return _player.getVariableFrameLabelAt(idx, frameIdx);
    }

    double EmotePlayer::getVariableFrameValueAt(tjs_int idx, tjs_int frameIdx) {
        return _player.getVariableFrameValueAt(idx, frameIdx);
    }

    // --- Wind/Force ---
    void EmotePlayer::startWind(double minAngle, double maxAngle,
                                double amplitude, double freqX, double freqY) {
        _player.startWind(minAngle, maxAngle, amplitude, freqX, freqY);
        _modified = true;
    }

    tjs_error EmotePlayer::startWindCompat(tTJSVariant *, tjs_int numparams,
                                           tTJSVariant **param,
                                           iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 5 || !param[0] || !param[1] || !param[2] || !param[3] ||
           !param[4]) {
            return TJS_E_INVALIDPARAM;
        }

        self->startWind(param[0]->AsReal(), param[1]->AsReal(),
                        param[2]->AsReal(), param[3]->AsReal(),
                        param[4]->AsReal());
        return TJS_S_OK;
    }

    void EmotePlayer::setCameraOffset(tTJSVariant offset) {
        _player.setCameraOffset(offset);
        _modified = true;
    }

    tjs_error EmotePlayer::hitTestCompat(tTJSVariant *result, tjs_int numparams,
                                         tTJSVariant **param,
                                         iTJSDispatch2 *objthis) {
        return containsCompat(result, numparams, param, objthis);
    }

    tjs_error EmotePlayer::assignCompat(tTJSVariant *, tjs_int, tTJSVariant **,
                                        iTJSDispatch2 *) {
        return TJS_S_OK;
    }

    tjs_error EmotePlayer::clearCompat(tTJSVariant *, tjs_int numparams,
                                       tTJSVariant **param, iTJSDispatch2 *) {
        if(numparams < 1 || !param[0]) {
            return TJS_E_BADPARAMCOUNT;
        }
        const tjs_uint32 neutralColor = (numparams >= 2 && param[1])
            ? static_cast<tjs_uint32>(param[1]->AsInteger())
            : 0;
        Player::clearLayerObject(param[0]->AsObjectNoAddRef(), neutralColor);
        return TJS_S_OK;
    }

    void EmotePlayer::stopWind() {
        _player.stopWind();
        _modified = true;
    }

    tjs_error EmotePlayer::stopWindCompat(tTJSVariant *, tjs_int,
                                          tTJSVariant **,
                                          iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        self->stopWind();
        return TJS_S_OK;
    }

    // --- Timeline methods: delegate to Player ---

    tjs_int EmotePlayer::countMainTimelines() {
        return _player.countMainTimelines();
    }

    ttstr EmotePlayer::getMainTimelineLabelAt(tjs_int idx) {
        return _player.getMainTimelineLabelAt(idx);
    }

    tTJSVariant EmotePlayer::getMainTimelineLabelList() {
        return _player.getMainTimelineLabelList();
    }

    tjs_int EmotePlayer::countDiffTimelines() {
        return _player.countDiffTimelines();
    }

    ttstr EmotePlayer::getDiffTimelineLabelAt(tjs_int idx) {
        return _player.getDiffTimelineLabelAt(idx);
    }

    tTJSVariant EmotePlayer::getDiffTimelineLabelList() {
        return _player.getDiffTimelineLabelList();
    }

    tjs_int EmotePlayer::countPlayingTimelines() {
        return _player.countPlayingTimelines();
    }

    ttstr EmotePlayer::getPlayingTimelineLabelAt(tjs_int idx) {
        return _player.getPlayingTimelineLabelAt(idx);
    }

    tjs_int EmotePlayer::getPlayingTimelineFlagsAt(tjs_int idx) {
        return _player.getPlayingTimelineFlagsAt(idx);
    }

    bool EmotePlayer::isLoopTimeline(ttstr label) {
        return _player.getLoopTimeline(label);
    }

    bool EmotePlayer::getLoopTimeline(ttstr label) {
        return isLoopTimeline(label);
    }

    tjs_int EmotePlayer::getTimelineTotalFrameCount(ttstr label) {
        return _player.getTimelineTotalFrameCount(label);
    }

    void EmotePlayer::playTimeline(ttstr label, tjs_int flags) {
        if(std::getenv("KRKR2_MOTION_TRACE_TL")) {
            G_PluginLog.warn("EP playTimeline({}, {})", label.AsU8String(),
                             static_cast<int>(flags));
        }
        _player.playTimeline(label, flags);
        _modified = true;
    }

    bool EmotePlayer::isTimelinePlaying(ttstr label) {
        return _player.getTimelinePlaying(label);
    }

    bool EmotePlayer::getTimelinePlaying(ttstr label) {
        return isTimelinePlaying(label);
    }

    void EmotePlayer::stopTimeline(ttstr label) { _player.stopTimeline(label); }

    tjs_error EmotePlayer::setTimelineBlendRatioCompat(tTJSVariant *,
                                                       tjs_int numparams,
                                                       tTJSVariant **param,
                                                       iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 2 || !param[0] || !param[1]) {
            return TJS_E_INVALIDPARAM;
        }
        const auto label = ttstr(*param[0]);
        const double ratio = param[1]->AsReal();
        const double time =
            (numparams >= 3 && param[2]) ? param[2]->AsReal() : 0.0;
        const double ease =
            (numparams >= 4 && param[3]) ? param[3]->AsReal() : 0.0;
        const bool stop =
            (numparams >= 5 && param[4] && param[4]->Type() != tvtVoid) &&
            param[4]->AsInteger() != 0;
        self->setTimelineBlendRatio(label, ratio, time, ease, stop);
        return TJS_S_OK;
    }

    void EmotePlayer::setTimelineBlendRatio(ttstr label, double ratio,
                                            double time, double ease,
                                            tTJSVariant stopWhenBlended) {
        const bool stop = stopWhenBlended.Type() != tvtVoid &&
            stopWhenBlended.AsInteger() != 0;
        _player.setTimelineBlendRatio(label, ratio, time, ease, stop);
    }

    double EmotePlayer::getTimelineBlendRatio(ttstr label) {
        return _player.getTimelineBlendRatio(label);
    }

    void EmotePlayer::fadeInTimeline(ttstr label, double duration,
                                     double easing) {
        _player.fadeInTimeline(label, duration, easing);
        _modified = true;
    }

    void EmotePlayer::fadeOutTimeline(ttstr label, double duration,
                                      double easing) {
        _player.fadeOutTimeline(label, duration, easing);
        _modified = true;
    }

    namespace {
        // krkrsdl3 c774f5e, plugins/emoteplayer/emoteplayer.cpp: controlCall.
        double optionalTimelineNumber(tjs_int count, tTJSVariant **args,
                                      int i) {
            return count > i && args[i] && args[i]->Type() != tvtVoid
                ? args[i]->AsReal()
                : 0.0;
        }

        ttstr optionalTimelineLabel(tjs_int count, tTJSVariant **args) {
            return count > 0 && args[0] && args[0]->Type() != tvtVoid
                ? ttstr(*args[0])
                : ttstr();
        }

        tjs_error
        fadeTimeline(tjs_int count, tTJSVariant **args, iTJSDispatch2 *objthis,
                     void (EmotePlayer::*fade)(ttstr, double, double)) {
            auto *self = ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(
                objthis, true);
            if(!self) {
                return TJS_E_INVALIDOBJECT;
            }
            if(count < 1 || !args[0]) {
                return TJS_E_BADPARAMCOUNT;
            }
            (self->*fade)(ttstr(*args[0]),
                          optionalTimelineNumber(count, args, 1),
                          optionalTimelineNumber(count, args, 2));
            return TJS_S_OK;
        }
    } // namespace

    tjs_error EmotePlayer::fadeInTimelineCompat(tTJSVariant *, tjs_int count,
                                                tTJSVariant **args,
                                                iTJSDispatch2 *objthis) {
        return fadeTimeline(count, args, objthis, &EmotePlayer::fadeInTimeline);
    }

    tjs_error EmotePlayer::fadeOutTimelineCompat(tTJSVariant *, tjs_int count,
                                                 tTJSVariant **args,
                                                 iTJSDispatch2 *objthis) {
        return fadeTimeline(count, args, objthis,
                            &EmotePlayer::fadeOutTimeline);
    }

    tjs_error EmotePlayer::playTimelineCompat(tTJSVariant *, tjs_int count,
                                              tTJSVariant **args,
                                              iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(count < 1 || !args[0]) {
            return TJS_E_BADPARAMCOUNT;
        }
        const auto flags = count > 1 && args[1] && args[1]->Type() != tvtVoid
            ? args[1]->AsInteger()
            : 0;
        self->playTimeline(ttstr(*args[0]), static_cast<tjs_int>(flags));
        return TJS_S_OK;
    }

    tjs_error EmotePlayer::stopTimelineCompat(tTJSVariant *, tjs_int count,
                                              tTJSVariant **args,
                                              iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        self->stopTimeline(optionalTimelineLabel(count, args));
        return TJS_S_OK;
    }

    tjs_error EmotePlayer::getTimelinePlayingCompat(tTJSVariant *result,
                                                    tjs_int count,
                                                    tTJSVariant **args,
                                                    iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(result) {
            *result =
                self->getTimelinePlaying(optionalTimelineLabel(count, args));
        }
        return TJS_S_OK;
    }

    tTJSVariant EmotePlayer::getPlayingTimelineInfoList() {
        return _player.getPlayingTimelineInfoList();
    }

    void EmotePlayer::setTimeline(ttstr label, bool loop) {
        // Player doesn't have an exact equivalent; use playTimeline + loop flag
        _player.playTimeline(label, 0);
    }

    bool EmotePlayer::play(ttstr label, tjs_int flags) {
        // 参考 sdl3/emoteplayerclass.cpp（不编译）: EmotePlayer::play()
        // 三种启动模式
        //   1) motionKey bound module
        //   2) single cached motion PSB (chara+motion path)
        //   3) multi-cache composite (addEmoteFile — not fully ported)
        if(label.IsEmpty()) {
            label = _clipLabel;
        }

        EmotePlayMode mode = EmotePlayMode::None;
        ttstr clipLookupLabel;
        bool selfClear = true;
        auto &rm = _player.getResourceManagerNative();
        const tTJSVariant module = boundModuleVariant(*this);

        if(_player.hasActiveMotion() || module.Type() == tvtObject) {
            if(!_player.hasActiveMotion() && module.Type() == tvtObject) {
                if(const auto snapshot = detail::lookupModuleSnapshot(module)) {
                    _player.loadFromSnapshot(snapshot);
                }
            }
            if(_player.hasActiveMotion()) {
                mode = EmotePlayMode::MotionKey;
                selfClear = true;
                const ttstr metaMotion =
                    readMetadataBaseField(module, TJS_W("motion"));
                clipLookupLabel = !metaMotion.IsEmpty() ? metaMotion : label;
                G_PluginLog.debug(
                    "EmotePlayer::play mode=MotionKey storageKey={} "
                    "clipLookup={} playLabel={}",
                    _storageKey.AsU8String(), clipLookupLabel.AsU8String(),
                    label.AsU8String());
            }
        }

        if(mode == EmotePlayMode::None) {
            const auto cached = rm.uniqueCachedModules();
            if(cached.size() == 1 && isMotionModule(cached.front().module)) {
                mode = EmotePlayMode::SingleCache;
                selfClear = true;
                const auto &entry = cached.front();
                if(!_player.hasActiveMotion()) {
                    _player.bindMotionModuleKey(ttstr(entry.key.c_str()));
                    _storageKey = ttstr(entry.key.c_str());
                    _module = entry.module;
                }
                clipLookupLabel = label;
                G_PluginLog.debug(
                    "EmotePlayer::play mode=SingleCache key={} chara={} "
                    "clipLookup={}",
                    entry.key, _player.getChara().AsU8String(),
                    clipLookupLabel.AsU8String());
            } else if(!cached.empty()) {
                // 参考 sdl3：multi-cache 分支 — 选主 PSB 后交叉链接其余缓存项
                mode = EmotePlayMode::MultiCache;
                selfClear = false;
                std::shared_ptr<detail::MotionSnapshot> primarySnapshot;
                for(const auto &entry : cached) {
                    const ttstr metaChara =
                        readMetadataBaseField(entry.module, TJS_W("chara"));
                    const ttstr metaMotion =
                        readMetadataBaseField(entry.module, TJS_W("motion"));
                    if(metaChara.IsEmpty() || metaMotion.IsEmpty()) {
                        continue;
                    }
                    const auto snapshot =
                        detail::lookupModuleSnapshot(entry.module);
                    if(!snapshot) {
                        continue;
                    }
                    if(!primarySnapshot) {
                        primarySnapshot = snapshot;
                        _player.bindMotionModuleKey(ttstr(entry.key.c_str()));
                        _storageKey = ttstr(entry.key.c_str());
                        _module = entry.module;
                        clipLookupLabel = metaMotion;
                        G_PluginLog.debug(
                            "EmotePlayer::play mode=MultiCache primary key={} "
                            "chara={} motion={}",
                            entry.key, metaChara.AsU8String(),
                            metaMotion.AsU8String());
                    }
                }
                if(primarySnapshot) {
                    for(const auto &entry : cached) {
                        const auto snapshot =
                            detail::lookupModuleSnapshot(entry.module);
                        if(snapshot &&
                           snapshot.get() != primarySnapshot.get()) {
                            _player.addEmoteFile(snapshot);
                        }
                    }
                    G_PluginLog.debug(
                        "EmotePlayer::play mode=MultiCache: linked {} attached "
                        "snapshot(s)",
                        _player.activeSnapshot()->attachedSnapshots.size());
                }
            }
        }

        if(clipLookupLabel.IsEmpty()) {
            if(label.IsEmpty()) {
                G_PluginLog.error(
                    "EmotePlayer::play(): no module/motion resolved in any "
                    "EmotePlayer play mode");
                throw std::runtime_error(
                    "motionplayer: EmotePlayer.play() could not resolve motion "
                    "module");
            }
            clipLookupLabel = label;
            G_PluginLog.warn(
                "EmotePlayer::play: no play mode matched; fallback to "
                "playLabel={}",
                label.AsU8String());
        }

        _clipLabel = label;
        _progress = 0.0;
        _isSelfClear = selfClear;

        // 参考 sdl3：play 开始时重置 tick / playing 状态
        _player.setTickCount(0.0);
        _player.setFrameLoopTime(0.0);
        _player.setSpeed(true);

        const bool started = _player.playMotion(clipLookupLabel, flags);
        if(!started && !label.IsEmpty() && clipLookupLabel != label) {
            G_PluginLog.debug(
                "EmotePlayer::play: clipLookup={} failed; retry playLabel={}",
                clipLookupLabel.AsU8String(), label.AsU8String());
            const bool retryStarted = _player.playMotion(label, flags);
            _player.setAllplaying(true);
            _modified = true;
            return retryStarted;
        }

        _player.setAllplaying(true);
        _modified = true;
        return started;
    }

    void EmotePlayer::draw(tTJSVariant target) {
        KRKR2_ZONE("motion.draw");
        krkr::frame_stats::Timer drawTimer(&krkr::frame_stats::Counters::draw);
        if(motionProfile()) {
            recordDrawProfile(timeMs([&] { _player.draw(target); }));
        } else {
            _player.draw(target);
        }
        _modified = true;
    }

    tjs_error EmotePlayer::setDrawAffineTranslateMatrixCompat(
        tTJSVariant *result, tjs_int numparams, tTJSVariant **param,
        iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        return Player::setDrawAffineTranslateMatrixCompat(
            result, numparams, param, &self->_player);
    }

    void EmotePlayer::addPlayCallback() { _playCallback = true; }

    void EmotePlayer::skip() {
        _player.skip();
        _modified = true;
    }

    void EmotePlayer::skipToSync() {
        _player.skipToSync();
        _modified = true;
    }

    // Aligned to libkrkr2.so sub_6818B4 wrapper path:
    // pass() is parameterless (manual.tjs / AffineSourceMotion sync); time
    // advancement is progress(tickStep) called separately by the script.
    void EmotePlayer::pass() {
        _player.releaseSyncWait();
        _modified = true;
    }

    void EmotePlayer::progress(double dt) {
        KRKR2_ZONE("motion.progress");
        krkr::frame_stats::Timer progressTimer(
            &krkr::frame_stats::Counters::progress);
        if(auto *stats = krkr::frame_stats::current) {
            stats->progressed.insert(this);
            if(dt > stats->maxDelta)
                stats->maxDelta = dt;
        }
        if(!std::isfinite(_speedRatio) || _speedRatio <= 0.0 ||
           !std::isfinite(dt)) {
            return;
        }
        if(dt < 0.0 || dt > 60000.0) {
            G_PluginLog.warn(
                "EmotePlayer::progress({}): clamping abnormal dt to 0", dt);
            dt = 0.0;
        }
        _progress += dt;
        const double adjusted = (dt * DefaultSpeedRatio) / _speedRatio;
        if(motionProfile()) {
            addProgressProfile(
                timeMs([&] { _player.advanceByMilliseconds(adjusted); }));
        } else {
            _player.advanceByMilliseconds(adjusted);
        }
        _modified = true;
    }

    tjs_error EmotePlayer::progressCompat(tTJSVariant *, tjs_int numparams,
                                          tTJSVariant **param,
                                          iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }

        double delta = 0.0;
        if(numparams > 0 && param[0] && param[0]->Type() != tvtVoid) {
            delta = param[0]->AsReal();
        }
        self->progress(delta);
        return TJS_S_OK;
    }

    // Aligned to libkrkr2.so sub_672D58: routes by label to bust/h/parts
    void EmotePlayer::setOuterForce(double x, double y) {
        setOuterForce(TJS_W("bust"), x, y, 0.0, 0.0);
    }

    void EmotePlayer::setOuterForce(ttstr label, double x, double y,
                                    double transition, double ease) {
        _player.setOuterForce(label, x, y, transition, ease);
        _modified = true;
    }

    tjs_error EmotePlayer::setOuterForceCompat(tTJSVariant *, tjs_int numparams,
                                               tTJSVariant **param,
                                               iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 3 || !param[0] || !param[1] || !param[2]) {
            return TJS_E_INVALIDPARAM;
        }

        const ttstr label(*param[0]);
        const double transition =
            (numparams >= 4 && param[3]) ? param[3]->AsReal() : 0.0;
        const double ease =
            (numparams >= 5 && param[4]) ? param[4]->AsReal() : 0.0;
        self->setOuterForce(label, param[1]->AsReal(), param[2]->AsReal(),
                            transition, ease);
        return TJS_S_OK;
    }

    tTJSVariant EmotePlayer::getOuterForce(ttstr label) {
        if(label.IsEmpty()) {
            label = TJS_W("bust");
        }
        return _player.getOuterForce(label);
    }

    tjs_error EmotePlayer::getOuterForceCompat(tTJSVariant *result,
                                               tjs_int numparams,
                                               tTJSVariant **param,
                                               iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(!result) {
            return TJS_E_INVALIDPARAM;
        }
        ttstr label;
        if(numparams >= 1 && param[0] && param[0]->Type() != tvtVoid) {
            label = *param[0];
        }
        *result = self->getOuterForce(label);
        return TJS_S_OK;
    }

    bool EmotePlayer::contains(double x, double y) {
        if(!_visible) {
            return false;
        }

        // Use local coordinate state for AABB test.
        // Aligned to libkrkr2.so sub_690DF0: supports circle/rect/quad;
        // we use AABB approximation for now.
        const double scale = static_cast<double>(_baseScale * _userScale);
        const double width = _player.getActiveMotionWidth();
        const double height = _player.getActiveMotionHeight();
        if(width <= 0.0 || height <= 0.0) {
            return false;
        }

        const auto scaledWidth = width * scale;
        const auto scaledHeight = height * scale;
        return x >= _coordX && x <= (_coordX + scaledWidth) && y >= _coordY &&
            y <= (_coordY + scaledHeight);
    }

    bool EmotePlayer::contains(ttstr label, double x, double y) {
        if(!_visible || label.IsEmpty()) {
            return false;
        }
        return _player.hitTestLayer(label, x, y);
    }

    tjs_error EmotePlayer::containsCompat(tTJSVariant *result,
                                          tjs_int numparams,
                                          tTJSVariant **param,
                                          iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<EmotePlayer>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(!result) {
            return TJS_E_INVALIDPARAM;
        }

        if(numparams >= 3 && param[0] && param[1] && param[2]) {
            *result = tTJSVariant(self->contains(
                ttstr(*param[0]), param[1]->AsReal(), param[2]->AsReal()));
            return TJS_S_OK;
        }
        if(numparams >= 2 && param[0] && param[1]) {
            *result = tTJSVariant(
                self->contains(param[0]->AsReal(), param[1]->AsReal()));
            return TJS_S_OK;
        }
        return TJS_E_INVALIDPARAM;
    }

    // --- members the retail EmotePlayer registers but this facade did not ---

    tTJSVariant EmotePlayer::getBounds() const {
        // The inner Player owns the calculated AABB; the emote facade reports
        // the same box so both facades agree, matching the retail split where
        // `bounds` exists on both classes.
        return const_cast<Player &>(_player).getBounds();
    }

    double EmotePlayer::getLastTime() const {
        // Last frame index of the main timeline, as Player reports it.
        return _player.getLastTime();
    }

    // The seven converge* setters are spring/damper parameters for the
    // pendulum/hair/parts/bust/eye/loop/clamp controllers. Measured arity and
    // return against the retail runtime (out/impl-vol1/probe_surface8.jsonl):
    //   convergeLoopControl(1)   -> void   (accepted)
    //   convergeClampControl(1)  -> void   (accepted)
    //   convergePendControl(1)   -> "system error"
    //   convergePendControl("x") -> "system error"
    // so the seven names do not share one signature and the accepted argument
    // shapes were not reversed. The names are registered for surface parity and
    // the supplied value is recorded per target; nothing is applied to the
    // integrators until the parameterisation is measured.
    void EmotePlayer::convergeControlRecord(const char *target,
                                            tTJSVariant value) {
        if(value.Type() == tvtVoid) {
            return;
        }
        _convergeValues[target] = value.AsReal();
        G_PluginLog.debug("EmotePlayer::converge{}Control({}) recorded; the "
                          "retail parameterisation is not reversed yet",
                          target, value.AsReal());
        _modified = true;
    }

    void EmotePlayer::convergePendControl(tTJSVariant value) {
        convergeControlRecord("Pend", value);
    }

    void EmotePlayer::convergeHairControl(tTJSVariant value) {
        convergeControlRecord("Hair", value);
    }

    void EmotePlayer::convergePartsControl(tTJSVariant value) {
        convergeControlRecord("Parts", value);
    }

    void EmotePlayer::convergeBustControl(tTJSVariant value) {
        convergeControlRecord("Bust", value);
    }

    void EmotePlayer::convergeEyeControl(tTJSVariant value) {
        convergeControlRecord("Eye", value);
    }

    void EmotePlayer::convergeLoopControl(tTJSVariant value) {
        convergeControlRecord("Loop", value);
    }

    void EmotePlayer::convergeClampControl(tTJSVariant value) {
        convergeControlRecord("Clamp", value);
    }

    tjs_error EmotePlayer::convergePendControlCompat(tTJSVariant *,
                                                     tjs_int numparams,
                                                     tTJSVariant **param,
                                                     iTJSDispatch2 *) {
        // Measured: convergePendControl(1) and (\"x\") raise "system error" in
        // the retail build, so this entry point rejects a bare direct call.
        if(numparams < 1 || !param[0]) {
            return TJS_E_BADPARAMCOUNT;
        }
        return TJS_E_INVALIDPARAM;
    }

    tjs_error EmotePlayer::convergeHairControlCompat(tTJSVariant *,
                                                     tjs_int numparams,
                                                     tTJSVariant **param,
                                                     iTJSDispatch2 *) {
        if(numparams < 1 || !param[0]) {
            return TJS_E_BADPARAMCOUNT;
        }
        return TJS_E_INVALIDPARAM;
    }

    tjs_error EmotePlayer::convergePartsControlCompat(tTJSVariant *,
                                                      tjs_int numparams,
                                                      tTJSVariant **param,
                                                      iTJSDispatch2 *) {
        if(numparams < 1 || !param[0]) {
            return TJS_E_BADPARAMCOUNT;
        }
        return TJS_E_INVALIDPARAM;
    }

    tjs_error EmotePlayer::convergeBustControlCompat(tTJSVariant *,
                                                     tjs_int numparams,
                                                     tTJSVariant **param,
                                                     iTJSDispatch2 *) {
        if(numparams < 1 || !param[0]) {
            return TJS_E_BADPARAMCOUNT;
        }
        return TJS_E_INVALIDPARAM;
    }

    tjs_error EmotePlayer::convergeEyeControlCompat(tTJSVariant *,
                                                    tjs_int numparams,
                                                    tTJSVariant **param,
                                                    iTJSDispatch2 *) {
        if(numparams < 1 || !param[0]) {
            return TJS_E_BADPARAMCOUNT;
        }
        return TJS_E_INVALIDPARAM;
    }

    // Measured: convergeLoopControl(1) and convergeClampControl(1) are accepted
    // and return void, so these two record their value and report success.
    tjs_error EmotePlayer::convergeLoopControlCompat(tTJSVariant *,
                                                     tjs_int numparams,
                                                     tTJSVariant **param,
                                                     iTJSDispatch2 *) {
        if(numparams < 1 || !param[0]) {
            return TJS_E_BADPARAMCOUNT;
        }
        G_PluginLog.debug("EmotePlayer.convergeLoopControl({}) recorded; the "
                          "retail parameterisation is not reversed yet",
                          param[0]->AsReal());
        return TJS_S_OK;
    }

    tjs_error EmotePlayer::convergeClampControlCompat(tTJSVariant *,
                                                      tjs_int numparams,
                                                      tTJSVariant **param,
                                                      iTJSDispatch2 *) {
        if(numparams < 1 || !param[0]) {
            return TJS_E_BADPARAMCOUNT;
        }
        G_PluginLog.debug("EmotePlayer.convergeClampControl({}) recorded; the "
                          "retail parameterisation is not reversed yet",
                          param[0]->AsReal());
        return TJS_S_OK;
    }

} // namespace motion
