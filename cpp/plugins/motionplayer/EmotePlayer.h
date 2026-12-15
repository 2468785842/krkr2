//
// Aligned to libkrkr2.so D3DEmotePlayer architecture:
// D3DEmotePlayerNativeInstance(24b) → EmoteObject(40b) → Player(1496b)
// EmotePlayer is a thin shell that delegates all animation logic to an owned
// Player.
//
#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <spdlog/spdlog.h>
#include "tjs.h"
#include "Player.h"

namespace motion {

    enum MaskMode { MaskModeStencil = 0, MaskModeAlpha = 1 };

    enum TimelinePlayFlag {
        TimelinePlayFlagParallel = 1,
        // bit1 marks the difference channel (retail startTimeline writes
        // flags | 1 | (diff ? 2 : 0)); Sequential is the legacy script name.
        TimelinePlayFlagDifference = 2,
        TimelinePlayFlagSequential = TimelinePlayFlagDifference
    };

    class EmotePlayer {
    public:
        explicit EmotePlayer(ResourceManager rm);
        ~EmotePlayer();

        // --- Properties ---
        void setUseD3D(bool v);
        [[nodiscard]] bool getUseD3D() const { return _useD3D; }

        void setCompletionType(int v) { _player.setCompletionType(v); }
        [[nodiscard]] int getCompletionType() const {
            return _player.getCompletionType();
        }

        void setChara(ttstr v) { _player.setChara(v); }
        [[nodiscard]] ttstr getChara() const { return _player.getChara(); }

        // motion 属性存 clip 名；play() 启动播放
        void setMotion(ttstr v);
        [[nodiscard]] ttstr getMotion() const;

        void setMotionKey(ttstr v);
        [[nodiscard]] ttstr getMotionKey() const { return _storageKey; }

        void setMaskMode(tjs_int v) { _player.setMaskMode(v); }
        [[nodiscard]] tjs_int getMaskMode() const {
            return _player.getMaskMode();
        }

        void setOutline(ttstr v) { _player.setOutline(v); }
        [[nodiscard]] ttstr getOutline() const { return _player.getOutline(); }

        void setPriorDraw(double v) { _player.setPriorDraw(v); }
        [[nodiscard]] double getPriorDraw() const {
            return _player.getPriorDraw();
        }

        void setFrameLastTime(double v) { _player.setFrameLastTime(v); }
        [[nodiscard]] double getFrameLastTime() const {
            return _player.getFrameLastTime();
        }

        void setFrameLoopTime(double v) { _player.setFrameLoopTime(v); }
        [[nodiscard]] double getFrameLoopTime() const {
            return _player.getFrameLoopTime();
        }

        void setLoopTime(double v) { _player.setLoopTime(v); }
        [[nodiscard]] double getLoopTime() const {
            return _player.getLoopTime();
        }

        void setProcessedMeshVerticesNum(int v) {
            _player.setProcessedMeshVerticesNum(v);
        }
        [[nodiscard]] int getProcessedMeshVerticesNum() const {
            return _player.getProcessedMeshVerticesNum();
        }

        void setSmoothing(bool v) { _smoothing = v; }
        [[nodiscard]] bool getSmoothing() const { return _smoothing; }

        void setMeshDivisionRatio(double v);
        [[nodiscard]] double getMeshDivisionRatio() const {
            return _meshDivisionRatio;
        }

        void setQueuing(bool v) { _queuing = v; }
        [[nodiscard]] bool getQueuing() const { return _queuing; }

        void setHairScale(double v);
        [[nodiscard]] double getHairScale() const { return _hairScale; }

        void setPartsScale(double v);
        [[nodiscard]] double getPartsScale() const { return _partsScale; }

        void setBustScale(double v);
        [[nodiscard]] double getBustScale() const { return _bustScale; }

        void setBodyScale(double v) { _bodyScale = v; }
        [[nodiscard]] double getBodyScale() const { return _bodyScale; }

        void setVisible(bool v);
        [[nodiscard]] bool getVisible() const { return _visible; }

        [[nodiscard]] bool getAnimating() const;

        // krkrsdl3 EmotePlayer.speed is the number of milliseconds per frame.
        void setSpeed(double v) { _speedRatio = v; }
        [[nodiscard]] double getSpeed() const { return _speedRatio; }

        void setProgress(double v) { _progress = v; }
        [[nodiscard]] double getProgress() const { return _progress; }
        [[nodiscard]] bool getPlaying() const { return _player.getPlaying(); }
        [[nodiscard]] bool getAllplaying() const {
            return _player.getAllplaying();
        }
        [[nodiscard]] double getTickCount() const {
            return _player.getClipClock();
        }
        void setTickCount(double v) { _player.setClipClock(v); }

        void setModified(bool v) { _modified = v; }
        [[nodiscard]] bool getModified() const { return _modified; }

        void setDrawVisible(bool v) { _drawVisible = v; }
        [[nodiscard]] bool getDrawVisible() const { return _drawVisible; }

        void setDrawOpacity(double v) { _drawOpacity = v; }
        [[nodiscard]] double getDrawOpacity() const { return _drawOpacity; }

        void setOpengl(bool v) { _opengl = v; }
        [[nodiscard]] bool getOpengl() const { return _opengl; }

        void setModule(tTJSVariant v);
        [[nodiscard]] tTJSVariant getModule() const;

        [[nodiscard]] bool getPlayCallback() const { return _playCallback; }

        // --- Methods ---
        void create();
        void load(tTJSVariant data);
        tTJSVariant clone();
        // Detached copy that clone() wraps (same EmotePlayer state + module
        // snapshot). Exposed so unit tests can check the copy state without a
        // TJS adaptor; clone() is the only production caller.
        [[nodiscard]] std::unique_ptr<EmotePlayer> createDetachedCopy() const;
        tTJSVariant serialize();
        void unserialize(tTJSVariant data);
        void show();
        void hide();
        void assignState();
        void initPhysics(tTJSVariant rule = tTJSVariant());

        void setRot(double rot, double transition = 0.0, double ease = 0.0);
        void setRotate(double rot, double transition = 0.0, double ease = 0.0);
        static tjs_error setRotCompat(tTJSVariant *result, tjs_int numparams,
                                      tTJSVariant **param,
                                      iTJSDispatch2 *objthis);
        double getRot();

        void setCoord(double x, double y, double transition = 0.0,
                      double ease = 0.0);
        static tjs_error setCoordCompat(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);
        void setScale(double s, double transition = 0.0, double ease = 0.0);
        static tjs_error setScaleCompat(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);
        double getScale();
        void setMirror(bool mirror);
        void setColor(tjs_int color, double transition = 0.0,
                      double ease = 0.0);
        static tjs_error setColorCompat(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);
        tjs_int getColor();

        tjs_int countVariables();
        tTJSVariant getVariableKeys();
        ttstr getVariableLabelAt(tjs_int idx);
        tjs_int countVariableFrameAt(tjs_int idx);
        ttstr getVariableFrameLabelAt(tjs_int idx, tjs_int frameIdx);
        double getVariableFrameValueAt(tjs_int idx, tjs_int frameIdx);

        void setVariable(ttstr label, double value, double transition = 0.0,
                         double ease = 0.0);
        static tjs_error setVariableCompat(tTJSVariant *result,
                                           tjs_int numparams,
                                           tTJSVariant **param,
                                           iTJSDispatch2 *objthis);
        static tjs_error setTimelineBlendRatioCompat(tTJSVariant *result,
                                                     tjs_int numparams,
                                                     tTJSVariant **param,
                                                     iTJSDispatch2 *objthis);
        static tjs_error playTimelineCompat(tTJSVariant *, tjs_int numparams,
                                            tTJSVariant **param,
                                            iTJSDispatch2 *objthis);
        static tjs_error stopTimelineCompat(tTJSVariant *, tjs_int numparams,
                                            tTJSVariant **param,
                                            iTJSDispatch2 *objthis);
        static tjs_error getTimelinePlayingCompat(tTJSVariant *result,
                                                  tjs_int numparams,
                                                  tTJSVariant **param,
                                                  iTJSDispatch2 *objthis);
        static tjs_error fadeInTimelineCompat(tTJSVariant *, tjs_int numparams,
                                              tTJSVariant **param,
                                              iTJSDispatch2 *objthis);
        static tjs_error fadeOutTimelineCompat(tTJSVariant *, tjs_int numparams,
                                               tTJSVariant **param,
                                               iTJSDispatch2 *objthis);
        double getVariable(ttstr label);
        tTJSVariant getVariableFrameList(ttstr label);

        void startWind(double minAngle, double maxAngle, double amplitude,
                       double freqX = 0.0, double freqY = 0.0);
        static tjs_error startWindCompat(tTJSVariant *result, tjs_int numparams,
                                         tTJSVariant **param,
                                         iTJSDispatch2 *objthis);
        void stopWind();
        static tjs_error stopWindCompat(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);

        tjs_int countMainTimelines();
        ttstr getMainTimelineLabelAt(tjs_int idx);
        tTJSVariant getMainTimelineLabelList();
        tjs_int countDiffTimelines();
        ttstr getDiffTimelineLabelAt(tjs_int idx);
        tTJSVariant getDiffTimelineLabelList();
        tjs_int countPlayingTimelines();
        ttstr getPlayingTimelineLabelAt(tjs_int idx);
        tjs_int getPlayingTimelineFlagsAt(tjs_int idx);

        bool isLoopTimeline(ttstr label);
        bool getLoopTimeline(ttstr label);
        tjs_int getTimelineTotalFrameCount(ttstr label);
        void playTimeline(ttstr label, tjs_int flags);
        bool isTimelinePlaying(ttstr label);
        bool getTimelinePlaying(ttstr label);
        void stopTimeline(ttstr label);

        // The 5th argument is a variant so TJS may pass 2-4 args: NCB turns
        // missing arguments into a void variant, and converting that to bool
        // threw, aborting the script (01_01.ks line 581 stall).
        void setTimelineBlendRatio(ttstr label, double ratio, double time = 0.0,
                                   double ease = 0.0,
                                   tTJSVariant stopWhenBlended = tTJSVariant());
        double getTimelineBlendRatio(ttstr label);
        void fadeInTimeline(ttstr label, double duration = 0.0,
                            double easing = 0.0);
        void fadeOutTimeline(ttstr label, double duration = 0.0,
                             double easing = 0.0);
        tTJSVariant getPlayingTimelineInfoList();

        void setTimeline(ttstr label, bool loop);

        bool play(ttstr label, tjs_int flags = 0);
        void draw(tTJSVariant target);
        static tjs_error setDrawAffineTranslateMatrixCompat(
            tTJSVariant *result, tjs_int numparams, tTJSVariant **param,
            iTJSDispatch2 *objthis);

        void skip();
        void skipToSync();
        void addPlayCallback();
        void pass();
        void progress(double dt);
        static tjs_error progressCompat(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);

        void setOuterForce(double x, double y);
        void setOuterForce(ttstr label, double x, double y,
                           double transition = 0.0, double ease = 0.0);
        static tjs_error setOuterForceCompat(tTJSVariant *result,
                                             tjs_int numparams,
                                             tTJSVariant **param,
                                             iTJSDispatch2 *objthis);
        tTJSVariant getOuterForce(ttstr label);
        // The reference registers setCameraOffset on both facades; forward to
        // the inner player that owns the camera state.
        void setCameraOffset(tTJSVariant offset);
        // Script entry point: getOuterForce() defaults to "bust", mirroring the
        // label dispatch the inner Player uses.
        static tjs_error getOuterForceCompat(tTJSVariant *result,
                                             tjs_int numparams,
                                             tTJSVariant **param,
                                             iTJSDispatch2 *objthis);
        // The reference also registers hitTest and assign on this class
        // (emoteplayer.cpp:93-110); assign is a logging stub there.
        static tjs_error hitTestCompat(tTJSVariant *result, tjs_int numparams,
                                       tTJSVariant **param,
                                       iTJSDispatch2 *objthis);
        static tjs_error assignCompat(tTJSVariant *, tjs_int, tTJSVariant **,
                                      iTJSDispatch2 *);
        // clear(layer, neutralColor) — same layer fill as the Player facade.
        static tjs_error clearCompat(tTJSVariant *result, tjs_int numparams,
                                     tTJSVariant **param,
                                     iTJSDispatch2 *objthis);
        bool contains(double x, double y);
        bool contains(ttstr label, double x, double y);
        static tjs_error containsCompat(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);

        // Access to internal Player for delegation from NCB methods
        Player &getPlayer() { return _player; }
        const Player &getPlayer() const { return _player; }

        // --- members the retail EmotePlayer registers but this facade did not
        // --- The retail class registers these 19 names besides the ones above
        // (out/re-vol1/emote_surface.md, EmotePlayer section). Each one is a
        // straight delegation to the inner Player, which already implements the
        // underlying state, so no behaviour is invented here.
        tTJSVariant getBounds() const;
        double getLastTime() const;
        // `project` is the loaded project metadata; the emote path keeps it on
        // the inner Player's project variant.
        tTJSVariant getProject() const { return _player.getProject(); }
        void setProject(tTJSVariant v) { _player.setProject(v); }
        // `directEdit`/`debugPrint` are flags on the inner Player.
        bool getDirectEdit() const { return _player.getDirectEdit(); }
        void setDirectEdit(bool v) { _player.setDirectEdit(v); }
        bool getDebugPrint() const { return _debugPrint; }
        void setDebugPrint(bool v) { _debugPrint = v; }
        void frameProgress(double dt) { _player.frameProgress(dt); }
        tTJSVariant getCameraOffset() { return _player.getCameraOffset(); }
        tTJSVariant getVariableRange(ttstr label) {
            return _player.getVariableRange(label);
        }
        void modifyRoot(tTJSVariant data) { _player.modifyRoot(data); }
        // converge*Control(threshold) — the retail registers seven static
        // helpers (flags 0x10000). Measured arity/return against the retail
        // runtime: convergeLoopControl(1) and convergeClampControl(1) return
        // void, while convergePendControl(1)/("x") raise "system error", so the
        // seven names do NOT share one signature. They are spring/damper
        // convergence setters for the pendulum/hair/parts/bust/eye/loop/clamp
        // controllers that motion::detail::EmotePhysics already integrates.
        void convergePendControl(tTJSVariant value);
        void convergeHairControl(tTJSVariant value);
        void convergePartsControl(tTJSVariant value);
        void convergeBustControl(tTJSVariant value);
        void convergeEyeControl(tTJSVariant value);
        void convergeLoopControl(tTJSVariant value);
        void convergeClampControl(tTJSVariant value);

        // RawCallback wrappers: the retail registers the seven converge*
        // helpers as class-level members (flags 0x10000), so they are
        // dispatched without an objthis and cannot go through ncbind's method
        // binding.
        static tjs_error convergePendControlCompat(tTJSVariant *result,
                                                   tjs_int numparams,
                                                   tTJSVariant **param,
                                                   iTJSDispatch2 *objthis);
        static tjs_error convergeHairControlCompat(tTJSVariant *result,
                                                   tjs_int numparams,
                                                   tTJSVariant **param,
                                                   iTJSDispatch2 *objthis);
        static tjs_error convergePartsControlCompat(tTJSVariant *result,
                                                    tjs_int numparams,
                                                    tTJSVariant **param,
                                                    iTJSDispatch2 *objthis);
        static tjs_error convergeBustControlCompat(tTJSVariant *result,
                                                   tjs_int numparams,
                                                   tTJSVariant **param,
                                                   iTJSDispatch2 *objthis);
        static tjs_error convergeEyeControlCompat(tTJSVariant *result,
                                                  tjs_int numparams,
                                                  tTJSVariant **param,
                                                  iTJSDispatch2 *objthis);
        static tjs_error convergeLoopControlCompat(tTJSVariant *result,
                                                   tjs_int numparams,
                                                   tTJSVariant **param,
                                                   iTJSDispatch2 *objthis);
        static tjs_error convergeClampControlCompat(tTJSVariant *result,
                                                    tjs_int numparams,
                                                    tTJSVariant **param,
                                                    iTJSDispatch2 *objthis);

    private:
        // Records one converge* parameter and logs that the retail
        // parameterisation is not reversed yet.
        void convergeControlRecord(const char *target, tTJSVariant value);
        std::unordered_map<std::string, double> _convergeValues;

    public:
    private:
        // Aligned to libkrkr2.so: EmoteObject(40b) owns ResourceManager +
        // Player(1496b). All animation logic delegates to this Player instance.
        Player _player;

        // EmotePlayer-specific state (not on Player)
        tTJSVariant _module;
        ttstr _storageKey; // motionKey: PSB 缓存路径
        ttstr _clipLabel; // motion: clip/timeline 名
        bool _useD3D = false;
        bool _smoothing = true;
        double _meshDivisionRatio = 1.0;
        bool _queuing = false;
        double _hairScale = 1.0;
        double _partsScale = 1.0;
        double _bustScale = 1.0;
        double _bodyScale = 1.0;
        static constexpr double DefaultSpeedRatio = 1000.0 / 60.0;
        double _speedRatio = DefaultSpeedRatio;
        double _progress = 0.0;
        bool _modified = false;
        bool _drawVisible = true;
        double _drawOpacity = 1.0;
        bool _opengl = false;
        bool _visible = true;
        bool _playCallback = false;
        bool _debugPrint = false;
        // 参考 sdl3 isSelfClear：motionKey/single-cache 时 draw 前 clear
        // mode.
        bool _isSelfClear = true;

        // Aligned to libkrkr2.so sub_530260: finalScale = baseScale * userScale
        float _baseScale = 1.0f; // +40 in binary D3DEmotePlayer wrapper
        float _userScale = 1.0f; // +44 in binary

        // Cached values for getScale/getRot/getColor
        // Binary getters return hardcoded 1.0/0.0/0 but we track for local use
        double _rot = 0.0;
        double _coordX = 0.0;
        double _coordY = 0.0;
        bool _mirrorBase = false;
        bool _mirrorRequested = false;
        bool _mirrorChanged = false;
        tjs_int _color = 0xFFFFFF;
    };

    // Thin wrapper for top-level NCB registration (avoids ncbind conflict)
    class D3DEmotePlayer : public EmotePlayer {
    public:
        explicit D3DEmotePlayer(ResourceManager rm) : EmotePlayer(rm) {
            // The D3D path was not part of the runtime oracle (which ran with
            // -d3dmode=no), so keep the pre-t9 coefficient here.
            getPlayer().setZFactor(1.0);
        }
    };

} // namespace motion
