// tlgSliceLoader.dll: SliceLayer / SliceLoader compatibility.
//
// Older Yuzusoft system/psdlayer.tjs scripts wrap image loading in
// SliceLayer.SliceLoader and use SliceLayer.Config.height to decide which
// layers need sliced loading.  The engine's Layer already decodes full TLG
// images, so these wrappers load the whole image into the target layer and
// keep the slicing API surface available.

#include "ncbind.hpp"
#include "MsgIntf.h"
#include "PluginStub.h"
#include "ScriptMgnIntf.h"
#include "tjsDictionary.h"
#include "tjsError.h"
#include "tjsVariant.h"

#define NCB_MODULE_NAME TJS_W("tlgSliceLoader.dll")

namespace {
    struct SliceVariantConvertor {
        void operator()(tTJSVariant &dst, const tTJSVariant &src) const {
            dst = src;
        }
    };
} // namespace

NCB_SET_TOVALUE_CONVERTOR(tTJSVariant, SliceVariantConvertor);

class SliceLoader {
    iTJSDispatch2 *owner_ = nullptr;
    iTJSDispatch2 *sliced_ = nullptr;

    static bool LoadIntoLayer(iTJSDispatch2 *layer, const ttstr &storage) {
        if(!layer)
            return false;
        tTJSVariant argument(storage);
        tTJSVariant *params[1] = { &argument };
        tjs_error status = layer->FuncCall(0, TJS_W("loadImages"), nullptr,
                                           nullptr, 1, params, layer);
        if(TJS_FAILED(status)) {
            TJSThrowFrom_tjs_error(status);
            return false;
        }
        status = layer->FuncCall(0, TJS_W("setSizeToImageSize"), nullptr,
                                 nullptr, 0, nullptr, layer);
        if(TJS_FAILED(status)) {
            TJSThrowFrom_tjs_error(status);
            return false;
        }
        status = layer->FuncCall(0, TJS_W("update"), nullptr, nullptr, 0,
                                 nullptr, layer);
        if(TJS_FAILED(status)) {
            TJSThrowFrom_tjs_error(status);
            return false;
        }
        return true;
    }

public:
    SliceLoader(tTJSVariant owner, tTJSVariant sliced) {
        if(owner.Type() == tvtObject) {
            owner_ = owner.AsObjectNoAddRef();
            if(owner_)
                owner_->AddRef();
        }
        if(sliced.Type() == tvtObject) {
            sliced_ = sliced.AsObjectNoAddRef();
            if(sliced_)
                sliced_->AddRef();
        }
    }

    SliceLoader(const SliceLoader &) = delete;
    SliceLoader &operator=(const SliceLoader &) = delete;

    ~SliceLoader() {
        if(owner_)
            owner_->Release();
        if(sliced_)
            sliced_->Release();
    }

    static tjs_error loadNormalImage(tTJSVariant *result, tjs_int numparams,
                                     tTJSVariant **param,
                                     iTJSDispatch2 * /*objthis*/) {
        bool ok = false;
        try {
            if(numparams >= 2 && param[0] && param[1] &&
               param[0]->Type() == tvtString) {
                iTJSDispatch2 *layer = param[1]->AsObjectNoAddRef();
                if(layer)
                    ok = LoadIntoLayer(layer, param[0]->GetString());
            }
        } catch(...) {
            ok = false;
        }
        if(result)
            *result = static_cast<tjs_int>(ok ? 1 : 0);
        return TJS_S_OK;
    }

    static tjs_error loadSlicedImage(tTJSVariant *result, tjs_int numparams,
                                     tTJSVariant **param,
                                     iTJSDispatch2 * /*objthis*/) {
        bool ok = false;
        try {
            if(numparams >= 3 && param[0] && param[2] &&
               param[0]->Type() == tvtString) {
                const ttstr storage = param[0]->GetString();
                iTJSDispatch2 *layers = param[2]->AsObjectNoAddRef();
                if(layers) {
                    tTJSVariant countValue;
                    if(TJS_SUCCEEDED(layers->PropGet(0, TJS_W("count"), nullptr,
                                                     &countValue, layers))) {
                        const tjs_int count =
                            static_cast<tjs_int>(countValue.AsInteger());
                        for(tjs_int i = 0; i < count; ++i) {
                            tTJSVariant item;
                            if(TJS_FAILED(layers->PropGetByNum(
                                   TJS_IGNOREPROP, i, &item, layers)))
                                continue;
                            iTJSDispatch2 *layer = item.AsObjectNoAddRef();
                            if(layer) {
                                LoadIntoLayer(layer, storage);
                                ok = true;
                            }
                        }
                    }
                }
            }
        } catch(...) {
            ok = false;
        }
        if(result)
            *result = static_cast<tjs_int>(ok ? 1 : 0);
        return TJS_S_OK;
    }

    static tjs_error loadImages(tTJSVariant *result, tjs_int numparams,
                                tTJSVariant **param, SliceLoader *self) {
        bool ok = false;
        try {
            if(self && self->owner_ && numparams >= 1 && param[0] &&
               param[0]->Type() == tvtString)
                ok = LoadIntoLayer(self->owner_, param[0]->GetString());
        } catch(...) {
            ok = false;
        }
        if(result)
            *result = static_cast<tjs_int>(ok ? 1 : 0);
        return TJS_S_OK;
    }

    static tjs_error setSliceProp(tTJSVariant * /*result*/, tjs_int numparams,
                                  tTJSVariant **param, SliceLoader *self) {
        try {
            if(self && self->owner_ && numparams >= 2 && param[0] &&
               param[0]->Type() == tvtString) {
                ttstr name = param[0]->GetString();
                self->owner_->PropSet(0, name.c_str(), name.GetHint(), param[1],
                                      self->owner_);
            }
        } catch(...) {
        }
        return TJS_S_OK;
    }

    static tjs_error getSliceDelayed(tTJSVariant *result, tjs_int,
                                     tTJSVariant **, SliceLoader * /*self*/) {
        if(result)
            result->Clear();
        return TJS_S_OK;
    }

    static tjs_error setSliceDelayed(tTJSVariant *, tjs_int, tTJSVariant **,
                                     SliceLoader * /*self*/) {
        return TJS_S_OK;
    }

    static tjs_error foreachSlice(tTJSVariant * /*result*/, tjs_int,
                                  tTJSVariant **, SliceLoader * /*self*/) {
        return TJS_S_OK;
    }
};

class SliceLayer {
public:
    SliceLayer() = default;
};

NCB_REGISTER_CLASS(SliceLoader) {
    NCB_CONSTRUCTOR((tTJSVariant, tTJSVariant));
    RawCallback(TJS_W("loadImages"), &SliceLoader::loadImages, 0);
    RawCallback(TJS_W("setSliceProp"), &SliceLoader::setSliceProp, 0);
    RawCallback(TJS_W("sliceDelayed"), &SliceLoader::getSliceDelayed,
                &SliceLoader::setSliceDelayed, 0);
    RawCallback(TJS_W("foreachSlice"), &SliceLoader::foreachSlice, 0);
    RawCallback(TJS_W("loadNormalImage"), &SliceLoader::loadNormalImage,
                TJS_STATICMEMBER);
    RawCallback(TJS_W("loadSlicedImage"), &SliceLoader::loadSlicedImage,
                TJS_STATICMEMBER);
}

NCB_REGISTER_CLASS(SliceLayer) { NCB_CONSTRUCTOR(()); }

static void InitSliceLayerStatics() {
    iTJSDispatch2 *global = TVPGetScriptDispatch();
    if(!global)
        return;
    tTJSVariant loaderVar;
    if(TJS_FAILED(global->PropGet(0, TJS_W("SliceLoader"), nullptr, &loaderVar,
                                  global)))
        return;
    iTJSDispatch2 *loaderClass = loaderVar.AsObjectNoAddRef();
    tTJSVariant layerVar;
    if(!loaderClass ||
       TJS_FAILED(
           global->PropGet(0, TJS_W("SliceLayer"), nullptr, &layerVar, global)))
        return;
    iTJSDispatch2 *layerClass = layerVar.AsObjectNoAddRef();
    if(!layerClass)
        return;

    tTJSVariant loaderValue(loaderClass);
    layerClass->PropSet(TJS_MEMBERENSURE, TJS_W("SliceLoader"), nullptr,
                        &loaderValue, layerClass);

    iTJSDispatch2 *config = TJSCreateDictionaryObject();
    if(config) {
        tTJSVariant limit(static_cast<tjs_int64>(16384));
        config->PropSet(TJS_MEMBERENSURE, TJS_W("height"), nullptr, &limit,
                        config);
        config->PropSet(TJS_MEMBERENSURE, TJS_W("width"), nullptr, &limit,
                        config);
        tTJSVariant configValue(config);
        layerClass->PropSet(TJS_MEMBERENSURE, TJS_W("Config"), nullptr,
                            &configValue, layerClass);
        config->Release();
    }
}

NCB_POST_REGIST_CALLBACK(InitSliceLayerStatics);
