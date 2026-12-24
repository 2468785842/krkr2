// PackinOne.dll: the retail "packed-in-one" plugin bundle.
//
// Games link it expecting the plugins it carries
// ("Plugins.link(\"PackinOne.dll\")" in KAG's system/Initialize.tjs) and then
// use their classes; Sabbat of the Witch dies on UILoader.tjs:6 because the
// bundle is what registers CSVParser. This build compiles those plugins in, so
// the bundle module only has to load them by name. Names and membership come
// from the string table of the shipped PackinOne.dll.
#include "PluginStub.h"
#include "ncbind.hpp"
#include "GraphicsLoaderIntf.h"
#include "LayerIntf.h"
#include "tjsBinarySerializer.h"

#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>

#define NCB_MODULE_NAME TJS_W("PackinOne.dll")

namespace {
    const tjs_char *const BundledPlugins[] = {
        TJS_W("addFont.dll"),      TJS_W("csvParser.dll"),
        TJS_W("fstat.dll"),        TJS_W("layerExBTOA.dll"),
        TJS_W("layerExImage.dll"), TJS_W("layerExRaster.dll"),
        TJS_W("savestruct.dll"),   TJS_W("scriptsEx.dll"),
        TJS_W("shrinkCopy.dll"),   TJS_W("systemEx.dll"),
    };

    void InitPlugin_PackinOne() {
        for(const tjs_char *name : BundledPlugins) {
            // Names this build does not implement simply stay unregistered:
            // callers see the plugin as absent, as they did before the bundle.
            ncbAutoRegister::LoadModule(name);
        }
    }

    //----------------------------------------------------------------------
    // Save data support
    //
    // The stock PackinOne exposes Scripts.saveDataPack/loadDataPack and
    // Storages.saveOctet/loadOctet.  Games based on KAG usually install their
    // own Scripts.loadDataPack = Dictionary.loadStruct when the native member
    // is absent; keep the missing half of that pair compatible with the
    // engine's own structured binary serializer.  A save file may carry an
    // image thumbnail before the structured payload.
    //----------------------------------------------------------------------
    constexpr std::size_t kMaxDataPackBytes = 256u * 1024u * 1024u;

    bool ReadStorageFile(const ttstr &name, std::vector<std::uint8_t> &out) {
        std::unique_ptr<tTJSBinaryStream> stream(
            TVPCreateStream(name, TJS_BS_READ));
        if(!stream)
            return false;
        const auto size = stream->GetSize();
        if(size > kMaxDataPackBytes)
            return false;
        out.resize(static_cast<std::size_t>(size));
        if(size &&
           stream->Read(out.data(), static_cast<tjs_uint>(size)) !=
               static_cast<tjs_uint>(size))
            return false;
        return true;
    }

    bool WriteStorageFile(const ttstr &name, const std::uint8_t *data,
                          std::size_t size) {
        std::unique_ptr<tTJSBinaryStream> stream(
            TVPCreateStream(name, TJS_BS_WRITE));
        if(!stream)
            return false;
        if(size)
            stream->WriteBuffer(data, static_cast<tjs_uint>(size));
        return true;
    }

    // Serializes a dictionary or array exactly like Dictionary.saveStruct
    // with the binary mode flag ("KBAD100\0" followed by structured binary).
    bool StoreStructuredBinary(tTJSVariant &data, tTJSBinaryStream &stream) {
        if(data.Type() != tvtObject) {
            TJS::tTJSBinarySerializer::PutVariant(&stream, data);
            return true;
        }
        iTJSDispatch2 *object = data.AsObjectNoAddRef();
        if(!object) {
            TJS::tTJSBinarySerializer::PutNull(&stream);
            return true;
        }
        tTJSDictionaryNI *dictionary = nullptr;
        if(TJS_SUCCEEDED(object->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, TJSGetDictionaryClassID(),
               reinterpret_cast<iTJSNativeInstance **>(&dictionary))) &&
           dictionary) {
            std::vector<iTJSDispatch2 *> stack{ object };
            dictionary->SaveStructuredBinary(stack, stream);
            return true;
        }
        tTJSArrayNI *array = nullptr;
        if(TJS_SUCCEEDED(object->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, TJSGetArrayClassID(),
               reinterpret_cast<iTJSNativeInstance **>(&array))) &&
           array) {
            std::vector<iTJSDispatch2 *> stack{ object };
            array->SaveStructuredBinary(stack, stream);
            return true;
        }
        return false;
    }

    // Locates and parses the structured binary in a data pack.  An image
    // thumbnail (BMP/PNG/JPEG) may precede the payload.
    tTJSVariant *LoadStructuredBinary(const std::vector<std::uint8_t> &raw) {
        static constexpr std::uint8_t kHeader[8] = { 'K', 'B', 'A', 'D',
                                                     '1', '0', '0', 0 };
        auto found = std::search(raw.begin(), raw.end(), std::begin(kHeader),
                                 std::end(kHeader));
        if(found == raw.end())
            return nullptr;
        const auto offset =
            static_cast<std::size_t>(std::distance(raw.begin(), found)) +
            std::size(kHeader);
        if(offset >= raw.size())
            return nullptr;
        tTVPMemoryStream memory(raw.data() + offset,
                                static_cast<tjs_uint>(raw.size() - offset));
        TJS::tTJSBinarySerializer serializer;
        return serializer.Read(&memory);
    }

    tjs_error SaveDataPack(tTJSVariant *result, tjs_int numparams,
                           tTJSVariant **param, iTJSDispatch2 * /*objthis*/) {
        bool ok = false;
        try {
            if(numparams >= 2 && param[0] && param[0]->Type() == tvtString &&
               param[1]) {
                const ttstr name = param[0]->GetString();
                tTVPMemoryStream payload;
                payload.WriteBuffer(TJS::tTJSBinarySerializer::HEADER,
                                    TJS::tTJSBinarySerializer::HEADER_LENGTH);
                if(StoreStructuredBinary(*param[1], payload)) {
                    std::vector<std::uint8_t> bytes;
                    // Optional thumbnail, kept in front of the structured
                    // data so the image loader can still read the file.
                    if(numparams >= 4 && param[3] &&
                       param[3]->Type() == tvtOctet) {
                        if(tTJSVariantOctet *thumbnail =
                               param[3]->AsOctetNoAddRef()) {
                            const std::uint8_t *data = thumbnail->GetData();
                            bytes.insert(bytes.end(), data,
                                         data + thumbnail->GetLength());
                        }
                    }
                    const auto *data = static_cast<const std::uint8_t *>(
                        payload.GetInternalBuffer());
                    bytes.insert(bytes.end(), data, data + payload.GetSize());
                    ok = WriteStorageFile(name, bytes.data(), bytes.size());
                }
            }
        } catch(...) {
            ok = false;
        }
        if(result)
            *result = static_cast<tjs_int>(ok ? 1 : 0);
        return TJS_S_OK;
    }

    tjs_error LoadDataPack(tTJSVariant *result, tjs_int numparams,
                           tTJSVariant **param, iTJSDispatch2 * /*objthis*/) {
        if(result)
            result->Clear();
        if(numparams < 1 || !param[0] || param[0]->Type() != tvtString)
            return TJS_E_BADPARAMCOUNT;
        const ttstr name = param[0]->GetString();
        std::vector<std::uint8_t> raw;
        if(!ReadStorageFile(name, raw))
            return TJS_E_INVALIDPARAM;
        try {
            std::unique_ptr<tTJSVariant> value(LoadStructuredBinary(raw));
            if(!value)
                return TJS_E_INVALIDPARAM;
            if(result)
                *result = *value;
            return TJS_S_OK;
        } catch(...) {
            return TJS_E_INVALIDPARAM;
        }
    }

    tjs_error MakeDataPackDigest(tTJSVariant *result, tjs_int numparams,
                                 tTJSVariant **param,
                                 iTJSDispatch2 * /*objthis*/) {
        std::uint64_t hash = 1469598103934665603ull;
        const auto addByte = [&hash](std::uint8_t byte) {
            hash ^= byte;
            hash *= 1099511628211ull;
        };
        try {
            for(tjs_int i = 0; i < numparams; ++i) {
                if(!param[i])
                    continue;
                switch(param[i]->Type()) {
                    case tvtString: {
                        const ttstr text = param[i]->GetString();
                        const std::string utf8 = text.AsU8String();
                        for(unsigned char byte : utf8)
                            addByte(byte);
                        break;
                    }
                    case tvtOctet: {
                        if(auto *octet = param[i]->AsOctetNoAddRef()) {
                            const auto *data = octet->GetData();
                            for(tjs_uint k = 0; k < octet->GetLength(); ++k)
                                addByte(data[k]);
                        }
                        break;
                    }
                    case tvtReal: {
                        double value = param[i]->AsReal();
                        std::uint64_t bits = 0;
                        std::memcpy(&bits, &value, sizeof(bits));
                        for(int k = 0; k < 8; ++k)
                            addByte(static_cast<std::uint8_t>(bits >> (k * 8)));
                        break;
                    }
                    case tvtVoid:
                        break;
                    default: {
                        const auto value =
                            static_cast<std::uint64_t>(param[i]->AsInteger());
                        for(int k = 0; k < 8; ++k)
                            addByte(
                                static_cast<std::uint8_t>(value >> (k * 8)));
                        break;
                    }
                }
                addByte(0x7c);
            }
        } catch(...) {
            for(int k = 0; k < 8; ++k)
                addByte(static_cast<std::uint8_t>(hash >> (k * 8)));
        }
        char text[17];
        std::snprintf(text, sizeof(text), "%016llx",
                      static_cast<unsigned long long>(hash));
        if(result)
            *result = ttstr(text);
        return TJS_S_OK;
    }

    // Scripts.makeDataPackThumb(layer, ext, quality, component) returns an
    // encoded image as an Octet.  BookMarkIO_DataPack places it in front of
    // the structured save data; the image loader discovers the format from
    // the magic bytes, while loadDataPack skips to the structured payload.
    tjs_error MakeDataPackThumb(tTJSVariant *result, tjs_int numparams,
                                tTJSVariant **param,
                                iTJSDispatch2 * /*objthis*/) {
        if(result)
            result->Clear();
        if(numparams < 1 || !param[0] || param[0]->Type() != tvtObject)
            return TJS_S_OK;
        try {
            iTJSDispatch2 *object = param[0]->AsObjectNoAddRef();
            tTJSNI_Layer *layer = nullptr;
            if(!object ||
               TJS_FAILED(object->NativeInstanceSupport(
                   TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
                   reinterpret_cast<iTJSNativeInstance **>(&layer))) ||
               !layer)
                return TJS_S_OK;
            iTVPBaseBitmap *image = layer->GetMainImage();
            if(!image)
                return TJS_S_OK;

            ttstr ext(TJS_W("jpg"));
            if(numparams >= 2 && param[1] && param[1]->Type() == tvtString) {
                ttstr requested = param[1]->GetString();
                requested.ToLowerCase();
                if(requested.StartsWith(TJS_W(".")))
                    requested = requested.SubString(1, requested.GetLen() - 1);
                if(requested == TJS_W("png") || requested == TJS_W("jpg") ||
                   requested == TJS_W("jpeg"))
                    ext = requested == TJS_W("jpeg") ? ttstr(TJS_W("jpg"))
                                                     : requested;
            }
            iTJSDispatch2 *meta = TJSCreateDictionaryObject();
            try {
                if(numparams >= 3 && param[2] && param[2]->Type() != tvtVoid) {
                    tTJSVariant quality((tjs_int)param[2]->AsInteger());
                    meta->PropSet(TJS_MEMBERENSURE, TJS_W("quality"), nullptr,
                                  &quality, meta);
                }
                ttstr temp = TVPGetTemporaryName();
                try {
                    TVPSaveImage(temp, ext, image, meta);
                } catch(...) {
                    TVPRemoveFile(temp);
                    throw;
                }
                std::vector<std::uint8_t> raw;
                const bool ok = ReadStorageFile(temp, raw);
                TVPRemoveFile(temp);
                if(ok && !raw.empty()) {
                    tTJSVariantOctet *octet = TJSAllocVariantOctet(
                        raw.data(), static_cast<tjs_uint>(raw.size()));
                    if(octet) {
                        if(result)
                            *result = octet;
                        octet->Release();
                    }
                }
            } catch(...) {
                meta->Release();
                throw;
            }
            meta->Release();
        } catch(...) {
            if(result)
                result->Clear();
        }
        return TJS_S_OK;
    }

    bool SaveOctetData(const ttstr &name, const tTJSVariant &data) {
        const std::uint8_t *bytes = nullptr;
        std::size_t size = 0;
        if(data.Type() == tvtOctet) {
            if(auto *octet = data.AsOctetNoAddRef()) {
                bytes = octet->GetData();
                size = octet->GetLength();
            }
        } else if(data.Type() == tvtString) {
            const ttstr text = data.GetString();
            const std::string utf8 = text.AsU8String();
            return WriteStorageFile(
                name, reinterpret_cast<const std::uint8_t *>(utf8.data()),
                utf8.size());
        }
        if(!bytes)
            return false;
        return WriteStorageFile(name, bytes, size);
    }

    tjs_error SaveOctet(tTJSVariant *result, tjs_int numparams,
                        tTJSVariant **param, iTJSDispatch2 * /*objthis*/) {
        bool ok = false;
        try {
            if(numparams >= 2 && param[0] && param[1] &&
               param[0]->Type() == tvtString)
                ok = SaveOctetData(param[0]->GetString(), *param[1]);
        } catch(...) {
            ok = false;
        }
        if(result)
            *result = static_cast<tjs_int>(ok ? 1 : 0);
        return TJS_S_OK;
    }

    tjs_error LoadOctet(tTJSVariant *result, tjs_int numparams,
                        tTJSVariant **param, iTJSDispatch2 * /*objthis*/) {
        if(result)
            result->Clear();
        if(numparams < 1 || !param[0] || param[0]->Type() != tvtString)
            return TJS_E_BADPARAMCOUNT;
        try {
            std::vector<std::uint8_t> raw;
            if(!ReadStorageFile(param[0]->GetString(), raw) || raw.empty())
                return TJS_S_OK;
            tTJSVariantOctet *octet = TJSAllocVariantOctet(
                raw.data(), static_cast<tjs_uint>(raw.size()));
            if(octet) {
                if(result)
                    *result = octet;
                octet->Release();
            }
        } catch(...) {
            if(result)
                result->Clear();
        }
        return TJS_S_OK;
    }

    // Scripts.loadDataPack is assigned by the game's bootstrap script when
    // the native member is missing.  Expose a member that keeps working with
    // thumbnail-prefixed files and cannot be replaced by that fallback.
    class NonOverridableMember : public tTJSDispatch {
        using inherited = tTJSDispatch;

    public:
        using Callback = tjs_error (*)(tTJSVariant *, tjs_int, tTJSVariant **,
                                       iTJSDispatch2 *);
        Callback callback;

        explicit NonOverridableMember(Callback fn) : callback(fn) {}
        tjs_error FuncCall(tjs_uint32 flag, const tjs_char *membername,
                           tjs_uint32 *hint, tTJSVariant *result,
                           tjs_int numparams, tTJSVariant **param,
                           iTJSDispatch2 *objthis) override {
            if(membername)
                return inherited::FuncCall(flag, membername, hint, result,
                                           numparams, param, objthis);
            return callback(result, numparams, param, objthis);
        }
        tjs_error PropGet(tjs_uint32 flag, const tjs_char *membername,
                          tjs_uint32 *hint, tTJSVariant *result,
                          iTJSDispatch2 *objthis) override {
            if(membername)
                return inherited::PropGet(flag, membername, hint, result,
                                          objthis);
            if(result)
                *result = static_cast<iTJSDispatch2 *>(this);
            return TJS_S_OK;
        }
        tjs_error PropSet(tjs_uint32 flag, const tjs_char *membername,
                          tjs_uint32 *hint, const tTJSVariant *param,
                          iTJSDispatch2 *objthis) override {
            if(membername)
                return inherited::PropSet(flag, membername, hint, param,
                                          objthis);
            return TJS_S_OK;
        }
        tjs_error IsInstanceOf(tjs_uint32 flag, const tjs_char *membername,
                               tjs_uint32 *hint, const tjs_char *classname,
                               iTJSDispatch2 *objthis) override {
            if(membername)
                return inherited::IsInstanceOf(flag, membername, hint,
                                               classname, objthis);
            return TJS_S_FALSE;
        }
    };

    void InstallNonOverridableMember(const tjs_char *name,
                                     NonOverridableMember::Callback callback) {
        iTJSDispatch2 *global = TVPGetScriptDispatch();
        if(!global)
            return;
        tTJSVariant scripts;
        if(TJS_FAILED(
               global->PropGet(0, TJS_W("Scripts"), nullptr, &scripts, global)))
            return;
        iTJSDispatch2 *object = scripts.AsObjectNoAddRef();
        if(!object)
            return;
        NonOverridableMember *member = new NonOverridableMember(callback);
        tTJSVariant value(static_cast<iTJSDispatch2 *>(member));
        object->PropSet(TJS_MEMBERENSURE, name, nullptr, &value, object);
        member->Release();
    }

    void InstallDataPackMembers() {
        InstallNonOverridableMember(TJS_W("loadDataPack"), &LoadDataPack);
        InstallNonOverridableMember(TJS_W("makeDataPackThumb"),
                                    &MakeDataPackThumb);
    }
} // namespace

NCB_PRE_REGIST_CALLBACK(InitPlugin_PackinOne);

class PbdDataPack {
public:
    static tjs_error saveDataPack(tTJSVariant *result, tjs_int numparams,
                                  tTJSVariant **param, iTJSDispatch2 *objthis) {
        return SaveDataPack(result, numparams, param, objthis);
    }
    static tjs_error makeDataPackDigest(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis) {
        return MakeDataPackDigest(result, numparams, param, objthis);
    }
};

NCB_ATTACH_CLASS(PbdDataPack, Scripts) {
    RawCallback(TJS_W("saveDataPack"), &PbdDataPack::saveDataPack,
                TJS_STATICMEMBER);
    RawCallback(TJS_W("makeDataPackDigest"), &PbdDataPack::makeDataPackDigest,
                TJS_STATICMEMBER);
};

NCB_POST_REGIST_CALLBACK(InstallDataPackMembers);

class StorageOctet {
public:
    static tjs_error saveOctet(tTJSVariant *result, tjs_int numparams,
                               tTJSVariant **param, iTJSDispatch2 *objthis) {
        return SaveOctet(result, numparams, param, objthis);
    }
    static tjs_error loadOctet(tTJSVariant *result, tjs_int numparams,
                               tTJSVariant **param, iTJSDispatch2 *objthis) {
        return LoadOctet(result, numparams, param, objthis);
    }
};

NCB_ATTACH_CLASS(StorageOctet, Storages) {
    RawCallback(TJS_W("saveOctet"), &StorageOctet::saveOctet, TJS_STATICMEMBER);
    RawCallback(TJS_W("loadOctet"), &StorageOctet::loadOctet, TJS_STATICMEMBER);
};
