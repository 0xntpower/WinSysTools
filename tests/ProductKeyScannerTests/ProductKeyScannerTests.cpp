// ProductKeyScannerTests -- the base-24 decoder, the blob dispatch and the seven exports.
//
// Lifted from the 3A proof of concept. The shipped Decoder.cpp and Export.cpp are
// compiled unchanged. The outside answer is an encoder written here from the
// public base-24 DigitalProductId description, run in the opposite direction from
// the tool's decoder. Key strings are generated at run time, the only literal keys
// are the two synthetic self-test vectors and Microsoft's published KMS client key
// for Windows 10/11 Pro for Workstations, all on tests\allowed-keys.sha256. The
// scanner itself is not compiled here: it reads this machine's registry.
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "GuardedBuffer.h"
#include "TempDir.h"
#include "ProductKeyScanner/Columns.h"
#include "ProductKeyScanner/Decoder.h"
#include "ProductKeyScanner/Export.h"

namespace
{
    constexpr char kAlpha[] = "BCDFGHJKMPQRTVWXY2346789";

    // 25 base-24 digits, most significant first, into a 15-byte little-endian number.
    void Encode(const std::vector<int>& digits, uint8_t region[15])
    {
        std::memset(region, 0, 15);
        for (const int d : digits)
        {
            unsigned carry = static_cast<unsigned>(d);
            for (int i = 0; i < 15; ++i)
            {
                const unsigned v = region[i] * 24u + carry;
                region[i] = static_cast<uint8_t>(v & 0xFF);
                carry = v >> 8;
            }
        }
    }

    // A dashed key to its region. A key holding N is the Windows 8 form: the N is
    // taken out, its position becomes the most significant digit, and bit 3 of the
    // last byte is set. Returns false for a symbol outside the alphabet.
    [[nodiscard]] bool EncodeKey(const std::string& dashed, uint8_t region[15])
    {
        std::string bare;
        for (const char c : dashed)
        {
            if (c != '-')
            {
                bare += c;
            }
        }
        const size_t n = bare.find('N');
        std::vector<int> digits;
        if (n != std::string::npos)
        {
            digits.push_back(static_cast<int>(n));
            bare.erase(n, 1);
        }
        for (const char c : bare)
        {
            const char* p = std::strchr(kAlpha, c);
            if (p == nullptr || c == '\0')
            {
                return false;
            }
            digits.push_back(static_cast<int>(p - kAlpha));
        }
        Encode(digits, region);
        if (n != std::string::npos)
        {
            region[14] |= 8;
        }
        return true;
    }

    [[nodiscard]] std::wstring Dashed(const std::string& k)
    {
        std::wstring w;
        for (size_t i = 0; i < k.size(); ++i)
        {
            if (i && i % 5 == 0)
            {
                w += L'-';
            }
            w += static_cast<wchar_t>(k[i]);
        }
        return w;
    }

    [[nodiscard]] std::wstring Wide(const std::string& s)
    {
        return std::wstring(s.begin(), s.end());
    }

    void Decoder()
    {
        // Self-test vectors, copied from ProductKeyScanner.cpp.
        const uint8_t v1[15] = {0x3b, 0x35, 0x72, 0xd4, 0xc9, 0x3e};
        const uint8_t v2[15] = {0x9f, 0x56, 0x7d, 0x2d, 0x52, 0xcf, 0x16, 0, 0, 0, 0, 0, 0, 0, 0x08};
        CHECK(DecodeProductKeyRegion(v1) == L"BBBBB-BBBBB-BBBBC-DFGHJ-KMPQR");
        CHECK(DecodeProductKeyRegion(v2) == L"NBBBB-BBBBB-BBBGH-JKMPQ-RTVWX");
        uint8_t enc[15] = {};
        CHECK(EncodeKey("BBBBB-BBBBB-BBBBC-DFGHJ-KMPQR", enc) && std::memcmp(enc, v1, 15) == 0);
        CHECK(EncodeKey("NBBBB-BBBBB-BBBGH-JKMPQ-RTVWX", enc) && std::memcmp(enc, v2, 15) == 0);
        const uint8_t zero[15] = {};
        CHECK(DecodeProductKeyRegion(zero).empty());

        // A published Microsoft generic key (KMS client setup key, Windows 10/11 Pro
        // for Workstations) through every blob layout the dispatch knows.
        const std::string gvlk = "NRG8B-VKK3Q-CXVCJ-9G2XF-6Q84J";
        uint8_t region[15] = {};
        CHECK(EncodeKey(gvlk, region));
        CHECK(DecodeProductKeyRegion(region) == Wide(gvlk));
        std::vector<uint8_t> id4(1272, 0xA5);               // DigitalProductId4, region at 808
        std::memcpy(id4.data() + 808, region, 15);
        CHECK(DecodeProductKeyBlob(id4.data(), id4.size()) == Wide(gvlk));
        std::vector<uint8_t> id(0xA4, 0x5A);                // DigitalProductId, region at 52
        std::memcpy(id.data() + 52, region, 15);
        CHECK(DecodeProductKeyBlob(id.data(), id.size()) == Wide(gvlk));
        uint8_t bare[16] = {};                               // the bare 16-byte form, region at 0
        std::memcpy(bare, region, 15);
        CHECK(DecodeProductKeyBlob(bare, sizeof(bare)) == Wide(gvlk));

        // F0c-4: every size the dispatch rejects, around each boundary.
        std::vector<uint8_t> blob(0x400, 0);
        std::memcpy(blob.data() + 52, v1, 15);
        for (const size_t n : {size_t{0}, size_t{1}, size_t{15}, size_t{17}, size_t{0x43}})
        {
            CHECK(DecodeProductKeyBlob(blob.data(), n).empty());
        }
        CHECK(DecodeProductKeyBlob(nullptr, 0).empty());
        CHECK(DecodeProductKeyBlob(blob.data(), 0x44) == L"BBBBB-BBBBB-BBBBC-DFGHJ-KMPQR");
        CHECK(DecodeProductKeyBlob(blob.data(), 0x337) == L"BBBBB-BBBBB-BBBBC-DFGHJ-KMPQR");
        CHECK(DecodeProductKeyBlob(blob.data(), 0x338).empty()); // region moves to 808, zero there
        std::memcpy(blob.data() + 808, v2, 15);
        CHECK(DecodeProductKeyBlob(blob.data(), 0x338) == L"NBBBB-BBBBB-BBBGH-JKMPQ-RTVWX");
        CHECK(DecodeProductKeyBlob(v1, 16) == L"BBBBB-BBBBB-BBBBC-DFGHJ-KMPQR");

        // Property test: the independent encoder and the tool's decoder agree.
        std::mt19937 rng(7);
        int classicOk = 0;
        int win8Ok = 0;
        constexpr int kRounds = 3000;
        for (int n = 0; n < kRounds; ++n)
        {
            std::vector<int> d(25);
            std::string key;
            for (int& x : d)
            {
                x = static_cast<int>(rng() % 24);
                key += kAlpha[x];
            }
            uint8_t r[15];
            Encode(d, r);
            if ((r[14] & 8) == 0 && std::any_of(r, r + 15, [](uint8_t b) { return b != 0; }))
            {
                classicOk += DecodeProductKeyRegion(r) == Dashed(key) ? 1 : 0;
            }
            else
            {
                ++classicOk; // all-zero or flag-bit collisions are not classic keys
            }

            const int p = static_cast<int>(rng() % 24);
            std::vector<int> e(25);
            e[0] = p;
            std::string rest;
            for (int i = 1; i < 25; ++i)
            {
                e[i] = static_cast<int>(rng() % 24);
                rest += kAlpha[e[i]];
            }
            Encode(e, r);
            r[14] |= 8;
            const std::string w8 = rest.substr(0, static_cast<size_t>(p)) + "N" + rest.substr(static_cast<size_t>(p));
            win8Ok += DecodeProductKeyRegion(r) == Dashed(w8) ? 1 : 0;
        }
        CHECK(classicOk == kRounds);
        CHECK(win8Ok == kRounds);

        // Hostile: every blob size from 0 to 0x400 on a buffer that ends at a no-access page.
        for (size_t n = 0; n <= 0x400; ++n)
        {
            std::vector<unsigned char> bytes(n);
            for (auto& b : bytes)
            {
                b = static_cast<unsigned char>(rng());
            }
            const rews::test::GuardedBuffer g(bytes);
            const std::wstring k = DecodeProductKeyBlob(g.data(), g.size());
            CHECK(k.empty() || k.size() == 29);
        }
    }

    [[nodiscard]] std::wstring Utf8ToWide(const std::string& s)
    {
        const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
        if (n > 0)
        {
            static_cast<void>(::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n));
        }
        return w;
    }

    void Exports()
    {
        std::vector<int> cols;
        for (int c = 0; c < kColumnCount; ++c)
        {
            cols.push_back(c);
        }
        std::vector<ProductKeyRecord> rows;
        for (const std::wstring& s : rews::exports::kHostile)
        {
            ProductKeyRecord r;
            r.productId = r.productKey = r.productName = r.scanType = r.registryKey = r.registryValue = r.modifiedTime = s;
            rows.push_back(r);
        }
        for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        {
            const std::string bytes = EncodeReport(rows, cols, f);
            CHECK(bytes.rfind("\xEF\xBB\xBF", 0) == 0);
            CHECK(!rews::exports::HasRawMarkup(bytes));
        }
        std::wstring why;
        CHECK(rews::exports::XmlParsesStrictly(EncodeReport(rows, cols, ExportFormat::Xml), &why));
        if (!why.empty())
        {
            NOTE("xml: %ls", why.c_str());
        }
        const std::string json = EncodeReport(rows, cols, ExportFormat::Json);
        CHECK(rews::exports::JsonParsesStrictly(Utf8ToWide(json.substr(3))));
        CHECK(rews::exports::JsonParsesStrictly(Utf8ToWide(EncodeReport({}, cols, ExportFormat::Json).substr(3))));
        CHECK(json.find("\\u0001\\u0008\\u001F") != std::string::npos);

        // The text format writes whole lines, past the old 1,024-character buffer.
        ProductKeyRecord longRow;
        longRow.productName = std::wstring(3000, L'n');
        const std::string text = EncodeReport({longRow}, {2}, ExportFormat::Text);
        CHECK(text.find(std::string(3000, 'n') + "\r\n") != std::string::npos);

        // The comma and tab formats with and without the header line.
        ProductKeyRecord one;
        one.productId = L"a,b";
        CHECK(EncodeReport({one}, {0}, ExportFormat::Csv) == "\xEF\xBB\xBF\"a,b\"\r\n");
        CHECK(EncodeReport({one}, {0}, ExportFormat::Csv, ExportOptions{true}) == "\xEF\xBB\xBFProduct ID\r\n\"a,b\"\r\n");

        // WriteReport writes those bytes and reports a path it cannot open.
        const rews::test::TempDir dir;
        const std::filesystem::path p = dir.path() / L"r.xml";
        CHECK(WriteReport(p.wstring(), rows, cols, ExportFormat::Xml));
        const std::vector<unsigned char> written = rews::test::ReadAll(p);
        CHECK(std::string(written.begin(), written.end()) == EncodeReport(rows, cols, ExportFormat::Xml));
        CHECK(!WriteReport(dir.path().wstring(), rows, cols, ExportFormat::Tab));
    }
}

int main()
{
    Decoder();
    Exports();
    return rews::test::Report("ProductKeyScannerTests");
}
