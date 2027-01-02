#include "Win32DialogResource.h"
#include "Win32DialogConstants.h"

#include <stdexcept>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef DS_SETFONT
#include <charconv>
#include <filesystem>
#include <system_error>
#include <type_traits>
#endif

namespace krkr::dialog {
    namespace {
        [[noreturn]] void Invalid() {
            throw std::invalid_argument(
                "win32dialog: invalid RT_DIALOG resource");
        }

        // RT_DIALOG is little endian. Do not cast unaligned resource data
        // to C structures or interpret variable length fields as pointers.
        class Reader {
            const std::uint8_t *data_;
            std::size_t size_;
            std::size_t offset_ = 0;

        public:
            Reader(const void *data, std::size_t size) :
                data_(static_cast<const std::uint8_t *>(data)), size_(size) {
                if(!data_)
                    Invalid();
            }

            void Skip(std::size_t count) {
                if(count > size_ - offset_)
                    Invalid();
                offset_ += count;
            }
            void AlignItem() { Skip((4 - offset_ % 4) % 4); }

            std::uint16_t Word() {
                Skip(2);
                return data_[offset_ - 2] | (data_[offset_ - 1] << 8);
            }
            std::uint32_t Dword() {
                const auto lo = Word();
                return lo | (std::uint32_t(Word()) << 16);
            }

            template <class T>
            void Bounds(T &rect) {
                rect.x = static_cast<std::int16_t>(Word());
                rect.y = static_cast<std::int16_t>(Word());
                rect.cx = static_cast<std::int16_t>(Word());
                rect.cy = static_cast<std::int16_t>(Word());
            }

            std::string Text(bool controlClass = false) {
                std::uint32_t c = Word();
                if(c == 0xffff) {
                    const auto ordinal = Word();
                    if(!controlClass)
                        return "#" + std::to_string(ordinal);
                    static constexpr const char *names[] = {
                        "Button",  "Edit",      "Static",
                        "ListBox", "ScrollBar", "ComboBox"
                    };
                    if(ordinal < 0x80 || ordinal > 0x85)
                        Invalid();
                    return names[ordinal - 0x80];
                }
                std::string result;
                for(; c; c = Word()) {
                    if(c >= 0xd800 && c <= 0xdfff) {
                        const auto low = Word();
                        if(c >= 0xdc00 || low < 0xdc00 || low > 0xdfff)
                            Invalid();
                        c = 0x10000 + ((c - 0xd800) << 10) + low - 0xdc00;
                    }
                    if(c < 0x80) {
                        result += static_cast<char>(c);
                        continue;
                    }
                    if(c < 0x800)
                        result += static_cast<char>(0xc0 | (c >> 6));
                    else {
                        if(c < 0x10000)
                            result += static_cast<char>(0xe0 | (c >> 12));
                        else {
                            result += static_cast<char>(0xf0 | (c >> 18));
                            result +=
                                static_cast<char>(0x80 | ((c >> 12) & 63));
                        }
                        result += static_cast<char>(0x80 | ((c >> 6) & 63));
                    }
                    result += static_cast<char>(0x80 | (c & 63));
                }
                return result;
            }
        };
    } // namespace

    DialogTemplate ParseDialogResource(const void *bytes, std::size_t size) {
        Reader data(bytes, size);
        DialogTemplate result;
        const auto first = data.Dword();
        const bool extended = (first >> 16) == 0xffff;
        if(extended) {
            if(first != 0xffff0001u)
                Invalid();
            data.Skip(4); // help ID
            result.exStyle = static_cast<int>(data.Dword());
            result.style = static_cast<int>(data.Dword());
        } else {
            result.style = static_cast<int>(first);
            result.exStyle = static_cast<int>(data.Dword());
        }
        const auto count = data.Word();
        data.Bounds(result);
        data.Text(); // menu and custom dialog classes are not instantiated
        data.Text();
        result.title = data.Text();
        if(result.style & win32::DS_SETFONT) {
            result.pointSize = data.Word();
            if(extended) {
                result.weight = data.Word();
                result.italic =
                    (data.Word() & 0xff) != 0; // high byte is charset
            }
            result.typeFace = data.Text();
        }

        for(unsigned n = 0; n < count; ++n) {
            data.AlignItem();
            DialogItemTemplate item;
            if(extended) {
                data.Skip(4);
                item.exStyle = static_cast<int>(data.Dword());
                item.style = static_cast<int>(data.Dword());
            } else {
                item.style = static_cast<int>(data.Dword());
                item.exStyle = static_cast<int>(data.Dword());
            }
            data.Bounds(item);
            if(extended)
                item.id = static_cast<int>(data.Dword());
            else {
                const auto id = data.Word();
                item.id = id == 0xffff ? -1 : id;
            }
            item.windowClass = data.Text(true);
            if(item.windowClass.empty())
                Invalid();
            item.text = data.Text();
            // The standard DLGITEMTEMPLATE count includes its own WORD.
            // DLGITEMTEMPLATEEX counts only the bytes following the WORD.
            const auto extra = data.Word();
            if(extra) {
                if(!extended && extra < 2)
                    Invalid();
                data.Skip(extended ? extra : extra - 2);
            }
            result.items.push_back(std::move(item));
        }
        return result;
    }

#ifdef _WIN32
    DialogTemplate LoadDialogResource(const std::string &filename,
                                      const std::string &name) {
        if(filename.empty() || name.empty() ||
           filename.find('\0') != std::string::npos ||
           name.find('\0') != std::string::npos)
            throw std::invalid_argument(
                "win32dialog: missing or invalid resource name");
        std::wstring label;
        LPCWSTR key;
        if(name[0] == '#') {
            unsigned id = 0;
            const auto *end = name.data() + name.size();
            const auto parsed = std::from_chars(name.data() + 1, end, id);
            if(parsed.ec != std::errc{} || parsed.ptr != end || id > 0xffff)
                throw std::invalid_argument(
                    "win32dialog: invalid dialog resource ID");
            key = MAKEINTRESOURCEW(id);
        } else {
            label = std::filesystem::u8path(name).wstring();
            key = label.c_str();
        }

        // Resolve exactly one file. Map it solely for reading resources,
        // never as a plugin or as executable code.
        const auto path =
            std::filesystem::absolute(std::filesystem::u8path(filename));
        const auto fail = [](const char *where) {
            throw std::system_error(static_cast<int>(GetLastError()),
                                    std::system_category(), where);
        };
        const auto release = [](HMODULE module) { FreeLibrary(module); };
        const std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(release)>
            module(LoadLibraryExW(path.c_str(), nullptr,
                                  LOAD_LIBRARY_AS_DATAFILE |
                                      LOAD_LIBRARY_AS_IMAGE_RESOURCE),
                   release);
        if(!module)
            fail("win32dialog: LoadLibraryExW");
        auto info =
            FindResourceW(module.get(), key, MAKEINTRESOURCEW(5)); // RT_DIALOG
        if(!info)
            fail("win32dialog: FindResourceW");
        const auto size = SizeofResource(module.get(), info);
        auto resource = LoadResource(module.get(), info);
        if(!resource)
            fail("win32dialog: LoadResource");
        return ParseDialogResource(LockResource(resource), size);
    }
#else
    DialogTemplate LoadDialogResource(const std::string &,
                                      const std::string &) {
        throw std::runtime_error("win32dialog: loadResource requires Windows");
    }
#endif
} // namespace krkr::dialog
