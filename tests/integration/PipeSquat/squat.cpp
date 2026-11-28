// squat.cpp -- named-pipe squatter for the S-H5 class of fixes (T-H3, T-M10).
//
//   squat.exe [--reply HEX] [--timeout MS] <pipe-name> [-- <client exe> [args...]]
//
// Creates \\.\pipe\<pipe-name> as the first instance, then starts the client
// (when one is given) on the same desktop, waits for it to connect, reads its
// request, impersonates it and reports the impersonation level the client
// handed over. With --reply the hex bytes are written back as the answer, so a
// test can feed a short or unterminated reply (T-M10). The pipe is then closed
// and the client given the rest of the timeout to exit.
//
// Output, one line: squat pipe=<name> connected=<0|1> read=<bytes> level=<name>
// client-exit=<code|none|timeout>
// Exit code: 0 connected at Identification or lower, 1 the client handed out an
// Impersonation or Delegation token, 3 the client never connected, 2 an error
// (pipe name taken, client did not start).
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace
{
    constexpr DWORD kDefaultTimeoutMs = 15000;
    constexpr DWORD kBufferBytes = 64 * 1024;
    constexpr int kExitOk = 0;
    constexpr int kExitImpersonated = 1;
    constexpr int kExitError = 2;
    constexpr int kExitNoClient = 3;

    struct HandleCloser
    {
        void operator()(HANDLE h) const noexcept
        {
            if (h != nullptr && h != INVALID_HANDLE_VALUE)
            {
                ::CloseHandle(h);
            }
        }
    };
    using UniqueHandle = std::unique_ptr<std::remove_pointer_t<HANDLE>, HandleCloser>;

    const wchar_t* LevelName(SECURITY_IMPERSONATION_LEVEL l)
    {
        switch (l)
        {
        case SecurityAnonymous: return L"Anonymous";
        case SecurityIdentification: return L"Identification";
        case SecurityImpersonation: return L"Impersonation";
        case SecurityDelegation: return L"Delegation";
        }
        return L"Unknown";
    }

    std::wstring Quote(const std::wstring& a)
    {
        if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos)
        {
            return a;
        }
        std::wstring o = L"\"";
        size_t slashes = 0;
        for (const wchar_t c : a)
        {
            if (c == L'\\')
            {
                ++slashes;
                continue;
            }
            o.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
            slashes = 0;
            o += c;
        }
        o.append(slashes * 2, L'\\');
        o += L'"';
        return o;
    }

    bool HexToBytes(const std::wstring& hex, std::vector<BYTE>& out)
    {
        if (hex.size() % 2 != 0)
        {
            return false;
        }
        for (size_t i = 0; i < hex.size(); i += 2)
        {
            wchar_t* end = nullptr;
            const std::wstring two = hex.substr(i, 2);
            const unsigned long v = std::wcstoul(two.c_str(), &end, 16);
            if (end != two.c_str() + 2)
            {
                return false;
            }
            out.push_back(static_cast<BYTE>(v));
        }
        return true;
    }

    // Waits for an overlapped operation, or for the client to exit, until the deadline.
    // Returns true when the operation completed.
    bool WaitIo(HANDLE pipe, OVERLAPPED& ov, HANDLE client, ULONGLONG deadline, DWORD& bytes)
    {
        HANDLE waits[2] = {ov.hEvent, client};
        const DWORD count = client != nullptr ? 2 : 1;
        const ULONGLONG now = ::GetTickCount64();
        const DWORD left = now >= deadline ? 0 : static_cast<DWORD>(deadline - now);
        if (::WaitForMultipleObjects(count, waits, FALSE, left) == WAIT_OBJECT_0)
        {
            return ::GetOverlappedResult(pipe, &ov, &bytes, FALSE) != FALSE;
        }
        ::CancelIoEx(pipe, &ov);
        ::GetOverlappedResult(pipe, &ov, &bytes, TRUE);
        return false;
    }
}

// squat.exe --client <pipe-name> <CreateFile flags>: a stand-in client for the
// harness self-check. Flags 0 hand the server an Impersonation token, 0x110000
// (SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION) only Identification.
int ClientMode(const wchar_t* name, const wchar_t* flagsText)
{
    const DWORD flags = static_cast<DWORD>(std::wcstoul(flagsText, nullptr, 0));
    const std::wstring path = std::wstring(L"\\\\.\\pipe\\") + name;
    if (!::WaitNamedPipeW(path.c_str(), 5000))
    {
        return kExitError;
    }
    const UniqueHandle h(::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, flags, nullptr));
    if (h.get() == INVALID_HANDLE_VALUE)
    {
        return kExitError;
    }
    DWORD n = 0;
    if (!::WriteFile(h.get(), "ping", 4, &n, nullptr))
    {
        return kExitError;
    }
    char buf[64] = {};
    (void)::ReadFile(h.get(), buf, sizeof(buf), &n, nullptr);
    return kExitOk;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc == 4 && std::wstring(argv[1]) == L"--client")
    {
        return ClientMode(argv[2], argv[3]);
    }
    std::wstring name;
    std::wstring replyHex;
    DWORD timeoutMs = kDefaultTimeoutMs;
    int clientAt = 0;
    for (int i = 1; i < argc; ++i)
    {
        const std::wstring a = argv[i];
        if (a == L"--")
        {
            clientAt = i + 1;
            break;
        }
        if (a == L"--reply" && i + 1 < argc)
        {
            replyHex = argv[++i];
        }
        else if (a == L"--timeout" && i + 1 < argc)
        {
            timeoutMs = static_cast<DWORD>(std::wcstoul(argv[++i], nullptr, 10));
        }
        else if (name.empty())
        {
            name = a;
        }
    }
    std::vector<BYTE> reply;
    if (name.empty() || !HexToBytes(replyHex, reply))
    {
        std::fwprintf(stderr, L"usage: squat.exe [--reply HEX] [--timeout MS] <pipe-name> [-- <client> [args...]]\n");
        return kExitError;
    }

    const std::wstring path = L"\\\\.\\pipe\\" + name;
    const UniqueHandle pipe(::CreateNamedPipeW(path.c_str(),
                                               PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE | FILE_FLAG_OVERLAPPED,
                                               PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, kBufferBytes,
                                               kBufferBytes, 0, nullptr));
    if (pipe.get() == INVALID_HANDLE_VALUE)
    {
        std::wprintf(L"squat pipe=%ls error=CreateNamedPipe %lu (the name is taken or invalid)\n", name.c_str(), ::GetLastError());
        return kExitError;
    }
    const UniqueHandle event(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event)
    {
        return kExitError;
    }
    OVERLAPPED ov{};
    ov.hEvent = event.get();
    const bool pending = !::ConnectNamedPipe(pipe.get(), &ov);
    const DWORD connectErr = ::GetLastError();
    if (pending && connectErr != ERROR_IO_PENDING && connectErr != ERROR_PIPE_CONNECTED)
    {
        std::wprintf(L"squat pipe=%ls error=ConnectNamedPipe %lu\n", name.c_str(), connectErr);
        return kExitError;
    }

    UniqueHandle client;
    if (clientAt > 0 && clientAt < argc)
    {
        std::wstring cmd;
        for (int k = clientAt; k < argc; ++k)
        {
            cmd += (cmd.empty() ? L"" : L" ") + Quote(argv[k]);
        }
        std::vector<wchar_t> buf(cmd.begin(), cmd.end());
        buf.push_back(L'\0');
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        {
            std::wprintf(L"squat pipe=%ls error=client did not start %lu\n", name.c_str(), ::GetLastError());
            return kExitError;
        }
        ::CloseHandle(pi.hThread);
        client.reset(pi.hProcess);
    }

    const ULONGLONG deadline = ::GetTickCount64() + timeoutMs;
    DWORD bytes = 0;
    bool connected = !pending || connectErr == ERROR_PIPE_CONNECTED;
    if (!connected)
    {
        connected = WaitIo(pipe.get(), ov, client.get(), deadline, bytes);
    }

    DWORD got = 0;
    SECURITY_IMPERSONATION_LEVEL level = SecurityAnonymous;
    bool impersonated = false;
    if (connected)
    {
        std::vector<BYTE> req(kBufferBytes);
        ::ResetEvent(event.get());
        if (::ReadFile(pipe.get(), req.data(), static_cast<DWORD>(req.size()), &got, &ov) ||
            (::GetLastError() == ERROR_IO_PENDING && WaitIo(pipe.get(), ov, client.get(), deadline, got)))
        {
            if (::ImpersonateNamedPipeClient(pipe.get()))
            {
                HANDLE rawToken = nullptr;
                if (::OpenThreadToken(::GetCurrentThread(), TOKEN_QUERY, TRUE, &rawToken))
                {
                    const UniqueHandle token(rawToken);
                    DWORD len = 0;
                    impersonated = ::GetTokenInformation(token.get(), TokenImpersonationLevel, &level, sizeof(level), &len) != FALSE;
                }
                if (!::RevertToSelf())
                {
                    return kExitError;
                }
            }
        }
        if (!reply.empty())
        {
            DWORD written = 0;
            ::ResetEvent(event.get());
            if (!::WriteFile(pipe.get(), reply.data(), static_cast<DWORD>(reply.size()), &written, &ov) &&
                ::GetLastError() == ERROR_IO_PENDING)
            {
                (void)WaitIo(pipe.get(), ov, nullptr, deadline, written);
            }
            ::FlushFileBuffers(pipe.get());
        }
        ::DisconnectNamedPipe(pipe.get());
    }

    std::wstring clientExit = L"none";
    if (client)
    {
        const ULONGLONG now = ::GetTickCount64();
        const DWORD left = now >= deadline ? 0 : static_cast<DWORD>(deadline - now);
        DWORD code = 0;
        if (::WaitForSingleObject(client.get(), left) == WAIT_OBJECT_0 && ::GetExitCodeProcess(client.get(), &code))
        {
            clientExit = std::to_wstring(code);
        }
        else
        {
            ::TerminateProcess(client.get(), WAIT_TIMEOUT);
            clientExit = L"timeout";
        }
    }

    const wchar_t* levelText = impersonated ? LevelName(level) : (connected ? L"none" : L"-");
    std::wprintf(L"squat pipe=%ls connected=%d read=%lu level=%ls client-exit=%ls\n", name.c_str(), connected ? 1 : 0, got,
                 levelText, clientExit.c_str());
    if (!connected)
    {
        return kExitNoClient;
    }
    return impersonated && level > SecurityIdentification ? kExitImpersonated : kExitOk;
}
