// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Writes and reads the few parts of the zip format that we need. zlib does the compression. Files can come from anywhere, so every
// number that is read is checked before it is used.
#include "zip.hpp"

#include "error.hpp"

#include <algorithm>
#include <cstdint>

#include <zlib.h>

namespace cad {
namespace {

constexpr std::uint64_t kMostUnpacked = 1ull << 30; // 1 GB; a few kB can otherwise unpack to more than the memory
constexpr std::size_t kMostEntries = 10000;
constexpr std::uint32_t kLocal = 0x04034b50, kCentral = 0x02014b50, kEnd = 0x06054b50;

[[noreturn]] void damaged(const std::string &why) { throw Error("The file is damaged: " + why + "."); }

void put(std::string &out, std::uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) out += static_cast<char>(value >> (8 * i) & 255);
}
std::uint32_t get(const std::string &in, std::uint64_t at, int bytes) {
    if (at + static_cast<std::uint64_t>(bytes) > in.size()) damaged("it ends too early");
    std::uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(in[at + static_cast<std::uint64_t>(i)])) << (8 * i);
    return v;
}
std::uint32_t checksum(const std::string &s) { return static_cast<std::uint32_t>(crc32_z(0, reinterpret_cast<const Bytef *>(s.data()), s.size())); }

std::string pack(const std::string &content) {
    z_stream z{};
    if (deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) throw Error("Compressing the file failed.");
    std::string out(deflateBound(&z, static_cast<uLong>(content.size())), '\0');
    z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(content.data())), z.avail_in = static_cast<uInt>(content.size());
    z.next_out = reinterpret_cast<Bytef *>(out.data()), z.avail_out = static_cast<uInt>(out.size());
    const int result = deflate(&z, Z_FINISH);
    out.resize(z.total_out);
    deflateEnd(&z);
    if (result != Z_STREAM_END) throw Error("Compressing the file failed.");
    return out;
}

std::string unpack(const char *data, std::uint32_t size, std::uint32_t unpacked) {
    std::string out(unpacked, '\0');
    char spare = 0; // zlib needs somewhere to write, even for an empty file
    z_stream z{};
    if (inflateInit2(&z, -15) != Z_OK) throw Error("Unpacking the file failed.");
    z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data)), z.avail_in = size;
    z.next_out = reinterpret_cast<Bytef *>(unpacked ? out.data() : &spare), z.avail_out = unpacked ? unpacked : 1;
    const int result = inflate(&z, Z_FINISH);
    const bool good = result == Z_STREAM_END && z.total_out == unpacked;
    inflateEnd(&z);
    if (!good) damaged("a part of it can't be unpacked");
    return out;
}

bool safe_name(const std::string &name) {
    if (name.empty() || name.size() > 1000 || name[0] == '/' || name.find_first_of(std::string("\\:\0", 3)) != std::string::npos) return false;
    for (std::size_t at = 0; at <= name.size();) {
        const std::size_t end = std::min(name.find('/', at), name.size());
        if (const std::string part = name.substr(at, end - at); part == ".." || part == ".") return false;
        at = end + 1;
    }
    return true;
}

} // namespace

std::string zip(const std::vector<std::pair<std::string, std::string>> &entries) {
    std::string out, directory;
    for (const auto &[name, content] : entries) {
        if (content.size() > 0xFFFFFFF0u || out.size() > 0xFFFFFFF0u) throw Error("The file would be larger than 4 GB.");
        std::string packed = pack(content);
        const bool smaller = packed.size() < content.size();
        const std::string &data = smaller ? packed : content;
        const std::uint64_t start = out.size();
        const auto common = [&](std::string &to) {
            put(to, 20, 2), put(to, 0x0800, 2), put(to, smaller ? 8 : 0, 2); // version 2.0, names in UTF-8, method
            put(to, 0, 2), put(to, 0x21, 2);                                // always 1980-01-01
            put(to, checksum(content), 4), put(to, data.size(), 4), put(to, content.size(), 4), put(to, name.size(), 2), put(to, 0, 2);
        };
        put(out, kLocal, 4), common(out);
        out += name, out += data;
        put(directory, kCentral, 4), put(directory, 20, 2), common(directory);
        put(directory, 0, 2), put(directory, 0, 2), put(directory, 0, 2), put(directory, 0, 4), put(directory, start, 4);
        directory += name;
    }
    const std::uint64_t at = out.size();
    out += directory;
    put(out, kEnd, 4), put(out, 0, 2), put(out, 0, 2), put(out, entries.size(), 2), put(out, entries.size(), 2), put(out, directory.size(), 4), put(out, at, 4), put(out, 0, 2);
    return out;
}

std::map<std::string, std::string> unzip(const std::string &in) {
    if (in.size() < 22) damaged("it is too short");
    std::uint64_t end = in.size() - 22;
    const std::uint64_t lowest = end > 65535 ? end - 65535 : 0; // a comment can follow
    while (get(in, end, 4) != kEnd) {
        if (end == lowest) damaged("its table of contents is missing");
        --end;
    }
    const std::size_t count = get(in, end + 10, 2);
    std::uint64_t at = get(in, end + 16, 4), total = 0;
    if (count > kMostEntries) damaged("it has too many parts");
    std::map<std::string, std::string> out;
    for (std::size_t i = 0; i < count; ++i) {
        if (get(in, at, 4) != kCentral) damaged("its table of contents is wrong");
        const std::uint32_t flags = get(in, at + 8, 2), method = get(in, at + 10, 2), crc = get(in, at + 16, 4), packed = get(in, at + 20, 4), size = get(in, at + 24, 4), name_size = get(in, at + 28, 2);
        const std::uint64_t local = get(in, at + 42, 4);
        if (at + 46 + name_size > in.size()) damaged("it ends too early");
        const std::string name = in.substr(at + 46, name_size);
        at += 46ull + name_size + get(in, at + 30, 2) + get(in, at + 32, 2);
        if (!safe_name(name)) damaged("a part of it has a name that is not allowed");
        if (flags & 1 || (method != 0 && method != 8)) damaged("\"" + name + "\" is packed in an unknown way");
        total += size;
        if (total > kMostUnpacked) throw Error("The file is larger than 1 GB when unpacked, so it was not opened.");
        if (get(in, local, 4) != kLocal) damaged("\"" + name + "\" is missing");
        const std::uint64_t data = local + 30 + get(in, local + 26, 2) + get(in, local + 28, 2);
        if (data + packed > in.size() || (method == 0 && packed != size)) damaged("\"" + name + "\" is cut short");
        std::string content = method == 8 ? unpack(in.data() + data, packed, size) : in.substr(data, size);
        if (checksum(content) != crc) damaged("the checksum of \"" + name + "\" is wrong");
        if (!out.emplace(name, std::move(content)).second) damaged("it contains \"" + name + "\" twice");
    }
    return out;
}

} // namespace cad
