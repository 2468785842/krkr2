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
#include "packinone_datapack.h"
#include "packinone_native.h"
#include "tjsArray.h"
#include "tjsBinarySerializer.h"
#include "tjsDictionary.h"
#include "tjsVariant.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#define NCB_MODULE_NAME TJS_W("PackinOne.dll")

namespace dp = krkr::packinone;

namespace {
    const tjs_char *const BundledPlugins[] = {
        TJS_W("addFont.dll"),      TJS_W("csvParser.dll"),
        TJS_W("fstat.dll"),        TJS_W("layerExBTOA.dll"),
        TJS_W("layerExImage.dll"), TJS_W("layerExRaster.dll"),
        TJS_W("savestruct.dll"),   TJS_W("scriptsEx.dll"),
        TJS_W("shrinkCopy.dll"),   TJS_W("tlgSliceLoader.dll"),
        TJS_W("systemEx.dll"),     TJS_W("process.dll"),
        TJS_W("proxyfs.dll"),      TJS_W("tjsDataPack.dll"),
        TJS_W("win32dialog.dll"),
    };

    void InitPlugin_PackinOne() {
        for(const tjs_char *name : BundledPlugins) {
            // Names this build does not implement simply stay unregistered:
            // callers see the plugin as absent, as they did before the bundle.
            ncbAutoRegister::LoadModule(name);
        }
    }

    //----------------------------------------------------------------------
    // Storage helpers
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
        tTJSBinaryWriteStreamPtr stream(TVPCreateStream(name, TJS_BS_WRITE));
        if(!stream)
            return false;
        if(size)
            stream->WriteBuffer(data, static_cast<tjs_uint>(size));
        stream->Finalize();
        return true;
    }

    // Legacy PackinOne/struct packs ("KBAD100" structured binary).  Games ship
    // .pbd UI definitions in this form, and preview builds wrote save slots as
    // a thumbnail followed by this payload; keep reading both.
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

    //----------------------------------------------------------------------
    // TJS <-> DataPackValue conversion
    //----------------------------------------------------------------------
    std::u16string FromTtstr(const ttstr &text) {
        return std::u16string(reinterpret_cast<const char16_t *>(text.c_str()),
                              static_cast<std::size_t>(text.GetLen()));
    }

    ttstr ToTtstr(const std::u16string &text) {
        if(text.empty())
            return ttstr();
        return ttstr(reinterpret_cast<const tjs_char *>(text.data()),
                     text.size());
    }

    tjs_int64 VariantInteger(const tTJSVariant &value) {
        switch(value.Type()) {
            case tvtInteger:
                return value.AsInteger();
            case tvtReal:
                return static_cast<tjs_int64>(value.AsReal());
            case tvtVoid:
                return 0;
            default:
                return value.AsInteger();
        }
    }

    std::vector<std::uint8_t> IVBytes(const tTJSVariant &value) {
        if(value.Type() == tvtVoid)
            return {};
        if(value.Type() == tvtOctet) {
            if(const auto *octet = value.AsOctetNoAddRef()) {
                return { octet->GetData(),
                         octet->GetData() + octet->GetLength() };
            }
            return {};
        }
        if(value.Type() == tvtString)
            return dp::IVBytesFromString(FromTtstr(ttstr(value)));
        throw std::runtime_error("DataPack: expected a string or Octet IV");
    }

    bool GetMember(iTJSDispatch2 *object, const tjs_char *name,
                   tTJSVariant &value) {
        value.Clear();
        return TJS_SUCCEEDED(
            object->PropGet(TJS_IGNOREPROP, name, nullptr, &value, object));
    }

    class MemberNameCollector : public tTJSDispatch {
    public:
        std::vector<ttstr> names;

        tjs_error FuncCall(tjs_uint32, const tjs_char *, tjs_uint32 *,
                           tTJSVariant *result, tjs_int numparams,
                           tTJSVariant **param, iTJSDispatch2 *) override {
            if(numparams >= 3) {
                const auto flags = VariantInteger(*param[1]);
                if(!(flags & TJS_HIDDENMEMBER))
                    names.push_back(ttstr(*param[0]));
            }
            if(result)
                *result = true;
            return TJS_S_OK;
        }
    };

    class ToDataPackValue {
        std::vector<iTJSDispatch2 *> active;

        dp::DataPackValue ConvertObject(tTJSVariant value, std::size_t depth) {
            iTJSDispatch2 *object = value.AsObjectNoAddRef();
            if(!object)
                return dp::DataPackValue::MakeNullObject();
            if(std::find(active.begin(), active.end(), object) != active.end())
                throw std::runtime_error("DataPack: cyclic object");
            if(depth > 128)
                throw std::runtime_error("DataPack: data is nested too deeply");
            active.push_back(object);
            try {
                if(object->IsInstanceOf(TJS_IGNOREPROP, nullptr, nullptr,
                                        TJS_W("Array"), object) == TJS_S_TRUE) {
                    tTJSVariant countValue;
                    if(TJS_FAILED(object->PropGet(0, TJS_W("count"), nullptr,
                                                  &countValue, object)))
                        throw std::runtime_error(
                            "DataPack: cannot read array count");
                    const tjs_int64 count = VariantInteger(countValue);
                    if(count < 0)
                        throw std::runtime_error(
                            "DataPack: invalid array count");
                    std::vector<dp::DataPackValue> items;
                    items.reserve(static_cast<std::size_t>(count));
                    for(tjs_int64 i = 0; i < count; ++i) {
                        tTJSVariant item;
                        if(TJS_FAILED(object->PropGetByNum(
                               TJS_IGNOREPROP, static_cast<tjs_int>(i), &item,
                               object)))
                            throw std::runtime_error(
                                "DataPack: cannot read array item");
                        items.push_back(Convert(item, depth + 1));
                    }
                    active.pop_back();
                    return dp::DataPackValue::MakeArray(std::move(items));
                }

                MemberNameCollector collector;
                tTJSVariantClosure closure(&collector);
                if(TJS_FAILED(
                       object->EnumMembers(TJS_IGNOREPROP, &closure, object)))
                    throw std::runtime_error(
                        "DataPack: cannot enumerate dictionary");
                std::sort(collector.names.begin(), collector.names.end(),
                          [](const ttstr &left, const ttstr &right) {
                              return FromTtstr(left) < FromTtstr(right);
                          });
                std::vector<std::pair<std::u16string, dp::DataPackValue>>
                    entries;
                entries.reserve(collector.names.size());
                for(const ttstr &key : collector.names) {
                    tTJSVariant item;
                    if(TJS_FAILED(object->PropGet(TJS_IGNOREPROP, key.c_str(),
                                                  nullptr, &item, object)))
                        throw std::runtime_error(
                            "DataPack: cannot read dictionary member");
                    entries.emplace_back(FromTtstr(key),
                                         Convert(item, depth + 1));
                }
                active.pop_back();
                return dp::DataPackValue::MakeDictionary(std::move(entries));
            } catch(...) {
                active.pop_back();
                throw;
            }
        }

    public:
        dp::DataPackValue Convert(const tTJSVariant &value,
                                  std::size_t depth = 0) {
            if(depth > 128)
                throw std::runtime_error("DataPack: data is nested too deeply");
            switch(value.Type()) {
                case tvtVoid:
                    return dp::DataPackValue::MakeVoid();
                case tvtString:
                    return dp::DataPackValue::MakeString(
                        FromTtstr(ttstr(value)));
                case tvtOctet: {
                    std::vector<std::uint8_t> bytes;
                    if(const auto *octet = value.AsOctetNoAddRef())
                        bytes.assign(octet->GetData(),
                                     octet->GetData() + octet->GetLength());
                    return dp::DataPackValue::MakeOctet(std::move(bytes));
                }
                case tvtInteger:
                    return dp::DataPackValue::MakeInteger(value.AsInteger());
                case tvtReal:
                    return dp::DataPackValue::MakeReal(value.AsReal());
                case tvtObject: {
                    tTJSVariant copy = value;
                    return ConvertObject(copy, depth);
                }
            }
            return dp::DataPackValue::MakeVoid();
        }
    };

    void ToTJSVariant(const dp::DataPackValue &value, tTJSVariant &result,
                      std::size_t depth = 0) {
        if(depth > 128)
            throw std::runtime_error("DataPack: data is nested too deeply");
        switch(value.type) {
            case dp::DataPackValue::Type::Void:
                result.Clear();
                break;
            case dp::DataPackValue::Type::NullObject:
                result = tTJSVariant(static_cast<iTJSDispatch2 *>(nullptr));
                break;
            case dp::DataPackValue::Type::String:
                result = ToTtstr(value.string);
                break;
            case dp::DataPackValue::Type::Octet: {
                if(value.octet.empty()) {
                    result =
                        tTJSVariant(static_cast<const tjs_uint8 *>(nullptr), 0);
                    break;
                }
                tTJSVariantOctet *octet = TJSAllocVariantOctet(
                    value.octet.data(),
                    static_cast<tjs_uint>(value.octet.size()));
                if(octet) {
                    result = octet;
                    octet->Release();
                } else {
                    result.Clear();
                }
                break;
            }
            case dp::DataPackValue::Type::Integer:
                result = static_cast<tjs_int64>(value.integer);
                break;
            case dp::DataPackValue::Type::Real:
                result = static_cast<tjs_real>(value.real);
                break;
            case dp::DataPackValue::Type::Array: {
                iTJSDispatch2 *array = TJSCreateArrayObject();
                if(!array)
                    throw std::runtime_error("DataPack: cannot create array");
                for(std::size_t i = 0; i < value.array.size(); ++i) {
                    tTJSVariant child;
                    try {
                        ToTJSVariant(value.array[i], child, depth + 1);
                    } catch(...) {
                        array->Release();
                        throw;
                    }
                    if(TJS_FAILED(array->PropSetByNum(TJS_MEMBERENSURE,
                                                      static_cast<tjs_int>(i),
                                                      &child, array))) {
                        array->Release();
                        throw std::runtime_error(
                            "DataPack: cannot store array item");
                    }
                }
                tTJSVariant resultObject(array, array);
                array->Release();
                result = resultObject;
                break;
            }
            case dp::DataPackValue::Type::Dictionary: {
                iTJSDispatch2 *dictionary = TJSCreateDictionaryObject();
                if(!dictionary)
                    throw std::runtime_error(
                        "DataPack: cannot create dictionary");
                for(const auto &entry : value.dictionary) {
                    const ttstr key = ToTtstr(entry.first);
                    tTJSVariant child;
                    try {
                        ToTJSVariant(entry.second, child, depth + 1);
                    } catch(...) {
                        dictionary->Release();
                        throw;
                    }
                    if(TJS_FAILED(dictionary->PropSet(TJS_MEMBERENSURE,
                                                      key.c_str(), nullptr,
                                                      &child, dictionary))) {
                        dictionary->Release();
                        throw std::runtime_error(
                            "DataPack: cannot store dictionary member");
                    }
                }
                tTJSVariant resultObject(dictionary, dictionary);
                dictionary->Release();
                result = resultObject;
                break;
            }
        }
    }

    dp::DataPackOptions ParseLoadOptions(const tTJSVariant *value,
                                         iTJSDispatch2 **optionsObject) {
        dp::DataPackOptions options;
        *optionsObject = nullptr;
        if(!value || value->Type() != tvtObject)
            return options;
        iTJSDispatch2 *object = value->AsObjectNoAddRef();
        if(!object)
            return options;
        *optionsObject = object;
        tTJSVariant item;
        if(GetMember(object, TJS_W("outeriv"), item))
            options.outeriv = IVBytes(item);
        if(GetMember(object, TJS_W("nocheck"), item))
            options.nocheck = VariantInteger(item) != 0;
        return options;
    }

    void ReportLoadOptions(iTJSDispatch2 *object,
                           const dp::DataPackContainerInfo &info) {
        if(!object)
            return;
        const auto set = [&](const tjs_char *name, const tTJSVariant &value) {
            object->PropSet(TJS_MEMBERENSURE | TJS_IGNOREPROP, name, nullptr,
                            &value, object);
        };
        set(TJS_W("checkfail"), tTJSVariant(info.checkFailed));
        set(TJS_W("bigendian"), tTJSVariant(info.bigendian));
        set(TJS_W("compress"),
            tTJSVariant(static_cast<tjs_int64>(info.compress)));
        set(TJS_W("cryptmode"),
            tTJSVariant(static_cast<tjs_int64>(info.cryptmode)));
        set(TJS_W("seed"), tTJSVariant(static_cast<tjs_int64>(info.seed)));
        if(info.iv.empty()) {
            set(TJS_W("iv"), tTJSVariant());
        } else {
            set(TJS_W("iv"),
                tTJSVariant(info.iv.data(),
                            static_cast<tjs_uint>(info.iv.size())));
        }
    }

    dp::DataPackOptions ParseSaveOptions(iTJSDispatch2 *object) {
        dp::DataPackOptions options;
        if(!object)
            return options;
        tTJSVariant item;
        if(GetMember(object, TJS_W("bigendian"), item))
            options.bigendian = VariantInteger(item) != 0;
        if(GetMember(object, TJS_W("compress"), item)) {
            const auto compress = VariantInteger(item);
            if(compress != 0 && compress != 1)
                throw std::runtime_error(
                    "saveDataPack: invalid compression mode");
            options.compress = static_cast<int>(compress);
        }
        if(GetMember(object, TJS_W("cryptmode"), item)) {
            const auto cryptmode = VariantInteger(item);
            if(cryptmode < 0 || cryptmode > 6)
                throw std::runtime_error("saveDataPack: invalid crypt mode");
            options.cryptmode = static_cast<unsigned>(cryptmode);
        }
        if(GetMember(object, TJS_W("seed"), item))
            options.seed = static_cast<std::uint32_t>(VariantInteger(item));
        if(GetMember(object, TJS_W("iv"), item))
            options.iv = IVBytes(item);
        if(GetMember(object, TJS_W("outeriv"), item))
            options.outeriv = IVBytes(item);
        if(GetMember(object, TJS_W("comment"), item) &&
           item.Type() == tvtString)
            options.comment = ttstr(item).AsU8String();
        return options;
    }

    bool LooksLikeImage(const std::vector<std::uint8_t> &bytes) {
        static constexpr std::uint8_t kPng[8] = { 0x89, 'P',  'N',  'G',
                                                  '\r', '\n', 0x1a, 0x0a };
        const bool png = bytes.size() >= sizeof(kPng) &&
            std::memcmp(bytes.data(), kPng, sizeof(kPng)) == 0;
        const bool jpeg =
            bytes.size() >= 2 && bytes[0] == 0xff && bytes[1] == 0xd8;
        return png || jpeg;
    }

    //----------------------------------------------------------------------
    // Native methods
    //----------------------------------------------------------------------
    tjs_error SaveDataPackNative(tTJSVariant *result, tjs_int numparams,
                                 tTJSVariant **param,
                                 iTJSDispatch2 * /*objthis*/) {
        bool ok = false;
        try {
            if(numparams >= 2 && param[0] && param[1] &&
               param[0]->Type() == tvtString) {
                const ttstr name = param[0]->GetString();
                dp::DataPackOptions options;
                if(numparams >= 3 && param[2] &&
                   param[2]->Type() == tvtObject) {
                    options = ParseSaveOptions(param[2]->AsObjectNoAddRef());
                }
                ToDataPackValue converter;
                const dp::DataPackValue data = converter.Convert(*param[1]);
                const std::vector<std::uint8_t> pack =
                    dp::EncodeTjsDataPack(data, options);

                std::vector<std::uint8_t> image;
                if(numparams >= 4 && param[3]) {
                    if(param[3]->Type() == tvtOctet) {
                        if(const auto *octet = param[3]->AsOctetNoAddRef()) {
                            if(octet->GetLength())
                                image.assign(octet->GetData(),
                                             octet->GetData() +
                                                 octet->GetLength());
                        }
                    } else if(param[3]->Type() == tvtString) {
                        std::vector<std::uint8_t> file;
                        if(ReadStorageFile(param[3]->GetString(), file) &&
                           LooksLikeImage(file))
                            image = std::move(file);
                    }
                }

                if(image.empty()) {
                    ok = WriteStorageFile(name, pack.data(), pack.size());
                } else {
                    const std::vector<std::uint8_t> output =
                        dp::AttachDataPackToImage(image, pack, options.comment);
                    ok = WriteStorageFile(name, output.data(), output.size());
                }
            }
        } catch(...) {
            ok = false;
        }
        if(result)
            *result = static_cast<tjs_int>(ok ? 1 : 0);
        return TJS_S_OK;
    }

    tjs_error LoadDataPackNative(tTJSVariant *result, tjs_int numparams,
                                 tTJSVariant **param,
                                 iTJSDispatch2 * /*objthis*/) {
        if(result)
            result->Clear();
        if(numparams < 1 || !param[0] || param[0]->Type() != tvtString)
            return TJS_E_BADPARAMCOUNT;
        const ttstr name = param[0]->GetString();
        std::vector<std::uint8_t> raw;
        if(!ReadStorageFile(name, raw)) {
            ttstr withExtension(name);
            withExtension += TJS_W(".pbd");
            if(!ReadStorageFile(withExtension, raw))
                return TJS_E_INVALIDPARAM;
        }
        try {
            iTJSDispatch2 *optionsObject = nullptr;
            const dp::DataPackOptions options = ParseLoadOptions(
                numparams >= 2 ? param[1] : nullptr, &optionsObject);

            // Plain .pbd / structured packs start directly with the binary
            // serializer header; parse them before any signature scan so a
            // "TJS/" string inside payload data cannot be mistaken for a pack.
            if(raw.size() >= 8 && std::memcmp(raw.data(), "KBAD100", 7) == 0 &&
               raw[7] == 0) {
                std::unique_ptr<tTJSVariant> value(LoadStructuredBinary(raw));
                if(value) {
                    if(result)
                        *result = *value;
                    return TJS_S_OK;
                }
            }

            std::vector<std::uint8_t> pack;
            if(dp::FindTjsDataPack(raw, pack)) {
                dp::DataPackContainerInfo info;
                const dp::DataPackValue value =
                    dp::DecodeTjsDataPack(pack, options, &info);
                tTJSVariant converted;
                ToTJSVariant(value, converted);
                if(result)
                    *result = converted;
                ReportLoadOptions(optionsObject, info);
                return TJS_S_OK;
            }

            // Legacy preview saves were a thumbnail followed by KBAD100, and
            // some games use plain KBAD100 .pbd packs.
            std::unique_ptr<tTJSVariant> legacy(LoadStructuredBinary(raw));
            if(legacy) {
                if(result)
                    *result = *legacy;
                return TJS_S_OK;
            }
            return TJS_E_INVALIDPARAM;
        } catch(...) {
            if(result)
                result->Clear();
            return TJS_E_INVALIDPARAM;
        }
    }

    tjs_error MakeDataPackDigestNative(tTJSVariant *result, tjs_int numparams,
                                       tTJSVariant **param,
                                       iTJSDispatch2 * /*objthis*/) {
        try {
            ToDataPackValue converter;
            dp::DataPackValue subject;
            dp::DataPackValue key;
            if(numparams >= 1 && param[0])
                subject = converter.Convert(*param[0]);
            if(numparams >= 3 && param[2])
                key = converter.Convert(*param[2]);
            const std::uint32_t seed = numparams >= 2 && param[1]
                ? static_cast<std::uint32_t>(VariantInteger(*param[1]))
                : 0;
            const int algorithm =
                numparams >= 4 && param[3] && param[3]->Type() != tvtVoid
                ? static_cast<int>(VariantInteger(*param[3]))
                : 0;
            const std::int64_t digest =
                dp::MakeDataPackDigest(subject, key, seed, algorithm);
            if(result)
                *result = static_cast<tjs_int64>(digest);
        } catch(...) {
            if(result)
                result->Clear();
        }
        return TJS_S_OK;
    }

    // Scripts.makeDataPackThumb(layer, ext, quality, component) returns an
    // encoded image as an Octet.  BookMarkIO_DataPack places it in front of
    // the structured save data; the image loader discovers the format from
    // the magic bytes, while loadDataPack skips to the structured payload.
    tjs_error MakeDataPackThumbNative(tTJSVariant *result, tjs_int numparams,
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
                if(requested == TJS_W("kdt"))
                    return TJS_S_OK;
                if(requested == TJS_W("png") || requested == TJS_W("jpg") ||
                   requested == TJS_W("jpeg"))
                    ext = requested == TJS_W("jpeg") ? ttstr(TJS_W("jpg"))
                                                     : requested;
            }
            iTJSDispatch2 *meta = TJSCreateDictionaryObject();
            try {
                if(numparams >= 3 && param[2] && param[2]->Type() != tvtVoid) {
                    tTJSVariant quality(
                        static_cast<tjs_int>(VariantInteger(*param[2])));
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
        InstallNonOverridableMember(TJS_W("loadDataPack"), &LoadDataPackNative);
        InstallNonOverridableMember(TJS_W("makeDataPackThumb"),
                                    &MakeDataPackThumbNative);
    }
} // namespace

namespace krkr::packinone::native {
    tjs_error SaveDataPack(tTJSVariant *result, tjs_int numparams,
                           tTJSVariant **param, iTJSDispatch2 *objthis) {
        return ::SaveDataPackNative(result, numparams, param, objthis);
    }
    tjs_error LoadDataPack(tTJSVariant *result, tjs_int numparams,
                           tTJSVariant **param, iTJSDispatch2 *objthis) {
        return ::LoadDataPackNative(result, numparams, param, objthis);
    }
    tjs_error MakeDataPackDigest(tTJSVariant *result, tjs_int numparams,
                                 tTJSVariant **param, iTJSDispatch2 *objthis) {
        return ::MakeDataPackDigestNative(result, numparams, param, objthis);
    }
    tjs_error MakeDataPackThumb(tTJSVariant *result, tjs_int numparams,
                                tTJSVariant **param, iTJSDispatch2 *objthis) {
        return ::MakeDataPackThumbNative(result, numparams, param, objthis);
    }
    void InstallDataPackMembers() { ::InstallDataPackMembers(); }
} // namespace krkr::packinone::native

NCB_PRE_REGIST_CALLBACK(InitPlugin_PackinOne);

class PbdDataPack {
public:
    static tjs_error saveDataPack(tTJSVariant *result, tjs_int numparams,
                                  tTJSVariant **param, iTJSDispatch2 *objthis) {
        return SaveDataPackNative(result, numparams, param, objthis);
    }
    static tjs_error makeDataPackDigest(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis) {
        return MakeDataPackDigestNative(result, numparams, param, objthis);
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
