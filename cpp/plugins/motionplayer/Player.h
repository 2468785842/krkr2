//
// Reverse-engineered from libkrkr2.so MMotionPlayer API surface
//
#pragma once

#include <array>
#include <cstdint>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <spdlog/spdlog.h>
#include "tjs.h"
#include "EmoteTween.h"
#include "MotionQueuedAnimators.h"
#include "MotionVisualCadence.h"
#include "ResourceManager.h"
#include "RuntimeSupport.h"
#include "StableGroupCache.h"
#include "ComplexRect.h"

class tTVPBaseTexture;
namespace PSB {
    class PSBDictionary;
    class PSBList;
    class IPSBValue;
} // namespace PSB

namespace motion {
    namespace internal {
        class ReloadTimer;
    }
    class D3DAdaptor;
    class Player;
    class SeparateLayerAdaptor;
} // namespace motion

namespace motion {
    namespace detail {
        struct MotionClip;
        struct MotionNode;
        struct MotionParameterEntry;
        struct MotionSnapshot;
        struct PlayerRuntime;
        struct EvaluationTestAccess;
        struct TimelineControlBinding;
        struct TimelineState;

        void buildNodeTree(PlayerRuntime &runtime,
                           const MotionSnapshot &snapshot,
                           const std::string &clipLabel,
                           motion::ResourceManager *resourceManager,
                           motion::Player *ownerPlayer,
                           int parentCompletionType);
    } // namespace detail

    // Motion class enums
    enum LayerType {
        LayerTypeObj = 0,
        LayerTypeShape = 1,
        LayerTypeLayout = 2,
        LayerTypeMotion = 3,
        LayerTypeParticle = 4,
        LayerTypeCamera = 5
    };

    enum ShapeType {
        ShapeTypePoint = 0,
        ShapeTypeCircle = 1,
        ShapeTypeRect = 2,
        ShapeTypeQuad = 3
    };

    enum PlayFlag {
        PlayFlagForce = 1,
        PlayFlagChain = 2,
        PlayFlagAsCan = 4,
        PlayFlagJoin = 8,
        PlayFlagStealth = 16
    };

    // Aligned to libkrkr2.so Motion_namespace_ncb_register (0x6D9B08)
    enum TransformOrder {
        TransformOrderFlip = 0,
        TransformOrderAngle = 1,
        TransformOrderZoom = 2,
        TransformOrderSlant = 3
    };

    enum CoordinateType {
        CoordinateRecutangularXY = 0,
        CoordinateRecutangularXZ = 1
    };

    class Player {
    public:
        explicit Player(ResourceManager rm = ResourceManager{},
                        Player *parentPlayer = nullptr);
        ~Player();

        // --- Properties (getter/setter) ---
        void setCompletionType(int v) { _completionType = v; }
        int getCompletionType() const { return _completionType; }

        void setMetadata(tTJSVariant v) { _metadata = v; }
        tTJSVariant getMetadata() const { return _metadata; }

        void setChara(ttstr v) { _chara = v; }
        ttstr getChara() const { return _chara; }

        void setMotion(ttstr v);
        ttstr getMotion() const { return _motionKey; }

        void setMotionKey(ttstr v) { setMotion(v); }
        ttstr getMotionKey() const { return _motionKey; }

        // Aligned to libkrkr2.so +1032: ttstr, not bool
        void setOutline(ttstr v) { _outline = v; }
        ttstr getOutline() const { return _outline; }

        // Aligned to libkrkr2.so +1160: double, not int
        void setPriorDraw(double v) { _priorDraw = v; }
        double getPriorDraw() const { return _priorDraw; }

        void setFrameLastTime(double v) { _frameLastTime = v; }
        double getFrameLastTime() const { return _frameLastTime; }

        void setProgressCompat(double v);
        double getProgressCompat() const;

        void setFrameLoopTime(double v) { _frameLoopTime = v; }
        double getFrameLoopTime() const { return _frameLoopTime; }

        void setLoopTime(double v) { _loopTime = v; }
        double getLoopTime() const { return _loopTime; }

        void setProcessedMeshVerticesNum(int v) {
            _processedMeshVerticesNum = v;
        }
        int getProcessedMeshVerticesNum() const {
            return _processedMeshVerticesNum;
        }

        void setQueuing(bool v) { _queuing = v; }
        bool getQueuing() const { return _queuing; }

        void setDirectEdit(bool v) { _directEdit = v; }
        bool getDirectEdit() const { return _directEdit; }

        void setSelectorEnabled(bool v);
        bool getSelectorEnabled() const { return _selectorEnabled; }

        void setVariableKeys(tTJSVariant v) {
            _pendingVariableLabels.reset();
            _variableKeys = v;
        }
        tTJSVariant getVariableKeys();

        void setAllplaying(bool v) { _allplaying = v; }
        bool getPlaying() const;
        bool getAllplaying() const;
        [[nodiscard]] double getClipClock() const { return _clipClock; }
        void setClipClock(double v) { _clipClock = v; }
        [[nodiscard]] bool getClipPlaying() const { return _clipPlaying; }
        void resetEmoteControlsForPlay();
        // Aligned to EmotePlayer::get_animating (emoteplayerclass.cpp:821-833):
        // difference timelines (flags & 2) do NOT keep the player animating;
        // running main timelines, control tweens and transform tweens do.
        [[nodiscard]] bool isAnimationActive() const;

        void setSyncWaiting(bool v) { _syncWaiting = v; }
        bool getSyncWaiting() const { return _syncWaiting; }

        void setSyncActive(bool v) { _syncActive = v; }
        bool getSyncActive() const { return _syncActive; }

        void setHasCamera(bool v) { _hasCamera = v; }
        bool getHasCamera() const { return _hasCamera; }

        void setCameraActive(bool v) { _cameraActive = v; }
        bool getCameraActive() const { return _cameraActive; }

        void setStereovisionActive(bool v) { _stereovisionActive = v; }
        bool getStereovisionActive() const { return _stereovisionActive; }

        // Aligned to libkrkr2.so: tickCount uses ms↔frame conversion (60fps
        // internal) Getter: frameTickCount * 1000/60; Setter: value * 60/1000
        void setTickCount(double v) { _frameTickCount = v * 60.0 / 1000.0; }
        double getTickCount() const {
            return _frameTickCount > 0 ? _frameTickCount * 1000.0 / 60.0 : 0.0;
        }

        // Aligned to libkrkr2.so +1093: bool flag (defaultSyncActive), not
        // double
        void setSpeed(bool v) { _speed = v; }
        bool getSpeed() const { return _speed; }

        void setFrameTickCount(double v) { _frameTickCount = v; }
        double getFrameTickCount() const { return _frameTickCount; }

        // Aligned to libkrkr2.so 0x6CD724 / 0x6CD710: packed color int at +1156
        void setColorWeight(tjs_int v);
        tjs_int getColorWeight() const;

        // Aligned to libkrkr2.so 0x6D9760 / 0x6D9758: raw int at +1148
        void setMaskMode(tjs_int v);
        tjs_int getMaskMode() const;

        // Aligned to libkrkr2.so 0x6CC9D4 / 0x6D9768: bool flag at +1097
        void setIndependentLayerInherit(bool v);
        bool getIndependentLayerInherit() const {
            return _independentLayerInherit;
        }

        void setZFactor(double v) { _zFactor = v; }
        double getZFactor() const { return _zFactor; }

        void setCameraTarget(tTJSVariant v) { _cameraTarget = v; }
        tTJSVariant getCameraTarget() const { return _cameraTarget; }

        void setCameraPosition(tTJSVariant v) { _cameraPosition = v; }
        tTJSVariant getCameraPosition() const { return _cameraPosition; }

        void setCameraFOV(double v) { _cameraFOV = v; }
        double getCameraFOV() const { return _cameraFOV; }

        void setCameraAlive(bool v) { _cameraAlive = v; }
        bool getCameraAlive() const { return _cameraAlive; }

        void setCanvasCaptureEnabled(bool v) { _canvasCaptureEnabled = v; }
        bool getCanvasCaptureEnabled() const { return _canvasCaptureEnabled; }

        void setClearEnabled(bool v) { _clearEnabled = v; }
        bool getClearEnabled() const { return _clearEnabled; }

        void setHitThreshold(double v) { _hitThreshold = v; }
        double getHitThreshold() const { return _hitThreshold; }

        void setPreview(bool v) { _preview = v; }
        bool getPreview() const { return _preview; }

        void setOutsideFactor(double v) { _outsideFactor = v; }
        double getOutsideFactor() const { return _outsideFactor; }

        void setResourceManager(tTJSVariant v) { _resourceManager = v; }
        tTJSVariant getResourceManager() const { return _resourceManager; }

        void setStealthChara(ttstr v) { _stealthChara = v; }
        ttstr getStealthChara() const { return _stealthChara; }

        void setStealthMotion(ttstr v) { _stealthMotion = v; }
        ttstr getStealthMotion() const { return _stealthMotion; }

        void setTags(tTJSVariant v) { _tags = v; }
        tTJSVariant getTags() const { return _tags; }

        void setProject(tTJSVariant v) { _project = v; }
        tTJSVariant getProject() const { return _project; }

        // libkrkr2.so Player_setUseD3DFlag @ 0x6D9920 and getter
        // sub_695DE0 read/write player+909, the same byte draw(D3DAdaptor)
        // sets before entering Player_drawD3D @ 0x6D5B90.
        void setUseD3D(bool v) { _d3dDrawMode = v; }
        bool getUseD3D() const { return _d3dDrawMode; }

        // Aligned to libkrkr2.so +1052: ttstr, not bool
        void setMeshline(ttstr v) { _meshline = v; }
        ttstr getMeshline() const { return _meshline; }

        bool getBusy() const { return _busy; }

        // --- Methods ---
        void initPhysics(tTJSVariant metadata);
        tTJSVariant serialize();
        void unserialize(tTJSVariant data);
        void setEmoteCoord(double x, double y, double transition = 0.0,
                           double ease = 0.0);
        void setEmoteScale(double scale, double transition = 0.0,
                           double ease = 0.0);
        void setRotate(double rot, double transition = 0.0, double ease = 0.0);
        // Samples the coord/scale/rotate tweens into the root delta for this
        // frame. No-op until a script setter actually armed one.
        void applyTransformTweens();
        void resetTransformTweens();
        // Reference reports a running coord/scale/rotate transition as part of
        // "needs another tick" (emoteplayerclass.cpp:824), which is what the
        // script-visible `animating` property exposes.
        [[nodiscard]] bool hasActiveTransformTweens() const;
        void setEmoteColor(tjs_uint32 color, double transition = 0.0,
                           double ease = 0.0);
        void setMirror(bool mirror);
        void setEmoteMeshDivisionRatio(double v);
        void setHairScale(double s);
        void setPartsScale(double s);
        void setBustScale(double s);
        void startWind(double minAngle, double maxAngle, double amplitude,
                       double freqX, double freqY);
        void stopWind();
        void setOuterForce(ttstr label, double x, double y,
                           double transition = 0.0, double ease = 0.0);
        tTJSVariant getOuterForce(ttstr label);
        void setDrawAffineTranslateMatrix(tTJSVariant m);
        tTJSVariant getCameraOffset();
        void setCameraOffset(tTJSVariant offset);
        void modifyRoot(tTJSVariant data);
        void debugPrint();

        double random(const char *site = "unknown");
        void debugDumpChildStateTree();
        void debugAppendEvaluationState(std::string &out, int depth) const;

        // Load from a pre-loaded snapshot (used by EmotePlayer.setModule)
        // Aligned to libkrkr2.so: EmoteObject_init (sub_67DBAC) sets Player's
        // activeMotion directly from loaded PSB data without file I/O.
        void loadFromSnapshot(std::shared_ptr<detail::MotionSnapshot> snapshot);
        // 参考 sdl3 emotefile::addEmoteFile（不编译）：MultiCache 复合链接
        void addEmoteFile(std::shared_ptr<detail::MotionSnapshot> snapshot);
        std::shared_ptr<detail::MotionSnapshot> activeSnapshot() const {
            return _runtime ? _runtime->activeMotion : nullptr;
        }
        // 参考 sdl3 set_motionKey（不编译）：仅绑定已缓存 PSB 模块
        void bindMotionModuleKey(ttstr storageKey);
        [[nodiscard]] bool hasActiveMotion() const {
            return _runtime && _runtime->activeMotion != nullptr;
        }

        // Resource management
        void unload(ttstr name);
        void unloadAll();
        bool isExistMotion(ttstr name);
        tTJSVariant findMotion(ttstr name);
        tjs_int requireLayerId(ttstr name);
        void releaseLayerId(tjs_int id);

        // Drawing/rendering
        void setClearColor(tjs_int color);
        void setResizable(bool v);
        void removeAllTextures();
        void removeAllBg();
        void removeAllCaption();
        void registerBg(tTJSVariant bg);
        void registerCaption(tTJSVariant caption);
        void unloadUnusedTextures();
        tjs_int alphaOpAdd();
        tTJSVariant captureCanvas();
        tTJSVariant findSource(ttstr name);
        void loadSource(ttstr name);
        void clearCache();
        void setSize(tjs_int w, tjs_int h);
        void copyRect(tTJSVariant args);
        void adjustGamma(tTJSVariant args);
        void draw(tTJSVariant target);
        void draw();
        void frameProgress(double dt);

        // Drives automatic blinking for eye controllers flagged blinkEnabled in
        // the motion metadata (see BlinkControl.h).
        void applyEyeBlink();

        // Collapses every queued animator so its tweens finish immediately,
        // mirroring the reference skip() (emoteplayerclass.cpp:1134-1143) which
        // zeroes all tween durations and skips the controls.
        void skip();

        // Advances the bust/hair/parts swing integrators one frame and writes
        // their variables (see PhysicsControl.h).
        void updateSwingPhysics(double frames);

        // Script-side hit test. The reference (emoteplayerclass.h:28-40,
        // dispatchEmoteHitTest) accepts hitTest(x, y) and hitTest(label, x, y).
        bool hitTest(ttstr label, double x, double y);
        bool hitTest(double x, double y);
        static tjs_error hitTestCompat(tTJSVariant *result, tjs_int numparams,
                                       tTJSVariant **param,
                                       iTJSDispatch2 *objthis);
        // Script transforms with optional transition/easing. The reference
        // dispatches them explicitly because ncbind cannot express default
        // arguments (emoteplayer.cpp:20-47).
        static tjs_error setCoordCompat(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);
        static tjs_error setScaleCompat(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);
        static tjs_error setColorCompat(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);
        // Members the reference also registers on this class
        // (emoteplayer.cpp:151-164). The wrappers exist because ncbind cannot
        // express the optional trailing arguments these calls take.
        static tjs_error setOuterForceCompat(tTJSVariant *result,
                                             tjs_int numparams,
                                             tTJSVariant **param,
                                             iTJSDispatch2 *objthis);
        static tjs_error startWindCompat(tTJSVariant *result, tjs_int numparams,
                                         tTJSVariant **param,
                                         iTJSDispatch2 *objthis);
        static tjs_error stopWindCompat(tTJSVariant *, tjs_int, tTJSVariant **,
                                        iTJSDispatch2 *);
        static tjs_error containsCompat(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);
        // clear(layer, neutralColor): the reference clears the layer's render
        // target; the native layer equivalent here is filling the layer's clip
        // rect with the given neutral colour (LayerIntf NeutralColor idiom).
        static tjs_error clearCompat(tTJSVariant *result, tjs_int numparams,
                                     tTJSVariant **param,
                                     iTJSDispatch2 *objthis);
        // Fills a TJS Layer object with neutralColor; shared by both facades
        // because the operation does not depend on player state.
        static void clearLayerObject(iTJSDispatch2 *layerObject,
                                     tjs_uint32 neutralColor);
        // The reference leaves pass()/assign() as logging stubs
        // (emoteplayerclass.cpp:1037-1040, 1152-1155); keep the API surface
        // without inventing behaviour.
        static tjs_error passCompat(tTJSVariant *, tjs_int, tTJSVariant **,
                                    iTJSDispatch2 *);
        static tjs_error assignCompat(tTJSVariant *, tjs_int, tTJSVariant **,
                                      iTJSDispatch2 *);

        // Viewport/display
        void setFlip(bool v);
        void setOpacity(double v);
        void setVisible(bool v);
        void setSlant(double v);
        void setZoom(double v);
        tTJSVariant getLayerNames();
        void releaseSyncWait();
        void calcViewParam();
        tTJSVariant getLayerMotion(ttstr name);
        tTJSVariant getLayerGetter(ttstr name);
        tTJSVariant getLayerGetterList();
        void skipToSync();
        void setStereovisionCameraPosition(double x, double y, double z);

        // Timeline/variable queries
        void setVariable(ttstr label, double value, double transition = 0.0,
                         double ease = 0.0);
        double getVariable(ttstr label);
        tjs_int countVariables();
        ttstr getVariableLabelAt(tjs_int idx);
        tjs_int countVariableFrameAt(tjs_int idx);
        ttstr getVariableFrameLabelAt(tjs_int idx, tjs_int frameIdx);
        double getVariableFrameValueAt(tjs_int idx, tjs_int frameIdx);
        bool getTimelinePlaying(ttstr label);
        tTJSVariant getVariableRange(ttstr label);
        tTJSVariant getVariableFrameList(ttstr label);
        tjs_int countMainTimelines();
        ttstr getMainTimelineLabelAt(tjs_int idx);
        tTJSVariant getMainTimelineLabelList();
        tjs_int countDiffTimelines();
        ttstr getDiffTimelineLabelAt(tjs_int idx);
        tTJSVariant getDiffTimelineLabelList();
        bool getLoopTimeline(ttstr label);
        tjs_int countPlayingTimelines();
        ttstr getPlayingTimelineLabelAt(tjs_int idx);
        tjs_int getPlayingTimelineFlagsAt(tjs_int idx);
        tjs_int getTimelineTotalFrameCount(ttstr label);
        void playTimeline(ttstr label, tjs_int flags);
        void stopTimeline(ttstr label);
        // The 5th argument is a variant so TJS may pass 2-4 args: NCB turns
        // missing arguments into a void variant, and converting that to bool
        // threw, aborting the script (01_01.ks line 581 stall).
        void setTimelineBlendRatio(ttstr label, double ratio, double time = 0.0,
                                   double ease = 0.0,
                                   tTJSVariant stopWhenBlended = tTJSVariant());
        // Timeline channel bits (retail startTimeline): bit0 is always set and
        // bit1 marks the difference channel. Motion PlayFlag* values are a
        // different domain and must not be stored here.
        [[nodiscard]] int timelineChannelFlags(const std::string &label,
                                               int flags) const;
        double getTimelineBlendRatio(ttstr label);
        void fadeInTimeline(ttstr label, double duration = 0.0,
                            double easing = 0.0);
        void fadeOutTimeline(ttstr label, double duration = 0.0,
                             double easing = 0.0);
        tTJSVariant getPlayingTimelineInfoList();

        // Selector
        bool isSelectorTarget(ttstr name);
        void deactivateSelectorTarget(ttstr name);

        // Misc
        tTJSVariant getCommandList();
        bool getD3DAvailable();
        void doAlphaMaskOperation();
        // Motion.doAlphaMaskOperation is registered as a class-level member
        // with TJS_STATICMEMBER (retail flags 0x10000). A direct call on it
        // raises "system error" in the retail runtime because there is no
        // player instance behind it, so the class-level entry point reports a
        // parameter error instead of silently succeeding.
        static tjs_error doAlphaMaskOperationStatic(tTJSVariant *result,
                                                    tjs_int numparams,
                                                    tTJSVariant **param,
                                                    iTJSDispatch2 *objthis);
        void onFindMotion(ttstr name, int flags = 0);
        bool playMotion(ttstr label, tjs_int flags);
        void advanceByMilliseconds(double deltaMs);
        // sdl3/emoteplayerclass.cpp::progress + emotemotion::progress(0) 路径。
        void advanceEmoteFrame(double deltaMs, iTJSDispatch2 *objthis);
        void evaluateEmoteLayers();
        void updateEmoteSurfaceGeometry(
            detail::VisualUpdate visual = detail::VisualUpdate::Exact);
        void dispatchPendingMotionEvents(iTJSDispatch2 *objthis);
        void setParentPlayer(Player *parent);
        Player *parentPlayer() const {
            auto owner = _parentRuntime.lock();
            return owner &&
                    owner->evaluationGeneration.resource == _parentGeneration
                ? _parentPlayer
                : nullptr;
        }
        // Aligned to libkrkr2.so 0x681CAC: motion property as raw callback
        // so we have objthis to call onFindMotion TJS callback.
        static tjs_error setMotionCompat(tTJSVariant *result, tjs_int numparams,
                                         tTJSVariant **param,
                                         iTJSDispatch2 *objthis);
        static tjs_error getMotionCompat(tTJSVariant *result, tjs_int numparams,
                                         tTJSVariant **param,
                                         iTJSDispatch2 *objthis);
        static tjs_error setDrawAffineTranslateMatrixCompat(
            tTJSVariant *result, tjs_int numparams, tTJSVariant **param,
            Player *nativeInstance);
        static tjs_error captureCanvasCompat(tTJSVariant *result,
                                             tjs_int numparams,
                                             tTJSVariant **param,
                                             Player *nativeInstance);
        void drawCompat(tTJSVariant *target);
        static tjs_error playCompat(tTJSVariant *result, tjs_int numparams,
                                    tTJSVariant **param,
                                    iTJSDispatch2 *objthis);
        static tjs_error progressCompatMethod(tTJSVariant *result,
                                              tjs_int numparams,
                                              tTJSVariant **param,
                                              iTJSDispatch2 *objthis);
        static tjs_error setVariableCompatMethod(tTJSVariant *result,
                                                 tjs_int numparams,
                                                 tTJSVariant **param,
                                                 iTJSDispatch2 *objthis);
        static tjs_error setTimelineBlendRatioCompat(tTJSVariant *result,
                                                     tjs_int numparams,
                                                     tTJSVariant **param,
                                                     iTJSDispatch2 *objthis);
        static tjs_error isPlayingCompat(tTJSVariant *result, tjs_int numparams,
                                         tTJSVariant **param,
                                         iTJSDispatch2 *objthis);
        static tjs_error stopCompat(tTJSVariant *result, tjs_int numparams,
                                    tTJSVariant **param,
                                    iTJSDispatch2 *objthis);
        tTJSVariant motionList();
        void emoteEdit(tTJSVariant args);

        // EmotePlayer play 模式分发用
        ResourceManager &getResourceManagerNative() {
            return _resourceManagerNative;
        }
        const ResourceManager &getResourceManagerNative() const {
            return _resourceManagerNative;
        }

        // Public accessor for EmotePlayer delegation
        double getActiveMotionWidth() const;
        double getActiveMotionHeight() const;
        bool hitTestLayer(ttstr name, double x, double y);

        // Root node position (x/y/left/top)
        // Aligned to libkrkr2.so:
        //   getter: Player_getRootX (0x6D98A8) reads root_node+1592
        //   setter: Player_setRootX (0x6CD028) writes root_node+1592, sets
        //   dirty
        double getX() const;
        double getY() const;
        void setX(double v);
        void setY(double v);
        double getLeft() const { return getX(); }
        double getTop() const { return getY(); }
        void setLeft(double v) { setX(v); }
        void setTop(double v) { setY(v); }

        // --- members the retail Player registers and this class did not ---
        // `bounds` is the AABB Player_calcBounds (0x6C3D04) stores at
        // player+152..176. Reported as a dictionary so scripts can read the
        // four edges without depending on a specific container class.
        tTJSVariant getBounds();
        // Last frame index of the active clip; player+1128 caches the maximum
        // totalFrames across timelines, which is what the script contract
        // (MainWindow.tjs:13700 `player.lastTime` as the export end tick)
        // means.
        double getLastTime() const { return _cachedTotalFrames; }
        void setLastTime(double v) { _cachedTotalFrames = v; }

        // Aggregate view transform for the whole player.
        // The retail Player registers flipX/flipY/zoomX/zoomY/slantX/slantY/
        // angleDeg/angleRad/opacity/visible as ONE view transform, set through
        // setFlip/setZoom/setSlant/setOpacity/setVisible and reported back by
        // calcViewParam (see the `flip`/`opacity`/`visible`/`slant`/`zoom`
        // dictionary keys). They are not per-layer values: LayerGetter is the
        // per-layer class, and copying its getters here would report a single
        // layer's transform as the player's.
        bool getFlipX() const { return _runtime && _runtime->flip; }
        bool getFlipY() const { return getFlipX(); }
        double getZoomX() const { return _runtime ? _runtime->zoom : 1.0; }
        double getZoomY() const { return getZoomX(); }
        double getSlantX() const { return _runtime ? _runtime->slant : 0.0; }
        double getSlantY() const { return getSlantX(); }
        double getAngleDeg() const;
        double getAngleRad() const;
        double getOpacity() const {
            // Single source of truth: _runtime->opacity, the 0..1 view opacity
            // that calcViewParam() publishes and Player::setOpacity() writes
            // (default 1.0). The packed colour-weight alpha at player+1156 is a
            // different quantity (0..255) and keeps its own `colorWeight`
            // property, so reading it here made `p.opacity = 1` read back 255
            // (review R-02).
            return _runtime ? _runtime->opacity : 1.0;
        }
        void setOpacityValue(double v);
        bool getVisible() const { return _runtime && _runtime->visible; }
        void setVisibleValue(bool v);
        void setFlipX(bool v);
        void setFlipY(bool v);
        void setZoomX(double v);
        void setZoomY(double v);
        void setSlantX(double v);
        void setSlantY(double v);
        void setAngleDeg(double v);
        void setAngleRad(double v);

        // `transformOrder` is the per-node 4-int order; the player-level
        // properties read/write the root node's copy.
        tTJSVariant getTransformOrder() const;
        void setTransformOrder(tTJSVariant v);
        int getCoordinate() const;
        void setCoordinate(int v);
        // Retail registers these two with TJS_STATICMEMBER (flags 0x10000):
        // class-level defaults, measured as
        //   Motion.Player.defaultSyncActive     -> 1 (Integer)
        //   Motion.Player.defaultTransformOrder -> Array [0, 3, 2, 1]
        // (out/impl-vol1/probe_surface7.jsonl). The array order differs from a
        // node's default {0,1,2,3}, so it is not derivable and is pinned here.
        // They are class-level *properties* in the retail build, so they are
        // registered as read-only RawCallbacks with TJS_STATICMEMBER.
        static tjs_error getDefaultTransformOrderStatic(tTJSVariant *result,
                                                        tjs_int numparams,
                                                        tTJSVariant **param,
                                                        iTJSDispatch2 *objthis);
        static tjs_error getDefaultSyncActiveStatic(tTJSVariant *result,
                                                    tjs_int numparams,
                                                    tTJSVariant **param,
                                                    iTJSDispatch2 *objthis);
        tTJSVariant getLayerSetter(ttstr name);
        void onAction(ttstr param1, ttstr param2);
        void onSync();

        // drawNitro2D/drawToIrrlicht are the retail's two non-D3D draw
        // back-ends. Neither is a D3D path: drawNitro2D targets the Nitro2D
        // canvas and drawToIrrlicht the Irrlicht scene. This build has one
        // software/GL renderer, so both forward to the existing draw() and log
        // that the back-end name was accepted (the retail entry points exist so
        // scripts that select a back-end by name keep working).
        void drawNitro2D(tTJSVariant target);
        void drawToIrrlicht(tTJSVariant target);

        // onGroundCorrection/onAction/onSync are TJS callbacks the retail
        // Player registers as *methods* (scripts assign them, the engine calls
        // them). The dispatch below already invokes them by name
        // (PlayerFrameProgress.cpp:1030-1034,
        // PlayerUpdateLayersInternal.h:489), so the registration just needs the
        // names to exist on the class.
        void onGroundCorrection(tTJSVariant parent, tTJSVariant child);

        // RawContext wrappers for the script-assignable callbacks and the two
        // legacy draw back-ends. They exist because ncbind cannot express the
        // optional argument shapes the retail dispatch accepts.
        static tjs_error onActionCompat(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);
        static tjs_error onSyncCompat(tTJSVariant *result, tjs_int numparams,
                                      tTJSVariant **param,
                                      iTJSDispatch2 *objthis);
        static tjs_error onGroundCorrectionCompat(tTJSVariant *result,
                                                  tjs_int numparams,
                                                  tTJSVariant **param,
                                                  iTJSDispatch2 *objthis);
        static tjs_error drawNitro2DCompat(tTJSVariant *result,
                                           tjs_int numparams,
                                           tTJSVariant **param,
                                           iTJSDispatch2 *objthis);
        static tjs_error drawToIrrlichtCompat(tTJSVariant *result,
                                              tjs_int numparams,
                                              tTJSVariant **param,
                                              iTJSDispatch2 *objthis);

        // meshDivisionRatio is EmotePlayer's state in the retail build, but the
        // retail Player also registers the property; both share the underlying
        // emote mesh division so the two facades report the same value.
        double getMeshDivisionRatio() const { return _emoteMeshDivisionRatio; }
        void setMeshDivisionRatio(double v) { setEmoteMeshDivisionRatio(v); }

        // Internal node-construction hook used by detail::buildNodeTree().
        // Not registered to TJS; keeps child Player init ordering aligned with
        // Player_initNodeFields case 3 (0x6B3C78).
        void inheritChildPlayerState(detail::MotionNode &node);

    private:
        bool ensureMotionLoaded();
        // Aligned to libkrkr2.so Player_initNonEmoteMotion (0x6B365C).
        // This is the native/LLDB init_motion stage boundary.
        void initNonEmoteMotion(std::uint32_t playFlags,
                                internal::ReloadTimer *timer = nullptr);
        // Aligned to libkrkr2.so Player_initEmoteMotion: emote (type=1) path
        // still runs buildNodeTree + initVariables before draw/progress.
        void initEmoteMotion(std::uint32_t playFlags,
                             internal::ReloadTimer *timer);
        void seedEmoteVariableDefaults();
        void syncParameterEntriesFromVariables();
        void logEmoteInitDiagnosticsOnce();
        void logEmoteFirstEvalDiagnosticsOnce();
        void loadMotionParameterTable();
        // 参考 sdl3 emotemotion 构造（emotefile.cpp:1896-1916）：clip 级
        // `parameterize` 的数值是“把该索引传播给本 clip 未标注节点”的开关。
        // 没有它时未标注节点按时间轴取帧。
        std::optional<int>
        clipLevelParameterizeIndex(const detail::MotionClip *clip) const;
        // Aligned to libkrkr2.so Player_buildNodeTree (0x6B51F0). Called
        // eagerly from play/onFindMotion paths; the binary has no lazy gate.
        void buildNodeTree(bool forceReload);
        void resetNodeTreeForBuild();
        // Aligned to libkrkr2.so Player_initVariables (0x6CD750). Writes the
        // Player+1296 std::vector<LabelEntry> from PSB content["variable"].
        // Currently a placeholder; real implementation lands with the
        // std::vector<VariableLabelEntry> field (see RuntimeSupport.h).
        void initVariables();
        friend void
        detail::buildNodeTree(detail::PlayerRuntime &runtime,
                              const detail::MotionSnapshot &snapshot,
                              const std::string &clipLabel,
                              motion::ResourceManager *resourceManager,
                              motion::Player *ownerPlayer,
                              int parentCompletionType);
        void syncVariableKeysFromActiveMotion();
        void syncSelectorControls();
        const detail::TimelineState *primaryTimelineState() const;
        void preProgressPlayingTimelines(
            double dt, std::unordered_map<std::string, double> *prevTimes);
        void
        resetTimelineControlState(detail::TimelineState &state,
                                  const detail::TimelineControlBinding &binding,
                                  double time);
        void scheduleTimelineControlAnimator(detail::TimelineState &state,
                                             size_t trackIndex, float value,
                                             double transition,
                                             double easeWeight);
        void applyTimelineControlWindow(
            detail::TimelineState &state,
            const detail::TimelineControlBinding &binding, double targetTime,
            bool inclusiveEnd);
        void applyTimelineControlFrameCrossing(
            const std::unordered_map<std::string, double> &prevTimes);
        void stepVariableAndControllerAnimators(double frames);
        void stepTimelineControlAnimators(double dt);
        void stepTimelineBlendAnimators(double dt);
        void setTimelineBlend(const std::string &label, bool autoStop,
                              double value, double transition, double ease);
        void refreshFixedControllerEvalOutputs();
        void setVariableResolvedWeight(const std::string &key, double value,
                                       double transition, double easeWeight);
        void resetControllerState();
        void applyEvalResultPostProcess();
        void applyClampControls();
        bool shouldMirrorEvalLabel(const std::string &label);
        double &ensureEvalResultSlot(const std::string &label);
        void removeEvalResultSlotLike_Reset(const std::string &label);
        detail::MotionParameterEntry *appendParameterEntry(
            const std::shared_ptr<const PSB::PSBDictionary> &dic);
        bool parseParameterList(const std::shared_ptr<PSB::IPSBValue> &value);
        void finalizeParameterTable();
        double initialParameterRawValue(const std::string &id) const;
        template <typename Visit>
        void visitParameterPlayers(Visit visit);
        void bindVariableTable(
            const std::unordered_map<std::string, double> *controls = nullptr);
        void publishSwingPhysics(double frames);
        bool storeEvalOutput(const std::string &label, double value);
        void bindParameterValue(const std::string &label, int mode,
                                double value,
                                const std::vector<Player *> *visits = nullptr);
        void writeEvalResultValue(const std::string &label, double value);
        void writeEvalResultValue(const std::string &label, int mode,
                                  double value);
        // Control lane write (retail controlVariables): updates the eval store
        // and parameter bindings but leaves the script-facing base variables
        // (_variableValues) untouched. Derived values (timeline contribution,
        // clamp controls) must go through this so they are rebuilt from the
        // base every frame instead of feeding themselves.
        void
        writeEvalOutputValue(const std::string &label, double value,
                             const std::vector<Player *> *visits = nullptr);
        bool renderToLayer(iTJSDispatch2 *layerObject, bool skipUpdate = false);
        bool renderToTargetCanvas(tTJSVariant *target,
                                  bool willCallUpdateLayerAfterDraw);
        bool renderToSeparateLayerAdaptor(iTJSDispatch2 *slaObject);
        bool renderToD3DAdaptor(D3DAdaptor *adaptor, bool prepared = false);
        bool renderViaSharedD3DAdaptor(iTJSDispatch2 *targetLayerObject);
        iTJSDispatch2 *
        resolveSeparateLayerRenderTarget(SeparateLayerAdaptor *sla,
                                         int &canvasWidth, int &canvasHeight);
        bool renderMotionFrameToTarget(iTJSDispatch2 *renderTargetObject,
                                       tjs_int canvasWidth,
                                       tjs_int canvasHeight);
        bool renderAccurateSla(SeparateLayerAdaptor *sla,
                               iTJSDispatch2 *slaObject,
                               iTJSDispatch2 *targetLayerObject,
                               tjs_int canvasWidth, tjs_int canvasHeight);
        const detail::MotionClip *selectActiveClip() const;
        const std::vector<std::string> &activeSourceCandidates() const;
        void calcBounds();
        void updateLayers();
        bool prepareRenderItems(bool inheritedFlag18 = false);
        Player *continueAppendPreparedRenderItems(detail::PlayerRuntime *pool,
                                                  size_t subtreeBegin);
        bool finishPreparedRenderItems(bool savedInheritedFlag18);
        void applyPreparedRenderItemTranslateOffsets();
        bool buildRenderCommands(tjs_int canvasWidth, tjs_int canvasHeight,
                                 bool localGeometry = true);
        void resetRenderResources();
        bool executeLayerRenderCommands(iTJSDispatch2 *renderLayerObject,
                                        bool skipUpdate);
        bool updateTargetAfterDraw(tTJSVariant *target);
        bool updateLayerAfterDraw(iTJSDispatch2 *targetLayerObject);
        bool updateAccurateSLAAfterDraw(iTJSDispatch2 *targetLayerObject);
        bool renderFromPlayer(D3DAdaptor *adaptor);
        bool renderItemsToD3DTexture(D3DAdaptor *adaptor);
        // updateLayers sub-phases (aligned to libkrkr2.so sub-functions)
        void updateLayersPhase1_PreLoop(double currentTime);
        void updateLayersPhase2_MainLoop(double currentTime);
        bool hasPhysicsAnchor(const detail::EmotePhysics &anchors) const;
        void updateLayersPhase3_CameraConstraint(); // sub_6BC000
        void updateLayersPhase3_VertexComputation(); // sub_6BC4F0
        void updateLayersPhase3_Visibility(); // sub_6BD8DC
        void updateLayersPhase3_CameraNode(); // sub_6BDA28
        void updateLayersPhase3_ShapeAABB(); // sub_6BDCC0
        void updateLayersPhase3_ShapeGeometry(); // sub_6BDE94
        Player *advanceMotionSubNodeStep(detail::MotionSubNodeStepState &state,
                                         double currentTime); // sub_6BE0C0
        void updateLayersPhase3_ParticleEmitter(); // sub_6BEDD0
        Player *
        advanceParticleSystemStep(detail::ParticleSystemStepState &state,
                                  double currentTime); // sub_6BF0DC
        void updateLayersPhase3_AnchorNode(); // sub_6C0528
        std::shared_ptr<const detail::MotionEvaluationPlan>
        advanceEmoteLogic(double dtFrames);
        void prepareEmoteLayers();
        void runEmotePrepass(
            double dtFrames, bool hasPhysics, bool hasCamera,
            const std::shared_ptr<const detail::MotionEvaluationPlan> &plan);
        void runEmoteFinal(
            detail::VisualUpdate visual,
            const std::shared_ptr<const detail::MotionEvaluationPlan> &plan);
        void finishEmoteFrame(iTJSDispatch2 *objthis);
        void dumpEmoteFrame(int dumpFrame);
        detail::VisualUpdate chooseVisualUpdate(double deltaMs, bool camera);
        bool needsImmediateVisualUpdate() const;
        void evaluateEmoteLayersPreSubNode(double currentTime);
        void evaluateEmoteLayersPostSubNode(double currentTime,
                                            detail::VisualUpdate visual);
        void updateLayersPreSubNode(double currentTime);
        void updateLayersPostSubNode(double currentTime);
        void evaluateEmoteLayersForPass(
            detail::EvaluationPass pass,
            const detail::EmotePhysics *anchorRules,
            std::shared_ptr<const detail::MotionEvaluationPlan> plan);
        bool runLayerTaskScheduler(
            bool startEvaluateEmoteLayers,
            detail::EvaluationPass pass = detail::EvaluationPass::Final,
            const detail::EmotePhysics *anchorRules = nullptr,
            std::shared_ptr<const detail::MotionEvaluationPlan> plan = nullptr,
            detail::VisualUpdate visual = detail::VisualUpdate::Exact);
        std::shared_ptr<const detail::MotionEvaluationPlan>
        ensureMotionEvaluationPlan();
        void computeAnchorClosure(const detail::EmotePhysics &rules,
                                  std::vector<std::uint8_t> &mask) const;
        void noteEvaluationInput(detail::EvaluationInputKind kind,
                                 bool continuous = false);
        void invalidateEvaluationResult();
        std::uint64_t computeEvaluationStateFingerprint(
            bool diagnosticLocalOnly = false) const;
        bool isEvaluationLeafCandidate() const;
        bool canSkipFinalLayerEvaluation() const;

    public:
        // Non-owning read access to the internal runtime for offline tooling.
        // Not part of the engine's public contract — do not call from
        // production code.
        const detail::PlayerRuntime *runtime() const { return _runtime.get(); }

    private:
        friend struct detail::EvaluationTestAccess;
        std::shared_ptr<detail::PlayerRuntime> _runtime;
        ResourceManager _resourceManagerNative;
        // A script can retain a child after its owning tree is gone.
        Player *_parentPlayer = nullptr;
        std::weak_ptr<detail::PlayerRuntime> _parentRuntime;
        std::uint64_t _parentGeneration = 0;
        ttstr _loadedChara;
        int _completionType = 0;
        tTJSVariant _metadata;
        ttstr _chara;
        ttstr _motionKey;
        ttstr _outline; // Aligned to libkrkr2.so +1032: ttstr
        double _priorDraw = 0.0; // Aligned to libkrkr2.so +1160: double
        detail::VisualCadence _visualCadence;
        double _frameLastTime = 0.0;
        double _frameLoopTime = 0.0;
        double _clampedEvalTime =
            0.0; // player+456: min(_frameLoopTime, totalFrames)
        double _loopTime = 0.0; // player+1136
        double _cachedTotalFrames =
            0.0; // player+1128: cached max totalFrames across timelines
        int _processedMeshVerticesNum = 0;
        bool _queuing = false;
        bool _directEdit = false;
        bool _selectorEnabled = false;
        tTJSVariant _variableKeys;
        std::optional<std::vector<std::string>> _pendingVariableLabels;
        bool _allplaying = false;
        bool _syncWaiting = false;
        bool _syncActive = false;
        bool _hasCamera = false;
        bool _cameraActive = false;
        bool _stereovisionActive = false;
        // Camera angle for stereovision (a1+472, sub_6BDA28 at 0x6BDC50)
        double _cameraAngle = 0.0;
        double _cameraPosX = 0, _cameraPosY = 0, _cameraPosZ = 0;
        double _cameraTargetX = 0, _cameraTargetY = 0, _cameraTargetZ = 0;
        bool _speed = true; // Aligned to libkrkr2.so +1093: bool flag
        double _frameTickCount = 0.0;
        // krkrsdl3 EmotePlayer 的 clockPassed/_playing：只随播放推进并可在
        // 主 clip 的 lastTime 结束后停下；与 timeline/controlTick 分离。
        double _clipClock = 0.0;
        bool _clipPlaying = false;
        bool _stopped = false;
        tjs_int _maskMode = 0; // libkrkr2.so +1148
        std::uint32_t _colorWeightPacked = 0xFF808080u; // libkrkr2.so +1156
        bool _independentLayerInherit = false; // libkrkr2.so +1097
        // Effective z→Y coefficient (retail player+0x268). The retail non-D3D
        // EmotePlayer runs at 0 (runtime oracle: geo1/geo3, 31k vertex passes,
        // only copy-propagated zeros, no writer of 0 in the binary), so
        // EmotePlayer's constructor narrows its inner player to 0. Motion
        // .Player is a public class used by non-emote titles and keeps the
        // historical default 1.0; D3DEmotePlayer also stays at 1.0 until that
        // path is measured. The `posZ * _zFactor` term in
        // PlayerUpdateGeometry.cpp:271-272 stays in place.
        double _zFactor = 1.0;
        tTJSVariant _cameraTarget;
        tTJSVariant _cameraPosition;
        double _cameraFOV = 60.0;
        bool _cameraAlive = false;
        bool _canvasCaptureEnabled = false;
        bool _clearEnabled = false;
        bool _d3dDrawMode = false; // libkrkr2.so player+909
        double _hitThreshold = 0.0;
        bool _preview = false; // libkrkr2.so +1096
        bool _renderItemInheritedFlag18 =
            false; // sub_6C2334 arg6 low-bit lineage
        double _outsideFactor = 0.0;
        tTJSVariant _resourceManager;
        ttstr _stealthChara;
        ttstr _stealthMotion;
        tTJSVariant _tags;
        tTJSVariant _project;
        ttstr _meshline; // Aligned to libkrkr2.so +1052: ttstr
        bool _busy = false;

        // Aligned to libkrkr2.so Player_updateLayers (0x6BB33C):
        // Camera velocity at player+784/792/800, damping at player+600
        double _cameraVelocityX = 0.0; // player+784
        double _cameraVelocityY = 0.0; // player+792
        double _cameraVelocityZ = 0.0; // player+800
        double _cameraDamping = 1.0; // player+600 (1.0 = no damping)
        double _rootOffsetX = 0.0; // player+120, root layer position offset
        double _rootOffsetY = 0.0; // player+128
        // Pending root position from TJS setter (player.x/y).
        // Applied to root node when nodes are built (deferred because
        // setter may be called before node tree exists).
        double _pendingRootX = 0.0;
        double _pendingRootY = 0.0;
        bool _hasPendingRootPos = false;
        double _rootOffsetZ = 0.0;
        float _cameraOffsetX =
            0.0f; // player+144, set by setCameraOffset (0x6D9A38)
        float _cameraOffsetY = 0.0f; // player+148

        // Aligned to libkrkr2.so Player_calcBounds (0x6C3D04):
        // AABB stored at player+152~176
        double _boundsMinX = 1e308;
        double _boundsMinY = 1e308;
        double _boundsMaxX = -1e308;
        double _boundsMaxY = -1e308;
        bool _needsInternalAssignImages =
            false; // flag +613 for updateLayerAfterDraw
        // 5a 精确 SLA 图层复制缓存：以目标图层对象为键，记录上次成功复制
        // 的源/裁剪/网格/拉伸输入与源缓存修订号；命中时跳过 setSize 和
        // AffineCopy/MeshCopy，逐项循环仍写位置/类型/可见性/透明度。
        // 遮罩结果同样缓存：记录所有参与累加的遮罩图层内容代次与相对
        // 偏移，输入不变时跳过重建遮罩与 MaskAlpha。
        struct AccurateSlaMaskDep {
            const void *layerObject = nullptr;
            std::uint64_t pixelRevision = 0;
            int relLeft = 0;
            int relTop = 0;
            int width = 0;
            int height = 0;
            bool operator==(const AccurateSlaMaskDep &other) const {
                return layerObject == other.layerObject &&
                    pixelRevision == other.pixelRevision &&
                    relLeft == other.relLeft && relTop == other.relTop &&
                    width == other.width && height == other.height;
            }
        };
        detail::StableGroupCache<AccurateSlaMaskDep, tTVPBaseTexture>
            _stableMaskGroups;
        std::shared_ptr<D3DAdaptor> _sharedD3DAdaptor;
        bool _drawing = false;
        struct AccurateSlaCopyCacheEntry {
            tTJSVariant layerRef; // 强引用，避免目标指针提前失效/地址复用
            std::shared_ptr<tTVPBaseTexture> pixels;
            bool valid = false;
            std::uint64_t sourceRevision = 0;
            std::string sourceKey;
            int blendMode = 0;
            std::array<std::uint32_t, 4> packedColors{};
            int clipLeft = 0;
            int clipTop = 0;
            int clipWidth = 0;
            int clipHeight = 0;
            bool movedSinceCopy = false;
            int meshType = 0;
            int meshDivX = 0;
            int meshDivY = 0;
            int stretchType = 0;
            // 实际传给 AffineCopy/MeshCopy 的图层局部坐标。
            // 只比较局部几何：整项做整数平移且局部形状不变时可复用像素，
            // 由后续 SetPosition(clip.left, clip.top) 负责移动图层。
            std::vector<tTVPPointD> localPoints;
            std::uint64_t touchedPass = 0;
            // 图层像素内容代次：基础复制、底层重拷或遮罩改写后递增，
            // 供其他项判断引用作遮罩的图层内容是否变化。
            std::uint64_t pixelRevision = 0;
            bool maskApplied = false;
            std::vector<AccurateSlaMaskDep> maskDeps;
        };
        std::unordered_map<const void *, AccurateSlaCopyCacheEntry>
            _accurateSlaCopyCache;
        std::uint64_t _accurateSlaCopyPass = 0;
        std::uint64_t _accurateSlaPixelRevision = 0;
        std::unordered_map<std::string, double> _variableValues;
        using VariableKeyframe = detail::VariableKeyframe;
        using VariableAnimatorState = detail::VariableAnimatorState;
        std::unordered_map<std::string, VariableAnimatorState>
            _variableAnimators;
        std::unordered_map<std::string, VariableAnimatorState>
            _type4ControllerAnimators;
        std::unordered_map<std::string, VariableAnimatorState>
            _type5ControllerAnimators;
        std::unordered_map<std::string, VariableAnimatorState>
            _type6ControllerAnimators;
        std::unordered_map<std::string, VariableAnimatorState>
            _type7ControllerAnimators;
        std::unordered_map<std::string, VariableAnimatorState>
            _type8ControllerAnimators;
        // One blink state per MotionSnapshot::eyeBlinkControls entry, in the
        // same order the metadata was read.
        std::vector<detail::BlinkState> _eyeBlinkStates;
        detail::EmotePhysics _physics;
        // Motion the integrators were built for; reset when it changes.
        const detail::MotionSnapshot *_physicsMotion = nullptr;
        // Non-null only for the anchor-sampling pass before physics updates.
        // Surface geometry beyond the requested anchors is rebuilt by the
        // final pass of the same tick.
        const detail::EmotePhysics *_physicsAnchorPass = nullptr;
        std::unordered_map<std::string, VariableAnimatorState> *
        controllerAnimatorBucket(int type);
        const std::unordered_map<std::string, VariableAnimatorState> *
        controllerAnimatorBucket(int type) const;
        VariableAnimatorState *
        findControllerAnimatorState(const std::string &label);
        const VariableAnimatorState *
        findControllerAnimatorState(const std::string &label) const;
        void eraseControllerAnimatorState(const std::string &label);
        void clearControllerAnimatorState();
        std::unordered_map<std::string, double> _evalResultValues;
        struct EvalResultEntry {
            std::string label;
            double value = 0.0;
        };
        std::list<EvalResultEntry> _evalResultList;
        std::unordered_map<std::string, std::list<EvalResultEntry>::iterator>
            _evalResultListIndex;
        bool _rootFlipX = false;
        bool _mirrorEvalEnabled = false;
        std::unordered_set<std::string> _mirrorPositiveCache;
        std::unordered_set<std::string> _mirrorNegativeCache;

        // Parent color propagated from parent motion node (sub_6BE0C0 at
        // 0x6BEB7C). Binary: *(_DWORD *)(childPlayer + 1156) = *(_DWORD *)(node
        // + 100) Stores colorBytes[0..3] packed as RGBA uint32 (default
        // 0xFF808080).
        uint32_t _parentColorPacked = 0xFF808080u; // player+1156

        // Per-frame flag cleared at end of updateLayers (player+608, 0x6BBDF8).
        // Set to true in constructor; checked by sub_6BE0C0 case 2 (0x6BE664)
        // and sub_6BEDD0 case 2 (0x6BEFF4). When true, case 2 falls through
        // to interpolated derivative path instead of using deltaPos.
        bool _noUpdateYet = true; // player+608

        // Aligned to libkrkr2.so emote scale/rotate fields:
        // sub_681F20: player+1184, sub_681F28: player+1192, sub_681F30:
        // player+1200 player+1168/+1176 are the duplicated meshDivisionRatio
        // doubles read by Player_startWind (0x6709AC).
        double _emoteMeshDivisionRatio = 1.0;
        double _emoteMeshDivisionRatioDup = 1.0;
        double _hairScale = 1.0; // player+1184
        double _partsScale = 1.0; // player+1192
        double _bustScale = 1.0; // player+1200
        double _rotateAngle = 0.0; // sub_672568 rotation parameter
        bool _physicsDisabled = false; // player+1159
        // True when initPhysics() took its rule set from the script object, so
        // updateSwingPhysics() must not replace it with the motion's own.
        bool _physicsRulesFromScript = false;
        bool _emoteAnimatorFlag = false; // player+1161
        bool _emoteDirty = false; // player+1162
        struct EmoteCoordState {
            double x = 0.0;
            double y = 0.0;
            double transition = 0.0;
            double ease = 0.0;
        } _emoteCoordState;
        struct EmoteScalarAnimatorState {
            double value = 0.0;
            double transition = 0.0;
            double ease = 0.0;
        } _emoteScaleState, _emoteRotState;
        // Per-property tweens for the script transition arguments. The
        // reference keeps coordX/coordY/scale/scaleY/rotation as separate
        // tweens and samples them every control tick
        // (emoteplayerclass.cpp:840-844); storing the target on its own made
        // setScale/setRotate jump instead of easing.
        detail::EmoteTween _coordTweenX;
        detail::EmoteTween _coordTweenY;
        detail::EmoteTween _scaleTweenX;
        detail::EmoteTween _scaleTweenY;
        detail::EmoteTween _rotTween;
        struct EmoteColorState {
            tjs_uint32 packed = 0;
            std::array<float, 4> rgbaBytes{ 0.f, 0.f, 0.f, 0.f };
            double transition = 0.0;
            double ease = 0.0;
        } _emoteColorState;

        struct WindState {
            bool active = false;
            double minAngle = 0.0;
            double maxAngle = 0.0;
            double amplitude = 0.0;
            double freqX = 0.0;
            double freqY = 0.0;
            double phase = 0.0;
            double prevPhase = 0.0;
            double scaledAmplitude = 0.0;
            int counter = 0;
        } _windState;

        struct OuterForceState {
            bool active = false;
            double x = 0.0;
            double y = 0.0;
            double transition = 0.0;
            double ease = 0.0;
        };

        OuterForceState _bustOuterForce;
        OuterForceState _hairOuterForce;
        OuterForceState _partsOuterForce;

        // Aligned to libkrkr2.so player+992: TJS Math.RandomGenerator object.
        // sub_6BA7B8 calls its "random" method to get [0.0, 1.0) doubles.
        // Created via TJS eval "new Math.RandomGenerator()" during init.
        tTJSVariant _tjsRandomGenerator; // player+992

        // Diagnostic RNG accounting: total draws, last value and an FNV-1a
        // hash of the IEEE-754 bit patterns. Used by the P0-0 child state
        // dump to compare shared-generator draw sequences.
        std::uint64_t _debugRandomDraws = 0;
        std::uint64_t _debugRandomHash = 1469598103934665603ull;
        double _debugRandomLast = 0.0;

        // Aligned to libkrkr2.so player+1012:
        // - written from Player_playImpl / load-motion result path
        // - propagated to child particle players (sub_6BF0DC at 0x6BF9C0)
        // - copied into render item +248 by sub_6C2334
        // Its exact semantic name is still under investigation, so keep the
        // local field neutral instead of claiming it is emoteEdit-specific.
        // libkrkr2.so player+1012:
        // second result returned by Player_loadMotion / Player_playImpl and
        // then fed back into Player_loadMotion as the first argument to
        // "findMotion" (0x6B0F10 / 0x6B2284), including child-player copies.
        tTJSVariant _findMotionContextVariant; // player+1012
    };

} // namespace motion
