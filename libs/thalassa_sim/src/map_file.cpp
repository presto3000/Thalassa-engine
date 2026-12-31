#include "thalassa/sim/map_file.hpp"

#include <fstream>
#include <iterator>

#include "thalassa/core/serialization/byte_stream.hpp"

namespace thalassa::sim {

namespace {

constexpr std::uint32_t kFileMagic = 0x504D4854u;  // "THMP"
constexpr std::uint32_t kFileFormat = 1;

// A u64 size then that many bytes (a view into the reader's buffer).
std::span<const std::byte> read_part(core::serialization::SafeByteReader& r) {
    const auto size = r.read_pod<std::uint64_t>();
    return r.read_view(size);
}

}  // namespace

std::vector<std::byte> serialize_map_file(const MapFile& file) {
    core::serialization::ByteWriter w;
    w.write_u32(kFileMagic);
    w.write_u32(kFileFormat);
    const std::vector<std::byte> content = serialize_map(file.content);
    w.write_u64(content.size());
    w.write_bytes(content.data(), content.size());
    const std::vector<std::byte> nav = file.nav_map ? file.nav_map->serialize() : std::vector<std::byte>{};
    w.write_u64(nav.size());
    if (!nav.empty()) w.write_bytes(nav.data(), nav.size());
    return w.bytes();
}

std::optional<MapFile> deserialize_map_file(std::span<const std::byte> bytes) {
    core::serialization::SafeByteReader r(bytes);
    if (r.read_pod<std::uint32_t>() != kFileMagic || r.read_pod<std::uint32_t>() != kFileFormat) return std::nullopt;
    const std::span<const std::byte> content = read_part(r);
    const std::span<const std::byte> nav = read_part(r);
    if (!r.good() || !r.at_end()) return std::nullopt;
    std::optional<MapDef> map = deserialize_map(content);
    if (!map) return std::nullopt;
    MapFile file{std::move(*map), nullptr};
    if (!nav.empty()) {
        file.nav_map = nav::NavMap::deserialize(nav);
        if (file.nav_map == nullptr) return std::nullopt;
    }
    return file;
}

bool save_map_file(const std::filesystem::path& path, const MapFile& file) {
    const std::vector<std::byte> bytes = serialize_map_file(file);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(f);
}

std::optional<MapFile> load_map_file(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return std::nullopt;
    const std::vector<char> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::vector<std::byte> bytes(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) bytes[i] = static_cast<std::byte>(raw[i]);
    return deserialize_map_file(bytes);
}

}  // namespace thalassa::sim
