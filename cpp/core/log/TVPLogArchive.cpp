#include "TVPPlatform.h"
#include "TVPLogArchive.h"
#include <archive.h>
#include <archive_entry.h>
#include <array>
#include <algorithm>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace {
    namespace fs = std::filesystem;
    void check(archive *writer, int result) {
        if(result != ARCHIVE_OK) {
            const char *error = archive_error_string(writer);
            throw std::runtime_error(error ? error : "ZIP write failed");
        }
    }
    void header(archive *writer, const std::string &name, std::uintmax_t size) {
        std::unique_ptr<archive_entry, decltype(&archive_entry_free)> entry(
            archive_entry_new(), archive_entry_free);
        if(!entry)
            throw std::bad_alloc();
        archive_entry_set_pathname(entry.get(), name.c_str());
        archive_entry_set_filetype(entry.get(), AE_IFREG);
        archive_entry_set_perm(entry.get(), 0600);
        archive_entry_set_size(entry.get(), static_cast<la_int64_t>(size));
        check(writer, archive_write_header(writer, entry.get()));
    }
    void writeBlock(archive *writer, const char *bytes, size_t size) {
        if(archive_write_data(writer, bytes, size) !=
           static_cast<la_ssize_t>(size))
            throw std::runtime_error("short ZIP write");
    }
} // namespace

void TVPExportLogArchive(const fs::path &output,
                         const std::vector<fs::path> &files,
                         const std::string &diagnostics, bool allowEmpty) {
    if((files.empty() && !allowEmpty) ||
       (!files.empty() && !fs::is_regular_file(files.front())))
        throw std::runtime_error("no session log");
    if(output.extension() != ".zip" || fs::exists(output))
        throw std::runtime_error("expected a new .zip path");
    if(output.has_parent_path())
        fs::create_directories(output.parent_path());
    auto staging = output;
    staging += ".tmp";
    if(!fs::create_directory(staging))
        throw std::runtime_error("ZIP export already in progress");
    const auto temp = staging / "logs.zip";
    try {
        std::unique_ptr<archive, decltype(&archive_write_free)> writer(
            archive_write_new(), archive_write_free);
        if(!writer)
            throw std::bad_alloc();
        auto *w = writer.get();
        check(w, archive_write_set_format_zip(w));
#if defined(TVP_PLATFORM_WINDOWS)
        check(w, archive_write_open_filename_w(w, temp.c_str()));
#else
        check(w, archive_write_open_filename(w, temp.c_str()));
#endif
        header(w, "manifest.json", diagnostics.size());
        writeBlock(w, diagnostics.data(), diagnostics.size());
        std::array<char, 65536> buffer;
        for(const auto &file : files) {
            if(!fs::exists(file))
                continue;
            if(fs::is_symlink(file) || !fs::is_regular_file(file))
                throw std::runtime_error("unexpected log file type");
            std::ifstream input(file, std::ios::binary);
            input.exceptions(std::ios::failbit | std::ios::badbit);
            auto remaining = fs::file_size(file);
            header(w, "logs/" + file.filename().u8string(), remaining);
            while(remaining) {
                const auto n = static_cast<size_t>(
                    (std::min<std::uintmax_t>)(remaining, buffer.size()));
                input.read(buffer.data(), n);
                writeBlock(w, buffer.data(), n);
                remaining -= n;
            }
        }
        check(w, archive_write_close(w));
        writer.reset();
        fs::rename(temp, output);
    } catch(...) {
        std::error_code ec;
        fs::remove(temp, ec);
        fs::remove(staging, ec);
        throw;
    }
    std::error_code ec;
    fs::remove(staging, ec);
}
