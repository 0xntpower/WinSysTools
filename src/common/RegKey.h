// RegKey.h -- the shared RAII registry key (A-H1, B-L4).
//
// The union of the methods in the 12 per-tool RegKey.h copies, with the two
// behaviours that differed between them made explicit at every call:
//
//   ExpandSz::Keep     REG_EXPAND_SZ comes back as stored (ProductKeyScanner,
//                      FileTypesMan, OfficeIns, rdpv, VNCPassView, DebugView,
//                      SimpleProgramDebugger)
//   ExpandSz::Expand   REG_EXPAND_SZ is run through ExpandEnvironmentStrings
//                      (MIMEView, CredentialsFileView, SimpleWMIView,
//                      TaskSchedulerView, WinUpdatesView)
//
//   DwordFrom::Dword        only REG_DWORD (most copies)
//   DwordFrom::DwordOrBinary REG_DWORD or a REG_BINARY of up to four bytes (MIMEView)
//   queryFlags              any type of up to four bytes (FileTypesMan EditFlags)
//
// There is no default for either option, so a tool that moves onto this header
// has to state what its original does.
//
// Strings and DWORDs are read with RegGetValueW and RRF_NOEXPAND, which checks
// the type and terminates the string in one call. Expansion, when asked for, is
// done here with ExpandEnvironmentStringsW, exactly as the copies did. A string
// is cut at its first embedded NUL, as wcslen did in the copies. The one
// difference from the copies: an odd-length REG_SZ loses its dangling byte,
// which the copies turned into one more character. Only corrupt data has an odd
// length, and tests\CommonTests pins both behaviours. queryBinary
// keeps RegQueryValueExW, because its contract is the raw stored bytes.
//
// Methods use the copies' lower-case names so a tool swaps the include and adds
// the option arguments, nothing else. Everything is in namespace rews, so the
// shared class and a tool's own copy can coexist while a group migrates.
#pragma once

#include <windows.h>

#include <cwchar>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rews
{
    enum class ExpandSz
    {
        Keep,
        Expand
    };

    enum class DwordFrom
    {
        Dword,
        DwordOrBinary
    };

    class RegKey
    {
      public:
        RegKey() = default;
        RegKey(const RegKey&) = delete;
        RegKey& operator=(const RegKey&) = delete;

        RegKey(RegKey&& other) noexcept
            : key_(std::exchange(other.key_, nullptr))
        {
        }

        RegKey& operator=(RegKey&& other) noexcept
        {
            if (this != &other)
            {
                reset();
                key_ = std::exchange(other.key_, nullptr);
            }
            return *this;
        }

        ~RegKey()
        {
            reset();
        }

        void reset() noexcept
        {
            if (key_ != nullptr)
            {
                ::RegCloseKey(key_);
                key_ = nullptr;
            }
        }

        // An empty sub opens a second handle to root itself.
        [[nodiscard]] bool open(HKEY root, const std::wstring& sub, REGSAM access = KEY_READ)
        {
            reset();
            return ::RegOpenKeyExW(root, sub.empty() ? nullptr : sub.c_str(), 0, access, &key_) == ERROR_SUCCESS;
        }

        [[nodiscard]] bool create(HKEY root, const std::wstring& sub, REGSAM access = KEY_READ | KEY_WRITE)
        {
            reset();
            return ::RegCreateKeyExW(root, sub.c_str(), 0, nullptr, 0, access, nullptr, &key_, nullptr) ==
                   ERROR_SUCCESS;
        }

        // Take ownership of an already opened key.
        bool adopt(HKEY key) noexcept
        {
            reset();
            key_ = key;
            return key_ != nullptr;
        }

        [[nodiscard]] bool valid() const noexcept
        {
            return key_ != nullptr;
        }

        [[nodiscard]] HKEY get() const noexcept
        {
            return key_;
        }

        // A REG_SZ or REG_EXPAND_SZ value. An empty name reads the default value.
        // Most values fit the stack buffer, so one call reads them. A longer one
        // reports ERROR_MORE_DATA with the size it needs and takes a sized read
        // (N-L6).
        [[nodiscard]] std::optional<std::wstring> queryString(const std::wstring& name, ExpandSz expand) const
        {
            if (key_ == nullptr)
            {
                return std::nullopt;
            }
            const wchar_t* const valueName = name.empty() ? nullptr : name.c_str();
            DWORD type = 0;
            wchar_t stack[kStackChars] = {};
            DWORD bytes = sizeof(stack);
            LSTATUS st = ::RegGetValueW(key_, nullptr, valueName, kStringFlags, &type, stack, &bytes);
            if (st == ERROR_SUCCESS)
            {
                return Finish(std::wstring(stack, ::wcsnlen(stack, bytes / sizeof(wchar_t))), type, expand);
            }
            for (int attempt = 0; st == ERROR_MORE_DATA && attempt < kMaxAttempts; ++attempt)
            {
                std::wstring buf(bytes / sizeof(wchar_t) + 1, L'\0');
                bytes = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
                st = ::RegGetValueW(key_, nullptr, valueName, kStringFlags, &type, buf.data(), &bytes);
                if (st == ERROR_SUCCESS)
                {
                    buf.resize(::wcsnlen(buf.c_str(), buf.size()));
                    return Finish(std::move(buf), type, expand);
                }
                // ERROR_MORE_DATA again: the value grew between the two calls
            }
            return std::nullopt;
        }

        [[nodiscard]] std::wstring queryStringOr(const std::wstring& name, ExpandSz expand,
                                                 const std::wstring& fallback = L"") const
        {
            std::optional<std::wstring> v = queryString(name, expand);
            return v ? std::move(*v) : fallback;
        }

        [[nodiscard]] std::wstring queryDefault(ExpandSz expand) const
        {
            return queryStringOr(L"", expand);
        }

        // True when name holds a REG_SZ or REG_EXPAND_SZ value (FileTypesMan's
        // hasValue, which only ever asked about strings). Asks for the type
        // only, the data is never read (N-L6).
        [[nodiscard]] bool hasValue(const std::wstring& name) const
        {
            return key_ != nullptr && ::RegGetValueW(key_, nullptr, name.empty() ? nullptr : name.c_str(), kStringFlags,
                                                     nullptr, nullptr, nullptr) == ERROR_SUCCESS;
        }

        [[nodiscard]] std::optional<DWORD> queryDword(const std::wstring& name, DwordFrom from) const
        {
            DWORD type = 0;
            const std::optional<DWORD> v = readUpTo4(name, type);
            if (!v)
            {
                return std::nullopt;
            }
            if (type == REG_DWORD || (from == DwordFrom::DwordOrBinary && type == REG_BINARY))
            {
                return v;
            }
            return std::nullopt;
        }

        // Up to four bytes of any type, zero-extended. EditFlags and BrowserFlags
        // are stored as REG_DWORD or REG_BINARY, and the original FileTypesMan reads
        // them into a 4-byte buffer without checking the type.
        [[nodiscard]] std::optional<DWORD> queryFlags(const std::wstring& name) const
        {
            DWORD type = 0;
            return readUpTo4(name, type);
        }

        // The raw stored bytes, whatever the type.
        [[nodiscard]] std::optional<std::vector<BYTE>> queryBinary(const std::wstring& name) const
        {
            if (key_ == nullptr)
            {
                return std::nullopt;
            }
            const wchar_t* const valueName = name.empty() ? nullptr : name.c_str();
            for (int attempt = 0; attempt < kMaxAttempts; ++attempt)
            {
                DWORD type = 0;
                DWORD bytes = 0;
                if (::RegQueryValueExW(key_, valueName, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS)
                {
                    return std::nullopt;
                }
                std::vector<BYTE> buf(bytes);
                if (bytes == 0)
                {
                    return buf;
                }
                const LSTATUS st = ::RegQueryValueExW(key_, valueName, nullptr, &type, buf.data(), &bytes);
                if (st == ERROR_MORE_DATA)
                {
                    continue;
                }
                if (st != ERROR_SUCCESS)
                {
                    return std::nullopt;
                }
                buf.resize(bytes);
                return buf;
            }
            return std::nullopt;
        }

        [[nodiscard]] bool setString(const std::wstring& name, const std::wstring& value)
        {
            return key_ != nullptr &&
                   ::RegSetValueExW(key_, name.empty() ? nullptr : name.c_str(), 0, REG_SZ,
                                    reinterpret_cast<const BYTE*>(value.c_str()),
                                    static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
        }

        [[nodiscard]] bool setDword(const std::wstring& name, DWORD value)
        {
            return key_ != nullptr && ::RegSetValueExW(key_, name.c_str(), 0, REG_DWORD,
                                                       reinterpret_cast<const BYTE*>(&value),
                                                       sizeof(value)) == ERROR_SUCCESS;
        }

        [[nodiscard]] bool setBinary(const std::wstring& name, const void* data, DWORD bytes)
        {
            return key_ != nullptr && ::RegSetValueExW(key_, name.c_str(), 0, REG_BINARY,
                                                       static_cast<const BYTE*>(data), bytes) == ERROR_SUCCESS;
        }

        [[nodiscard]] bool deleteValue(const std::wstring& name)
        {
            return key_ != nullptr && ::RegDeleteValueW(key_, name.c_str()) == ERROR_SUCCESS;
        }

        [[nodiscard]] std::optional<FILETIME> lastWriteTime() const
        {
            if (key_ == nullptr)
            {
                return std::nullopt;
            }
            FILETIME ft{};
            if (::RegQueryInfoKeyW(key_, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                   nullptr, nullptr, &ft) != ERROR_SUCCESS)
            {
                return std::nullopt;
            }
            return ft;
        }

        // Immediate subkey names, stopping at the first enumeration error. A key
        // name is at most 255 characters, so the buffer always fits.
        [[nodiscard]] std::vector<std::wstring> subKeys() const
        {
            std::vector<std::wstring> out;
            if (key_ == nullptr)
            {
                return out;
            }
            for (DWORD i = 0;; ++i)
            {
                wchar_t name[256] = {};
                DWORD cch = static_cast<DWORD>(std::size(name));
                if (::RegEnumKeyExW(key_, i, name, &cch, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
                {
                    break;
                }
                out.emplace_back(name, cch);
            }
            return out;
        }

        // Open a subkey and read one of its string values, empty when either fails.
        [[nodiscard]] std::wstring subValue(const std::wstring& subKey, const std::wstring& valueName,
                                            ExpandSz expand) const
        {
            RegKey k;
            if (key_ == nullptr || !k.open(key_, subKey))
            {
                return {};
            }
            return k.queryStringOr(valueName, expand);
        }

      private:
        static constexpr int kMaxAttempts = 4;
        static constexpr DWORD kStackChars = 256;
        static constexpr DWORD kStringFlags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND;

        [[nodiscard]] static std::wstring Finish(std::wstring text, DWORD type, ExpandSz expand)
        {
            if (expand == ExpandSz::Expand && type == REG_EXPAND_SZ && !text.empty())
            {
                return ExpandEnvironment(text);
            }
            return text;
        }

        // Read a value of at most four bytes. A larger value fails, as the
        // copies' 4-byte RegQueryValueExW did.
        [[nodiscard]] std::optional<DWORD> readUpTo4(const std::wstring& name, DWORD& type) const
        {
            if (key_ == nullptr)
            {
                return std::nullopt;
            }
            DWORD value = 0;
            DWORD cb = sizeof(value);
            if (::RegGetValueW(key_, nullptr, name.empty() ? nullptr : name.c_str(), RRF_RT_ANY | RRF_NOEXPAND, &type,
                               &value, &cb) != ERROR_SUCCESS)
            {
                return std::nullopt;
            }
            return value;
        }

        [[nodiscard]] static std::wstring ExpandEnvironment(const std::wstring& raw)
        {
            DWORD need = ::ExpandEnvironmentStringsW(raw.c_str(), nullptr, 0);
            for (int attempt = 0; need != 0 && attempt < kMaxAttempts; ++attempt)
            {
                std::wstring out(need, L'\0');
                const DWORD got = ::ExpandEnvironmentStringsW(raw.c_str(), out.data(), need);
                if (got == 0)
                {
                    break;
                }
                if (got <= need)
                {
                    out.resize(got - 1);
                    return out;
                }
                need = got; // the environment changed between the calls
            }
            return raw; // expansion failed, keep the stored text as the copies did
        }

        HKEY key_ = nullptr;
    };
}
