// GroupDir.h -- a bounded view of one RT_GROUP_ICON or RT_GROUP_CURSOR directory.
//
// Trust contract: the input is any PE file the user points at. Counts and sizes
// read from RT_GROUP_ICON and RT_GROUP_CURSOR are untrusted. The entry count is
// cut to the entries that fit in the size SizeofResource reports, and every
// field is read through rews::ByteReader (S-M1, B-H2). A well-formed group reads
// exactly as before, a malformed one lists fewer images.
//
// Layout (byte sizes in parentheses):
//   GRPICONDIR      = reserved(2), type(2), count(2), then entries
//   GRPICONDIRENTRY = w(1), h(1), colorCount(1), reserved(1), planes(2),
//                     bitCount(2), bytesInRes(4), id(2)          14 bytes
//   A cursor entry keeps width and height as two WORDs in the first 4 bytes.
#pragma once
#include <windows.h>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <optional>
#include <span>
#include <vector>
#include "../common/ByteReader.h"

inline constexpr size_t kGroupHeaderBytes = 6;
inline constexpr size_t kGroupEntryBytes = 14;
inline constexpr size_t kGroupCountOffset = 4;

// The bytes of one resource, sized by SizeofResource, or nullopt when the
// resource is missing or cannot be loaded.
[[nodiscard]] inline std::optional<rews::ByteReader> LockResourceBytes(HMODULE hModule, const wchar_t* name,
                                                                       const wchar_t* type)
{
    const HRSRC hRes = ::FindResourceW(hModule, name, type);
    if (hRes == nullptr)
    {
        return std::nullopt;
    }
    const DWORD size = ::SizeofResource(hModule, hRes);
    const HGLOBAL hData = ::LoadResource(hModule, hRes);
    const void* const data = hData != nullptr ? ::LockResource(hData) : nullptr;
    if (data == nullptr)
    {
        return std::nullopt;
    }
    return rews::ByteReader(data, size);
}

class GroupDir
{
public:
    GroupDir() = default;

    explicit GroupDir(rews::ByteReader bytes) : bytes_(bytes)
    {
        if (const auto declared = bytes_.At<WORD>(kGroupCountOffset))
        {
            // At<WORD>(4) succeeded, so the buffer holds the 6-byte header.
            const size_t fit = (bytes_.Size() - kGroupHeaderBytes) / kGroupEntryBytes;
            count_ = static_cast<WORD>(std::min<size_t>(*declared, fit));
            valid_ = true;
        }
    }

    explicit GroupDir(const std::optional<rews::ByteReader>& bytes) : GroupDir(bytes.value_or(rews::ByteReader{})) {}

    // False when the resource is shorter than the 6-byte header.
    [[nodiscard]] bool valid() const noexcept { return valid_; }

    // The entries that fit in the resource, at most the declared count.
    [[nodiscard]] WORD count() const noexcept { return count_; }

    // A field of entry i. i must be below count(), off + sizeof(T) at most 14.
    template <class T>
    [[nodiscard]] T Field(WORD i, size_t off) const noexcept
    {
        return bytes_.At<T>(kGroupHeaderBytes + kGroupEntryBytes * i + off).value_or(T{});
    }

    // The 14 raw bytes of entry i (i below count()).
    [[nodiscard]] std::span<const std::byte> Entry(WORD i) const noexcept
    {
        return bytes_.Slice(kGroupHeaderBytes + kGroupEntryBytes * i, kGroupEntryBytes).value_or(std::span<const std::byte>{});
    }

    [[nodiscard]] WORD MemberId(WORD i) const noexcept { return Field<WORD>(i, 12); }
    [[nodiscard]] DWORD BytesInRes(WORD i) const noexcept { return Field<DWORD>(i, 8); }

    // Sum of every entry's bytesInRes (the Total Size column, sub_4014A4).
    [[nodiscard]] unsigned TotalSize() const noexcept
    {
        unsigned total = 0;
        for (WORD i = 0; i < count_; ++i)
        {
            total += BytesInRes(i);
        }
        return total;
    }

    // sub_401610: does the group hold an image of width w, height h and bit
    // count bits? 0 means any.
    [[nodiscard]] bool Matches(int w, int h, int bits) const noexcept
    {
        for (WORD i = 0; i < count_; ++i)
        {
            const int ew = Field<BYTE>(i, 0);
            const int eh = Field<BYTE>(i, 1);
            const int eb = Field<WORD>(i, 6);
            if ((w == 0 || ew == w) && (h == 0 || eh == h) && (bits == 0 || eb == bits))
            {
                return true;
            }
        }
        return false;
    }

    // A copy of the directory holding only the entries that fit, with its count
    // field set to match, for APIs such as LookupIconIdFromDirectoryEx that take
    // a directory without its size.
    [[nodiscard]] std::vector<BYTE> BoundedCopy() const
    {
        std::vector<BYTE> out;
        if (!valid_)
        {
            return out;
        }
        const auto used = bytes_.Slice(0, kGroupHeaderBytes + kGroupEntryBytes * count_);
        if (!used)
        {
            return out;
        }
        out.resize(used->size());
        std::memcpy(out.data(), used->data(), used->size());
        std::memcpy(out.data() + kGroupCountOffset, &count_, sizeof(count_));
        return out;
    }

private:
    rews::ByteReader bytes_;
    WORD count_ = 0;
    bool valid_ = false;
};
