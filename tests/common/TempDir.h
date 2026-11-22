// TempDir.h -- a folder under %TEMP%\rews-tests\tmp that is removed on scope exit,
// plus small file helpers.
//
// FixturePath(L"cfg\\smsniff_original.cfg") resolves against tests\fixtures\ in
// the source tree, found from this header's own path, so a test finds its
// fixtures however its exe was started. Fixtures are synthetic by rule (see
// tests\README.md) and check-sensitive.ps1 exempts that folder, so review them
// by hand.
#pragma once
#include <windows.h>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace rews::test
{
    [[nodiscard]] inline std::vector<unsigned char> ReadAll(const std::filesystem::path& p)
    {
        std::ifstream f(p, std::ios::binary);
        if (!f)
        {
            return {};
        }
        return std::vector<unsigned char>(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }

    [[nodiscard]] inline bool WriteAll(const std::filesystem::path& p, std::span<const unsigned char> bytes)
    {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        if (!f)
        {
            return false;
        }
        f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        f.flush();
        return f.good();
    }

    [[nodiscard]] inline bool WriteAll(const std::filesystem::path& p, std::string_view bytes)
    {
        return WriteAll(p, std::span<const unsigned char>(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()));
    }

    [[nodiscard]] inline std::filesystem::path FixturePath(std::wstring_view relative)
    {
        return std::filesystem::path(__FILE__).parent_path().parent_path() / L"fixtures" / std::filesystem::path(relative);
    }

    class TempDir
    {
    public:
        TempDir()
        {
            static std::atomic<unsigned> counter{0};
            std::error_code ec;
            const std::filesystem::path root = std::filesystem::temp_directory_path(ec) / L"rews-tests" / L"tmp";
            if (ec)
            {
                return;
            }
            const std::wstring leaf = std::to_wstring(::GetCurrentProcessId()) + L"-" + std::to_wstring(::GetTickCount64()) +
                                      L"-" + std::to_wstring(counter.fetch_add(1));
            path_ = root / leaf;
            std::filesystem::create_directories(path_, ec);
            if (ec)
            {
                path_.clear();
            }
        }

        ~TempDir()
        {
            if (!path_.empty())
            {
                std::error_code ec;
                std::filesystem::remove_all(path_, ec);
            }
        }

        TempDir(const TempDir&) = delete;
        TempDir& operator=(const TempDir&) = delete;
        TempDir(TempDir&&) = delete;
        TempDir& operator=(TempDir&&) = delete;

        [[nodiscard]] bool ok() const noexcept { return !path_.empty(); }
        [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

        // Writes name inside the folder and returns its path, or an empty path on failure.
        [[nodiscard]] std::filesystem::path Write(std::wstring_view name, std::span<const unsigned char> bytes) const
        {
            const std::filesystem::path p = path_ / std::filesystem::path(name);
            return ok() && WriteAll(p, bytes) ? p : std::filesystem::path();
        }

        [[nodiscard]] std::filesystem::path Write(std::wstring_view name, std::string_view bytes) const
        {
            return Write(name, std::span<const unsigned char>(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()));
        }

    private:
        std::filesystem::path path_;
    };
}
