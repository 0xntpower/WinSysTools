// PsExecTests -- the PsExec parser, the raw argument tail (S-L48), the exact
// narrowing it relies on, and the limited-user token (S-L5), compiled from the
// shipped headers.
//
// Nothing here starts a process. The limited token is built from this test's
// own token and only inspected, never used.
#include "PsExec/CommandLine.h"
#include "PsExec/LocalExec.h"

#include <string>
#include <vector>

#include "check.h"

namespace
{
    struct Argv
    {
        std::vector<std::string> store;
        std::vector<char*> ptrs;

        explicit Argv(std::vector<const char*> args)
        {
            for (const char* a : args)
            {
                store.emplace_back(a);
            }
            for (auto& s : store)
            {
                ptrs.push_back(s.data());
            }
            ptrs.push_back(nullptr);
        }

        [[nodiscard]] int Count() const
        {
            return static_cast<int>(store.size());
        }

        [[nodiscard]] char** Data()
        {
            return ptrs.data();
        }
    };

    void TestRawTail()
    {
        std::string tail;
        {
            // -accepteula and -nobanner were stripped from argv but stay in the raw line.
            Argv a({"C:\\t\\psexec.exe", "cmd", "/c", "echo a  b"});
            CHECK(psexec::RawArgumentTail(L"\"C:\\t\\psexec.exe\" -accepteula -nobanner cmd /c \"echo a  b\"", a.Data(),
                                          1, tail));
            CHECK(tail == "/c \"echo a  b\"");
        }
        {
            // A quoted command loses its closing quote and one space, nothing more.
            Argv a({"psexec", "C:\\Program Files\\a.exe", "x y", "z"});
            CHECK(psexec::RawArgumentTail(L"psexec \"C:\\Program Files\\a.exe\" \"x y\"   z", a.Data(), 1, tail));
            CHECK(tail == "\"x y\"   z");
        }
        {
            Argv a({"psexec", "-d", "cmd"});
            CHECK(psexec::RawArgumentTail(L"psexec -d cmd", a.Data(), 2, tail));
            CHECK(tail.empty());
        }
        {
            // A token the raw line does not hold falls back to the argv join.
            Argv a({"psexec", "cmd", "x"});
            CHECK(!psexec::RawArgumentTail(L"psexec other x", a.Data(), 1, tail));
            CHECK(!psexec::RawArgumentTail(nullptr, a.Data(), 1, tail));
        }

        std::string narrow;
        CHECK(psexec::NarrowExact(L"plain text", narrow) && narrow == "plain text");
        CHECK(psexec::NarrowExact(L"", narrow) && narrow.empty());
        // A fullwidth quote has only a best-fit ANSI form, so it is refused.
        CHECK(!psexec::NarrowExact(L"a\xFF02" L"b", narrow));
    }

    void TestParse()
    {
        for (const auto& bad : std::vector<std::vector<const char*>>{
                 {"psexec"}, {"psexec", "-zz"}, {"psexec", "-l", "-h", "cmd"}, {"psexec", "-p", "x", "cmd"},
                 {"psexec", "-f", "cmd"}, {"psexec", "-u"}, {"psexec", "\\\\a", "\\\\b", "cmd"}})
        {
            Argv a(bad);
            psexec::Options o;
            bool service = false;
            CHECK(!psexec::ParseCommandLine(a.Count(), a.Data(), o, service));
        }

        // The test's own command line does not hold these tokens, so the tail is
        // the argv join.
        Argv joined({"rews-not-in-the-command-line", "-d", "-low", "-a", "1,3", "cmd", "/c", "echo", "x"});
        psexec::Options o;
        bool service = false;
        CHECK(psexec::ParseCommandLine(joined.Count(), joined.Data(), o, service));
        CHECK(o.app == "cmd" && o.args == "/c echo x" && o.dontWait && !service);
        CHECK(o.priorityClass == IDLE_PRIORITY_CLASS && o.affinityMask == 0xA);

        // -u with -l parses. main refuses the pair before the local launch (S-M10).
        Argv ul({"psexec", "-u", "x", "-p", "y", "-l", "cmd"});
        psexec::Options u;
        CHECK(psexec::ParseCommandLine(ul.Count(), ul.Data(), u, service));
        CHECK(u.haveUser && u.limited);

        std::string account;
        std::string domain;
        psexec::SplitUser("CORP\\alice", account, domain);
        CHECK(account == "alice" && domain == "CORP");
    }

    void TestLimitedToken()
    {
        rews::UniqueHandle self;
        CHECK(::OpenProcessToken(::GetCurrentProcess(), psexec::kTokenAccess, self.put()) != FALSE);
        if (!self)
        {
            return;
        }
        const rews::UniqueHandle limited(psexec::CreateLimitedUserToken(self.get()));
        CHECK(static_cast<bool>(limited));
        if (!limited)
        {
            return;
        }

        // S-L5: the token comes back only at Low integrity.
        BYTE buffer[256] = {};
        DWORD len = 0;
        CHECK(::GetTokenInformation(limited.get(), TokenIntegrityLevel, buffer, sizeof(buffer), &len) != FALSE);
        const auto* label = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(buffer);
        const DWORD rid = *::GetSidSubAuthority(label->Label.Sid, *::GetSidSubAuthorityCount(label->Label.Sid) - 1);
        CHECK(rid == SECURITY_MANDATORY_LOW_RID);

        // Administrators, when present, is deny-only.
        std::vector<BYTE> groups(64 * 1024);
        CHECK(::GetTokenInformation(limited.get(), TokenGroups, groups.data(), static_cast<DWORD>(groups.size()), &len) !=
              FALSE);
        SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
        PSID admins = nullptr;
        CHECK(::AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0,
                                         &admins) != FALSE);
        const auto* tg = reinterpret_cast<const TOKEN_GROUPS*>(groups.data());
        for (DWORD i = 0; i < tg->GroupCount; ++i)
        {
            if (::EqualSid(tg->Groups[i].Sid, admins))
            {
                CHECK((tg->Groups[i].Attributes & SE_GROUP_USE_FOR_DENY_ONLY) != 0);
            }
        }
        ::FreeSid(admins);
    }
}

int main()
{
    TestRawTail();
    TestParse();
    TestLimitedToken();
    return rews::test::Report("PsExecTests");
}
