//
// Created by LiDon on 2025/9/15.
// Aligned to libkrkr2.so D3DEmotePlayer architecture:
// D3DEmotePlayerNativeInstance(24b) → EmoteObject(40b) → Player(1496b)
// EmotePlayer is a thin shell that delegates all animation logic to an owned
// Player.
//
#pragma once

#include <memory>
#include <string>
#include <spdlog/spdlog.h>
#include "tjs.h"
#include "Player.h"

namespace motion {

    enum MaskMode { MaskModeStencil = 0, MaskModeAlpha = 1 };

    enum TimelinePlayFlag {
        TimelinePlayFlagParallel = 1,
        TimelinePlayFlagSequential = 2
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

        void setProgress(double v) { _progress = v; }
        [[nodiscard]] double getProgress() const { return _progress; }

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

        void setTimelineBlendRatio(ttstr label, double ratio);
        double getTimelineBlendRatio(ttstr label);
        void fadeInTimeline(ttstr label, double duration, tjs_int flags);
        void fadeOutTimeline(ttstr label, double duration, tjs_int flags);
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
        double _progress = 0.0;
        bool _modified = false;
        bool _drawVisible = true;
        double _drawOpacity = 1.0;
        bool _opengl = false;
        bool _visible = true;
        bool _playCallback = false;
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
        explicit D3DEmotePlayer(ResourceManager rm) : EmotePlayer(rm) {}
    };

} // namespace motion
