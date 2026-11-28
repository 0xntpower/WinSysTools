// CredFile.h -- Windows Credentials file parsing and DPAPI decode.
//
// Trust contract: every byte read here, the file on disk and the plaintext
// CryptUnprotectData returns, is untrusted and read only through a bounds-checked
// ByteReader, so a short or hostile structure yields empty fields, never a read
// past the buffer.
//
// A Credentials file on Vista and later is a small CredentialFile header
// followed by one DPAPI blob. CryptUnprotectData turns that blob into a
// CREDENTIAL structure whose fields become the upper-pane columns. On Windows
// XP a single file holds several entries, each prefixed by its own length.
//
// The running-system decode path (CryptUnprotectData) is reproduced here. The
// offline master-key path used by the "Decrypt Credentials files of any system"
// option, which derives keys from the SYSTEM and SECURITY hives of an external
// drive, is out of scope and is noted in analysis/CredentialsFileView.md.
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "CredRecord.h"
#include "../common/ScanResult.h"
#include "../common/WorkerPost.h"

// One decryption request, built from the Decryption Options dialog or the
// command line. source mirrors the original's DataSource value (1..4).
struct DecodeRequest
{
    int source = 2;                        // 1 current user, 2 any system, 3 another user, 4 all users
    std::vector<std::wstring> credFolders; // Windows Credentials folders to scan
    std::wstring password;                 // Windows login password (external path)
    DisplayOptions display;
};

// A Credentials file is a few hundred bytes. Anything larger than this is not
// one and is skipped before it is read.
inline constexpr long long kMaxCredFileBytes = 1024 * 1024;

// Enumerate and decode every Credentials file under the request's folders, one
// CredRecord per decrypted entry. error and where name the first folder or file
// that could not be read (a file that does not decrypt is skipped silently, as
// in the original). A stop request ends the scan between files.
[[nodiscard]] rews::ScanResult<CredRecord> DecodeFolders(const DecodeRequest& req, rews::CancelToken stop = {});

// Decode a single Credentials file. Appends one record per entry it holds and
// returns the number added. readError receives the Win32 error when the file
// could not be opened or read, 0 otherwise.
int DecodeFile(const std::wstring& path, const DecodeRequest& req, std::vector<CredRecord>& out, DWORD* readError = nullptr);

// Parse one already-decrypted Vista CREDENTIAL structure into a record's
// decoded columns (Entry Type, Persist, Modified Time, Entry Name, User Name,
// Password, Decrypted Size). Returns false if the buffer is too small. Exposed
// for the self-check.
[[nodiscard]] bool ParseVistaEntry(const BYTE* plain, size_t size, const DisplayOptions& disp, CredRecord& rec);

// Decode the entries of a decrypted plaintext (the XP multi-entry layout or one
// Vista entry), without the file columns. Exposed for the tests.
[[nodiscard]] std::vector<CredRecord> ParsePlaintext(const std::vector<BYTE>& plain, const DisplayOptions& disp, bool& xp);

// Render the three time columns (Modified Time, File Modified Time, File Created
// Time) again from the stored keys, for the Show Time In GMT toggle.
void RenderTimes(CredRecord& rec, bool gmt);

// Locate the DPAPI blob inside raw file bytes by scanning the first 16 bytes
// for the DPAPI provider GUID, the way the original does. Returns the offset,
// or -1 if no blob is found.
[[nodiscard]] int LocateDpapiBlob(const BYTE* data, size_t size);

// Self-check: parse a synthetic decrypted entry with known, non-secret values
// and confirm every decoded column. detail receives a short pass/fail note.
[[nodiscard]] bool CredSelfTest(std::wstring& detail);
