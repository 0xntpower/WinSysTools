// FileOut.h -- checked file output and temp reports (Q-M13, S-M7, S-M20).
//
//   WriteAll(h, p, n)        WriteFile until n bytes are written, false on any
//                            failure or short write
//   FlushOk(stream)          flush, then report whether every write and the
//                            flush succeeded. Check it after the last write, not
//                            before, or a full disk at the final flush goes unseen
//   Utf8FileWriter           streams UTF-16 text to a HANDLE as UTF-8 through a
//                            fixed 64 KiB buffer, so a large save never holds the
//                            whole report in memory twice
//   CreateTempReport         a new, uniquely named report file in %TEMP%, created
//                            link-safe and opened for writing
//   CreateTempReportNamed    the same for a fixed name such as report.html, for
//                            the tools whose original uses one
//   TempReportList           remembers reports and deletes them at exit
//   PathHasLinkedDirectory   true when a directory on the way to a path is a
//                            junction or a directory symbolic link
//   CreateLinkSafe           a new file for an elevated writer, optionally
//                            replacing the name, never following a link
//
// Link-safe creation (S-M7). GetTempPathW and GetTempFileNameW are checked and
// write into zeroed buffers. GetTempFileNameW only reserves a unique stem, so its
// .tmp file is deleted at once. The report itself is created with CREATE_NEW and
// FILE_FLAG_OPEN_REPARSE_POINT, so a file, symbolic link or mount point planted
// at that name makes the call fail instead of being followed. The caller writes
// through the returned handle and closes it before opening the report.
//
// Create or replace for an elevated writer (S-M3, S-M6, S-M21, LiveKd and
// ProcDump). A standard user can plant a junction in a folder they can write,
// or a file, hard or symbolic link at the name, and an elevated CREATE_ALWAYS
// would write through it. CreateLinkSafe refuses a path whose directories hold
// a junction or a directory symbolic link (cloud-file and other reparse tags are
// left alone), with IfExists::Replace removes an existing name first with POSIX
// semantics (the name itself, never a link's target, and never a directory),
// then creates the file with CREATE_NEW and FILE_FLAG_OPEN_REPARSE_POINT, the
// caller's sharing and security, and refuses a result with a second link. Both
// refusals report ERROR_CANT_ACCESS_FILE. The path is used as given, so a caller
// that wants every directory checked passes a full path.
//
// Delete at exit (S-M20). The five tools whose reports hold secrets
// (CredentialsFileView, VNCPassView, rdpv, SniffPass, ProductKeyScanner) keep a
// TempReportList member, Add each report path, and call DeleteAll from OnDestroy.
// That is a recorded deviation from the originals, which leave the file behind.
// The other tools keep the original behaviour and do not use the list.
#pragma once

#include "UniqueHandle.h"

#include <windows.h>

#include <cstddef>
#include <iterator>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rews
{
    // Write all n bytes, in chunks WriteFile can take.
    [[nodiscard]] inline bool WriteAll(HANDLE h, const void* data, size_t bytes)
    {
        constexpr size_t kMaxChunk = 0x40000000; // 1 GiB per WriteFile call
        const auto* p = static_cast<const BYTE*>(data);
        while (bytes > 0)
        {
            const DWORD chunk = static_cast<DWORD>(bytes > kMaxChunk ? kMaxChunk : bytes);
            DWORD written = 0;
            if (!::WriteFile(h, p, chunk, &written, nullptr) || written != chunk)
            {
                return false;
            }
            p += written;
            bytes -= written;
        }
        return true;
    }

    [[nodiscard]] inline bool WriteAll(HANDLE h, std::string_view bytes)
    {
        return WriteAll(h, bytes.data(), bytes.size());
    }

    // Flush, then report whether the stream is still good. Call it once after the
    // last write.
    [[nodiscard]] inline bool FlushOk(std::ostream& out)
    {
        out.flush();
        return out.good();
    }

    // Stream UTF-16 text to a file as UTF-8. Put appends, Finish writes what is
    // left and returns whether every write succeeded. A high surrogate at the end
    // of a chunk waits for its partner, so a pair is never split. No BOM is
    // written, a caller whose format has one writes it first with WriteAll.
    class Utf8FileWriter
    {
      public:
        explicit Utf8FileWriter(HANDLE h)
            : h_(h)
        {
            wide_.reserve(kChunk + 64);
        }

        ~Utf8FileWriter() = default; // Finish writes the tail, the destructor does not
        Utf8FileWriter(const Utf8FileWriter&) = delete;
        Utf8FileWriter& operator=(const Utf8FileWriter&) = delete;
        Utf8FileWriter(Utf8FileWriter&&) = delete;
        Utf8FileWriter& operator=(Utf8FileWriter&&) = delete;

        void Put(std::wstring_view s)
        {
            if (!ok_)
            {
                return;
            }
            wide_.append(s);
            if (wide_.size() >= kChunk)
            {
                Drain(false);
            }
        }

        [[nodiscard]] bool Finish()
        {
            if (ok_)
            {
                Drain(true);
            }
            return ok_;
        }

        [[nodiscard]] bool ok() const noexcept
        {
            return ok_;
        }

      private:
        static constexpr size_t kChunk = 32 * 1024; // characters, at most 96 KiB of UTF-8

        void Drain(bool all)
        {
            size_t count = wide_.size();
            if (!all && count > 0 && IS_HIGH_SURROGATE(wide_[count - 1]))
            {
                --count;
            }
            if (count == 0)
            {
                return;
            }
            const int n = ::WideCharToMultiByte(CP_UTF8, 0, wide_.data(), static_cast<int>(count), nullptr, 0, nullptr,
                                                nullptr);
            if (n <= 0)
            {
                ok_ = false;
                return;
            }
            narrow_.resize(static_cast<size_t>(n));
            if (::WideCharToMultiByte(CP_UTF8, 0, wide_.data(), static_cast<int>(count), narrow_.data(), n, nullptr,
                                      nullptr) != n ||
                !WriteAll(h_, narrow_.data(), narrow_.size()))
            {
                ok_ = false;
                return;
            }
            wide_.erase(0, count);
        }

        HANDLE h_ = nullptr;
        std::wstring wide_;
        std::string narrow_;
        bool ok_ = true;
    };

    struct TempReport
    {
        std::wstring path;
        UniqueFile file; // open for writing, close it before showing the report
    };

    namespace detail
    {
        // The temp folder with its trailing backslash, or empty on failure.
        [[nodiscard]] inline std::wstring TempFolder()
        {
            wchar_t dir[MAX_PATH + 1] = {};
            const DWORD n = ::GetTempPathW(static_cast<DWORD>(std::size(dir)), dir);
            if (n == 0 || n >= std::size(dir))
            {
                return {};
            }
            return std::wstring(dir, n);
        }

        [[nodiscard]] inline std::optional<TempReport> CreateNew(std::wstring path)
        {
            UniqueFile f{::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                       FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
            if (!f)
            {
                return std::nullopt;
            }
            return TempReport{std::move(path), std::move(f)};
        }
    }

    // A new report named <prefix>XXXX.tmp<extension> in the temp folder, the
    // pattern the copies made with GetTempFileNameW plus ".html". prefix uses at
    // most its first three characters, as GetTempFileNameW does. On failure the
    // result is empty and GetLastError says why.
    [[nodiscard]] inline std::optional<TempReport> CreateTempReport(const wchar_t* prefix,
                                                                    const wchar_t* extension = L".html")
    {
        const std::wstring dir = detail::TempFolder();
        if (dir.empty())
        {
            return std::nullopt;
        }
        wchar_t stem[MAX_PATH] = {};
        if (::GetTempFileNameW(dir.c_str(), prefix, 0, stem) == 0)
        {
            return std::nullopt;
        }
        ::DeleteFileW(stem); // only the unique name is wanted, not the empty .tmp file
        return detail::CreateNew(std::wstring(stem) + extension);
    }

    // A report with a fixed name in the temp folder. An earlier report, or a
    // link planted at that name, is deleted first (DeleteFileW removes a link
    // itself, never its target). If the name is still taken the call fails.
    [[nodiscard]] inline std::optional<TempReport> CreateTempReportNamed(const wchar_t* fileName)
    {
        const std::wstring dir = detail::TempFolder();
        if (dir.empty())
        {
            return std::nullopt;
        }
        std::wstring path = dir + fileName;
        ::DeleteFileW(path.c_str());
        return detail::CreateNew(std::move(path));
    }

    // True when a directory on the way to path is a junction or a directory
    // symbolic link. The drive root, or the \\server\share root, is not checked.
    [[nodiscard]] inline bool PathHasLinkedDirectory(const std::wstring& path)
    {
        size_t from = 0;
        if (path.size() > 2 && path[1] == L':')
        {
            from = 3; // past "C:\"
        }
        else if (path.rfind(L"\\\\", 0) == 0)
        {
            const size_t server = path.find(L'\\', 2);
            const size_t share = server == std::wstring::npos ? server : path.find(L'\\', server + 1);
            from = share == std::wstring::npos ? path.size() : share + 1; // past "\\server\share\"
        }
        for (size_t slash = path.find(L'\\', from); slash != std::wstring::npos; slash = path.find(L'\\', slash + 1))
        {
            WIN32_FIND_DATAW find{};
            const HANDLE h = ::FindFirstFileW(path.substr(0, slash).c_str(), &find);
            if (h == INVALID_HANDLE_VALUE)
            {
                continue;
            }
            ::FindClose(h);
            if ((find.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                (find.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT || find.dwReserved0 == IO_REPARSE_TAG_SYMLINK))
            {
                return true;
            }
        }
        return false;
    }

    enum class IfExists
    {
        Fail,   // an existing name makes the call fail (ERROR_FILE_EXISTS)
        Replace // an existing file or link at the name is removed first
    };

    // A new file at path, created link-safe (see the header). access always
    // gains DELETE, so a refused result can be dropped through its handle. On
    // failure the handle is empty and GetLastError says why.
    [[nodiscard]] inline UniqueFile CreateLinkSafe(const std::wstring& path, DWORD access, DWORD share,
                                                   SECURITY_ATTRIBUTES* security, DWORD attributes, IfExists existing)
    {
        if (PathHasLinkedDirectory(path))
        {
            ::SetLastError(ERROR_CANT_ACCESS_FILE);
            return UniqueFile();
        }
        if (existing == IfExists::Replace)
        {
            const UniqueFile old(::CreateFileW(path.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                               nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            if (old)
            {
                // POSIX semantics drop the name at once even if someone holds the
                // file open, so the CREATE_NEW below does not meet a pending delete.
                FILE_DISPOSITION_INFO_EX gone{};
                gone.Flags = FILE_DISPOSITION_FLAG_DELETE | FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
                             FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE;
                FILE_DISPOSITION_INFO plain{};
                plain.DeleteFile = TRUE;
                if (!::SetFileInformationByHandle(old.get(), FileDispositionInfoEx, &gone, sizeof(gone)) &&
                    !::SetFileInformationByHandle(old.get(), FileDispositionInfo, &plain, sizeof(plain)))
                {
                    return UniqueFile();
                }
            }
        }
        UniqueFile file(::CreateFileW(path.c_str(), access | DELETE, share, security, CREATE_NEW,
                                      attributes | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!file)
        {
            return file;
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if (!::GetFileInformationByHandle(file.get(), &info) || info.nNumberOfLinks != 1)
        {
            FILE_DISPOSITION_INFO drop{};
            drop.DeleteFile = TRUE;
            static_cast<void>(::SetFileInformationByHandle(file.get(), FileDispositionInfo, &drop, sizeof(drop)));
            ::SetLastError(ERROR_CANT_ACCESS_FILE);
            return UniqueFile();
        }
        return file;
    }

    // Reports to delete when the tool exits (S-M20).
    class TempReportList
    {
      public:
        TempReportList() = default;
        TempReportList(const TempReportList&) = delete;
        TempReportList& operator=(const TempReportList&) = delete;
        TempReportList(TempReportList&&) = delete;
        TempReportList& operator=(TempReportList&&) = delete;

        ~TempReportList()
        {
            static_cast<void>(DeleteAll());
        }

        void Add(std::wstring path)
        {
            paths_.push_back(std::move(path));
        }

        // Delete every report recorded so far. Returns how many could not be
        // deleted, for example because a viewer still holds one open without
        // delete sharing. A report already gone counts as deleted.
        [[nodiscard]] size_t DeleteAll() noexcept
        {
            size_t failed = 0;
            for (const std::wstring& p : paths_)
            {
                if (!::DeleteFileW(p.c_str()) && ::GetLastError() != ERROR_FILE_NOT_FOUND)
                {
                    ++failed;
                }
            }
            paths_.clear();
            return failed;
        }

      private:
        std::vector<std::wstring> paths_;
    };
}
