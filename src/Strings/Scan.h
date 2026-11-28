// Strings scan engine: the per-file byte walker and the directory/wildcard
// walker that feeds it (mirrors sub_1400037E0 and sub_1400033B0).
#pragma once

#include "StringsUtil.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace strings
{
    inline void ShowProgress(Config& cfg)
    {
        ++cfg.filesScanned;
        if (cfg.filesScanned % kProgressInterval != 0)
        {
            return;
        }
        if (cfg.progressState == kProgressDots)
        {
            std::fputs("\r     \r", stdout);
            cfg.progressState = 0;
        }
        else
        {
            ++cfg.progressState;
            std::fputs(".", stdout);
        }
        std::fflush(stdout);
    }

    // The original keeps 32-bit offsets, so past 4 GiB it prints the offset modulo
    // 2^32 (checked on a 5 GiB sparse file). The offset is carried in 64 bits here
    // so nothing overflows (S-L31), and printed in the original's two 32-bit forms:
    // "%04u:" inside a window and "%04d:" at a window flush.
    inline void PrintPrefix(const Config& cfg, const char* name, long long offset, bool flushForm)
    {
        if (cfg.showName)
        {
            std::fprintf(stdout, "%s: ", name);
        }
        if (cfg.printOffset)
        {
            const auto low = static_cast<unsigned int>(offset);
            if (flushForm)
            {
                std::fprintf(stdout, "%04d:", static_cast<int>(low));
            }
            else
            {
                std::fprintf(stdout, "%04u:", low);
            }
        }
    }

    // Open a single file and walk it for ASCII and Unicode runs. The two run
    // trackers advance together so that once one kind reaches the minimum length
    // the other is suppressed, which is how the original avoids double reporting.
    inline void ScanFile(DWORD attributes, const char* name, Config& cfg)
    {
        if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        {
            return;
        }

        const rews::UniqueFile file(
            CreateFileA(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        if (!file)
        {
            std::fprintf(stdout, "\rFailed to open %s: ", name);
            const DWORD error = GetLastError();
            char* message = nullptr;
            FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                           nullptr, error, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), reinterpret_cast<LPSTR>(&message),
                           0, nullptr);
            const rews::UniqueLocal owned(message);
            std::fprintf(stdout, "%s\n", message != nullptr ? message : "");
            return;
        }

        ShowProgress(cfg);

        if (cfg.startOffset != 0)
        {
            LARGE_INTEGER move{};
            move.QuadPart = cfg.startOffset;
            SetFilePointer(file.get(), move.LowPart, &move.HighPart, FILE_BEGIN);
        }

        DWORD firstRead = kChunkSize;
        if (cfg.maxBytes != -1 && cfg.maxBytes < static_cast<long long>(kChunkSize))
        {
            firstRead = static_cast<DWORD>(cfg.maxBytes);
        }

        char* const buffer = cfg.buffer.data();
        DWORD bytesRead = 0;
        long long base = 0;  // file position of buffer[0] relative to the scan start
        int asciiStart = -1; // buffer index where the live ASCII run began
        int uniStart = -1;   // buffer index where the live Unicode run began

        if (!ReadFile(file.get(), buffer, firstRead, &bytesRead, nullptr))
        {
            return;
        }
        // The scan looks one byte past what was read. A fresh per-file buffer had
        // zero there, and the shared one must too, not the last file's byte.
        buffer[bytesRead] = '\0';

        DWORD nextRead = firstRead;
        do
        {
            if (bytesRead == 0 || static_cast<int>(bytesRead) < cfg.minLength)
            {
                break;
            }

            int pos = 0;
            for (int i = 0; pos < static_cast<int>(bytesRead); ++i)
            {
                if (cfg.unicodeSearch && (asciiStart == -1 || pos - asciiStart < cfg.minLength))
                {
                    // The high byte may be the one past the read, the zeroed spare
                    // byte of the buffer, as in the original.
                    const unsigned int wide =
                        static_cast<unsigned char>(buffer[i]) |
                        (static_cast<unsigned int>(static_cast<unsigned char>(cfg.buffer[static_cast<size_t>(i) + 1]))
                         << 8);
                    if (IsPrintableWide(wide))
                    {
                        if (uniStart == -1)
                        {
                            uniStart = pos;
                        }
                        ++pos;
                        ++i;
                    }
                    else if (uniStart != -1)
                    {
                        if (pos - uniStart >= 2 * cfg.minLength)
                        {
                            PrintPrefix(cfg, name, uniStart + base, false);
                            for (int j = uniStart; j < i; j += 2)
                            {
                                std::fputc(static_cast<unsigned char>(buffer[j]), stdout);
                            }
                            std::fputc('\n', stdout);
                            cfg.foundAny = true;
                        }
                        uniStart = -1;
                    }
                }

                if (cfg.asciiSearch && (uniStart == -1 || pos - uniStart < cfg.minLength))
                {
                    if (!IsPrintableAscii(static_cast<unsigned char>(buffer[i])))
                    {
                        if (asciiStart != -1)
                        {
                            if (pos - asciiStart >= cfg.minLength)
                            {
                                PrintPrefix(cfg, name, asciiStart + base, false);
                                std::fwrite(buffer + asciiStart, 1, static_cast<size_t>(i - asciiStart), stdout);
                                std::fputc('\n', stdout);
                                cfg.foundAny = true;
                            }
                            asciiStart = -1;
                        }
                    }
                    else if (asciiStart == -1)
                    {
                        asciiStart = pos;
                    }
                }

                ++pos;
            }

            // Flush a run that reaches the end of this window. A run that began at
            // index 0 is a continuation across a window boundary, so it stays open
            // and prints without a trailing newline.
            if (cfg.unicodeSearch && ((bytesRead < kChunkSize && uniStart != -1) || uniStart == 0) &&
                pos - uniStart >= 2 * cfg.minLength)
            {
                PrintPrefix(cfg, name, uniStart + base, true);
                for (int j = uniStart; j < pos; j += 2)
                {
                    std::fputc(static_cast<unsigned char>(buffer[j]), stdout);
                }
                if (uniStart != 0)
                {
                    std::fputc('\n', stdout);
                    uniStart = -1;
                }
                cfg.foundAny = true;
            }

            if (cfg.asciiSearch && ((bytesRead < kChunkSize && asciiStart != -1) || asciiStart == 0) &&
                pos - asciiStart >= cfg.minLength)
            {
                PrintPrefix(cfg, name, asciiStart + base, true);
                std::fwrite(buffer + asciiStart, 1, static_cast<size_t>(pos - asciiStart), stdout);
                if (asciiStart != 0)
                {
                    std::fputc('\n', stdout);
                    asciiStart = -1;
                }
                cfg.foundAny = true;
            }

            base += static_cast<long long>(bytesRead);

            // On a full window with a run still open, rewind the file to the run
            // start and re-read from there so the run is seen whole. The base is
            // adjusted so printed offsets stay anchored to the scan start.
            if (bytesRead == kChunkSize)
            {
                if (asciiStart <= 0)
                {
                    if (uniStart > 0)
                    {
                        SetFilePointer(file.get(), static_cast<LONG>(uniStart - static_cast<int>(kChunkSize)), nullptr,
                                       FILE_CURRENT);
                        base += uniStart - static_cast<int>(bytesRead);
                        uniStart = 0;
                    }
                }
                else
                {
                    SetFilePointer(file.get(), static_cast<LONG>(asciiStart - static_cast<int>(kChunkSize)), nullptr,
                                   FILE_CURRENT);
                    base += asciiStart - static_cast<int>(bytesRead);
                    asciiStart = 0;
                }
            }

            nextRead = kChunkSize;
            if (cfg.maxBytes != -1 && static_cast<unsigned long long>(cfg.maxBytes - base) <= kChunkSize)
            {
                nextRead = static_cast<DWORD>(cfg.maxBytes - base);
            }
        } while (ReadFile(file.get(), buffer, nextRead, &bytesRead, nullptr));
    }

    [[nodiscard]] inline std::string DirectoryOf(const std::string& pattern)
    {
        const std::string::size_type slash = pattern.find_last_of('\\');
        if (slash == std::string::npos)
        {
            return std::string();
        }
        return pattern.substr(0, slash + 1);
    }

    // One enumeration of pattern. scanFiles scans each match. subdirs, when given,
    // collects the subdirectories in enumeration order, so one pass serves both
    // when the two patterns are the same (C-L7). A directory that is a reparse
    // point (a junction or a directory link) is not descended into, so -s stays
    // inside the tree it was given and cannot loop (S-L31).
    inline void Enumerate(const std::string& pattern, Config& cfg, bool scanFiles, std::vector<std::string>* subdirs)
    {
        const std::string dir = DirectoryOf(pattern);
        WIN32_FIND_DATAA find{};
        const FindHandle handle(FindFirstFileExA(pattern.c_str(), FindExInfoStandard, &find, FindExSearchNameMatch,
                                                 nullptr, FIND_FIRST_EX_LARGE_FETCH));
        if (!handle)
        {
            return;
        }
        do
        {
            if (std::strcmp(find.cFileName, ".") == 0 || std::strcmp(find.cFileName, "..") == 0)
            {
                continue;
            }
            const std::string full = dir + find.cFileName;
            if (scanFiles)
            {
                ScanFile(find.dwFileAttributes, full.c_str(), cfg);
            }
            if (subdirs != nullptr && (find.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
                (find.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0)
            {
                subdirs->push_back(full);
            }
        } while (FindNextFileA(handle.get(), &find));
    }

    // Expand one path argument. A path with a wildcard, or any path under -s, is
    // enumerated with FindFirstFile and each match is scanned. With -s the walk
    // then descends into every subdirectory. topLevel marks the first call so the
    // nested calls use the plain "dir\*.*" pattern the original builds.
    inline void Walk(const std::string& path, Config& cfg, bool topLevel)
    {
        std::string filePattern;
        std::string subdirPattern;
        const bool hasWildcard = path.find('*') != std::string::npos;

        if (topLevel)
        {
            if (hasWildcard)
            {
                cfg.showName = true;
                filePattern = path;
                subdirPattern = DirectoryOf(path) + "*.*";
            }
            else if (cfg.recurse)
            {
                cfg.showName = true;
                filePattern = path + "\\*.*";
                subdirPattern = filePattern;
            }
            else
            {
                filePattern = path;
                subdirPattern = path + "\\*.*";
            }
        }
        else
        {
            filePattern = path + "\\*.*";
            subdirPattern = filePattern;
        }

        std::vector<std::string> subdirs;
        const bool onePass = cfg.recurse && filePattern == subdirPattern;
        Enumerate(filePattern, cfg, true, onePass ? &subdirs : nullptr);
        if (cfg.recurse && !onePass)
        {
            Enumerate(subdirPattern, cfg, false, &subdirs);
        }
        for (const std::string& sub : subdirs)
        {
            Walk(sub, cfg, false);
        }
    }
} // namespace strings
