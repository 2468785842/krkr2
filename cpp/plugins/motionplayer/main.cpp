//
// Reverse-engineered from libkrkr2.so emoteplayer.dll + motionplayer.dll
//
#include "tjs.h"
#include "ncbind.hpp"
#include "psbfile/PSBFile.h"

#include "ResourceManager.h"
#include "EmotePlayer.h"
#include "Player.h"
#include "SeparateLayerAdaptor.h"
#include "D3DEmoteModule.h"
#include "SourceCache.h"
#include "D3DAdaptor.h"
#include "LayerSetter.h"
#include "BezierPatchTjs.h"

using namespace motion;

#define NCB_MODULE_NAME TJS_W("motionplayer.dll")
#include "log/TVPLog.h"

// ============================================================
// Subclass registrations (used as Motion.XXX)
// ============================================================

NCB_REGISTER_SUBCLASS_DELAY(SourceCache) {
    NCB_CONSTRUCTOR((tTJSVariant, tjs_int));
    NCB_METHOD(loadSource);
    NCB_METHOD(clearCache);
    NCB_PROPERTY_RO(bufLayer, getBufLayer);
}
// ObjSource registers a 32x32 box centred by a 16px origin in the retail build
// (measured defaults on a fresh instance: originX 16, originY 16, width 32,
// height 32; typeof clip === "void", typeof drawLayer === "Object").
NCB_REGISTER_SUBCLASS_DELAY(ObjSource) {
    NCB_CONSTRUCTOR(());
    NCB_PROPERTY_RO(originX, getOriginX);
    NCB_PROPERTY_RO(originY, getOriginY);
    NCB_PROPERTY_RO(width, getWidth);
    NCB_PROPERTY_RO(height, getHeight);
    NCB_PROPERTY_RO(clip, getClip);
    NCB_METHOD(drawLayer);
}

// Aligned to libkrkr2.so Motion.Point/Circle/Rect/Quad/LayerGetter
// (0x690FBC~0x69B350)
NCB_REGISTER_SUBCLASS_DELAY(Point) {
    NCB_CONSTRUCTOR(());
    NCB_PROPERTY_RO(type, getType);
    NCB_METHOD(contains);
    NCB_PROPERTY_RO(x, getX);
    NCB_PROPERTY_RO(y, getY);
}
NCB_REGISTER_SUBCLASS_DELAY(Circle) {
    NCB_CONSTRUCTOR(());
    NCB_PROPERTY_RO(type, getType);
    NCB_METHOD(contains);
    NCB_PROPERTY_RO(x, getX);
    NCB_PROPERTY_RO(y, getY);
    NCB_PROPERTY_RO(r, getR);
}
NCB_REGISTER_SUBCLASS_DELAY(Rect) {
    NCB_CONSTRUCTOR(());
    NCB_PROPERTY_RO(type, getType);
    NCB_METHOD(contains);
    NCB_PROPERTY_RO(l, getL);
    NCB_PROPERTY_RO(t, getT);
    NCB_PROPERTY_RO(w, getW);
    NCB_PROPERTY_RO(h, getH);
}
NCB_REGISTER_SUBCLASS_DELAY(Quad) {
    NCB_CONSTRUCTOR(());
    NCB_PROPERTY_RO(type, getType);
    NCB_METHOD(contains);
    NCB_PROPERTY_RO(p, getP);
}
NCB_REGISTER_SUBCLASS_DELAY(LayerGetter) {
    NCB_CONSTRUCTOR(());
    NCB_PROPERTY_RO(type, getType);
    NCB_PROPERTY_RO(label, getLabel);
    // `src` (the layer's current source name) and `coord` (its coordinate
    // mode) complete the retail LayerGetter, which registers 30 members
    // besides finalize/constructor.
    NCB_PROPERTY_RO(src, getSrc);
    NCB_PROPERTY_RO(coord, getCoord);
    NCB_PROPERTY_RO(visible, getVisible);
    NCB_PROPERTY_RO(branchVisible, getBranchVisible);
    NCB_PROPERTY_RO(layerVisible, getLayerVisible);
    NCB_PROPERTY_RO(x, getX);
    NCB_PROPERTY_RO(y, getY);
    NCB_PROPERTY_RO(left, getLeft);
    NCB_PROPERTY_RO(top, getTop);
    NCB_PROPERTY_RO(flipX, getFlipX);
    NCB_PROPERTY_RO(flipY, getFlipY);
    NCB_PROPERTY_RO(zoomX, getZoomX);
    NCB_PROPERTY_RO(zoomY, getZoomY);
    NCB_PROPERTY_RO(angleDeg, getAngleDeg);
    NCB_PROPERTY_RO(angleRad, getAngleRad);
    NCB_PROPERTY_RO(slantX, getSlantX);
    NCB_PROPERTY_RO(slantY, getSlantY);
    NCB_PROPERTY_RO(originX, getOriginX);
    NCB_PROPERTY_RO(originY, getOriginY);
    NCB_PROPERTY_RO(opacity, getOpacity);
    NCB_PROPERTY_RO(mtx, getMtx);
    NCB_PROPERTY_RO(vtx, getVtx);
    NCB_PROPERTY_RO(color, getColor);
    NCB_PROPERTY_RO(bezierPatch, getBezierPatch);
    NCB_PROPERTY_RO(shape, getShape);
    NCB_PROPERTY_RO(motion, getMotion);
    NCB_PROPERTY_RO(particle, getParticle);
}
// Aligned to libkrkr2.so SeparateLayerAdaptor_ncb_registerMembers (0x6ABFAC)
NCB_REGISTER_SUBCLASS_DELAY(SeparateLayerAdaptor) {
    Factory(&SeparateLayerAdaptor::factory);
    NCB_PROPERTY(absolute, getAbsolute, setAbsolute);
    NCB_PROPERTY(targetLayer, getTargetLayer, setTargetLayer);
    NCB_METHOD(clear);
    RawCallback(TJS_W("assign"), &SeparateLayerAdaptor::assignCompat, 0);
    RawCallback(TJS_W("layerTreeOwnerInterface"),
                &SeparateLayerAdaptor::getLayerTreeOwnerInterfaceCompat, (int)0,
                TJS_HIDDENMEMBER);
}
// Motion.LayerSetter — its own TJS class in the retail build
// (ncbNativeClassAutoRegister<VLayerSetter@Player>, RTTI 0xF77D8..0xF8B60),
// with 20 members besides finalize/constructor. A bare instance has no target
// layer, so the proxied members report their neutral value instead of faulting
// on the retail build's uninitialised target pointer (see LayerSetter.h).
// LayerSetter is a Motion subclass in the retail build: the RTTI carries both
// `ncbNativeClassAutoRegister<VLayerSetter@Player>` (which is what
// ncbRegistSubClass emits) and `ncbSubClassItem`, and the measured surface has
// `typeof Motion.LayerSetter === "Object"` with no top-level `LayerSetter`.
NCB_REGISTER_SUBCLASS_DELAY(LayerSetter) {
    NCB_CONSTRUCTOR(());
    NCB_PROPERTY(visible, getVisible, setVisible);
    NCB_PROPERTY(branchVisible, getBranchVisible, setBranchVisible);
    NCB_METHOD(setCoord);
    // left/top are the deprecated spellings (retail: "Motion::LayerSetter::left
    // is obsolete property. use Motion::LayerSetter::x instead."), kept as
    // aliases of x/y.
    NCB_PROPERTY(left, getLeft, setLeft);
    NCB_PROPERTY(top, getTop, setTop);
    NCB_PROPERTY(x, getX, setX);
    NCB_PROPERTY(y, getY, setY);
    NCB_METHOD(setFlip);
    NCB_PROPERTY(flipX, getFlipX, setFlipX);
    NCB_PROPERTY(flipY, getFlipY, setFlipY);
    NCB_METHOD(setZoom);
    NCB_PROPERTY(zoomX, getZoomX, setZoomX);
    NCB_PROPERTY(zoomY, getZoomY, setZoomY);
    NCB_PROPERTY(angleDeg, getAngleDeg, setAngleDeg);
    NCB_PROPERTY(angleRad, getAngleRad, setAngleRad);
    NCB_METHOD(setSlant);
    NCB_PROPERTY(slantX, getSlantX, setSlantX);
    NCB_PROPERTY(slantY, getSlantY, setSlantY);
    NCB_PROPERTY(opacity, getOpacity, setOpacity);
}

// BezierPatch is a top-level TJS class of its own (ncbNativeClassAutoRegister<
// VBezierPatch>); it is NOT reachable as Motion.BezierPatch (measured:
// typeof Motion.BezierPatch === "undefined"). All nine members are class-level
// (flags 0x10000) and there is deliberately no constructor: the retail build
// has no NCB_CONSTRUCTOR, so `new BezierPatch()` reports "system error" through
// ncbind's _AddDummyConstructor(). Leaving NCB_CONSTRUCTOR out reproduces that.
NCB_REGISTER_CLASS_DIFFER(BezierPatch, BezierPatchTjs) {
    RawCallback(TJS_W("calcBezierPatch"), &BezierPatchTjs::calcBezierPatch,
                TJS_STATICMEMBER);
    RawCallback(TJS_W("translatePatch"), &BezierPatchTjs::translatePatch,
                TJS_STATICMEMBER);
    RawCallback(TJS_W("affinePatch"), &BezierPatchTjs::affinePatch,
                TJS_STATICMEMBER);
    RawCallback(TJS_W("affineTranslatePatch"),
                &BezierPatchTjs::affineTranslatePatch, TJS_STATICMEMBER);
    RawCallback(TJS_W("calcPatchBounds"), &BezierPatchTjs::calcPatchBounds,
                TJS_STATICMEMBER);
    RawCallback(TJS_W("calcMeshBounds"), &BezierPatchTjs::calcMeshBounds,
                TJS_STATICMEMBER);
    RawCallback(TJS_W("reverseCalcBezierPatch"),
                &BezierPatchTjs::reverseCalcBezierPatch, TJS_STATICMEMBER);
    RawCallback(TJS_W("calcBezierPatchList"),
                &BezierPatchTjs::calcBezierPatchList, TJS_STATICMEMBER);
}

NCB_REGISTER_SUBCLASS_DELAY(D3DAdaptor) {
    Factory(&D3DAdaptor::factory);
    NCB_METHOD(setPos);
    NCB_METHOD(setSize);
    NCB_METHOD(setClearColor);
    NCB_METHOD(setResizable);
    NCB_METHOD(removeAllTextures);
    NCB_METHOD(removeAllBg);
    NCB_METHOD(removeAllCaption);
    NCB_METHOD(registerBg);
    NCB_METHOD(registerCaption);
    NCB_METHOD(unloadUnusedTextures);
    RawCallback(TJS_W("captureCanvas"), &D3DAdaptor::captureCanvasStatic, 0);
    NCB_PROPERTY(visible, getVisible, setVisible);
    NCB_PROPERTY(alphaOpAdd, getAlphaOpAdd, setAlphaOpAdd);
    NCB_PROPERTY(canvasCaptureEnabled, getCanvasCaptureEnabled,
                 setCanvasCaptureEnabled);
    NCB_PROPERTY(clearEnabled, getClearEnabled, setClearEnabled);
}

NCB_REGISTER_CLASS(Player) {
    NCB_CONSTRUCTOR((ResourceManager));

    // Properties
    // Root node position — aligned to libkrkr2.so NCB registration (0x6D69C8)
    NCB_PROPERTY(x, getX, setX);
    NCB_PROPERTY(y, getY, setY);
    NCB_PROPERTY(left, getLeft, setLeft);
    NCB_PROPERTY(top, getTop, setTop);

    NCB_PROPERTY(completionType, getCompletionType, setCompletionType);
    NCB_PROPERTY(metadata, getMetadata, setMetadata);
    NCB_PROPERTY(chara, getChara, setChara);
    // Aligned to libkrkr2.so 0x681CAC: raw callback to access objthis
    // for onFindMotion TJS callback during motion loading
    NCB_PROPERTY_RAW_CALLBACK(motion, Player::getMotionCompat,
                              Player::setMotionCompat, 0);
    NCB_PROPERTY(motionKey, getMotionKey, setMotionKey);
    NCB_PROPERTY(outline, getOutline, setOutline);
    NCB_PROPERTY(priorDraw, getPriorDraw, setPriorDraw);
    NCB_PROPERTY(frameLastTime, getFrameLastTime, setFrameLastTime);
    NCB_PROPERTY(frameLoopTime, getFrameLoopTime, setFrameLoopTime);
    NCB_PROPERTY(loopTime, getLoopTime, setLoopTime);
    NCB_PROPERTY(processedMeshVerticesNum, getProcessedMeshVerticesNum,
                 setProcessedMeshVerticesNum);
    NCB_PROPERTY_RO(playing, getPlaying);
    // Re-partition (t6): `queuing`/`directEdit`/`variableKeys` are the retail
    // EmotePlayer's members; Player only carries `varibleKeys` (below).
    NCB_PROPERTY(selectorEnabled, getSelectorEnabled, setSelectorEnabled);
    // The retail motionplayer exposes this misspelled alias and Sabbat of the
    // Witch reads it for the non-emote branch
    // (system/MotionAffineSourceLayer.tjs:778, marked "XXX typo on the plugin
    // side" there). Keep it spelled as shipped.
    NCB_PROPERTY_RO(varibleKeys, getVariableKeys);
    NCB_PROPERTY_RO(allplaying, getAllplaying);
    NCB_PROPERTY(syncWaiting, getSyncWaiting, setSyncWaiting);
    NCB_PROPERTY(syncActive, getSyncActive, setSyncActive);
    NCB_PROPERTY(hasCamera, getHasCamera, setHasCamera);
    NCB_PROPERTY(cameraActive, getCameraActive, setCameraActive);
    NCB_PROPERTY(stereovisionActive, getStereovisionActive,
                 setStereovisionActive);
    NCB_PROPERTY(tickCount, getTickCount, setTickCount);
    NCB_PROPERTY(speed, getSpeed, setSpeed);
    NCB_PROPERTY(frameTickCount, getFrameTickCount, setFrameTickCount);
    NCB_PROPERTY(maskMode, getMaskMode, setMaskMode);
    NCB_PROPERTY(colorWeight, getColorWeight, setColorWeight);
    NCB_PROPERTY(independentLayerInherit, getIndependentLayerInherit,
                 setIndependentLayerInherit);
    NCB_PROPERTY(zFactor, getZFactor, setZFactor);
    NCB_PROPERTY(cameraTarget, getCameraTarget, setCameraTarget);
    NCB_PROPERTY(cameraPosition, getCameraPosition, setCameraPosition);
    NCB_PROPERTY(cameraFOV, getCameraFOV, setCameraFOV);
    NCB_PROPERTY(cameraAlive, getCameraAlive, setCameraAlive);
    NCB_PROPERTY(canvasCaptureEnabled, getCanvasCaptureEnabled,
                 setCanvasCaptureEnabled);
    NCB_PROPERTY(clearEnabled, getClearEnabled, setClearEnabled);
    NCB_PROPERTY(hitThreshold, getHitThreshold, setHitThreshold);
    NCB_PROPERTY(preview, getPreview, setPreview);
    NCB_PROPERTY(outsideFactor, getOutsideFactor, setOutsideFactor);
    NCB_PROPERTY(resourceManager, getResourceManager, setResourceManager);
    NCB_PROPERTY(stealthChara, getStealthChara, setStealthChara);
    NCB_PROPERTY(stealthMotion, getStealthMotion, setStealthMotion);
    NCB_PROPERTY(tags, getTags, setTags);
    NCB_PROPERTY(project, getProject, setProject);
    NCB_PROPERTY(useD3D, getUseD3D, setUseD3D);
    NCB_PROPERTY(meshline, getMeshline, setMeshline);
    NCB_PROPERTY_RO(busy, getBusy);

    // Core methods
    // NOTE (re-partition, t6): the retail Player class has 94 members and does
    // NOT carry the emote-only or resource-manager-only entries that used to be
    // registered here. Each one lives on the class the retail build puts it on:
    //   EmotePlayer     : random? no — see below; initPhysics, serialize,
    //                     unserialize, setRotate, setMirror, setHairScale,
    //                     setPartsScale, setBustScale, debugPrint, directEdit,
    //                     pass, skip, startWind, stopWind, playTimeline,
    //                     stopTimeline, setTimelineBlendRatio,
    //                     getTimelineBlendRatio, getTimelinePlaying,
    //                     getMainTimelineLabelList, getDiffTimelineLabelList,
    //                     getLoopTimeline, getPlayingTimelineInfoList,
    //                     getVariableFrameList, variableKeys, setColor,
    //                     setScale, queuing
    //   ResourceManager : random, findMotion, findSource, loadSource,
    //                     clearCache, unload, unloadAll, requireLayerId,
    //                     releaseLayerId
    //   Motion          : doAlphaMaskOperation
    //   SeparateLayerAdaptor : assign
    // The C++ members above stay; only the TJS registration moved. Call-site
    // evidence that this is safe for the bundled games: every use of the moved
    // names sits under a `_storageType == "emote"` guard or on a
    // Motion.EmotePlayer / ResourceManager receiver
    // (system/MotionAffineSourceLayer.tjs:83,120,302-323,432-465,493-620,766,
    // 836-860,896-905; system/MotionStandAffineSourceLayer.tjs:375-383;
    // system/AnimKAGLayer.tjs:1126 non-emote path uses only members the retail
    // Player does keep).
    NCB_METHOD_RAW_CALLBACK(setDrawAffineTranslateMatrix,
                            &Player::setDrawAffineTranslateMatrixCompat, 0);
    NCB_METHOD(getCameraOffset);
    NCB_METHOD(setCameraOffset);
    NCB_METHOD(modifyRoot);

    // Resource management: only isExistMotion is on the retail Player; the rest
    // moved to ResourceManager.
    NCB_METHOD(isExistMotion);

    // Drawing/rendering
    NCB_METHOD(setClearColor);
    NCB_METHOD(setResizable);
    NCB_METHOD(removeAllTextures);
    NCB_METHOD(removeAllBg);
    NCB_METHOD(removeAllCaption);
    NCB_METHOD(registerBg);
    NCB_METHOD(registerCaption);
    NCB_METHOD(unloadUnusedTextures);
    NCB_METHOD(alphaOpAdd);
    NCB_METHOD_RAW_CALLBACK(captureCanvas, &Player::captureCanvasCompat, 0);
    NCB_METHOD(setSize);
    NCB_METHOD(copyRect);
    NCB_METHOD(adjustGamma);
    NCB_METHOD_DETAIL(draw, Class, void, Class::draw, (tTJSVariant));
    NCB_METHOD(frameProgress);

    // Viewport/display
    NCB_METHOD(setFlip);
    NCB_METHOD(setOpacity);
    NCB_METHOD(setVisible);
    NCB_METHOD(setSlant);
    NCB_METHOD(setZoom);
    NCB_METHOD(getLayerNames);
    NCB_METHOD(releaseSyncWait);
    NCB_METHOD(calcViewParam);
    NCB_METHOD(getLayerMotion);
    NCB_METHOD(getLayerGetter);
    NCB_METHOD(getLayerGetterList);
    NCB_METHOD(skipToSync);
    NCB_METHOD(setStereovisionCameraPosition);

    // Script transforms and hit test. The reference registers the same four
    // members on Player and EmotePlayer (emoteplayer.cpp:151-164).
    // setCoord stays on Player (retail #51). setScale/setColor are emote-only
    // there and now registered on EmotePlayer; `contains`/`hitTest` are the
    // retail Player's shape queries (contains #83, hitTest via the same).
    NCB_METHOD_RAW_CALLBACK(setCoord, &Player::setCoordCompat, 0);
    NCB_METHOD_RAW_CALLBACK(hitTest, &Player::hitTestCompat, 0);
    NCB_METHOD_RAW_CALLBACK(contains, &Player::containsCompat, 0);
    NCB_METHOD_RAW_CALLBACK(clear, &Player::clearCompat, 0);

    // Timeline/variable queries. The retail Player keeps
    // setVariable/getVariable, getVariableRange and varibleKeys; the timeline
    // plumbing
    // (playTimeline/stopTimeline/fade*/getTimeline*/getMainTimelineLabelList/
    // getDiffTimelineLabelList/getLoopTimeline/getPlayingTimelineInfoList/
    // getVariableFrameList/variableKeys) is EmotePlayer-only there.
    NCB_METHOD_RAW_CALLBACK(setVariable, &Player::setVariableCompatMethod, 0);
    NCB_METHOD(getVariable);
    NCB_METHOD(getVariableRange);
    // `varibleKeys` (the retail's own misspelling) is registered once, above in
    // the properties block. It used to be registered a second time here, which
    // ncbind tolerated but was an unintended duplicate (review R-03). The name
    // is intentionally left misspelled to match the original surface.

    // Selector
    NCB_METHOD(isSelectorTarget);
    NCB_METHOD(deactivateSelectorTarget);

    // Misc
    NCB_METHOD(getCommandList);
    NCB_METHOD(getD3DAvailable);
    NCB_METHOD(onFindMotion);
    NCB_METHOD_RAW_CALLBACK(play, &Player::playCompat, 0);
    NCB_METHOD_RAW_CALLBACK(progress, &Player::progressCompatMethod, 0);
    NCB_METHOD_RAW_CALLBACK(isPlaying, &Player::isPlayingCompat, 0);
    NCB_METHOD_RAW_CALLBACK(stop, &Player::stopCompat, 0);
    NCB_METHOD(motionList);
    NCB_METHOD(emoteEdit);

    // --- members the retail Player registers and this class did not ----------
    // The ten view-transform members below are the PLAYER-LEVEL aggregate: the
    // retail setFlip/setZoom/setSlant/setOpacity/setVisible write one shared
    // view transform and these read it back (the same values calcViewParam
    // publishes as flip/opacity/visible/slant/zoom). They are not the per-layer
    // LayerGetter values; reusing that class here would report a single layer's
    // transform as the player's.
    NCB_PROPERTY(flipX, getFlipX, setFlipX);
    NCB_PROPERTY(flipY, getFlipY, setFlipY);
    NCB_PROPERTY(zoomX, getZoomX, setZoomX);
    NCB_PROPERTY(zoomY, getZoomY, setZoomY);
    NCB_PROPERTY(slantX, getSlantX, setSlantX);
    NCB_PROPERTY(slantY, getSlantY, setSlantY);
    NCB_PROPERTY(angleDeg, getAngleDeg, setAngleDeg);
    // angleRad must bind setAngleRad: setAngleDeg expects degrees and converts,
    // so binding it here made `p.angleRad = x` store x as degrees (review
    // R-01).
    NCB_PROPERTY(angleRad, getAngleRad, setAngleRad);
    NCB_PROPERTY(opacity, getOpacity, setOpacityValue);
    NCB_PROPERTY(visible, getVisible, setVisibleValue);

    NCB_PROPERTY_RO(bounds, getBounds);
    NCB_PROPERTY(lastTime, getLastTime, setLastTime);
    NCB_PROPERTY(transformOrder, getTransformOrder, setTransformOrder);
    NCB_PROPERTY(coordinate, getCoordinate, setCoordinate);
    NCB_PROPERTY(meshDivisionRatio, getMeshDivisionRatio, setMeshDivisionRatio);
    // Both carry TJS_STATICMEMBER in the retail build (measured flags 0x10000),
    // and their measured values are Motion.Player.defaultSyncActive === 1 and
    // Motion.Player.defaultTransformOrder === [0, 3, 2, 1]. They are
    // class-level read-only properties there.
    RawCallback(TJS_W("defaultTransformOrder"),
                &Player::getDefaultTransformOrderStatic, (int)0,
                TJS_STATICMEMBER);
    RawCallback(TJS_W("defaultSyncActive"), &Player::getDefaultSyncActiveStatic,
                (int)0, TJS_STATICMEMBER);
    NCB_METHOD(getLayerSetter);

    // Script-assignable callbacks. The engine already dispatches them by name
    // (PlayerFrameProgress.cpp:1030-1034 onAction/onSync,
    // PlayerUpdateLayersInternal.h:489 onGroundCorrection); the retail
    // registers them as methods so scripts can assign over them.
    NCB_METHOD_RAW_CALLBACK(onAction, &Player::onActionCompat, 0);
    NCB_METHOD_RAW_CALLBACK(onSync, &Player::onSyncCompat, 0);
    NCB_METHOD_RAW_CALLBACK(onGroundCorrection,
                            &Player::onGroundCorrectionCompat, 0);

    // The retail's two non-D3D draw back-ends. This build has one
    // software/GL renderer, so both forward to draw() rather than being
    // absent: scripts that pick a back-end by name keep working.
    NCB_METHOD_RAW_CALLBACK(drawNitro2D, &Player::drawNitro2DCompat, 0);
    NCB_METHOD_RAW_CALLBACK(drawToIrrlicht, &Player::drawToIrrlichtCompat, 0);
}

NCB_REGISTER_SUBCLASS_DELAY(EmotePlayer) {
    NCB_CONSTRUCTOR((ResourceManager));

    // Timeline play flags are class constants on the player classes in the
    // original plugin, not only on the D3D module.
    Variant(TJS_W("TimelinePlayFlagParallel"),
            (tjs_int)TimelinePlayFlagParallel);
    Variant(TJS_W("TimelinePlayFlagDifference"),
            (tjs_int)TimelinePlayFlagDifference);

    // Properties
    NCB_PROPERTY_RO(module, getModule);
    NCB_PROPERTY(completionType, getCompletionType, setCompletionType);
    NCB_PROPERTY(chara, getChara, setChara);
    NCB_PROPERTY(motion, getMotion, setMotion);
    NCB_PROPERTY(motionKey, getMotionKey, setMotionKey);
    NCB_PROPERTY(maskMode, getMaskMode, setMaskMode);
    NCB_PROPERTY(outline, getOutline, setOutline);
    NCB_PROPERTY(priorDraw, getPriorDraw, setPriorDraw);
    NCB_PROPERTY(frameLastTime, getFrameLastTime, setFrameLastTime);
    NCB_PROPERTY(frameLoopTime, getFrameLoopTime, setFrameLoopTime);
    NCB_PROPERTY(speed, getSpeed, setSpeed);
    NCB_PROPERTY(loopTime, getLoopTime, setLoopTime);
    NCB_PROPERTY(processedMeshVerticesNum, getProcessedMeshVerticesNum,
                 setProcessedMeshVerticesNum);
    // `visible` is the retail Player's property (#68); EmotePlayer does not
    // carry it (re-partition, t6). show()/hide() remain the emote-path
    // switches.
    NCB_PROPERTY(smoothing, getSmoothing, setSmoothing);
    NCB_PROPERTY(meshDivisionRatio, getMeshDivisionRatio, setMeshDivisionRatio);
    NCB_PROPERTY(queing, getQueuing, setQueuing); // original typo preserved
    NCB_PROPERTY(queuing, getQueuing, setQueuing); // alias used by scripts
    NCB_PROPERTY(hairScale, getHairScale, setHairScale);
    NCB_PROPERTY(partsScale, getPartsScale, setPartsScale);
    NCB_PROPERTY(bustScale, getBustScale, setBustScale);
    NCB_PROPERTY(bodyScale, getBodyScale, setBodyScale);
    NCB_PROPERTY(useD3D, getUseD3D, setUseD3D);
    NCB_PROPERTY(progress, getProgress, setProgress);
    NCB_PROPERTY(modified, getModified, setModified);
    NCB_PROPERTY(drawvisible, getDrawVisible, setDrawVisible);
    NCB_PROPERTY(drawOpacity, getDrawOpacity, setDrawOpacity);
    NCB_PROPERTY(opengl, getOpengl, setOpengl);
    NCB_PROPERTY_RO(animating, getAnimating);
    NCB_PROPERTY_RO(playCallback, getPlayCallback);
    // krkrsdl3 EmotePlayer 的公开状态：playing 是主 clip 播放状态，
    // allplaying 是聚合状态，tickCount 是 clockPassed（帧）。
    NCB_PROPERTY_RO(playing, getPlaying);
    NCB_PROPERTY_RO(allplaying, getAllplaying);
    NCB_PROPERTY(tickCount, getTickCount, setTickCount);

    // Methods
    NCB_METHOD(create);
    // Re-partition (t6): `load` belongs to ResourceManager in the retail
    // surface; system/D3DaffineSourceEmote.tjs:477 calls it on a
    // D3DEmotePlayer, which is a different class.
    NCB_METHOD(clone);
    NCB_METHOD(serialize);
    NCB_METHOD(unserialize);
    NCB_METHOD(show);
    NCB_METHOD(hide);
    NCB_METHOD(assignState);
    NCB_METHOD(initPhysics);
    NCB_METHOD_RAW_CALLBACK(setRot, &EmotePlayer::setRotCompat, 0);
    NCB_METHOD_RAW_CALLBACK(setRotate, &EmotePlayer::setRotCompat, 0);
    NCB_METHOD(getRot);
    NCB_METHOD_RAW_CALLBACK(setCoord, &EmotePlayer::setCoordCompat, 0);
    NCB_METHOD_RAW_CALLBACK(setScale, &EmotePlayer::setScaleCompat, 0);
    NCB_METHOD(getScale);
    NCB_METHOD(setMirror);
    NCB_METHOD_RAW_CALLBACK(setColor, &EmotePlayer::setColorCompat, 0);
    NCB_METHOD(getColor);
    NCB_METHOD(countVariables);
    NCB_PROPERTY_RO(variableKeys, getVariableKeys);
    // The misspelled varibleKeys belongs to the retail Player; the emote path
    // uses the correctly-spelled name, which is what
    // system/MotionAffineSourceLayer.tjs:766/795 reads.
    NCB_METHOD(getVariableLabelAt);
    NCB_METHOD(countVariableFrameAt);
    NCB_METHOD(getVariableFrameLabelAt);
    NCB_METHOD(getVariableFrameValueAt);
    NCB_METHOD_RAW_CALLBACK(setVariable, &EmotePlayer::setVariableCompat, 0);
    NCB_METHOD(getVariable);
    NCB_METHOD(getVariableFrameList);
    NCB_METHOD_RAW_CALLBACK(startWind, &EmotePlayer::startWindCompat, 0);
    NCB_METHOD_RAW_CALLBACK(stopWind, &EmotePlayer::stopWindCompat, 0);
    NCB_METHOD(countMainTimelines);
    NCB_METHOD(getMainTimelineLabelAt);
    NCB_METHOD(getMainTimelineLabelList);
    NCB_METHOD(countDiffTimelines);
    NCB_METHOD(getDiffTimelineLabelAt);
    NCB_METHOD(getDiffTimelineLabelList);
    NCB_METHOD(countPlayingTimelines);
    NCB_METHOD(getPlayingTimelineLabelAt);
    NCB_METHOD(getPlayingTimelineFlagsAt);
    NCB_METHOD(isLoopTimeline);
    NCB_METHOD(getLoopTimeline);
    NCB_METHOD(getTimelineTotalFrameCount);
    NCB_METHOD(play);
    NCB_METHOD_RAW_CALLBACK(playTimeline, &EmotePlayer::playTimelineCompat, 0);
    NCB_METHOD(isTimelinePlaying);
    NCB_METHOD_RAW_CALLBACK(getTimelinePlaying,
                            &EmotePlayer::getTimelinePlayingCompat, 0);
    NCB_METHOD_RAW_CALLBACK(stopTimeline, &EmotePlayer::stopTimelineCompat, 0);
    NCB_METHOD(setTimeline);
    NCB_METHOD_RAW_CALLBACK(setTimelineBlendRatio,
                            &EmotePlayer::setTimelineBlendRatioCompat, 0);
    NCB_METHOD(getTimelineBlendRatio);
    NCB_METHOD_RAW_CALLBACK(fadeInTimeline, &EmotePlayer::fadeInTimelineCompat,
                            0);
    NCB_METHOD_RAW_CALLBACK(fadeOutTimeline,
                            &EmotePlayer::fadeOutTimelineCompat, 0);
    NCB_METHOD(getPlayingTimelineInfoList);
    NCB_METHOD(skip);
    NCB_METHOD(addPlayCallback);
    NCB_METHOD(pass);
    NCB_METHOD(progress);
    NCB_METHOD_DETAIL(draw, Class, void, Class::draw, (tTJSVariant));
    NCB_METHOD_RAW_CALLBACK(setDrawAffineTranslateMatrix,
                            &EmotePlayer::setDrawAffineTranslateMatrixCompat,
                            0);
    NCB_METHOD_RAW_CALLBACK(setOuterForce, &EmotePlayer::setOuterForceCompat,
                            0);
    NCB_METHOD_RAW_CALLBACK(getOuterForce, &EmotePlayer::getOuterForceCompat,
                            0);
    NCB_METHOD(setCameraOffset);
    // Re-partition (t6): the retail EmotePlayer does NOT register assign,
    // clear, contains, load, skipToSync, varibleKeys or visible — those belong
    // to SeparateLayerAdaptor / Player / ResourceManager /
    // LayerGetter+LayerSetter respectively, where they are now registered.
    // Keeping them here would have meant a class with members its retail
    // counterpart never had. `load`/`clear` uses in the bundled scripts are
    // both guarded: system/MotionAffineSourceLayer.tjs:893 wraps
    // `_player.clear` in `typeof _player.clear != "undefined"` and :894 only
    // runs for the emote path via D3DaffineSourceEmote;
    // system/D3DaffineSourceEmote.tjs:477 calls
    // `_player.load` on a D3DAdaptor-backed player.

    // --- members the retail EmotePlayer registers and this facade did not ----
    // These 19 names complete the retail class (70 members + 2 constants). Each
    // one delegates to the inner Player, which already owns the state, so no
    // behaviour is duplicated.
    NCB_PROPERTY_RO(bounds, getBounds);
    NCB_PROPERTY_RO(lastTime, getLastTime);
    NCB_PROPERTY(project, getProject, setProject);
    NCB_PROPERTY(directEdit, getDirectEdit, setDirectEdit);
    NCB_PROPERTY(debugPrint, getDebugPrint, setDebugPrint);
    NCB_METHOD(frameProgress);
    NCB_METHOD(getCameraOffset);
    NCB_METHOD(getVariableRange);
    NCB_METHOD(modifyRoot);
    NCB_METHOD(setHairScale);
    NCB_METHOD(setPartsScale);
    NCB_METHOD(setBustScale);
    // The seven converge* helpers carry TJS_STATICMEMBER in the retail build
    // (measured flags 0x10000). Their parameterisation is not reversed; see
    // EmotePlayer::convergeControlRecord for the measured arity/return.
    RawCallback(TJS_W("convergePendControl"),
                &EmotePlayer::convergePendControlCompat, TJS_STATICMEMBER);
    RawCallback(TJS_W("convergeHairControl"),
                &EmotePlayer::convergeHairControlCompat, TJS_STATICMEMBER);
    RawCallback(TJS_W("convergePartsControl"),
                &EmotePlayer::convergePartsControlCompat, TJS_STATICMEMBER);
    RawCallback(TJS_W("convergeBustControl"),
                &EmotePlayer::convergeBustControlCompat, TJS_STATICMEMBER);
    RawCallback(TJS_W("convergeEyeControl"),
                &EmotePlayer::convergeEyeControlCompat, TJS_STATICMEMBER);
    RawCallback(TJS_W("convergeLoopControl"),
                &EmotePlayer::convergeLoopControlCompat, TJS_STATICMEMBER);
    RawCallback(TJS_W("convergeClampControl"),
                &EmotePlayer::convergeClampControlCompat, TJS_STATICMEMBER);
}

// ============================================================
// ResourceManager (existing, unchanged)
// ============================================================

NCB_REGISTER_SUBCLASS(ResourceManager) {
    NCB_CONSTRUCTOR((iTJSDispatch2 *, tjs_int));
    NCB_METHOD(load);
    NCB_METHOD(loadSource);
    NCB_METHOD(unload);
    NCB_METHOD(unloadAll);
    NCB_METHOD(clearCache);
    NCB_METHOD(findSource);
    NCB_METHOD(requireLayerId);
    NCB_METHOD(releaseLayerId);
    // Retail members this class was missing (measured: ResourceManager has 14
    // members; bufLayer is a property, the other three are methods).
    NCB_PROPERTY_RO(bufLayer, getBufLayer);
    NCB_METHOD(isExistMotion);
    NCB_METHOD(findMotion);
    NCB_METHOD(random);
    NCB_METHOD_RAW_CALLBACK(setEmotePSBDecryptSeed,
                            &ResourceManager::setEmotePSBDecryptSeed,
                            TJS_STATICMEMBER);
    NCB_METHOD_RAW_CALLBACK(setEmotePSBDecryptFunc,
                            &ResourceManager::setEmotePSBDecryptFunc,
                            TJS_STATICMEMBER);
}

// ============================================================
// Motion top-level class with constants and subclasses
// ============================================================

class Motion {
public:
    // Scripts probe D3D availability before choosing a drawing path
    // (`if(Motion.getD3DAvailable()) ...`). This build always reports the
    // software/GL path, so availability is constant true and the enable flag is
    // only a script-visible switch.
    static tjs_error getD3DAvailableStatic(tTJSVariant *result, tjs_int,
                                           tTJSVariant **, iTJSDispatch2 *) {
        if(result) {
            *result = true;
        }
        return TJS_S_OK;
    }

    static tjs_error getEnableD3DStatic(tTJSVariant *result, tjs_int,
                                        tTJSVariant **, iTJSDispatch2 *) {
        if(result) {
            *result = _enableD3D;
        }
        return TJS_S_OK;
    }

    static tjs_error setEnableD3DStatic(tTJSVariant *, tjs_int numparams,
                                        tTJSVariant **param, iTJSDispatch2 *) {
        if(numparams < 1) {
            return TJS_E_BADPARAMCOUNT;
        }
        _enableD3D = static_cast<tjs_int>(*param[0]) != 0;
        return TJS_S_OK;
    }

private:
    inline static bool _enableD3D = false;
};

NCB_REGISTER_CLASS(Motion) {
    RawCallback(TJS_W("getD3DAvailable"), &Motion::getD3DAvailableStatic,
                TJS_STATICMEMBER);
    RawCallback(TJS_W("enableD3D"), &Motion::getEnableD3DStatic,
                &Motion::setEnableD3DStatic, TJS_STATICMEMBER);

    // Subclasses (Player registered as top-level class, aliased in
    // PostRegistCallback)
    NCB_SUBCLASS(ResourceManager, ResourceManager);
    NCB_SUBCLASS(EmotePlayer, EmotePlayer);
    NCB_SUBCLASS(SeparateLayerAdaptor, SeparateLayerAdaptor);
    NCB_SUBCLASS(D3DAdaptor, D3DAdaptor);
    NCB_SUBCLASS(SourceCache, SourceCache);
    NCB_SUBCLASS(ObjSource, ObjSource);
    // Aligned to libkrkr2.so Motion_namespace_ncb_register (0x6D9B08)
    NCB_SUBCLASS(Point, Point);
    NCB_SUBCLASS(Circle, Circle);
    NCB_SUBCLASS(Rect, Rect);
    NCB_SUBCLASS(Quad, Quad);
    NCB_SUBCLASS(LayerGetter, LayerGetter);
    // Motion.LayerSetter is a real subclass link in the retail build: the class
    // itself is registered at top level and Motion.LayerSetter resolves to it
    // (measured typeof Motion.LayerSetter === "Object").
    NCB_SUBCLASS(LayerSetter, LayerSetter);

    // Motion.doAlphaMaskOperation carries TJS_STATICMEMBER (measured flags
    // 0x10000) and the retail runtime rejects a direct call with "system
    // error", i.e. it is only valid on a concrete render path. Keep the name
    // registered with the same class-level flag.
    RawCallback(TJS_W("doAlphaMaskOperation"),
                &Player::doAlphaMaskOperationStatic, TJS_STATICMEMBER);

    // Layer types
    Variant(TJS_W("LayerTypeObj"), (tjs_int)LayerTypeObj);
    Variant(TJS_W("LayerTypeShape"), (tjs_int)LayerTypeShape);
    Variant(TJS_W("LayerTypeLayout"), (tjs_int)LayerTypeLayout);
    Variant(TJS_W("LayerTypeMotion"), (tjs_int)LayerTypeMotion);
    Variant(TJS_W("LayerTypeParticle"), (tjs_int)LayerTypeParticle);
    Variant(TJS_W("LayerTypeCamera"), (tjs_int)LayerTypeCamera);

    // Shape types
    Variant(TJS_W("ShapeTypePoint"), (tjs_int)ShapeTypePoint);
    Variant(TJS_W("ShapeTypeCircle"), (tjs_int)ShapeTypeCircle);
    Variant(TJS_W("ShapeTypeRect"), (tjs_int)ShapeTypeRect);
    Variant(TJS_W("ShapeTypeQuad"), (tjs_int)ShapeTypeQuad);

    // Play flags
    Variant(TJS_W("PlayFlagForce"), (tjs_int)PlayFlagForce);
    Variant(TJS_W("PlayFlagChain"), (tjs_int)PlayFlagChain);
    Variant(TJS_W("PlayFlagAsCan"), (tjs_int)PlayFlagAsCan);
    Variant(TJS_W("PlayFlagJoin"), (tjs_int)PlayFlagJoin);
    Variant(TJS_W("PlayFlagStealth"), (tjs_int)PlayFlagStealth);

    // Transform orders
    Variant(TJS_W("TransformOrderFlip"), (tjs_int)TransformOrderFlip);
    Variant(TJS_W("TransformOrderSlant"), (tjs_int)TransformOrderSlant);
    Variant(TJS_W("TransformOrderZoom"), (tjs_int)TransformOrderZoom);
    Variant(TJS_W("TransformOrderAngle"), (tjs_int)TransformOrderAngle);

    // Coordinate types
    Variant(TJS_W("CoordinateRecutangularXY"),
            (tjs_int)CoordinateRecutangularXY);
    Variant(TJS_W("CoordinateRecutangularXZ"),
            (tjs_int)CoordinateRecutangularXZ);

    Variant("MaskModeStencil", (tjs_int)MaskModeStencil);
    Variant("MaskModeAlpha", (tjs_int)MaskModeAlpha);
}

// ============================================================
// Callbacks (must be under motionplayer.dll module)
// ============================================================

static void PostRegistCallback() {
    iTJSDispatch2 *global = TVPGetScriptDispatch();
    if(!global)
        return;

    auto ensurePlayerClassUseD3DProbe = [](iTJSDispatch2 *playerClass) {
        if(!playerClass) {
            return;
        }
        tTJSVariant marker;
        try {
            TVPExecuteExpression(TJS_W("%[]"), &marker);
        } catch(...) {
            return;
        }
        if(marker.Type() != tvtObject) {
            return;
        }

        // Player_ncb_registerMembers @ 0x6D69C8 registers useD3D as a
        // property object on the Player class; game scripts probe that with
        // typeof Motion.Player.useD3D. This restores the class-level NCB shape
        // without adding a mutable static useD3D state.
        playerClass->PropSet(TJS_MEMBERENSURE | TJS_STATICMEMBER,
                             TJS_W("useD3D"), nullptr, &marker, playerClass);
    };

    // Alias Player class into Motion namespace
    tTJSVariant motionVar;
    if(TJS_SUCCEEDED(
           global->PropGet(0, TJS_W("Motion"), nullptr, &motionVar, global))) {
        iTJSDispatch2 *motion = motionVar.AsObjectNoAddRef();
        if(motion) {
            tTJSVariant playerVar;
            if(TJS_SUCCEEDED(global->PropGet(0, TJS_W("Player"), nullptr,
                                             &playerVar, global))) {
                if(playerVar.Type() == tvtObject &&
                   playerVar.AsObjectNoAddRef() != nullptr) {
                    ensurePlayerClassUseD3DProbe(playerVar.AsObjectNoAddRef());
                    motion->PropSet(TJS_MEMBERENSURE, TJS_W("Player"), nullptr,
                                    &playerVar, motion);
                }
            }
        }
    }

    // Define ShortCutInitialPadKeyMap and related members as empty
    // dictionaries. These are referenced by encrypted keybinder.tjs but may not
    // be defined if the gamepad initialization script hasn't run yet.
    {
        tTJSVariant r;
        try {
            TVPExecuteExpression(
                TJS_W("global.ShortCutInitialPadKeyMap === void "
                      "? (global.ShortCutInitialPadKeyMap = %[]) : void"),
                &r);
            TVPExecuteExpression(
                TJS_W("global.ShortCutInitialGamePadKeyMap === void "
                      "? (global.ShortCutInitialGamePadKeyMap = %[]) : void"),
                &r);
        } catch(...) {
        }
    }

    global->Release();
}

static void PreRegistCallback() {}
static void PostUnregistCallback() {}

NCB_PRE_REGIST_CALLBACK(PreRegistCallback);
NCB_POST_REGIST_CALLBACK(PostRegistCallback);
NCB_POST_UNREGIST_CALLBACK(PostUnregistCallback);

// ============================================================
// emoteplayer.dll module — separate from motionplayer.dll
// In libkrkr2.so, emoteplayer.dll is an independent module whose
// entry callback (sub_682528) loads motionplayer.dll as a dependency,
// then registers EmotePlayer into the Motion namespace.
// ============================================================

NCB_REGISTER_CLASS(D3DEmoteModule) {
    NCB_CONSTRUCTOR(());

    Variant(TJS_W("TimelinePlayFlagParallel"),
            (tjs_int)TimelinePlayFlagParallel);
    Variant(TJS_W("TimelinePlayFlagSequential"),
            (tjs_int)TimelinePlayFlagSequential);
    // The original plugin names the value 2 flag "Difference"; keep both names
    // because scripts and manual.tjs use either spelling.
    Variant(TJS_W("TimelinePlayFlagDifference"),
            (tjs_int)TimelinePlayFlagDifference);

    // Properties
    NCB_PROPERTY(maskMode, getMaskMode, setMaskMode);
    NCB_PROPERTY(maskRegionClipping, getMaskRegionClipping,
                 setMaskRegionClipping);
    NCB_PROPERTY(mipMapEnabled, getMipMapEnabled, setMipMapEnabled);
    NCB_PROPERTY(alphaOp, getAlphaOp, setAlphaOp);
    NCB_PROPERTY(protectTranslucentTextureColor,
                 getProtectTranslucentTextureColor,
                 setProtectTranslucentTextureColor);
    NCB_PROPERTY(pixelateDivision, getPixelateDivision, setPixelateDivision);

    // Methods
    NCB_METHOD(setMaxTextureSize);
}

NCB_REGISTER_CLASS(D3DEmotePlayer) {
    NCB_CONSTRUCTOR((ResourceManager));

    // Properties (same as EmotePlayer subclass, matching IDA registration
    // order)
    NCB_PROPERTY_RO(module, getModule);
    NCB_PROPERTY(completionType, getCompletionType, setCompletionType);
    NCB_PROPERTY(chara, getChara, setChara);
    NCB_PROPERTY(motion, getMotion, setMotion);
    NCB_PROPERTY(motionKey, getMotionKey, setMotionKey);
    NCB_PROPERTY(maskMode, getMaskMode, setMaskMode);
    NCB_PROPERTY(outline, getOutline, setOutline);
    NCB_PROPERTY(priorDraw, getPriorDraw, setPriorDraw);
    NCB_PROPERTY(frameLastTime, getFrameLastTime, setFrameLastTime);
    NCB_PROPERTY(frameLoopTime, getFrameLoopTime, setFrameLoopTime);
    NCB_PROPERTY(speed, getSpeed, setSpeed);
    NCB_PROPERTY(loopTime, getLoopTime, setLoopTime);
    NCB_PROPERTY(processedMeshVerticesNum, getProcessedMeshVerticesNum,
                 setProcessedMeshVerticesNum);
    NCB_PROPERTY(visible, getVisible, setVisible);
    NCB_PROPERTY(smoothing, getSmoothing, setSmoothing);
    NCB_PROPERTY(meshDivisionRatio, getMeshDivisionRatio, setMeshDivisionRatio);
    NCB_PROPERTY(queing, getQueuing, setQueuing);
    NCB_PROPERTY(hairScale, getHairScale, setHairScale);
    NCB_PROPERTY(partsScale, getPartsScale, setPartsScale);
    NCB_PROPERTY(bustScale, getBustScale, setBustScale);
    NCB_PROPERTY(bodyScale, getBodyScale, setBodyScale);
    NCB_PROPERTY(useD3D, getUseD3D, setUseD3D);
    NCB_PROPERTY(progress, getProgress, setProgress);
    NCB_PROPERTY(modified, getModified, setModified);
    NCB_PROPERTY(drawvisible, getDrawVisible, setDrawVisible);
    NCB_PROPERTY(drawOpacity, getDrawOpacity, setDrawOpacity);
    NCB_PROPERTY(opengl, getOpengl, setOpengl);
    NCB_PROPERTY_RO(animating, getAnimating);
    NCB_PROPERTY_RO(playCallback, getPlayCallback);
    // krkrsdl3 EmotePlayer 的公开状态：playing 是主 clip 播放状态，
    // allplaying 是聚合状态，tickCount 是 clockPassed（帧）。
    NCB_PROPERTY_RO(playing, getPlaying);
    NCB_PROPERTY_RO(allplaying, getAllplaying);
    NCB_PROPERTY(tickCount, getTickCount, setTickCount);

    // Methods
    NCB_METHOD(create);
    NCB_METHOD(load);
    NCB_METHOD(clone);
    NCB_METHOD(serialize);
    NCB_METHOD(unserialize);
    NCB_METHOD(show);
    NCB_METHOD(hide);
    NCB_METHOD(assignState);
    NCB_METHOD(initPhysics);
    NCB_METHOD_RAW_CALLBACK(setRot, &EmotePlayer::setRotCompat, 0);
    NCB_METHOD_RAW_CALLBACK(setRotate, &EmotePlayer::setRotCompat, 0);
    NCB_METHOD(getRot);
    NCB_METHOD_RAW_CALLBACK(setCoord, &EmotePlayer::setCoordCompat, 0);
    NCB_METHOD_RAW_CALLBACK(setScale, &EmotePlayer::setScaleCompat, 0);
    NCB_METHOD(getScale);
    NCB_METHOD(setMirror);
    NCB_METHOD_RAW_CALLBACK(setColor, &EmotePlayer::setColorCompat, 0);
    NCB_METHOD(getColor);
    NCB_METHOD(countVariables);
    NCB_PROPERTY_RO(variableKeys, getVariableKeys);
    // Misspelled alias expected by system/MotionAffineSourceLayer.tjs:808.
    NCB_PROPERTY_RO(varibleKeys, getVariableKeys);
    NCB_METHOD(getVariableLabelAt);
    NCB_METHOD(countVariableFrameAt);
    NCB_METHOD(getVariableFrameLabelAt);
    NCB_METHOD(getVariableFrameValueAt);
    NCB_METHOD_RAW_CALLBACK(setVariable, &EmotePlayer::setVariableCompat, 0);
    NCB_METHOD(getVariable);
    NCB_METHOD(getVariableFrameList);
    NCB_METHOD_RAW_CALLBACK(startWind, &EmotePlayer::startWindCompat, 0);
    NCB_METHOD_RAW_CALLBACK(stopWind, &EmotePlayer::stopWindCompat, 0);
    NCB_METHOD(countMainTimelines);
    NCB_METHOD(getMainTimelineLabelAt);
    NCB_METHOD(countDiffTimelines);
    NCB_METHOD(getDiffTimelineLabelAt);
    NCB_METHOD(getDiffTimelineLabelList);
    NCB_METHOD(countPlayingTimelines);
    NCB_METHOD(getPlayingTimelineLabelAt);
    NCB_METHOD(getPlayingTimelineFlagsAt);
    NCB_METHOD(isLoopTimeline);
    NCB_METHOD(getLoopTimeline);
    NCB_METHOD(getTimelineTotalFrameCount);
    NCB_METHOD(play);
    NCB_METHOD_RAW_CALLBACK(playTimeline, &EmotePlayer::playTimelineCompat, 0);
    NCB_METHOD(isTimelinePlaying);
    NCB_METHOD_RAW_CALLBACK(getTimelinePlaying,
                            &EmotePlayer::getTimelinePlayingCompat, 0);
    NCB_METHOD_RAW_CALLBACK(stopTimeline, &EmotePlayer::stopTimelineCompat, 0);
    NCB_METHOD(setTimeline);
    NCB_METHOD_RAW_CALLBACK(setTimelineBlendRatio,
                            &EmotePlayer::setTimelineBlendRatioCompat, 0);
    NCB_METHOD(getTimelineBlendRatio);
    NCB_METHOD_RAW_CALLBACK(fadeInTimeline, &EmotePlayer::fadeInTimelineCompat,
                            0);
    NCB_METHOD_RAW_CALLBACK(fadeOutTimeline,
                            &EmotePlayer::fadeOutTimelineCompat, 0);
    NCB_METHOD(getPlayingTimelineInfoList);
    NCB_METHOD(skip);
    NCB_METHOD(skipToSync);
    NCB_METHOD(addPlayCallback);
    NCB_METHOD(pass);
    NCB_METHOD(progress);
    NCB_METHOD_DETAIL(draw, Class, void, Class::draw, (tTJSVariant));
    NCB_METHOD_RAW_CALLBACK(setDrawAffineTranslateMatrix,
                            &EmotePlayer::setDrawAffineTranslateMatrixCompat,
                            0);
    NCB_METHOD_RAW_CALLBACK(setOuterForce, &EmotePlayer::setOuterForceCompat,
                            0);
    NCB_METHOD_RAW_CALLBACK(getOuterForce, &EmotePlayer::getOuterForceCompat,
                            0);
    NCB_METHOD(setCameraOffset);
    NCB_METHOD_RAW_CALLBACK(hitTest, &EmotePlayer::hitTestCompat, 0);
    NCB_METHOD_RAW_CALLBACK(assign, &EmotePlayer::assignCompat, 0);
    NCB_METHOD_RAW_CALLBACK(clear, &EmotePlayer::clearCompat, 0);
    NCB_METHOD_RAW_CALLBACK(contains, &EmotePlayer::containsCompat, 0);
}
