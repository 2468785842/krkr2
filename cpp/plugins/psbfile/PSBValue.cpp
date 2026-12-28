//
// Created by lidong on 25-3-18.
//
#include "PSBValue.h"

#include <spdlog/spdlog.h>

#include "PSBExtension.h"
#include "tjsArray.h"
#include "tjsDictionary.h"

#include "tjsObject.h"

namespace PSB {
    namespace {

        bool isNumericRealType(PSBObjType type) {
            return (type >= PSBObjType::NumberN0 &&
                    type <= PSBObjType::NumberN8) ||
                type == PSBObjType::Float0 || type == PSBObjType::Float ||
                type == PSBObjType::Double;
        }

        template <typename Items, typename Convert>
        tTJSVariant toTJSArray(const Items &items, Convert convert) {
            auto *array =
                static_cast<tTJSArrayObject *>(TJSCreateArrayObject());
            tTJSVariant result(array, array);
            array->Release();
            // 与 TJS 二进制反序列化一致。每个新数组只取一次原生实例，
            // 仍经 Add 处理对象闭包的引用计数。
            iTJSNativeInstance *native = nullptr;
            if(TJS_SUCCEEDED(array->NativeInstanceSupport(
                   TJS_NIS_GETINSTANCE, TJSGetArrayClassID(), &native)) &&
               native) {
                auto *ni = static_cast<tTJSArrayNI *>(native);
                ni->Items.reserve(items.size());
                for(const auto &item : items)
                    array->Add(ni, convert(item));
            } else {
                for(const auto &item : items) {
                    tTJSVariant tmp = convert(item);
                    tTJSVariant *args[] = { &tmp };
                    static tjs_uint addHint = 0;
                    array->FuncCall(0, TJS_W("add"), &addHint, nullptr, 1, args,
                                    array);
                }
            }
            return result;
        }

    } // namespace

    PSBNumber::PSBNumber(PSBObjType objType, TJS::tTJSBinaryStream *stream) {
        switch(objType) {
            case PSBObjType::NumberN0:
            case PSBObjType::NumberN1:
            case PSBObjType::NumberN2:
            case PSBObjType::NumberN3:
            case PSBObjType::NumberN4:
            case PSBObjType::KeyNameN1:
            case PSBObjType::KeyNameN2:
            case PSBObjType::KeyNameN3:
            case PSBObjType::KeyNameN4:
                numberType = PSBNumberType::Int;
                data.resize(4);
                break;
            case PSBObjType::NumberN5:
            case PSBObjType::NumberN6:
            case PSBObjType::NumberN7:
            case PSBObjType::NumberN8:
                numberType = PSBNumberType::Long;
                data.resize(8);
                break;
            case PSBObjType::Float0:
            case PSBObjType::Float:
                numberType = PSBNumberType::Float;
                break;
            case PSBObjType::Double:
                numberType = PSBNumberType::Double;
                break;
            default:
                break;
        }

        switch(objType) {
            case PSBObjType::NumberN0:
                setValue<int>(0);
                return;
            case PSBObjType::NumberN1:
            case PSBObjType::KeyNameN1:
                Extension::readAndUnzip(stream, 1, data);
                return;
            case PSBObjType::NumberN2:
            case PSBObjType::KeyNameN2:
                Extension::readAndUnzip(stream, 2, data);
                return;
            case PSBObjType::NumberN3:
            case PSBObjType::KeyNameN3:
                Extension::readAndUnzip(stream, 3, data);
                return;
            case PSBObjType::NumberN4:
            case PSBObjType::KeyNameN4:
                Extension::readAndUnzip(stream, 4, data);
                return;
            case PSBObjType::NumberN5:
                Extension::readAndUnzip(stream, 5, data);
                return;
            case PSBObjType::NumberN6:
                Extension::readAndUnzip(stream, 6, data);
                return;
            case PSBObjType::NumberN7:
                Extension::readAndUnzip(stream, 7, data);
                return;
            case PSBObjType::NumberN8:
                Extension::readAndUnzip(stream, 8, data);
                return;
            case PSBObjType::Float0:
                data = BitConverter::toByteArray(0.0f);
                return;
            case PSBObjType::Float:
                data = BitConverter::toByteArray(stream->ReadI32LE());
                return;
            case PSBObjType::Double:
                data = BitConverter::toByteArray(stream->ReadI64LE());
                return;
        }
    }


    std::int64_t PSBNumber::getLongValue() const {
        switch(numberType) {
            case PSBNumberType::Int:
                return static_cast<std::int64_t>(getValue<int>());
            case PSBNumberType::Long:
                return getValue<std::int64_t>();
            default:
                break;
        }
        return BitConverter::fromByteArray<std::int64_t>(data);
    }

    float PSBNumber::getFloatValue() const {
        return BitConverter::fromByteArray<float>(data);
    }


    PSBObjType PSBNumber::getType() const {
        switch(numberType) {
            case PSBNumberType::Int:
            case PSBNumberType::Long:
                switch(Extension::getSize(getLongValue())) {
                    case 0:
                        return PSBObjType::NumberN0;
                    case 1:
                        if(getLongValue() == 0) {
                            return PSBObjType::NumberN0;
                        }
                        return PSBObjType::NumberN1;
                    case 2:
                        return PSBObjType::NumberN2;
                    case 3:
                        return PSBObjType::NumberN3;
                    case 4:
                        return PSBObjType::NumberN4;
                    case 5:
                        return PSBObjType::NumberN5;
                    case 6:
                        return PSBObjType::NumberN6;
                    case 7:
                        return PSBObjType::NumberN7;
                    case 8:
                        return PSBObjType::NumberN8;
                    default:
                        throw std::runtime_error("Not a valid Integer");
                }

            case PSBNumberType::Float:
                // TODO: Float0 or not
                if(std::fabs(getFloatValue()) <
                   std::numeric_limits<float>::epsilon()) { // should we just
                                                            // use 0?
                    return PSBObjType::Float0;
                }

                return PSBObjType::Float;
            case PSBNumberType::Double:
                return PSBObjType::Double;
            default:
                throw std::runtime_error("Unknown number type");
        }
    }

    tTJSVariant PSBNull::toTJSVal() const { return {}; }

    tTJSVariant PSBBool::toTJSVal() const { return { this->value }; }

    tTJSVariant PSBNumber::toTJSVal() const {
        switch(numberType) {
            case PSBNumberType::Int:
                return { getValue<int>() };
            case PSBNumberType::Float:
                return { getValue<float>() };
            case PSBNumberType::Double:
                return { getValue<double>() };
            case PSBNumberType::Long:
            default:
                return { getValue<tjs_int64>() };
        }
    }


    tTJSVariant PSBArray::toTJSVal() const {
        return toTJSArray(value, [](std::uint32_t item) {
            return tTJSVariant{ static_cast<tjs_int32>(item) };
        });
    }

    tTJSVariant PSBString::toTJSVal() const { return ttstr{ this->value }; }

    tTJSVariant PSBResource::toTJSVal() const {
        tTJSVariant result(this->data.data(), this->data.size());
        return result;
    }

    tTJSVariant PSBDictionary::toTJSVal() const {
        iTJSDispatch2 *dsp = TJSCreateDictionaryObject();
        tTJSVariant result(dsp, dsp);
        dsp->Release();
        for(const auto &[k, v] : this->_map) {
            tTJSVariant tmp = v->toTJSVal();
            const ttstr key{ k };
            // PropSetByVS 直接持有键名。空键沿用 PropSet 的标识符检查。
            if(*key.c_str())
                dsp->PropSetByVS(TJS_MEMBERENSURE,
                                 key.AsVariantStringNoAddRef(), &tmp, dsp);
            else
                dsp->PropSet(TJS_MEMBERENSURE, key.c_str(), nullptr, &tmp, dsp);
        }
        return result;
    }

    tTJSVariant PSBList::toTJSVal() const {
        return toTJSArray(_vec,
                          [](const auto &item) { return item->toTJSVal(); });
    }

    bool readIntegerValue(PSBObjType type, TJS::tTJSBinaryStream *stream,
                          std::int64_t &output) {
        if(type == PSBObjType::Null) {
            return false;
        }
        if(type < PSBObjType::NumberN0 || type > PSBObjType::NumberN8) {
            return false;
        }
        PSBNumber num(type, stream);
        output = num.getLongValue();
        return true;
    }

    bool readRealValue(PSBObjType type, TJS::tTJSBinaryStream *stream,
                       double &output) {
        if(type == PSBObjType::Null || !isNumericRealType(type)) {
            return false;
        }
        PSBNumber num(type, stream);
        switch(num.numberType) {
            case PSBNumberType::Float:
                output = num.getFloatValue();
                return true;
            case PSBNumberType::Double:
                output = num.getValue<double>();
                return true;
            case PSBNumberType::Int:
                output = static_cast<double>(num.getValue<int>());
                return true;
            case PSBNumberType::Long:
                output = static_cast<double>(num.getLongValue());
                return true;
        }
        return false;
    }

    bool readResourceIndex(PSBObjType type, TJS::tTJSBinaryStream *stream,
                           std::int32_t &output) {
        if(type < PSBObjType::ResourceN1 || type > PSBObjType::ResourceN4) {
            return false;
        }
        const int indexBytes = static_cast<int>(type) -
            static_cast<int>(PSBObjType::ResourceN1) + 1;
        PSBResource res(indexBytes, stream);
        if(!res.index.has_value()) {
            return false;
        }
        output = static_cast<std::int32_t>(res.index.value());
        return true;
    }

} // namespace PSB
