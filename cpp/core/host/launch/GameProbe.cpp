#include "GameProbe.h"
#include "ProbeTitle.h"
#include "LaunchTarget.h"
#include <map>
#include <cstdlib>
#include <sstream>
#include <nlohmann/json.hpp>
#include <picosha2.h>
#include <zlib.h>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <set>
#include <string_view>
#include <utility>

namespace krkr::launch {
    namespace {
        namespace fs = std::filesystem;
        using Json = nlohmann::json;
        using View = std::string_view;
        using Size = std::uint64_t;
        constexpr Size limit = 64 * 1024 * 1024;
        struct Failure {
            const char *reason;
        };
        void check(bool valid, const char *reason = "corrupt_index") {
            if(!valid)
                throw Failure{ reason };
        }
        Size number(View data, size_t offset, unsigned length = 8) {
            check(offset <= data.size() && length <= data.size() - offset);
            Size value = 0;
            while(length)
                value = value * 256 +
                    static_cast<unsigned char>(data[offset + --length]);
            return value;
        }
        void append(std::string &out, Size value, int bytes) {
            while(bytes--) {
                out.push_back(static_cast<char>(value & 255));
                value >>= 8;
            }
        }
        std::string normalize(std::string name) {
            for(auto &c : name) {
                if(c == '\\')
                    c = '/';
                if(c >= 'A' && c <= 'Z')
                    c += 'a' - 'A';
            }
            check(!name.empty() && name.size() <= 4096 &&
                      name.find_first_of(":\0", 0, 2) == std::string::npos,
                  "unsafe_path");
            size_t start = 0;
            while(true) {
                auto end = name.find('/', start);
                auto part = View(name).substr(start, end - start);
                check(!part.empty() && part != ".." && part != ".",
                      "unsafe_path");
                if(end == std::string::npos)
                    break;
                start = end + 1;
            }
            return name;
        }
        std::string decodeName(View info) {
            auto count = number(info, 20, 2);
            check(count <= 4096, "limit_exceeded");
            std::string name;
            for(size_t i = 0; i < count; i++) {
                auto c = number(info, 22 + i * 2, 2);
                if(c >= 0xd800 && c <= 0xdbff) {
                    check(++i < count);
                    auto low = number(info, 22 + i * 2, 2);
                    check(low >= 0xdc00 && low <= 0xdfff);
                    c = 65536 + (c - 0xd800) * 1024 + low - 0xdc00;
                }
                check(c < 0xd800 || c > 0xdfff);
                if(c < 128)
                    name += char(c);
                else {
                    if(c >= 65536) {
                        name += char(240 | (c >> 18));
                        name += char(128 | ((c >> 12) & 63));
                    } else if(c >= 2048)
                        name += char(224 | (c >> 12));
                    if(c >= 2048)
                        name += char(128 | ((c >> 6) & 63));
                    else
                        name += char(192 | (c >> 6));
                    name += char(128 | (c & 63));
                }
            }
            return normalize(name);
        }
        View chunk(View &data, View &tag) {
            auto length = number(data, 4);
            check(length <= data.size() - 12);
            tag = data.substr(0, 4);
            auto result = data.substr(12, length);
            data.remove_prefix(12 + length);
            return result;
        }

        struct Asset {
            std::string name, segments;
            Size size;
            bool marked = false;
        };
        struct Index {
            std::string entry;
            std::map<std::string, Asset> scripts;
            std::map<std::pair<int, std::string>, Asset> images;
            std::map<std::string, Asset> layouts;
            Size base = 0;
            bool filtered = false;
            bool sizeMismatch = false;
            void remember(const std::string &name, View info, View segments,
                          bool marked) {
                auto size = number(info, 4);
                if(segments.size() > 28 * 1024)
                    return;
                auto policy = std::getenv("KRKR2_XP3_PROTECTED");
                if(marked && policy && View(policy) == "reject")
                    return;
                if(name == entry || name == "config.tjs" ||
                   name == "system/config.tjs") {
                    if(!marked && size <= 1048576 &&
                       number(info, 12) <= 1048576)
                        scripts.emplace(
                            name, Asset{ name, std::string(segments), size });
                    return;
                }
                if(size > 8388608 || number(info, 12) > 8388608)
                    return;
                auto file = name.substr(name.rfind('/') + 1);
                if(file == "title.csv" && !marked && size <= 65536 &&
                   number(info, 12) <= 65536 && layouts.size() < 16) {
                    layouts.emplace(name,
                                    Asset{ name, std::string(segments), size });
                    return;
                }
                auto dot = file.rfind('.');
                if(dot == file.npos)
                    return;
                auto ext = file.substr(dot);
                if(ext != ".png" && ext != ".jpg" && ext != ".jpeg" &&
                   ext != ".webp")
                    return;
                auto stem = file.substr(0, dot);
                auto suffix = stem.find_last_not_of("0123456789");
                if(suffix != stem.npos && suffix + 1 < stem.size() &&
                   stem.size() - suffix <= 4) {
                    auto prefix = stem.substr(0, suffix + 1);
                    if(prefix == "title_bg" || prefix == "titlebg" ||
                       prefix == "title_bg_")
                        stem = "title_bg";
                }
                int rank = 0;
                for(auto key : { "title@背景%base", "title@キャラ%layer",
                                 "title@ロゴ%layer", "title_bg", "titlebg",
                                 "title_background", "bg_title", "mainmenu_bg",
                                 "menu_bg", "background", "cover", "poster",
                                 "banner", "title", "mainmenu" }) {
                    if(stem == key) {
                        images.emplace(
                            std::make_pair(rank, name),
                            Asset{ name, std::string(segments), size, marked });
                        if(images.size() > 9)
                            images.erase(std::prev(images.end()));
                        return;
                    }
                    ++rank;
                }
            }
            // 只读取与标题素材同目录的静态布局，忽略 button 和其他交互项。
            void position(const fs::path &path, const Asset &asset,
                          Json &item) {
                auto dir = asset.name.substr(0, asset.name.rfind('/') + 1);
                auto file = asset.name.substr(dir.size());
                if(file.find("title@") != 0)
                    return;
                auto layout = layouts.find(dir + "title.csv");
                if(layout == layouts.end())
                    return;
                try {
                    std::istringstream rows(
                        DecodeProbeText(extract(path, layout->second)));
                    std::string line;
                    while(std::getline(rows, line)) {
                        std::istringstream row(line);
                        std::string type, name, kind;
                        int x, y;
                        char comma;
                        if(std::getline(row, type, ',') && type == "type" &&
                           std::getline(row, name, ',') &&
                           std::getline(row, kind, ',') && kind == "layer" &&
                           "title@" + name + "%layer" ==
                               file.substr(0, file.rfind('.')) &&
                           row >> x >> comma >> y && comma == ',' &&
                           x >= -16384 && x <= 16384 && y >= -16384 &&
                           y <= 16384) {
                            item["offset"] = { x, y };
                            return;
                        }
                    }
                } catch(Failure) {
                    return;
                }
            }
            std::string extract(const fs::path &path, const Asset &asset) {
                std::ifstream in(path, std::ios::binary);
                std::string bytes(asset.size, 0);
                size_t pos = 0;
                View segments = asset.segments;
                while(!segments.empty()) {
                    poll();
                    auto offset = number(segments, 4),
                         raw = number(segments, 12),
                         stored = number(segments, 20);
                    in.seekg(base + offset);
                    if(number(segments, 0, 4) & 1) {
                        std::string packed(stored, 0);
                        check(bool(in.read(packed.data(), stored)),
                              "unreadable");
                        uLongf n = raw;
                        check(
                            uncompress(
                                reinterpret_cast<Bytef *>(bytes.data() + pos),
                                &n,
                                reinterpret_cast<const Bytef *>(packed.data()),
                                stored) == Z_OK &&
                                n == raw,
                            "unreadable");
                    } else
                        check(bool(in.read(bytes.data() + pos, raw)),
                              "unreadable");
                    pos += raw;
                    segments.remove_prefix(28);
                }
                return bytes;
            }
            std::vector<std::pair<std::string, Size>> files;
            std::chrono::steady_clock::time_point deadline =
                std::chrono::steady_clock::now() + std::chrono::seconds(10);
            std::function<bool()> cancel;
            void poll() {
                check(std::chrono::steady_clock::now() < deadline, "timeout");
                check(!cancel || !cancel(), "cancelled");
            }
            void parse(View data, Size length) {
                View tag;
                while(!data.empty()) {
                    poll();
                    auto file = chunk(data, tag);
                    if(tag != "File")
                        continue;
                    check(files.size() < 200000, "limit_exceeded");
                    View info, segments;
                    while(!file.empty()) {
                        auto part = chunk(file, tag);
                        if(tag == "info")
                            info = part;
                        if(tag == "segm")
                            segments = part;
                    }
                    auto name = decodeName(info);
                    const bool marked = (number(info, 0, 4) & 0x80000000u) != 0;
                    if(marked && name == entry)
                        filtered = true;
                    auto allSegments = segments;
                    auto original = number(info, 4), packed = number(info, 12);
                    check(segments.data() && segments.size() % 28 == 0);
                    while(!segments.empty()) {
                        auto flags = number(segments, 0, 4),
                             offset = number(segments, 4),
                             size = number(segments, 12),
                             stored = number(segments, 20);
                        check(offset <= length && stored <= length - offset &&
                              stored <= packed && size <= original);
                        check((flags & 7) <= 1, "unsupported_filter");
                        check((flags & 7) || size == stored);
                        original -= size;
                        packed -= stored;
                        segments.remove_prefix(28);
                    }
                    // 运行时打开流时会访问首段。默认入口和指定入口都必须完整。
                    const bool mismatch = original || packed;
                    sizeMismatch |= mismatch;
                    if(name == "startup.tjs" || name == entry)
                        check(!allSegments.empty() && !mismatch);
                    // 受保护归档的提示文本可能虚报大小，只计入结构指纹。
                    if(!mismatch)
                        remember(name, info, allSegments, marked);
                    files.emplace_back(std::move(name), number(info, 4));
                }
            }
            // 与运行时 XP3Archive::ReadIndex
            // 使用相同块布局，探测不挂载、不调用过滤器。
            void archive(const fs::path &path) {
                auto length = fs::file_size(path);
                std::ifstream stream(path, std::ios::binary);
                check(bool(stream), "unreadable");
                Size position = 0;
                auto read = [&](Size size) {
                    check(position <= length && size <= length - position);
                    std::string bytes(size, 0);
                    if(size)
                        check(bool(stream.read(bytes.data(), size)),
                              "unreadable");
                    position += size;
                    return bytes;
                };
                // 与 TVPGetXP3ArchiveOffset 一致，只在 MZ 文件中检查 16
                // 字节边界。
                auto signature = [](View head) {
                    return head.substr(0, 8) == "XP3\r\n \n\x1a" &&
                        head.substr(8, 3) == "\x8b\x67\x01";
                };
                auto head = read(11);
                if(head.substr(0, 2) == "MZ") {
                    constexpr Size block = 256 * 1024;
                    for(Size start = 16; start < length && !base;
                        start += block) {
                        poll();
                        check(start < limit, "limit_exceeded");
                        stream.seekg(start);
                        position = start;
                        auto bytes = read(std::min(block, length - start));
                        for(size_t i = 0; i + 11 <= bytes.size(); i += 16)
                            if(signature(View(bytes).substr(i, 11))) {
                                base = start + i;
                                break;
                            }
                    }
                    check(base != 0, "unsupported_format");
                    position = base + 11;
                    stream.seekg(position);
                } else
                    check(signature(head), "unsupported_format");
                Size budget = limit, input = limit;
                std::set<Size> visited;
                for(;;) {
                    poll();
                    auto offset = number(read(8), 0);
                    check(visited.size() < 4096, "limit_exceeded");
                    check(offset < length - base &&
                          visited.insert(offset).second);
                    offset += base;
                    stream.seekg(offset);
                    position = offset;
                    auto flags = number(read(1), 0, 1);
                    check((flags & 127) <= 1, "unsupported_filter");
                    auto size = number(read(8), 0);
                    auto raw = (flags & 1) ? number(read(8), 0) : size;
                    check(size <= input && raw <= budget, "limit_exceeded");
                    input -= size;
                    budget -= raw;
                    auto bytes = read(size);
                    if(flags & 1) {
                        std::string decoded(raw, 0);
                        uLongf n = raw;
                        check(uncompress(
                                  reinterpret_cast<Bytef *>(decoded.data()), &n,
                                  reinterpret_cast<const Bytef *>(bytes.data()),
                                  size) == Z_OK &&
                              n == raw);
                        bytes.swap(decoded);
                    }
                    parse(bytes, length - base);
                    if(!(flags & 128))
                        break;
                }
            }
        };
        // 保护标记不代表内容经过变换。只接受已是标准图片的原始数据。
        bool validImage(const Asset &asset, const std::string &bytes) {
            if(!asset.marked)
                return true;
            View b(bytes);
            return b.substr(0, 8) == "\x89PNG\r\n\x1a\n" ||
                b.substr(0, 3) == "\xff\xd8\xff" ||
                (b.size() >= 12 && b.substr(0, 4) == "RIFF" &&
                 b.substr(8, 4) == "WEBP");
        }
        std::string readImage(Index &index, const fs::path &target,
                              const Asset &asset) {
            try {
                auto bytes = index.extract(target, asset);
                if(validImage(asset, bytes))
                    return bytes;
            } catch(Failure) {
                // 单张损坏保留空槽，取消和超时仍要中止整批。
                index.poll();
            }
            return {};
        }
    } // namespace
    std::string Probe(const fs::path &input, std::string entry,
                      const std::function<bool()> &cancel, unsigned image,
                      std::vector<std::string> *images) {
        if(images)
            images->clear();
        Json result = { { "v", 1 },
                        { "status", "unknown" },
                        { "entry", entry },
                        { "target", nullptr },
                        { "evidence", Json::array() },
                        { "warnings", Json::array() },
                        { "metadata", Json::object() } };
        Index index;
        auto warn = [&](std::string reason) {
            auto &warnings = result["warnings"];
            if(std::find(warnings.begin(), warnings.end(), reason) ==
               warnings.end())
                warnings.push_back(reason);
        };
        try {
            auto wanted = normalize(entry);
            check(wanted.find('/') == std::string::npos, "unsafe_path");
            check(!fs::is_symlink(input), "unsafe_path");
            auto target = fs::absolute(input).lexically_normal();
            bool loose = fs::is_directory(target);
            check(!fs::is_symlink(target), "unsafe_path");
            result["target"] = loose ? "." : target.filename().u8string();
            index.cancel = cancel;
            index.entry = wanted;
            std::set<std::string> titles;
            auto metadata = [&](const std::string &name,
                                const std::string &bytes) {
                result["fingerprint"]
                      [name == wanted ? "entry_hash" : "config_hash"] =
                          picosha2::hash256_hex_string(bytes);
                auto title = ProbeTitle(bytes);
                if(!title.empty())
                    titles.insert(title);
            };
            if(loose) {
                check(fs::is_regular_file(target / "startup.tjs"),
                      "entry_missing");
                for(auto name : { entry, std::string("Config.tjs"),
                                  std::string("config.tjs"),
                                  std::string("system/Config.tjs"),
                                  std::string("system/config.tjs") }) {
                    auto path = target / fs::u8path(name);
                    if(name.find('/') != std::string::npos &&
                       fs::is_symlink(path.parent_path()))
                        continue;
                    check(!fs::is_symlink(path), "unsafe_path");
                    if(!fs::is_regular_file(path))
                        continue;
                    auto key = normalize(name);
                    if(std::any_of(
                           index.files.begin(), index.files.end(),
                           [&](auto &item) { return item.first == key; }))
                        continue;
                    auto size = fs::file_size(path);
                    index.files.emplace_back(key, size);
                    if(size <= 1048576) {
                        std::ifstream file(path, std::ios::binary);
                        std::string bytes(size, 0);
                        check(bool(file.read(bytes.data(), size)),
                              "unreadable");
                        metadata(key, bytes);
                    }
                }
            } else {
                index.archive(target);
                check(std::any_of(index.files.begin(), index.files.end(),
                                  [](const auto &item) {
                                      return item.first == "startup.tjs";
                                  }),
                      "entry_missing");
                for(auto &[name, asset] : index.scripts) {
                    try {
                        metadata(name, index.extract(target, asset));
                    } catch(Failure error) {
                        warn(error.reason);
                    }
                }
                unsigned id = 0;
                for(auto &[rank, asset] : index.images) {
                    ++id;
                    if(id == image)
                        return readImage(index, target, asset);
                    if(image)
                        continue;
                    auto slash = asset.name.rfind('/') + 1;
                    Json item = { { "id", id },
                                  { "source", asset.name.substr(slash) } };
                    if(asset.name.compare(slash, 6, "title@") == 0) {
                        item["group"] = picosha2::hash256_hex_string(
                            asset.name.substr(0, slash));
                        index.position(target, asset, item);
                    }
                    result["metadata"]["images"].push_back(item);
                    if(images)
                        images->push_back(readImage(index, target, asset));
                }
            }
            if(titles.size() == 1)
                result["metadata"]["title"] = *titles.begin();
            std::sort(index.files.begin(), index.files.end());
            std::string structure;
            bool found = false;
            for(auto &[name, size] : index.files) {
                found |= name == wanted;
                append(structure, name.size(), 4);
                structure += name;
                append(structure, size, 8);
            }
            result["fingerprint"]["version"] = 1;
            result["fingerprint"]["index_hash"] =
                picosha2::hash256_hex_string(structure);
            result["status"] = found ? "confirmed" : "probable";
            result["evidence"].push_back(loose       ? "loose_startup"
                                             : found ? "xp3_entry"
                                                     : "xp3_index");
            if(!found)
                warn("entry_missing");
            index.poll();
        } catch(Failure error) {
            result["status"] = "unknown";
            View reason(error.reason);
            if(reason == "corrupt_index" || reason == "unsafe_path" ||
               reason == "unsupported_format")
                result["status"] = "invalid";
            warn(error.reason);
        } catch(const fs::filesystem_error &error) {
            warn(error.code() == std::errc::permission_denied
                     ? "permission_denied"
                     : "unreadable");
        } catch(const std::invalid_argument &) {
            warn("entry_missing");
        }
        if(image)
            return {};
        if(images && result["status"] == "unknown") {
            images->clear();
            result["metadata"].erase("images");
        }
        if(index.filtered)
            warn("unsupported_filter");
        if(index.sizeMismatch)
            warn("size_mismatch");
        return result.dump(-1, ' ', false, Json::error_handler_t::replace);
    }

    std::vector<std::string> ProbeImages(const fs::path &input,
                                         const std::vector<unsigned> &images) {
        std::vector<std::string> output(images.size());
        std::map<unsigned, std::vector<size_t>> slots;
        for(size_t i = 0; i < images.size(); ++i)
            if(images[i])
                slots[images[i]].push_back(i);
        if(slots.empty())
            return output;
        try {
            check(!fs::is_symlink(input), "unsafe_path");
            auto target = fs::absolute(input).lexically_normal();
            check(!fs::is_symlink(target), "unsafe_path");
            if(fs::is_directory(target))
                return output;
            Index index;
            index.entry = "startup.tjs";
            index.archive(target);
            check(std::any_of(index.files.begin(), index.files.end(),
                              [](const auto &item) {
                                  return item.first == "startup.tjs";
                              }),
                  "entry_missing");
            unsigned id = 0;
            for(auto &[rank, asset] : index.images) {
                ++id;
                auto slot = slots.find(id);
                if(slot == slots.end())
                    continue;
                auto bytes = readImage(index, target, asset);
                for(auto position : slot->second)
                    output[position] = bytes;
            }
            index.poll();
        } catch(Failure) {
            return output;
        } catch(const fs::filesystem_error &) {
            return output;
        } catch(const std::invalid_argument &) {
            return output;
        }
        return output;
    }
} // namespace krkr::launch
