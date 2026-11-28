// Oracles.h -- Windows' own DES, Base64 and DPAPI, used as outside oracles.
//
// A decoder tested only against its author's model of the format passes with a
// wrong constant. That is how S-F1 shipped. These wrappers give a test an
// implementation the repo does not own:
//
//   DesEcb               CNG BCRYPT_DES_ALGORITHM in ECB mode, one 8-byte block
//   Base64Decode/Encode  CryptStringToBinaryA and CryptBinaryToStringA
//   SealRdpPasswordHex   CryptProtectData of a UTF-16 password with no
//                        terminator and description "psw", as mstsc stores the
//                        password of an .rdp file, returned as uppercase hex
//   Unseal               CryptUnprotectData, to read such a blob back
//
// Only invented values may pass through them. The DPAPI calls are bound to the
// current user, so a sealed blob is useless anywhere else.
#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <dpapi.h>
#include <wincrypt.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "crypt32.lib")

namespace rews::oracle
{
    namespace detail
    {
        struct AlgCloser
        {
            void operator()(BCRYPT_ALG_HANDLE h) const noexcept { ::BCryptCloseAlgorithmProvider(h, 0); }
        };
        struct KeyCloser
        {
            void operator()(BCRYPT_KEY_HANDLE h) const noexcept { ::BCryptDestroyKey(h); }
        };
        using UniqueAlg = std::unique_ptr<void, AlgCloser>;
        using UniqueKey = std::unique_ptr<void, KeyCloser>;

        // Frees a DPAPI output blob after wiping it.
        struct BlobGuard
        {
            DATA_BLOB blob{};
            BlobGuard() = default;
            BlobGuard(const BlobGuard&) = delete;
            BlobGuard& operator=(const BlobGuard&) = delete;
            ~BlobGuard()
            {
                if (blob.pbData != nullptr)
                {
                    ::SecureZeroMemory(blob.pbData, blob.cbData);
                    ::LocalFree(blob.pbData);
                }
            }
        };
    }

    [[nodiscard]] inline bool DesEcb(const uint8_t key[8], const uint8_t in[8], uint8_t out[8], bool decrypt)
    {
        BCRYPT_ALG_HANDLE rawAlg = nullptr;
        if (!BCRYPT_SUCCESS(::BCryptOpenAlgorithmProvider(&rawAlg, BCRYPT_DES_ALGORITHM, nullptr, 0)))
        {
            return false;
        }
        const detail::UniqueAlg alg(rawAlg);
        wchar_t mode[] = BCRYPT_CHAIN_MODE_ECB;
        if (!BCRYPT_SUCCESS(::BCryptSetProperty(alg.get(), BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(mode), sizeof(mode), 0)))
        {
            return false;
        }
        BCRYPT_KEY_HANDLE rawKey = nullptr;
        uint8_t keyCopy[8] = {};
        std::copy(key, key + 8, keyCopy);
        if (!BCRYPT_SUCCESS(::BCryptGenerateSymmetricKey(alg.get(), &rawKey, nullptr, 0, keyCopy, 8, 0)))
        {
            return false;
        }
        const detail::UniqueKey k(rawKey);
        uint8_t inCopy[8] = {};
        std::copy(in, in + 8, inCopy);
        ULONG got = 0;
        const NTSTATUS st = decrypt ? ::BCryptDecrypt(k.get(), inCopy, 8, nullptr, nullptr, 0, out, 8, &got, 0)
                                    : ::BCryptEncrypt(k.get(), inCopy, 8, nullptr, nullptr, 0, out, 8, &got, 0);
        return BCRYPT_SUCCESS(st) && got == 8;
    }

    // false when the OS decoder rejects the input.
    [[nodiscard]] inline bool Base64Decode(std::string_view in, std::string& out)
    {
        DWORD n = 0;
        if (!::CryptStringToBinaryA(in.data(), static_cast<DWORD>(in.size()), CRYPT_STRING_BASE64, nullptr, &n, nullptr, nullptr))
        {
            return false;
        }
        out.assign(n, '\0');
        if (!::CryptStringToBinaryA(in.data(), static_cast<DWORD>(in.size()), CRYPT_STRING_BASE64,
                                    reinterpret_cast<BYTE*>(out.data()), &n, nullptr, nullptr))
        {
            return false;
        }
        out.resize(n);
        return true;
    }

    // Canonical encoding with padding and no line breaks. Empty on failure or empty input.
    [[nodiscard]] inline std::string Base64Encode(std::string_view raw)
    {
        if (raw.empty())
        {
            return {};
        }
        const auto* p = reinterpret_cast<const BYTE*>(raw.data());
        const DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
        DWORD n = 0;
        if (!::CryptBinaryToStringA(p, static_cast<DWORD>(raw.size()), flags, nullptr, &n))
        {
            return {};
        }
        std::string s(n, '\0');
        if (!::CryptBinaryToStringA(p, static_cast<DWORD>(raw.size()), flags, s.data(), &n))
        {
            return {};
        }
        s.resize(n);
        return s;
    }

    [[nodiscard]] inline std::wstring SealRdpPasswordHex(std::wstring_view password)
    {
        DATA_BLOB in{static_cast<DWORD>(password.size() * sizeof(wchar_t)),
                     reinterpret_cast<BYTE*>(const_cast<wchar_t*>(password.data()))};
        detail::BlobGuard out;
        if (!::CryptProtectData(&in, L"psw", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out.blob))
        {
            return {};
        }
        std::wstring hex;
        hex.reserve(out.blob.cbData * 2);
        constexpr wchar_t kDigits[] = L"0123456789ABCDEF";
        for (DWORD i = 0; i < out.blob.cbData; ++i)
        {
            hex += kDigits[out.blob.pbData[i] >> 4];
            hex += kDigits[out.blob.pbData[i] & 0x0F];
        }
        return hex;
    }

    // description receives the stored description when not null.
    [[nodiscard]] inline bool Unseal(std::span<const uint8_t> blob, std::vector<uint8_t>& plain, std::wstring* description = nullptr)
    {
        DATA_BLOB in{static_cast<DWORD>(blob.size()), const_cast<BYTE*>(blob.data())};
        detail::BlobGuard out;
        LPWSTR desc = nullptr;
        if (!::CryptUnprotectData(&in, &desc, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out.blob))
        {
            return false;
        }
        if (desc != nullptr)
        {
            if (description != nullptr)
            {
                *description = desc;
            }
            ::LocalFree(desc);
        }
        plain.assign(out.blob.pbData, out.blob.pbData + out.blob.cbData);
        return true;
    }
}
