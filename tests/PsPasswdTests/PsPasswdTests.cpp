// PsPasswdTests -- the PsPasswd parser, the list exit mapping and the password
// call on an account that does not exist.
//
// PsPasswd.cpp is compiled into this file with its wmain renamed, so the
// functions in its unnamed namespace are reachable. No real password is changed:
// the only ChangePassword call names an account that does not exist on this
// computer, and NetUserSetInfo fails with NERR_UserNotFound before it writes.
#define wmain PsPasswdToolWmain
#include "PsPasswd/PsPasswd.cpp"
#undef wmain

#include <string>
#include <vector>

#include "check.h"

namespace
{
    [[nodiscard]] bool Parse(std::vector<const char*> args, Options& o)
    {
        std::vector<std::string> store{"pspasswd"};
        for (const char* a : args)
        {
            store.emplace_back(a);
        }
        std::vector<char*> argv;
        for (auto& s : store)
        {
            argv.push_back(s.data());
        }
        argv.push_back(nullptr);
        return ParseCommandLine(static_cast<int>(store.size()), argv.data(), o);
    }

    void TestParse()
    {
        for (const auto& bad : std::vector<std::vector<const char*>>{
                 {}, {"-x", "a"}, {"-p", "x", "a"}, {"-u", "x", "a"}, {"\\\\h", "d\\a"}, {"\\\\h", "-u", "x", "d\\a"},
                 {"a", "b", "c"}, {"\\\\h", "\\\\g", "a"}, {"-u"}})
        {
            Options o;
            CHECK(!Parse(bad, o));
        }

        Options local;
        CHECK(Parse({"alice", "-starts-with-dash"}, local));
        CHECK(local.account == "alice" && local.newPassword == "-starts-with-dash");
        CHECK(local.computerList == pstools::LocalComputerName());

        Options empty;
        CHECK(Parse({"alice"}, empty));
        CHECK(empty.newPassword.empty()); // I-8: an omitted new password is an empty one

        Options remote;
        CHECK(Parse({"\\\\h1,h2", "-u", "admin", "-p", "pw", "alice", "new"}, remote));
        CHECK(remote.computerList == "h1,h2" && remote.user == "admin" && remote.password == "pw");
        CHECK(IsTargetList(remote.computerList));

        Options all;
        CHECK(Parse({"\\\\*", "alice"}, all));
        CHECK(all.computerList == "*" && IsTargetList(all.computerList));

        Options file;
        CHECK(Parse({"@hosts.txt", "alice"}, file));
        CHECK(file.computerList == "@hosts.txt" && IsTargetList(file.computerList));

        Options domain;
        CHECK(Parse({"CORP\\alice", "new"}, domain));
        CHECK(!IsTargetList(domain.computerList));
    }

    void TestChange()
    {
        // S-L47: level 1003 reports a missing account the same way the original's
        // level 1 read does, so this exits through the same error text.
        const std::string local = pstools::LocalComputerName();
        CHECK(ChangePassword(local.c_str(), "rews-no-such-account-7d1f", "x") == NERR_UserNotFound);
    }
}

int main()
{
    TestParse();
    TestChange();
    return rews::test::Report("PsPasswdTests");
}
