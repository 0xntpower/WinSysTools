// Decoder.cpp -- base-24 DigitalProductId decode plus the Windows 8+ variant.
// Faithful port of sub_14000FB8C and the blob dispatch in sub_14000FE18.
#include "Decoder.h"
#include "../common/ByteReader.h"
#include <array>
#include <cstring>

namespace
{
    // The 24-symbol alphabet strcpy'd on the stack in sub_14000FB8C.
    constexpr char kAlphabet[] = "BCDFGHJKMPQRTVWXY2346789";  // 24 symbols
    constexpr size_t kRegionBytes = 15;
    constexpr int kSymbols = 24;            // a key holds 25 digits, the Win8 path keeps 24 of them
    constexpr int kDashedLength = 29;       // five groups of five and four dashes

    // Region offsets of the blob dispatch in sub_14000FE18.
    constexpr size_t kProductId4Bytes = 0x338;  // DigitalProductId4 and larger
    constexpr size_t kProductId4Region = 808;
    constexpr size_t kBareRegionBytes = 16;     // a bare region with one trailing byte
    constexpr size_t kProductIdBytes = 0x44;    // DigitalProductId
    constexpr size_t kProductIdRegion = 52;

    std::wstring widen(const std::string& s)
    {
        std::wstring w;
        w.reserve(s.size());
        for (const char c : s) w += static_cast<wchar_t>(static_cast<unsigned char>(c));
        return w;
    }
}

std::wstring DecodeProductKeyRegion(const uint8_t region[15])
{
    std::array<uint8_t, kRegionBytes> key{};
    std::memcpy(key.data(), region, kRegionBytes);
    if (key == std::array<uint8_t, kRegionBytes>{})
        return {};  // no key stored (sub_14000FB8C returns 0)

    // Windows 8+ detection: bit 3 of the last key byte. When set, clear it and
    // fold in (byte >> 1) & 0x78, then re-insert an 'N' after decoding.
    const bool isWin8 = (key[14] & 8) != 0;
    if (isWin8)
        key[14] = static_cast<uint8_t>((key[14] & 0xF7) | ((key[14] >> 1) & 0x78));

    std::string out(kDashedLength, '\0');  // the 29-char dashed key (a2 in the original)
    std::string src;                       // the dashless digits the Win8 path keeps, most significant first
    src.reserve(kSymbols);
    int lastRem = 0;                       // v6: remainder of the final (most significant) digit
    int counter = 29;                      // v10: paired with the output position for dash spacing
    int digits = 0;

    for (int outPos = kDashedLength - 1; outPos >= 0; --outPos, --counter)
    {
        if (counter % 6 == 0)
        {
            out[static_cast<size_t>(outPos)] = '-';
            continue;
        }

        // Divide the 15-byte big-endian-of-little number by 24, low byte first.
        unsigned rem = 0;
        for (int i = 14; i >= 0; --i)
        {
            const unsigned acc = static_cast<unsigned>(key[static_cast<size_t>(i)]) | (rem << 8);
            key[static_cast<size_t>(i)] = static_cast<uint8_t>(acc / 24);
            rem = acc % 24;
        }

        // The original fills its accumulator backwards from index 23. Its 25th
        // write lands at index -1 and is discarded, so only 24 digits are kept.
        if (isWin8 && digits < kSymbols)
            src.insert(src.begin(), kAlphabet[rem]);
        ++digits;
        lastRem = static_cast<int>(rem);
        out[static_cast<size_t>(outPos)] = kAlphabet[rem];
    }

    if (isWin8)
    {
        // Insert 'N' at position lastRem (always under 24), giving 25 symbols, then
        // regroup into five dash-separated groups of five.
        std::string merged = src;
        merged.insert(static_cast<size_t>(lastRem), 1, 'N');
        out.clear();
        for (size_t g = 0; g < 5; ++g)
        {
            if (g) out += '-';
            out += merged.substr(g * 5, 5);
        }
    }

    return widen(out);
}

std::wstring DecodeProductKeyBlob(const uint8_t* blob, size_t size)
{
    // Region dispatch from sub_14000FE18: a DigitalProductId blob (>= 0x44 bytes)
    // keeps the 15-byte region at offset 52, a DigitalProductId4 blob (>= 0x338)
    // keeps it at offset 808, and a bare 16-byte blob keeps it at offset 0.
    size_t off = 0;
    if (size >= kProductId4Bytes)
        off = kProductId4Region;
    else if (size == kBareRegionBytes)
        off = 0;
    else if (size >= kProductIdBytes)
        off = kProductIdRegion;
    else
        return {};

    const rews::ByteReader reader(blob, size);
    const auto region = reader.Slice(off, kRegionBytes);
    if (!region)
        return {};
    return DecodeProductKeyRegion(reinterpret_cast<const uint8_t*>(region->data()));
}
