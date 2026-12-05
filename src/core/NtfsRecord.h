#pragma once

// The parts of an NTFS FILE record that the MFT reader (Ntfs.cpp) and the
// bulk reader (NtfsBulk.cpp) read the same way: the attribute walk, and the
// little-endian loads it makes. One copy, kept in step here.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ws::ntfs::record {

template <typename T> T load(const std::byte* p) noexcept
{
    T v;
    std::memcpy(&v, p, sizeof v);
    return v;
}

// File record layout (offsets into the record).
constexpr std::size_t kFirstAttribute = 0x14;
constexpr std::size_t kBytesInUse = 0x18;
constexpr std::uint32_t kEndOfAttributes = 0xFFFF'FFFF;

// Calls f(type, header, length) for each attribute of a fixed-up record.
template <typename F> bool forEachAttribute(const std::byte* data, std::size_t size, F&& f)
{
    const std::size_t used = std::min<std::size_t>(load<std::uint32_t>(data + kBytesInUse), size);
    std::size_t pos = load<std::uint16_t>(data + kFirstAttribute);
    while (pos + 4 <= used) {
        const auto type = load<std::uint32_t>(data + pos);
        if (type == kEndOfAttributes)
            break;
        const auto length = pos + 8 <= used ? load<std::uint32_t>(data + pos + 4) : 0;
        if (length < 16 || length > used - pos)
            return false;
        f(type, data + pos, static_cast<std::size_t>(length));
        pos += length;
    }
    return true;
}

} // namespace ws::ntfs::record
