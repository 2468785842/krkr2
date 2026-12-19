#include "LaunchTarget.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <zlib.h>

namespace krkr::launch {
    namespace {
        namespace fs = std::filesystem;
        using Size = std::uint64_t;
        using View = std::string_view;
        constexpr Size archiveLimit = 64 * 1024 * 1024;

        struct CorruptArchive {};

        void require(bool valid) {
            if(!valid)
                throw CorruptArchive{};
        }

        Size number(View data, size_t offset, unsigned length = 8) {
            require(offset <= data.size() && length <= data.size() - offset);
            Size value = 0;
            while(length)
                value = value * 256 +
                    static_cast<unsigned char>(data[offset + --length]);
            return value;
        }

        View chunk(View &data, View &tag) {
            auto length = number(data, 4);
            require(length <= data.size() - 12);
            tag = data.substr(0, 4);
            auto body = data.substr(12, length);
            data.remove_prefix(12 + length);
            return body;
        }

        bool rootStartupName(View info, View wanted) {
            require(info.size() >= 22);
            auto count = number(info, 20, 2);
            require(count <= 4096);
            require(count * 2 <= info.size() - 22);
            if(count != wanted.size())
                return false;
            for(size_t i = 0; i < count; ++i) {
                auto unit = number(info, 22 + i * 2, 2);
                if(unit >= 128)
                    return false;
                char c = static_cast<char>(unit);
                if(c >= 'A' && c <= 'Z')
                    c += 'a' - 'A';
                if(c != wanted[i])
                    return false;
            }
            return true;
        }

        bool indexContains(View bytes, View wanted) {
            View tag;
            while(!bytes.empty()) {
                auto body = chunk(bytes, tag);
                if(tag != "File")
                    continue;
                View fieldTag;
                while(!body.empty()) {
                    auto field = chunk(body, fieldTag);
                    if(fieldTag == "info" && rootStartupName(field, wanted))
                        return true;
                }
            }
            return false;
        }

        // Read-only entry check for launch resolution. It follows the same
        // XP3 index layout as GameProbe, but only decodes root entry names.
        bool archiveContains(const fs::path &path, View wanted) {
            try {
                auto length = fs::file_size(path);
                if(length < 19)
                    return false;
                std::ifstream stream(path, std::ios::binary);
                if(!stream)
                    return false;
                auto read = [&](Size position, Size count) {
                    require(position <= length && count <= length - position);
                    stream.seekg(static_cast<std::streamoff>(position));
                    std::string bytes(static_cast<size_t>(count), 0);
                    if(count)
                        require(bool(
                            stream.read(bytes.data(),
                                        static_cast<std::streamsize>(count))));
                    return bytes;
                };
                constexpr View signature = "XP3\r\n \n\x1a\x8b\x67\x01";
                auto head =
                    read(0,
                         signature.size() < length ? signature.size()
                                                   : static_cast<Size>(length));
                Size base = 0;
                if(head.size() >= 2 && View(head).substr(0, 2) == "MZ") {
                    constexpr Size block = 256 * 1024;
                    for(Size start = 16; start + signature.size() <= length &&
                        start < archiveLimit;
                        start += block) {
                        auto bytes =
                            read(start, std::min(block, length - start));
                        for(size_t i = 0; i + signature.size() <= bytes.size();
                            i += 16) {
                            if(View(bytes).substr(i, signature.size()) ==
                               signature) {
                                base = start + i;
                                break;
                            }
                        }
                        if(base)
                            break;
                    }
                    require(base != 0);
                } else {
                    require(head.size() == signature.size() &&
                            View(head) == signature);
                }

                Size input = archiveLimit;
                Size budget = archiveLimit;
                std::set<Size> visited;
                Size offsetPosition = base + signature.size();
                for(;;) {
                    auto offset = number(read(offsetPosition, 8), 0);
                    require(offset < length - base &&
                            visited.insert(offset).second &&
                            visited.size() <= 4096);
                    Size position = base + offset;
                    auto flags = number(read(position, 1), 0, 1);
                    position += 1;
                    require((flags & 127) <= 1);
                    Size size = number(read(position, 8), 0);
                    position += 8;
                    Size raw = size;
                    if(flags & 1) {
                        raw = number(read(position, 8), 0);
                        position += 8;
                    }
                    require(size <= input && raw <= budget);
                    input -= size;
                    budget -= raw;
                    auto bytes = read(position, size);
                    if(flags & 1) {
                        std::string decoded(static_cast<size_t>(raw), 0);
                        uLongf decodedSize = static_cast<uLongf>(raw);
                        require(
                            uncompress(
                                reinterpret_cast<Bytef *>(decoded.data()),
                                &decodedSize,
                                reinterpret_cast<const Bytef *>(bytes.data()),
                                static_cast<uLong>(bytes.size())) == Z_OK &&
                            decodedSize == raw);
                        bytes.swap(decoded);
                    }
                    if(indexContains(bytes, wanted))
                        return true;
                    if(!(flags & 128))
                        break;
                    // A chained index stores the next offset immediately after
                    // the flags/size header of the preceding chunk.
                    offsetPosition = position;
                }
            } catch(const CorruptArchive &) {
            } catch(const fs::filesystem_error &) {
            } catch(const std::ios_base::failure &) {
            }
            return false;
        }

        std::string lowerAscii(std::string value) {
            for(auto &c : value)
                if(c >= 'A' && c <= 'Z')
                    c += 'a' - 'A';
            return value;
        }

        fs::path findArchive(const fs::path &directory) {
            std::vector<fs::path> candidates;
            std::error_code error;
            for(fs::directory_iterator it(directory, error), end;
                !error && it != end; it.increment(error)) {
                const auto &entry = *it;
                std::error_code statusError;
                auto status = entry.symlink_status(statusError);
                if(statusError || fs::is_symlink(status) ||
                   !fs::is_regular_file(status))
                    continue;
                const auto path = entry.path();
                if(lowerAscii(path.extension().u8string()) != ".xp3")
                    continue;
                candidates.push_back(path);
            }
            std::sort(candidates.begin(), candidates.end(),
                      [](const fs::path &left, const fs::path &right) {
                          auto a = lowerAscii(left.filename().u8string());
                          auto b = lowerAscii(right.filename().u8string());
                          if((a == "data.xp3") != (b == "data.xp3"))
                              return a == "data.xp3";
                          return a < b;
                      });
            for(const auto &archive : candidates) {
                if(archiveContains(archive, "startup.tjs"))
                    return archive;
            }
            return {};
        }
    } // namespace

    std::filesystem::path ResolveTarget(const std::filesystem::path &input) {
        namespace fs = std::filesystem;
        if(input.empty())
            throw std::invalid_argument("Empty game path");
        const auto path = fs::absolute(input).lexically_normal();
        if(fs::is_directory(path)) {
            if(fs::is_regular_file(path / "startup.tjs"))
                return path / "";
            auto archive = findArchive(path);
            if(!archive.empty())
                return archive;
            throw std::invalid_argument(
                "Game directory needs startup.tjs or data.xp3 (or another "
                "XP3 archive containing startup.tjs): " +
                path.u8string());
        }
        if(!fs::is_regular_file(path))
            throw std::invalid_argument(
                "Game path is not a regular file or directory: " +
                path.u8string());
        return path;
    }
} // namespace krkr::launch
