// Signature.h -- Authenticode verification and version-info lookup.
//
// Verifier::Query reads the image's version info (FileDescription, CompanyName,
// FileVersion) and runs WinVerifyTrust with WINTRUST_ACTION_GENERIC_VERIFY_V2
// over the file, then over the security catalog that vouches for it when the
// file carries no embedded signature. This runs on a background worker,
// exactly as the original defers verification off the UI thread.
//
// One Verifier per worker holds one SHA-256 catalog admin context, so a scan of
// a thousand Windows images acquires it once (2B.A-M2). The catalog's signer is
// read from the verify itself, so no catalog is parsed a second time.
//
// The signer name comes from the verified state itself through
// WTHelperProvDataFromStateData and WTHelperGetProvSignerFromChain, the calls the
// original imports, instead of re-opening the file by path afterwards (S-L32).
// Revocation is checked across the whole chain from the local cache only, so no
// verify reaches the network. A certificate the cache shows as revoked fails the
// verify. A chain whose revocation status is simply not cached still counts as
// verified, as it did before.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <softpub.h>
#include <wintrust.h>
#include <wincrypt.h>
#include <mscat.h>
#include <bcrypt.h>
#include <string>
#include <vector>

#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "version.lib")

#include "AutorunEntry.h"
#include "../common/Format.h"
#include "../common/UniqueHandle.h"

namespace ar::sig
{
    struct Info
    {
        SigState state = SigState::NotVerified;
        std::wstring signer;
        std::wstring description;
        std::wstring company;
        std::wstring version;
    };

    inline std::wstring VerString(const unsigned char* block, const std::wstring& lang, const wchar_t* field)
    {
        const std::wstring sub = rews::FormatW(L"\\StringFileInfo\\%s\\%s", lang.c_str(), field);
        void* p = nullptr;
        UINT n = 0;
        if (::VerQueryValueW(block, sub.c_str(), &p, &n) && p && n)
        {
            return std::wstring(static_cast<wchar_t*>(p), n ? n - 1 : 0);
        }
        return {};
    }

    inline void ReadVersionInfo(const std::wstring& path, Info& out)
    {
        DWORD handle = 0;
        const DWORD size = ::GetFileVersionInfoSizeW(path.c_str(), &handle);
        if (size == 0)
        {
            return;
        }
        std::wstring buf;
        buf.resize((size + 1) / sizeof(wchar_t) + 1);
        if (!::GetFileVersionInfoW(path.c_str(), 0, size, buf.data()))
        {
            return;
        }
        const auto* block = reinterpret_cast<const unsigned char*>(buf.data());

        // Pick the first translation, then fall back to the common US-English
        // and Unicode code-page pairings when no translation table is present.
        struct LangCp
        {
            WORD lang;
            WORD cp;
        } pair{0x0409, 0x04B0};
        void* tp = nullptr;
        UINT tn = 0;
        if (::VerQueryValueW(block, L"\\VarFileInfo\\Translation", &tp, &tn) && tp && tn >= sizeof(LangCp))
        {
            pair = *static_cast<LangCp*>(tp);
        }
        const std::wstring lang = rews::FormatW(L"%04x%04x", pair.lang, pair.cp);

        out.description = VerString(block, lang, L"FileDescription");
        out.company = VerString(block, lang, L"CompanyName");
        out.version = VerString(block, lang, L"FileVersion");
        if (out.description.empty())
        {
            out.description = VerString(block, L"040904B0", L"FileDescription");
        }
        if (out.company.empty())
        {
            out.company = VerString(block, L"040904B0", L"CompanyName");
        }
    }

    // A verify result that counts as trusted. Revocation that could not be
    // checked from the cache is not a failure, a revoked certificate is.
    [[nodiscard]] inline bool Trusted(LONG r)
    {
        return r == ERROR_SUCCESS || r == static_cast<LONG>(CERT_E_REVOCATION_FAILURE) ||
               r == static_cast<LONG>(CRYPT_E_REVOCATION_OFFLINE) || r == static_cast<LONG>(CRYPT_E_NO_REVOCATION_CHECK);
    }

    // The signer's simple display name, read from the state of a verify that
    // has not been closed yet.
    [[nodiscard]] inline std::wstring SignerFromState(HANDLE state)
    {
        CRYPT_PROVIDER_DATA* prov = ::WTHelperProvDataFromStateData(state);
        if (!prov)
        {
            return {};
        }
        CRYPT_PROVIDER_SGNR* sgnr = ::WTHelperGetProvSignerFromChain(prov, 0, FALSE, 0);
        if (!sgnr || sgnr->csCertChain == 0 || !sgnr->pasCertChain || !sgnr->pasCertChain[0].pCert)
        {
            return {};
        }
        PCCERT_CONTEXT cert = sgnr->pasCertChain[0].pCert;
        const DWORD n = ::CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, nullptr, 0);
        if (n <= 1)
        {
            return {};
        }
        std::wstring name(n, L'\0');
        const DWORD got = ::CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, name.data(), n);
        name.resize(got > 0 ? got - 1 : 0);
        return name;
    }

    // Run one verify, read the signer while the state is open, then close it.
    [[nodiscard]] inline bool RunVerify(WINTRUST_DATA& wd, std::wstring& signer)
    {
        wd.cbStruct = sizeof(wd);
        wd.dwUIChoice = WTD_UI_NONE;
        wd.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
        wd.dwStateAction = WTD_STATEACTION_VERIFY;
        wd.dwProvFlags = WTD_SAFER_FLAG | WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT;
        GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
        const LONG r = ::WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wd);
        const bool ok = Trusted(r);
        if (ok)
        {
            signer = SignerFromState(wd.hWVTStateData);
        }
        wd.dwStateAction = WTD_STATEACTION_CLOSE;
        static_cast<void>(::WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wd));
        return ok;
    }

    // Verify an embedded Authenticode signature on the file itself.
    [[nodiscard]] inline bool VerifyEmbedded(const std::wstring& path, std::wstring& signer)
    {
        WINTRUST_FILE_INFO fi{};
        fi.cbStruct = sizeof(fi);
        fi.pcwszFilePath = path.c_str();
        WINTRUST_DATA wd{};
        wd.dwUnionChoice = WTD_CHOICE_FILE;
        wd.pFile = &fi;
        return RunVerify(wd, signer);
    }

    // One per worker thread. Not shared between threads.
    class Verifier
    {
      public:
        Verifier()
        {
            // Modern Windows catalogs hash with SHA-256, so the SHA-256 context is
            // used through CryptCATAdminAcquireContext2. The legacy SHA-1 path would
            // miss every current OS catalog and leave Windows images unverified.
            if (!::CryptCATAdminAcquireContext2(&m_admin, nullptr, BCRYPT_SHA256_ALGORITHM, nullptr, 0))
            {
                m_admin = nullptr;
            }
        }

        ~Verifier()
        {
            if (m_admin)
            {
                ::CryptCATAdminReleaseContext(m_admin, 0);
            }
        }

        Verifier(const Verifier&) = delete;
        Verifier& operator=(const Verifier&) = delete;

        [[nodiscard]] Info Query(const std::wstring& path)
        {
            Info out;
            if (path.empty())
            {
                return out;
            }
            ReadVersionInfo(path, out);
            if (VerifyEmbedded(path, out.signer) || VerifyCatalog(path, out.signer))
            {
                out.state = SigState::Verified;
            }
            else
            {
                out.signer.clear();
                out.state = SigState::NotVerified;
            }
            return out;
        }

      private:
        HCATADMIN m_admin = nullptr;

        // Many Windows components carry no embedded signature and are trusted
        // through a security catalog instead. Hash the file, find the catalog that
        // vouches for it and verify through WTD_CHOICE_CATALOG, matching how the
        // original reports these images as verified.
        [[nodiscard]] bool VerifyCatalog(const std::wstring& path, std::wstring& signer)
        {
            if (!m_admin)
            {
                return false;
            }
            const rews::UniqueFile file(::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (!file)
            {
                return false;
            }
            DWORD hashLen = 0;
            static_cast<void>(::CryptCATAdminCalcHashFromFileHandle2(m_admin, file.get(), &hashLen, nullptr, 0));
            if (hashLen == 0)
            {
                return false;
            }
            std::vector<BYTE> hash(hashLen);
            if (!::CryptCATAdminCalcHashFromFileHandle2(m_admin, file.get(), &hashLen, hash.data(), 0))
            {
                return false;
            }
            HCATINFO cat = ::CryptCATAdminEnumCatalogFromHash(m_admin, hash.data(), hashLen, 0, nullptr);
            if (!cat)
            {
                return false;
            }
            bool ok = false;
            CATALOG_INFO ci{};
            ci.cbStruct = sizeof(ci);
            if (::CryptCATCatalogInfoFromContext(cat, &ci, 0))
            {
                std::wstring tag;
                tag.reserve(static_cast<size_t>(hashLen) * 2);
                for (DWORD i = 0; i < hashLen; ++i)
                {
                    tag += rews::FormatW(L"%02X", hash[i]);
                }
                WINTRUST_CATALOG_INFO wci{};
                wci.cbStruct = sizeof(wci);
                wci.pcwszCatalogFilePath = ci.wszCatalogFile;
                wci.pcwszMemberFilePath = path.c_str();
                wci.pcwszMemberTag = tag.c_str();
                wci.hMemberFile = file.get();
                wci.pbCalculatedFileHash = hash.data();
                wci.cbCalculatedFileHash = hashLen;
                // The admin context carries the SHA-256 algorithm, so WinVerifyTrust
                // hashes the member the same way the catalog did. Without it the
                // verify defaults to SHA-1 and fails with TRUST_E_NOSIGNATURE.
                wci.hCatAdmin = m_admin;

                WINTRUST_DATA wd{};
                wd.dwUnionChoice = WTD_CHOICE_CATALOG;
                wd.pCatalog = &wci;
                ok = RunVerify(wd, signer);
            }
            static_cast<void>(::CryptCATAdminReleaseCatalogContext(m_admin, cat, 0));
            return ok;
        }
    };

    // A one-off verify on the calling thread (Verify Image).
    [[nodiscard]] inline Info Query(const std::wstring& path)
    {
        Verifier v;
        return v.Query(path);
    }
} // namespace ar::sig
