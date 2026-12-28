#include "tp_stub.h"
#include "ncbind.hpp"

#include <cstdint>
#include <memory>
#include <string>

#include "jsonFormat.h"

#define NCB_MODULE_NAME TJS_W("json.dll")

namespace {
    using JsonValue = krkr::json::Value;

    std::string ToUtf8(const tTJSVariant &value) {
        return ttstr{ value }.AsU8String();
    }

    tTJSVariant FromUtf8(const std::string &text) {
        return tTJSVariant(ttstr{ text });
    }

    JsonValue JsonFromVariant(const tTJSVariant &value);

    // EnumMembers callback collecting a TJS dictionary into a JSON object in
    // member order.
    class MemberCollector : public tTJSDispatch {
    public:
        explicit MemberCollector(JsonValue *object) : object_(object) {}

        tjs_error FuncCall(tjs_uint32, const tjs_char *membername, tjs_uint32 *,
                           tTJSVariant *result, tjs_int numparams,
                           tTJSVariant **param, iTJSDispatch2 *) override {
            if(membername)
                return TJS_E_MEMBERNOTFOUND;
            if(numparams > 2) {
                const tTVInteger flags = param[1]->AsInteger();
                if(!(flags & TJS_HIDDENMEMBER)) {
                    (*object_)[ToUtf8(*param[0])] = JsonFromVariant(*param[2]);
                }
            }
            if(result)
                *result = true;
            return TJS_S_OK;
        }

    private:
        JsonValue *object_;
    };

    JsonValue JsonFromVariantObject(const tTJSVariant &value) {
        iTJSDispatch2 *object = value.AsObjectNoAddRef();
        if(!object)
            return JsonValue(nullptr);
        if(object->IsInstanceOf(TJS_IGNOREPROP, nullptr, nullptr,
                                TJS_W("Array"), object) == TJS_S_TRUE) {
            JsonValue array = JsonValue::array();
            const tjs_int count = TJSGetArrayElementCount(object);
            for(tjs_int i = 0; i < count; ++i) {
                tTJSVariant element;
                if(object->PropGetByNum(TJS_IGNOREPROP, i, &element, object) ==
                   TJS_S_OK)
                    array.push_back(JsonFromVariant(element));
                else
                    array.push_back(nullptr);
            }
            return array;
        }
        JsonValue dict = JsonValue::object();
        MemberCollector collector(&dict);
        tTJSVariantClosure closure(&collector);
        object->EnumMembers(TJS_IGNOREPROP, &closure, object);
        return dict;
    }

    JsonValue JsonFromVariant(const tTJSVariant &value) {
        switch(value.Type()) {
            case tvtInteger:
                return JsonValue(static_cast<std::int64_t>(value.AsInteger()));
            case tvtReal:
                return JsonValue(static_cast<double>(value.AsReal()));
            case tvtString:
                return JsonValue(ToUtf8(value));
            case tvtObject:
                return JsonFromVariantObject(value);
            case tvtOctet:
            case tvtVoid:
                // Octets have no JSON representation, and the original plugin
                // wrote every unsupported value as null.
                return JsonValue(nullptr);
        }
        return JsonValue(nullptr);
    }

    void VariantFromJson(const JsonValue &value, tTJSVariant &result) {
        switch(value.type()) {
            case JsonValue::value_t::boolean:
                result = tTJSVariant(value.get<bool>());
                break;
            case JsonValue::value_t::number_integer:
                result = tTJSVariant(
                    static_cast<tTVInteger>(value.get<std::int64_t>()));
                break;
            case JsonValue::value_t::number_unsigned:
                result = tTJSVariant(
                    static_cast<tTVInteger>(value.get<std::uint64_t>()));
                break;
            case JsonValue::value_t::number_float:
                result = tTJSVariant(static_cast<tTVReal>(value.get<double>()));
                break;
            case JsonValue::value_t::string:
                result = FromUtf8(value.get_ref<const std::string &>());
                break;
            case JsonValue::value_t::array: {
                iTJSDispatch2 *array = TJSCreateArrayObject();
                result = tTJSVariant(array, array);
                array->Release();
                iTJSDispatch2 *target = result.AsObjectNoAddRef();
                tjs_int index = 0;
                for(const auto &element : value) {
                    tTJSVariant element_var;
                    VariantFromJson(element, element_var);
                    target->PropSetByNum(TJS_MEMBERENSURE, index++,
                                         &element_var, target);
                }
                break;
            }
            case JsonValue::value_t::object: {
                iTJSDispatch2 *dict = TJSCreateDictionaryObject();
                result = tTJSVariant(dict, dict);
                dict->Release();
                iTJSDispatch2 *target = result.AsObjectNoAddRef();
                for(const auto &item : value.items()) {
                    tTJSVariant member;
                    VariantFromJson(item.value(), member);
                    const ttstr name{ item.key() };
                    target->PropSet(TJS_MEMBERENSURE, name.c_str(), nullptr,
                                    &member, target);
                }
                break;
            }
            default:
                // JsonValue::value_t::null, and discarded values, which the
                // original plugin also produced for "null" and "void".
                result.Clear();
                break;
        }
    }

    JsonValue ParseText(const std::string &text) {
        try {
            return krkr::json::Parse(text);
        } catch(const krkr::json::ParseError &) {
            TVPThrowExceptionMessage(
                TJS_W("JSONファイル のパースに失敗しました"));
            throw;
        }
    }

    std::string ReadStorage(const ttstr &filename, bool utf8) {
        if(!utf8) {
            // Let the engine text stream detect the encoding, which also
            // covers the UTF-16 and legacy code page files it writes itself.
            std::unique_ptr<iTJSTextReadStream> stream{
                TVPCreateTextStreamForRead(filename, TJS_W(""))
            };
            tTJSString text;
            stream->Read(text, 0);
            return text.AsU8String();
        }
        std::unique_ptr<tTJSBinaryStream> stream{ TVPCreateStream(
            filename, TJS_BS_READ) };
        const tjs_uint64 size = stream->GetSize();
        std::string raw(static_cast<size_t>(size), '\0');
        if(size)
            stream->ReadBuffer(raw.data(), static_cast<tjs_uint>(size));
        return raw;
    }

    void WriteStorage(const ttstr &filename, const std::string &text) {
        tTJSBinaryWriteStreamPtr stream{ TVPCreateStream(filename,
                                                         TJS_BS_WRITE) };
        if(!text.empty())
            stream->WriteBuffer(text.data(),
                                static_cast<tjs_uint>(text.size()));
        stream->Finalize();
    }
} // namespace

// 静态工具类
struct Scripts {
    // 1) evalJSON
    static tjs_error evalJSON(tTJSVariant *result, tjs_int numparams,
                              tTJSVariant **param, iTJSDispatch2 *) {
        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;
        const JsonValue value = ParseText(ToUtf8(*param[0]));
        if(result)
            VariantFromJson(value, *result);
        return TJS_S_OK;
    }

    // 2) evalJSONStorage
    static tjs_error evalJSONStorage(tTJSVariant *result, tjs_int numparams,
                                     tTJSVariant **param, iTJSDispatch2 *) {
        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;
        const ttstr filename{ *param[0] };
        const bool utf8 = numparams > 1 && static_cast<tjs_int>(*param[1]) != 0;
        const JsonValue value = ParseText(ReadStorage(filename, utf8));
        if(result)
            VariantFromJson(value, *result);
        return TJS_S_OK;
    }

    // 3) saveJSON
    static tjs_error saveJSON(tTJSVariant *result, tjs_int numparams,
                              tTJSVariant **param, iTJSDispatch2 *) {
        if(numparams < 2)
            return TJS_E_BADPARAMCOUNT;
        const ttstr filename{ *param[0] };
        const int newline = numparams > 3 ? static_cast<tjs_int>(*param[3]) : 0;
        // param[2] (utf8) selects the engine text encoding in the original
        // plugin. This engine's narrow encoding is UTF-8, so both settings
        // write UTF-8 bytes.
        bool saved = true;
        try {
            WriteStorage(
                filename,
                krkr::json::Serialize(JsonFromVariant(*param[1]), newline));
        } catch(...) {
            TVPAddLog(TJS_W("saveJSON: ") + filename);
            saved = false;
        }
        if(result)
            *result = saved;
        return TJS_S_OK;
    }

    // 4) toJSONString
    static tjs_error toJSONString(tTJSVariant *result, tjs_int numparams,
                                  tTJSVariant **param, iTJSDispatch2 *) {
        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;
        const int newline = numparams > 1 ? static_cast<tjs_int>(*param[1]) : 0;
        const std::string text =
            krkr::json::Serialize(JsonFromVariant(*param[0]), newline);
        if(result)
            *result = FromUtf8(text);
        return TJS_S_OK;
    }
};

// 注册到 TJS 全局命名空间
NCB_ATTACH_CLASS(Scripts, Scripts) {
    RawCallback("evalJSON", &Scripts::evalJSON, TJS_STATICMEMBER);
    RawCallback("evalJSONStorage", &Scripts::evalJSONStorage, TJS_STATICMEMBER);
    RawCallback("saveJSON", &Scripts::saveJSON, TJS_STATICMEMBER);
    RawCallback("toJSONString", &Scripts::toJSONString, TJS_STATICMEMBER);
}
