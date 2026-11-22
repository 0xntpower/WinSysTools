// VncEnumerator.cpp -- reconstructs VNCPassView's password scan.
// Mirrors sub_40867A (registry scan of the known VNC server keys), sub_4089B4
// (read the REG_BINARY "Password" value), sub_4088EF (DES-decrypt it) and
// sub_4087BF / sub_40806F (UltraVNC's ultravnc.ini passwd= value), written as
// straight-line C++ over EnumerateVncPasswords().
#include "VncPassword.h"
#include "../common/RegKey.h"
#include "../common/Wipe.h"
#include "Des.h"
#include <windows.h>
#include <iterator>
#include <string>

namespace
{
    // sub_4089B4 reads at most 254 bytes of the value.
    constexpr size_t kMaxBlob = 0xFF;

    // Read the encrypted "Password" REG_BINARY value, decrypt it, and append a row.
    void addFromRegistry(std::vector<VncPassword>& out, HKEY root,
                         const std::wstring& subKey, Hive hive, VncVersion ver)
    {
        rews::RegKey key;
        if (!key.open(root, subKey)) return;
        auto blob = key.queryBinary(L"Password");
        if (!blob || blob->size() < 8 || blob->size() >= kMaxBlob) return;

        VncPassword rec;
        rec.hive = hive;
        rec.version = ver;
        rec.password = DecodeVncPassword(blob->data(), blob->size());
        out.push_back(std::move(rec));
    }

    // sub_4087BF / sub_40806F: UltraVNC stores passwd= (hex) under [ultravnc] in
    // ultravnc.ini, found in its install directory (registry InstallLocation).
    void addFromUltraVnc(std::vector<VncPassword>& out)
    {
        rews::RegKey key;
        if (!key.open(HKEY_LOCAL_MACHINE,
                      L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Ultravnc2_is1"))
            return;
        auto install = key.queryString(L"InstallLocation", rews::ExpandSz::Keep);
        if (!install || install->empty()) return;

        std::wstring iniPath = *install;
        if (iniPath.back() != L'\\') iniPath += L'\\';
        iniPath += L"ultravnc.ini";
        if (iniPath.size() >= MAX_PATH) iniPath = L"ultravnc.ini";  // falls back to %windir%

        wchar_t buf[1024] = {};
        ::GetPrivateProfileStringW(L"ultravnc", L"passwd", L"", buf,
                                   static_cast<DWORD>(std::size(buf)), iniPath.c_str());
        if (buf[0] == 0) return;

        const std::vector<unsigned char> blob = VncHexToBytes(buf);
        if (blob.size() < 8) return;

        VncPassword rec;
        rec.hive = Hive::System;
        rec.version = VncVersion::UltraVNC;
        rec.password = DecodeVncPassword(blob.data(), blob.size());
        out.push_back(std::move(rec));
    }
}

std::vector<unsigned char> VncHexToBytes(const std::wstring& hex)
{
    std::vector<unsigned char> bytes;
    for (size_t i = 0; i + 1 < hex.size(); )
    {
        if (hex[i] == L' ') { ++i; continue; }
        const wchar_t pair[3] = { hex[i], hex[i + 1], 0 };
        bytes.push_back(static_cast<unsigned char>(wcstoul(pair, nullptr, 16)));
        i += 2;
    }
    return bytes;
}

std::wstring DecodeVncPassword(const unsigned char* blob, size_t len)
{
    std::string pw = des::vncDecrypt(blob, len);
    const rews::WipeOnExit<std::string> wipe(pw);
    std::wstring out;
    if (pw.empty()) return out;
    // Each byte is read in the ANSI code page, as the ANSI original shows it. A
    // byte of 0x80 or more stays one character instead of sign-extending.
    const int n = ::MultiByteToWideChar(CP_ACP, 0, pw.data(), static_cast<int>(pw.size()), nullptr, 0);
    if (n <= 0) return out;
    out.resize(static_cast<size_t>(n));
    if (::MultiByteToWideChar(CP_ACP, 0, pw.data(), static_cast<int>(pw.size()), out.data(), n) != n)
        out.clear();
    return out;
}

std::vector<VncPassword> EnumerateVncPasswords()
{
    std::vector<VncPassword> out;

    // Order and (hive, version) codes exactly as sub_40867A scans them.
    addFromRegistry(out, HKEY_CURRENT_USER,  L"SOFTWARE\\RealVNC\\WinVNC4",       Hive::CurrentUser, VncVersion::RealVnc4);
    addFromRegistry(out, HKEY_LOCAL_MACHINE, L"SOFTWARE\\RealVNC\\WinVNC4",       Hive::System,      VncVersion::RealVnc4);
    addFromRegistry(out, HKEY_CURRENT_USER,  L"SOFTWARE\\ORL\\WinVNC3",           Hive::CurrentUser, VncVersion::Vnc3);
    addFromRegistry(out, HKEY_CURRENT_USER,  L"SOFTWARE\\ORL\\WinVNC3\\Default",  Hive::CurrentUser, VncVersion::Vnc3);
    addFromRegistry(out, HKEY_LOCAL_MACHINE, L"SOFTWARE\\ORL\\WinVNC3",           Hive::System,      VncVersion::Vnc3);
    addFromRegistry(out, HKEY_LOCAL_MACHINE, L"SOFTWARE\\ORL\\WinVNC3\\Default",  Hive::System,      VncVersion::Vnc3);
    addFromRegistry(out, HKEY_CURRENT_USER,  L"SOFTWARE\\TightVNC\\Server",       Hive::CurrentUser, VncVersion::TightVNC);
    addFromRegistry(out, HKEY_LOCAL_MACHINE, L"SOFTWARE\\TightVNC\\Server",       Hive::System,      VncVersion::TightVNC);

    addFromUltraVnc(out);

    return out;
}
