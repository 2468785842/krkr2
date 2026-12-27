// tjsDataPack.dll: direct link surface for games that load the data pack
// plugin by its standalone module name instead of PackinOne.dll.

#include "packinone_native.h"

#define NCB_MODULE_NAME TJS_W("tjsDataPack.dll")

class TjsDataPackModule {
public:
    static tjs_error saveDataPack(tTJSVariant *result, tjs_int numparams,
                                  tTJSVariant **param, iTJSDispatch2 *objthis) {
        return krkr::packinone::native::SaveDataPack(result, numparams, param,
                                                     objthis);
    }
    static tjs_error makeDataPackDigest(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis) {
        return krkr::packinone::native::MakeDataPackDigest(result, numparams,
                                                           param, objthis);
    }
};

NCB_ATTACH_CLASS(TjsDataPackModule, Scripts) {
    RawCallback(TJS_W("saveDataPack"), &TjsDataPackModule::saveDataPack,
                TJS_STATICMEMBER);
    RawCallback(TJS_W("makeDataPackDigest"),
                &TjsDataPackModule::makeDataPackDigest, TJS_STATICMEMBER);
}

static void InstallTjsDataPackMembers() {
    krkr::packinone::native::InstallDataPackMembers();
}

NCB_POST_REGIST_CALLBACK(InstallTjsDataPackMembers);
