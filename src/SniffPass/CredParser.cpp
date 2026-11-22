// CredParser.cpp -- reproduction of the original credential state machine
// (sub_14000DCF0). It scans a connection's segments, splits each into CRLF lines, and
// runs the protocol detectors. Segment index drives the POP3, FTP and SMTP timing, the
// same way the original keys off the packet index. Only the five plaintext auth schemes
// the original handles are recovered here.
//
// Every byte here is untrusted network data. Each read is bounded by the std::string it
// comes from. The original copies into fixed buffers (a 1022-character line, 128
// characters of user and password, a 31-character IMAP tag, a decode buffer of 1000 or
// 256 bytes). The recreation keeps the whole value instead, a recorded deviation.
// Everything else follows the decompiled control flow, including its quirks, which the
// tests pin (T-M4).
#include "CredParser.h"
#include "Columns.h"
#include <cctype>

namespace
{
    // Case insensitive first occurrence index, or -1. Matches sub_140004DFC.
    int findCI(const std::string& hay, const char* needle)
    {
        size_t nlen = 0;
        while (needle[nlen]) ++nlen;
        if (nlen == 0 || hay.size() < nlen) return -1;
        for (size_t i = 0; i + nlen <= hay.size(); ++i)
        {
            size_t k = 0;
            for (; k < nlen; ++k)
                if (std::tolower(static_cast<unsigned char>(hay[i + k])) != std::tolower(static_cast<unsigned char>(needle[k]))) break;
            if (k == nlen) return static_cast<int>(i);
        }
        return -1;
    }

    bool startsWithCI(const std::string& s, const std::string& prefix)
    {
        if (prefix.size() > s.size()) return false;
        for (size_t i = 0; i < prefix.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(prefix[i]))) return false;
        return true;
    }

    bool ieq(const std::string& a, const char* b)
    {
        size_t i = 0;
        for (; i < a.size() && b[i]; ++i)
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
        return i == a.size() && b[i] == 0;
    }

    // The original keeps every decoded value in a char buffer and reads it back as a C
    // string, so a decoded NUL ends the value.
    std::string cstr(const std::string& s)
    {
        return s.substr(0, s.find('\0'));
    }

    // Split on single spaces, dropping empty tokens. Matches sub_14000DBB8.
    std::vector<std::string> splitSpace(const std::string& s)
    {
        std::vector<std::string> out;
        size_t i = 0;
        while (i < s.size())
        {
            while (i < s.size() && s[i] == ' ') ++i;
            size_t start = i;
            while (i < s.size() && s[i] != ' ') ++i;
            if (i > start) out.emplace_back(s.substr(start, i - start));
        }
        return out;
    }

    // The quote aware split of the IMAP LOGIN path, a literal port of the loop inside
    // sub_14000DCF0. A token ends at an unquoted space or at the end of the line. When it
    // holds a quote, the token is what lies between the first opening quote and the last
    // closing quote. strchr("\"", c) also matches the terminating NUL, so an unterminated
    // quote is closed by the end of the line. Leading spaces are then dropped by the
    // original's counting loop, which stops early on a long run, and trailing spaces are
    // trimmed. An empty token is kept.
    std::vector<std::string> splitQuoted(const std::string& s)
    {
        std::vector<std::string> out;
        const auto at = [&s](size_t k) { return k < s.size() ? s[k] : '\0'; };
        size_t pos = 0;   // index of the next character, the original's uVar20
        size_t start = 0; // first character of the token, local_ae8
        while (at(pos) != '\0')
        {
            bool inQuote = false;
            long long qOpen = -1;
            long long qClose = -1;
            char c = '\0';
            for (;;)
            {
                c = at(pos);
                if (c == '"' || c == '\0')
                {
                    inQuote = !inQuote;
                    if (inQuote)
                    {
                        if (qOpen < 0) qOpen = static_cast<long long>(pos);
                    }
                    else
                    {
                        qClose = static_cast<long long>(pos);
                    }
                }
                if (c == '\0' || (c == ' ' && !inQuote)) break;
                ++pos;
            }
            long long len = static_cast<long long>(pos) - static_cast<long long>(start);
            size_t from = start;
            if (qOpen >= 0 && qClose >= 0)
            {
                from = static_cast<size_t>(qOpen + 1);
                len = qClose - qOpen - 1;
            }
            std::string tok;
            if (len > 0)
            {
                long long counted = 0;
                do
                {
                    if (at(from) == ' ')
                    {
                        --len;
                        ++from;
                    }
                    ++counted;
                } while (counted < len);
                if (len > 0)
                {
                    tok = s.substr(from, static_cast<size_t>(len));
                    while (!tok.empty() && tok.back() == ' ') tok.pop_back();
                }
            }
            out.emplace_back(std::move(tok));
            start = pos;
            if (c != '\0')
            {
                ++pos;
                start = pos;
            }
        }
        return out;
    }

    // Split a segment into lines on CR, LF or CRLF, stopping at a NUL.
    std::vector<std::string> splitLines(const std::string& seg)
    {
        std::vector<std::string> out;
        size_t i = 0;
        while (i < seg.size() && seg[i] != 0)
        {
            size_t start = i;
            while (i < seg.size() && seg[i] != '\r' && seg[i] != '\n' && seg[i] != 0) ++i;
            out.emplace_back(seg.substr(start, i - start));
            if (i < seg.size() && seg[i] == '\r' && i + 1 < seg.size() && seg[i + 1] == '\n') ++i;
            if (i < seg.size() && seg[i] != 0) ++i;
        }
        return out;
    }

    // Drop leading spaces and tabs, matching the original's skip before each detector.
    std::string lstripWs(const std::string& line)
    {
        size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        return line.substr(i);
    }

    // sub_140001C6C: the alphabet value, 0 for any other character.
    int b64Value(char c)
    {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return 0;
    }
}

// sub_140001CA8, without its output size cap. The input is read as a C string. Nothing
// is decoded below three characters. A group of four is decoded while at least three
// characters remain, and a short last group reads the terminator as value 0. A '=' in
// the third or fourth place of a group ends the output after one or two bytes of that
// group. Characters outside the alphabet count as 0, as in the original.
std::string Base64Decode(const std::string& input)
{
    const std::string in = cstr(input);
    std::string out;
    if (in.size() < 3) return out;
    const size_t last = in.size() - 3;
    const auto at = [&in](size_t k) { return k < in.size() ? in[k] : '\0'; };
    for (size_t pos = 0; pos <= last; pos += 4)
    {
        const int a = b64Value(at(pos));
        const int b = b64Value(at(pos + 1));
        const int c = b64Value(at(pos + 2));
        const int d = b64Value(at(pos + 3));
        out.push_back(static_cast<char>((a << 2) | (b >> 4)));
        if (at(pos + 2) == '=') break;
        out.push_back(static_cast<char>(((b << 4) | (c >> 2)) & 0xFF));
        if (at(pos + 3) == '=') break;
        out.push_back(static_cast<char>(((c << 6) | d) & 0xFF));
    }
    return out;
}

void ParseConnection(const Connection& conn, std::vector<Credential>& out)
{
    std::string user, pass, imapTag;
    int state = 0;            // local_res20: 1 SMTP after AUTH LOGIN, 2 POP3, 3 IMAP after LOGIN, 4 FTP
    int userSeg = -1;         // local_aec
    int authSeg = -1;         // local_adc
    int smtpPrompts = 0;      // local_b28

    auto emit = [&](int proto, bool swap) {
        Credential c;
        c.protocol = proto;
        if (swap) { c.localIP = conn.bIP; c.localPort = conn.bPort; c.remoteIP = conn.aIP; c.remotePort = conn.aPort; }
        else      { c.localIP = conn.aIP; c.localPort = conn.aPort; c.remoteIP = conn.bIP; c.remotePort = conn.bPort; }
        c.user = user;
        c.pass = pass;
        out.push_back(std::move(c));
    };

    for (int seg = 0; seg < static_cast<int>(conn.segments.size()); ++seg)
    {
        bool httpFlag = false;    // bVar3, reset per segment
        int lineIdx = 0;          // local_af0

        for (const std::string& raw : splitLines(conn.segments[seg]))
        {
            const std::string i = lstripWs(raw);

            const int userPos = findCI(i, "user ");
            const int passPos = findCI(i, "pass ");
            const int getPos  = findCI(i, "get ");
            const int loginPos = findCI(i, "login ");

            // HTTP basic auth: an Authorization header on a GET connection.
            if (httpFlag && findCI(i, "authorization") == 0)
            {
                auto toks = splitSpace(i);
                if (toks.size() >= 3 && ieq(toks[toks.size() - 2], "basic"))
                {
                    const std::string dec = cstr(Base64Decode(toks.back()));
                    const size_t colon = dec.find(':');
                    if (colon != std::string::npos)
                    {
                        user = dec.substr(0, colon);
                        pass = dec.substr(colon + 1);
                        emit(PROTO_HTTP, false);
                        user.clear(); pass.clear();
                        break;
                    }
                }
            }
            if (getPos == 0 && lineIdx == 0) httpFlag = true;

            // IMAP tagged response after a LOGIN closes the record. The original compares
            // strlen(tag) characters, so an empty tag matches any line.
            if (state == 3 && startsWithCI(i, imapTag))
            {
                emit(PROTO_IMAP, true);
                user.clear(); pass.clear(); state = 0;
                break;
            }

            // IMAP LOGIN, as "<tag> LOGIN <user> <pass>".
            if (loginPos > 0)
            {
                auto toks = splitQuoted(i);
                if (toks.size() == 4 && ieq(toks[1], "login"))
                {
                    state = 3;
                    user = toks[2]; pass = toks[3]; imapTag = toks[0];
                }
            }

            // POP3 / FTP username line.
            if (userPos == 0 && user.empty())
            {
                user = i.substr(5);
                userSeg = seg;
            }

            // POP3 / FTP password line. It closes the record only when both values are
            // non-empty. Without a user the line goes straight to the SMTP check.
            bool replyCheck = true;
            if (passPos == 0 && pass.empty())
            {
                if (user.empty())
                {
                    replyCheck = false;
                }
                else
                {
                    pass = i.substr(5);
                    if (!pass.empty())
                    {
                        emit(state, true);
                        user.clear(); pass.clear(); state = 0;
                    }
                }
            }

            // POP3 vs FTP: the server reply in the segment right after the username. A
            // '+' marks POP3 and skips the SMTP check for this line, as the original does.
            bool smtpCheck = true;
            if (replyCheck && !user.empty() && userSeg + 1 == seg)
            {
                if (!i.empty() && i[0] == '+')
                {
                    state = 2;
                    smtpCheck = false;
                }
                else if (!i.empty() && std::isdigit(static_cast<unsigned char>(i[0])))
                {
                    state = 4;
                }
            }

            // SMTP AUTH LOGIN base64 handshake, keyed off the segment distance from AUTH.
            if (smtpCheck && state == 1)
            {
                const int d = seg - authSeg;
                if ((d == 1 || d == 3) && startsWithCI(i, "334 ")) ++smtpPrompts;
                if (d == 2 || d == 4)
                {
                    auto toks = splitSpace(i);
                    if (toks.size() == 1)
                    {
                        const std::string dec = cstr(Base64Decode(toks[0]));
                        if (d == 2) user = dec;
                        if (d == 4)
                        {
                            pass = dec;
                            if (smtpPrompts == 2)
                            {
                                emit(PROTO_SMTP, true);
                                user.clear(); pass.clear(); state = 0;
                            }
                        }
                    }
                }
            }

            // AUTH LOGIN command opens the SMTP state.
            if (startsWithCI(i, "auth "))
            {
                auto toks = splitSpace(i);
                if (toks.size() == 2 && ieq(toks[0], "auth") && ieq(toks[1], "login"))
                {
                    state = 1; authSeg = seg; smtpPrompts = 0;
                }
            }

            ++lineIdx;
        }
    }
}

// ---------------------------------------------------------------------------
// Self test. Each vector is a hand built byte stream with invented values. No real
// capture and no real credential is ever involved.
namespace
{
    struct Vector
    {
        const char* name;
        Connection  conn;
        int         proto;
        const char* user;
        const char* pass;
    };

    Connection makeConn(std::vector<std::string> segs)
    {
        Connection c;
        c.aIP = 0x0100007F;   // 127.0.0.1
        c.bIP = 0x0101A8C0;   // 192.168.1.1
        c.aPort = 1050;
        c.bPort = 110;
        c.segments = std::move(segs);
        return c;
    }
}

bool RunParserSelfTest(std::string& report)
{
    std::vector<Vector> vectors = {
        // POP3: USER then a server +OK then PASS.
        { "POP3", makeConn({ "USER alice\r\n", "+OK\r\n", "PASS wonderland\r\n" }),
          PROTO_POP3, "alice", "wonderland" },
        // FTP: USER then a 3 digit server reply then PASS.
        { "FTP", makeConn({ "USER bob\r\n", "331 Password required\r\n", "PASS buildr\r\n" }),
          PROTO_FTP, "bob", "buildr" },
        // IMAP: a tagged LOGIN then the tagged OK response.
        { "IMAP", makeConn({ "a1 LOGIN carol p@ssw0rd\r\n", "a1 OK LOGIN completed\r\n" }),
          PROTO_IMAP, "carol", "p@ssw0rd" },
        // SMTP: AUTH LOGIN then the two base64 334 prompts and the two base64 replies.
        { "SMTP", makeConn({ "AUTH LOGIN\r\n", "334 VXNlcm5hbWU6\r\n", "ZGVtbw==\r\n",
                             "334 UGFzc3dvcmQ6\r\n", "czNjcjN0\r\n" }),
          PROTO_SMTP, "demo", "s3cr3t" },
        // HTTP basic: a GET request with an Authorization header, one segment.
        { "HTTP", makeConn({ "GET /secure HTTP/1.1\r\nHost: example.test\r\n"
                             "Authorization: Basic d2VidXNlcjp3M2JwNHNz\r\n\r\n" }),
          PROTO_HTTP, "webuser", "w3bp4ss" },
    };

    bool allPass = true;
    for (const Vector& v : vectors)
    {
        std::vector<Credential> got;
        ParseConnection(v.conn, got);
        bool ok = got.size() == 1 && got[0].protocol == v.proto &&
                  got[0].user == v.user && got[0].pass == v.pass;
        if (!ok) allPass = false;
        report += v.name;
        report += ok ? ": PASS" : ": FAIL";
        if (!ok)
        {
            report += " (got ";
            report += std::to_string(got.size());
            report += " rows";
            if (!got.empty())
            {
                report += ", proto=" + std::to_string(got[0].protocol);
                report += " user=" + got[0].user + " pass=" + got[0].pass;
            }
            report += ")";
        }
        report += "\n";
    }
    return allPass;
}
