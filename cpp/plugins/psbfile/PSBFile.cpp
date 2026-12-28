#include "PSBStreamDecompress.h"

#include "PSBFile.h"

#include <iostream>
#include <memory>

#include "EMoteCTX.h"
#include "ncbind.hpp"
#include "xp3filter.h"

#include "log/TVPLog.h"

namespace PSB {
    namespace {
        void seekChecked(TJS::tTJSBinaryStream *stream, std::uint64_t position,
                         std::uint64_t length = 1) {
            const auto size = stream->GetSize();
            if(position > size || length > size - position)
                throw std::runtime_error("PSB offset outside input");
            stream->SetPosition(position);
        }
        void appendEntry(const std::shared_ptr<PSBDictionary> &dictionary,
                         const std::string &name,
                         const std::shared_ptr<IPSBValue> &obj) {
            if(!obj)
                return;
            switch(obj->kind()) {
                case ValueKind::Dictionary:
                case ValueKind::List:
                    static_cast<IPSBChild *>(obj.get())->parent = dictionary;
                    break;
                case ValueKind::Resource:
                    static_cast<PSBResource *>(obj.get())->parents.push_back(
                        dictionary);
                    break;
                default:
                    break;
            }
            dictionary->emplace(name, obj);
        }
    } // namespace


    PSBFile::PSBFile() = default;
    PSBFile::~PSBFile() = default;
    PSBFile::PSBFile(PSBFile &&) noexcept = default;
    PSBFile &PSBFile::operator=(PSBFile &&) noexcept = default;

    void PSBFile::loadKeys(TJS::tTJSBinaryStream *stream) {
        const size_t len = nameIndexes.value.size();
        names.reserve(len);
        for(int i = 0; i < len; i++) {
            seekChecked(stream,
                        static_cast<std::uint64_t>(_header.offsetNames) +
                            nameIndexes[i]);
            names.push_back(PSB::Extension::readStringZeroTrim(stream));
        }
    }

    void PSBFile::loadNames() {
        const size_t len = nameIndexes.value.size();
        names.reserve(len);
        for(int i = 0; i < len; i++) {
            std::string codepoints;
            const auto index = nameIndexes[i];
            auto chr = namesData[index];
            size_t remaining = namesData.value.size();
            while(chr != u'\0') {
                if(remaining-- == 0)
                    throw std::runtime_error("Cyclic PSB name table");
                const auto code = namesData[chr];
                const auto d = charset[code];
                const auto realChr = chr - d;
                codepoints.push_back(realChr);

                chr = code;
            }

            std::reverse(codepoints.begin(), codepoints.end()); // little endian
            names.push_back(std::move(codepoints));
        }
    }

    void PSBFile::loadString(std::unique_ptr<PSB::PSBString> &str,
                             TJS::tTJSBinaryStream *stream) {
        assert(str->index.has_value() && "Index can not be null");
        auto idx = str->index;
        const auto refStr = std::find_if(
            strings.begin(), strings.end(),
            [idx](const PSB::PSBString &s) { return s.index == idx; });

        seekChecked(stream,
                    static_cast<std::uint64_t>(_header.offsetStringsData) +
                        stringOffsets[static_cast<int>(idx.value())]);
        auto strValue = PSB::Extension::readStringZeroTrim(stream);

        // Strict value equal check
        if(refStr != strings.end() && strValue == refStr->value) {
            str = std::make_unique<PSBString>(*refStr);
            return;
        }

        if(refStr != strings.end()) {
            G_PluginLog.info("{} does not match {}", refStr->value, strValue);
        }

        str->value = strValue;
        strings.emplace_back(*str);
    }

    std::shared_ptr<PSB::PSBList>
    PSBFile::loadList(TJS::tTJSBinaryStream *stream, bool lazyLoad) {
        auto offsets = PSB::PSBList::loadIntoList(
            stream->ReadI8LE() -
                static_cast<std::uint8_t>(PSB::PSBObjType::ArrayN1) + 1,
            stream);
        const size_t pos = stream->GetPosition();
        auto list = std::make_shared<PSB::PSBList>(offsets.size());
        std::optional<std::uint32_t> maxOffset{};
        size_t endPos = pos;
        if(lazyLoad && !offsets.empty()) {
            maxOffset = *std::max_element(offsets.cbegin(), offsets.cend());
        }
        for(const auto offset : offsets) {
            seekChecked(stream, static_cast<std::uint64_t>(pos) + offset);
            auto obj = unpack(stream);
            if(obj != nullptr) {
                if(typeid(obj.get()) == typeid(PSB::IPSBChild)) {
                    dynamic_cast<PSB::IPSBChild *>(obj.get())->parent = list;
                }
                if(typeid(obj.get()) == typeid(PSB::IPSBSingleton)) {
                    dynamic_cast<PSB::IPSBSingleton *>(obj.get())
                        ->parents.push_back(list);
                }

                list->push_back(obj);
            }

            if(lazyLoad && offset == maxOffset) {
                endPos = stream->GetPosition();
            }
        }

        if(lazyLoad) {
            stream->SetPosition(endPos);
        }
        return std::move(list);
    }

    std::shared_ptr<PSB::PSBDictionary>
    PSBFile::loadObjects(TJS::tTJSBinaryStream *stream, bool lazyLoad) {
        const auto names = PSB::PSBList::loadIntoList(
            stream->ReadI8LE() -
                static_cast<std::uint8_t>(PSB::PSBObjType::ArrayN1) + 1,
            stream);
        const auto offsets = PSB::PSBList::loadIntoList(
            stream->ReadI8LE() -
                static_cast<std::uint8_t>(PSB::PSBObjType::ArrayN1) + 1,
            stream);
        auto pos = stream->GetPosition();
        auto dictionary = std::make_shared<PSB::PSBDictionary>(names.size());
        std::optional<std::uint32_t> maxOffset{};
        auto endPos = pos;
        if(lazyLoad && !offsets.empty()) {
            maxOffset = *std::max_element(offsets.cbegin(), offsets.cend());
        }

        for(size_t i = 0; i < names.size(); i++) {
            const auto nameIdx = names[i];
            if(nameIdx >= PSBFile::names.size()) {
                G_PluginLog.warn(
                    "Bad PSB format: at position:{}, name index {} >= "
                    "Names count ({}), skipping.",
                    pos, nameIdx, PSBFile::names.size());
                continue;
            }
            const auto &name = PSBFile::names[nameIdx];
            std::shared_ptr<PSB::IPSBValue> obj = nullptr;
            std::uint32_t offset = 0;
            if(i < offsets.size()) {
                offset = offsets[i];
                seekChecked(stream, static_cast<std::uint64_t>(pos) + offset);
                obj = unpack(stream, lazyLoad);
            } else {
                G_PluginLog.warn(
                    "Bad PSB format: at position:{}, offset index {} "
                    ">= offsets count ({}), skipping.",
                    pos, i, offsets.size());
            }

            appendEntry(dictionary, name, obj);

            if(lazyLoad && offset == maxOffset) {
                endPos = stream->GetPosition();
            }
        }

        if(lazyLoad) {
            stream->SetPosition(endPos);
        }
        return std::move(dictionary);
    }

    std::shared_ptr<PSBDictionary>
    PSBFile::loadObjectsV1(TJS::tTJSBinaryStream *stream, bool lazyLoad) {
        auto offsets = PSB::PSBList::loadIntoList(
            stream->ReadI8LE() -
                static_cast<std::uint8_t>(PSBObjType::ArrayN1) + 1,
            stream);
        std::optional<std::uint32_t> maxOffset{};
        if(lazyLoad && !offsets.empty()) {
            maxOffset = *std::max_element(offsets.cbegin(), offsets.cend());
        }
        const auto pos = stream->GetPosition();
        auto endPos = pos;
        auto dictionary = std::make_shared<PSBDictionary>(offsets.size());
        for(const auto offset : offsets) {
            seekChecked(stream, static_cast<std::uint64_t>(pos) + offset);
            const int width = stream->ReadI8LE() -
                static_cast<int>(PSBObjType::KeyNameN1) + 1;
            if(width < 1 || width > 4)
                throw std::runtime_error("Invalid PSB v1 key type");
            std::uint32_t nameIdx = 0;
            stream->ReadBuffer(&nameIdx, width);
            const auto &name = PSBFile::names.at(nameIdx);
            auto obj = unpack(stream, lazyLoad);
            appendEntry(dictionary, name, obj);

            if(lazyLoad && offset == maxOffset) {
                endPos = stream->GetPosition();
            }
        }

        if(lazyLoad) {
            stream->SetPosition(endPos);
        }

        return std::move(dictionary);
    }

    std::shared_ptr<PSB::IPSBValue>
    PSBFile::unpack(TJS::tTJSBinaryStream *stream, bool lazyLoad) {

        if(_parseDepth >= 256)
            throw std::runtime_error("PSB nesting limit exceeded");
        struct DepthGuard {
            unsigned &depth;
            explicit DepthGuard(unsigned &value) : depth(value) { ++depth; }
            ~DepthGuard() { --depth; }
        } guard(_parseDepth);
        auto typeByte = stream->ReadI8LE();

        switch(auto type = static_cast<PSB::PSBObjType>(typeByte)) {
            case PSB::PSBObjType::None:
                return nullptr;
            case PSB::PSBObjType::Null:
                return std::make_shared<PSB::PSBNull>();
            case PSB::PSBObjType::False:
            case PSB::PSBObjType::True:
                return std::make_shared<PSB::PSBBool>(type ==
                                                      PSB::PSBObjType::True);
            case PSB::PSBObjType::NumberN0:
            case PSB::PSBObjType::NumberN1:
            case PSB::PSBObjType::NumberN2:
            case PSB::PSBObjType::NumberN3:
            case PSB::PSBObjType::NumberN4:
            case PSB::PSBObjType::NumberN5:
            case PSB::PSBObjType::NumberN6:
            case PSB::PSBObjType::NumberN7:
            case PSB::PSBObjType::NumberN8:
            case PSB::PSBObjType::Float0:
            case PSB::PSBObjType::Float:
            case PSB::PSBObjType::Double:
                return std::make_shared<PSB::PSBNumber>(type, stream);
            case PSB::PSBObjType::ArrayN1:
            case PSB::PSBObjType::ArrayN2:
            case PSB::PSBObjType::ArrayN3:
            case PSB::PSBObjType::ArrayN4:
            case PSB::PSBObjType::ArrayN5:
            case PSB::PSBObjType::ArrayN6:
            case PSB::PSBObjType::ArrayN7:
            case PSB::PSBObjType::ArrayN8:
                return std::make_shared<PSB::PSBArray>(
                    typeByte -
                        static_cast<std::int8_t>(PSB::PSBObjType::ArrayN1) + 1,
                    stream);
            case PSB::PSBObjType::StringN1:
            case PSB::PSBObjType::StringN2:
            case PSB::PSBObjType::StringN3:
            case PSB::PSBObjType::StringN4: {
                const int width = typeByte -
                    static_cast<std::int8_t>(PSB::PSBObjType::StringN1) + 1;
                // 初次解包读取的是固定的内存流，成员按偏移寻址。仅复用
                // 已解码的值，各引用仍获得独立对象。公开的延迟读取和
                // loadString 保留原查找及流位置语义。
                if(!lazyLoad && !_loadingStrings.empty()) {
                    auto str = std::make_shared<PSBString>(width, stream);
                    const auto idx = *str->index;
                    auto &slot = _loadingStrings.at(idx);
                    if(slot) {
                        str->value = strings[slot - 1].value;
                    } else {
                        seekChecked(stream,
                                    std::uint64_t(_header.offsetStringsData) +
                                        stringOffsets.value[idx]);
                        str->value = Extension::readStringZeroTrim(stream);
                        strings.emplace_back(*str);
                        slot = static_cast<std::uint32_t>(strings.size());
                    }
                    return str;
                }
                auto str = std::make_unique<PSBString>(width, stream);
                if(lazyLoad) {
                    const auto foundStr = std::find_if(
                        strings.begin(), strings.end(),
                        [&str](const PSB::PSBString &s) {
                            return s.index.has_value() && s.index == str->index;
                        });
                    if(foundStr == strings.end()) {
                        strings.emplace_back(*str);
                    } else {
                        str = std::make_unique<PSB::PSBString>(*foundStr);
                    }
                } else {
                    loadString(str, stream);
                }

                return std::move(str);
            }
            case PSB::PSBObjType::ResourceN1:
            case PSB::PSBObjType::ResourceN2:
            case PSB::PSBObjType::ResourceN3:
            case PSB::PSBObjType::ResourceN4:
            case PSB::PSBObjType::ExtraChunkN1:
            case PSB::PSBObjType::ExtraChunkN2:
            case PSB::PSBObjType::ExtraChunkN3:
            case PSB::PSBObjType::ExtraChunkN4: {
                const bool isExtra = type >= PSB::PSBObjType::ExtraChunkN1;
                auto &resList = isExtra ? extraResources : resources;
                auto res = std::make_shared<PSBResource>(
                    typeByte -
                        static_cast<std::uint8_t>(
                            isExtra ? PSB::PSBObjType::ExtraChunkN1
                                    : PSB::PSBObjType::ResourceN1) +
                        1,
                    stream);
                res->isExtra = isExtra;
                const auto foundRes =
                    std::find_if(resList.begin(), resList.end(),
                                 [&res](const std::shared_ptr<PSBResource> &r) {
                                     return r->index == res->index;
                                 });

                if(foundRes == resList.end()) {
                    resList.push_back(res);
                } else {
                    res = *foundRes;
                }

                return res;
            }
            case PSB::PSBObjType::List:
                return loadList(stream, lazyLoad);
            case PSB::PSBObjType::Objects:
                return _header.version != 1 ? loadObjects(stream, lazyLoad)
                                            : loadObjectsV1(stream, lazyLoad);
            default:
                throw std::runtime_error("Unknown PSB object type");
        }
    }

    bool PSBFile::loadFromStream(TJS::tTJSBinaryStream *stream) {
        stream->SetPosition(0);
        _header = PSB::parsePSBHeader(stream);

        if(_seed > 0) {
            std::uint32_t key[4];
            key[0] = 0x075BCD15;
            key[1] = 0x159A55E5;
            key[2] = 0x1F123BB5;
            key[3] = static_cast<std::uint32_t>(_seed);
            EMoteCTX emoteCtx{};
            init_emote_ctx(&emoteCtx, key);

            if(_header.isEncrypted() &&
               _header.GetHeaderLength() > stream->GetSize()) {
                emote_decrypt(
                    &emoteCtx,
                    reinterpret_cast<std::uint8_t *>(&_header.offsetEncrypt),
                    4);
                emote_decrypt(
                    &emoteCtx,
                    reinterpret_cast<std::uint8_t *>(&_header.offsetNames), 4);
                emote_decrypt(
                    &emoteCtx,
                    reinterpret_cast<std::uint8_t *>(&_header.offsetStrings),
                    4);
                emote_decrypt(&emoteCtx,
                              reinterpret_cast<std::uint8_t *>(
                                  &_header.offsetStringsData),
                              4);
                emote_decrypt(&emoteCtx,
                              reinterpret_cast<std::uint8_t *>(
                                  &_header.offsetChunkOffsets),
                              4);
                emote_decrypt(&emoteCtx,
                              reinterpret_cast<std::uint8_t *>(
                                  &_header.offsetChunkLengths),
                              4);
                emote_decrypt(
                    &emoteCtx,
                    reinterpret_cast<std::uint8_t *>(&_header.offsetChunkData),
                    4);
                emote_decrypt(
                    &emoteCtx,
                    reinterpret_cast<std::uint8_t *>(&_header.offsetEntries),
                    4);

                if(_header.version > 2) {
                    emote_decrypt(
                        &emoteCtx,
                        reinterpret_cast<std::uint8_t *>(&_header.checksum), 4);
                }

                if(_header.version > 3) {
                    emote_decrypt(&emoteCtx,
                                  reinterpret_cast<std::uint8_t *>(
                                      &_header.offsetExtraChunkOffsets),
                                  4);
                    emote_decrypt(&emoteCtx,
                                  reinterpret_cast<std::uint8_t *>(
                                      &_header.offsetExtraChunkLengths),
                                  4);
                    emote_decrypt(&emoteCtx,
                                  reinterpret_cast<std::uint8_t *>(
                                      &_header.offsetExtraChunkData),
                                  4);
                }
            }

            if(_header.version == 2) {
                if(_header.offsetEncrypt > _header.offsetChunkOffsets ||
                   _header.offsetChunkOffsets > stream->GetSize())
                    return false;
                auto *memStream = dynamic_cast<tTVPMemoryStream *>(stream);
                if(memStream != nullptr) {
                    emote_decrypt(
                        &emoteCtx,
                        &static_cast<std::uint8_t *>(
                            memStream
                                ->GetInternalBuffer())[_header.offsetEncrypt],
                        _header.offsetChunkOffsets - _header.offsetEncrypt);
                }
            }
        }

        if(_decryptClo.Object != NULL) {
            auto decrypted = std::make_unique<tTVPMemoryStream>(
                nullptr, static_cast<tjs_uint>(stream->GetSize()));
            stream->SetPosition(0);
            stream->ReadBuffer(decrypted->GetInternalBuffer(),
                               stream->GetSize());
            auto *cba = new CBinaryAccessor(reinterpret_cast<unsigned char *>(
                                                decrypted->GetInternalBuffer()),
                                            decrypted->GetSize());
            tTJSVariant buff(cba);
            cba->Release();
            tTJSVariant bufferLen(static_cast<tjs_int>(decrypted->GetSize()));
            tTJSVariant *vars[] = { &buff, &bufferLen };
            _decryptClo.FuncCall(0, NULL, NULL, NULL, 2, vars, NULL);
            _stream = std::move(decrypted);
            stream = _stream.get();
            stream->SetPosition(0);
            _header = PSB::parsePSBHeader(stream);
        }

        if(std::strcmp(_header.signature, PSB::PsbSignature) != 0) {
            return false;
        }

        if(_header.isEncrypted() &&
           _header.GetHeaderLength() > stream->GetSize() && _seed == 0) {
            G_PluginLog.critical("psb file is encrypted");
            return false;
        }

        if(_header.version < 1 || _header.version > 4) {
            G_PluginLog.critical("unsupported PSB version {}", _header.version);
            return false;
        }

        for(const auto offset :
            { _header.offsetNames, _header.offsetStrings,
              _header.offsetStringsData, _header.offsetChunkOffsets,
              _header.offsetChunkLengths, _header.offsetChunkData,
              _header.offsetEntries })
            seekChecked(stream, offset, 0);
        seekChecked(stream, _header.offsetStrings);
        stringOffsets = PSB::PSBArray(
            stream->ReadI8LE() -
                static_cast<std::uint8_t>(PSB::PSBObjType::ArrayN1) + 1,
            stream);

        if(_header.version == 1) {
            if(_header.offsetEncrypt >= stream->GetSize()) {
                _header.offsetEncrypt = _header.GetHeaderLength();
            }
            stream->SetPosition(_header.offsetEncrypt);
            nameIndexes = PSB::PSBArray(
                stream->ReadI8LE() -
                    static_cast<std::uint8_t>(PSB::PSBObjType::ArrayN1) + 1,
                stream);
            loadKeys(stream);
        } else {
            stream->SetPosition(_header.offsetNames);
            charset = PSB::PSBArray(
                stream->ReadI8LE() -
                    static_cast<std::uint8_t>(PSB::PSBObjType::ArrayN1) + 1,
                stream);
            namesData = PSB::PSBArray(
                stream->ReadI8LE() -
                    static_cast<std::uint8_t>(PSB::PSBObjType::ArrayN1) + 1,
                stream);
            nameIndexes = PSB::PSBArray(
                stream->ReadI8LE() -
                    static_cast<std::uint8_t>(PSB::PSBObjType::ArrayN1) + 1,
                stream);
            loadNames();
        }

        stream->SetPosition(_header.offsetChunkOffsets);
        chunkOffsets = PSB::PSBArray(
            stream->ReadI8LE() -
                static_cast<std::uint8_t>(PSB::PSBObjType::ArrayN1) + 1,
            stream);
        stream->SetPosition(_header.offsetChunkLengths);
        chunkLengths = PSB::PSBArray(
            stream->ReadI8LE() -
                static_cast<std::uint8_t>(PSB::PSBObjType::ArrayN1) + 1,
            stream);

        resources.clear();
        resources.reserve(chunkLengths.value.size());

        if(_header.version >= 4) {
            seekChecked(stream, _header.offsetExtraChunkData, 0);
            seekChecked(stream, _header.offsetExtraChunkOffsets);
            extraChunkOffsets = PSB::PSBArray(
                stream->ReadI8LE() -
                    static_cast<std::uint8_t>(PSB::PSBObjType::ArrayN1) + 1,
                stream);
            seekChecked(stream, _header.offsetExtraChunkLengths);
            extraChunkLengths = PSB::PSBArray(
                stream->ReadI8LE() -
                    static_cast<std::uint8_t>(PSB::PSBObjType::ArrayN1) + 1,
                stream);
            extraResources.clear();
            extraResources.reserve(extraChunkLengths.value.size());
        }

        stream->SetPosition(_header.offsetEntries);
        _loadingStrings.resize(stringOffsets.value.size());
        auto obj = unpack(stream);
        std::vector<std::uint32_t>().swap(_loadingStrings);
        if(!obj) {
            G_PluginLog.error("Can not parse objects");
            return false;
        }

        _root = std::move(obj);
        for(auto &res : resources) {
            loadResource(*res, stream);
        }

        if(_header.version >= 4) {
            for(auto &res : extraResources) {
                loadExtraResource(*res, stream);
            }
        }

        afterLoad();
        return true;
    }

    bool PSBFile::loadPSBFile(const ttstr &filePath) {
        G_PluginLog.debug("load psb file: {}", filePath.AsU8String());
        try {
            std::unique_ptr<tTJSBinaryStream> stream(TVPCreateStream(filePath));
            return loadPSBStream(stream.get());
        } catch(const std::exception &ex) {
            G_PluginLog.error("failed to load psb file: {}", ex.what());
            return false;
        }
    }

    bool PSBFile::loadPSBStream(TJS::tTJSBinaryStream *stream) {
        if(!stream)
            return false;
        try {
            PSBFile candidate;
            candidate._seed = _seed;
            candidate._decryptClo = _decryptClo;
            candidate._stream = openDecompressedStream(stream);
            if(!candidate._stream || candidate._stream->GetSize() < 40 ||
               !candidate.loadFromStream(candidate._stream.get()))
                return false;
            *this = std::move(candidate);
            return true;
        } catch(const std::exception &ex) {
            G_PluginLog.error("failed to load psb stream: {}", ex.what());
            return false;
        }
    }

    void PSBFile::loadResource(PSBResource &res,
                               TJS::tTJSBinaryStream *stream) const {
        if(!res.index.has_value()) {
            throw std::runtime_error("Resource Index invalid");
        }

        auto index = static_cast<int>(res.index.value());
        auto offset = chunkOffsets[index];
        auto length = chunkLengths[index];
        seekChecked(stream,
                    static_cast<std::uint64_t>(_header.offsetChunkData) +
                        offset,
                    length);
        std::vector<std::uint8_t> tmp(length);
        stream->ReadBuffer(tmp.data(), length);
        res.data = std::move(tmp);
    }

    void PSBFile::loadExtraResource(PSBResource &res,
                                    TJS::tTJSBinaryStream *stream) const {
        if(!res.index.has_value()) {
            throw std::runtime_error("Extra Resource Index invalid");
        }

        auto index = static_cast<int>(res.index.value());
        auto offset = extraChunkOffsets[index];
        auto length = extraChunkLengths[index];
        seekChecked(stream,
                    static_cast<std::uint64_t>(_header.offsetExtraChunkData) +
                        offset,
                    length);
        std::vector<std::uint8_t> tmp(length);
        stream->ReadBuffer(tmp.data(), length);
        res.data = std::move(tmp);
    }

    void PSBFile::afterLoad() {
        constexpr auto intMax = static_cast<std::uint32_t>(INT_MAX);
        std::sort(strings.begin(), strings.end(),
                  [intMax](const PSB::PSBString &r1, const PSB::PSBString &r2) {
                      return r1.index.value_or(intMax) <
                          r2.index.value_or(intMax);
                  });
        std::sort(resources.begin(), resources.end(),
                  [intMax](const std::shared_ptr<PSBResource> &r1,
                           const std::shared_ptr<PSBResource> &r2) {
                      return r1->index.value_or(intMax) <
                          r2->index.value_or(intMax);
                  });
        std::sort(extraResources.begin(), extraResources.end(),
                  [intMax](const std::shared_ptr<PSBResource> &r1,
                           const std::shared_ptr<PSBResource> &r2) {
                      return r1->index.value_or(intMax) <
                          r2->index.value_or(intMax);
                  });
        inferType();
    }
} // namespace PSB
