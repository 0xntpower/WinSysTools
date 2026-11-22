// PsFileTests -- the PsFile argument grammar.
//
// PsFile.cpp is compiled into this file with its wmain renamed, so its parser in
// the unnamed namespace is reachable. Nothing here lists or closes a file.
#define wmain PsFileToolWmain
#include "PsFile/PsFile.cpp"
#undef wmain

#include <string>
#include <vector>

#include "check.h"

namespace
{
    [[nodiscard]] bool ParseArgs(std::vector<const char*> args, Options& o)
    {
        std::vector<std::string> store{"psfile"};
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
        return Parse(static_cast<int>(store.size()), argv.data(), o);
    }
}

int main()
{
    for (const auto& bad : std::vector<std::vector<const char*>>{
             {"-z"}, {"-c"}, {"-c", "12"}, {"-p", "x"}, {"-u", "x"}, {"12", "C:\\x"}, {"\\\\a", "\\\\b"}, {"-u"},
             {"99999999999999999999"}})
    {
        Options o;
        CHECK(!ParseArgs(bad, o));
    }

    Options none;
    CHECK(ParseArgs({}, none));
    CHECK(!none.haveId && !none.havePath && !none.computerSpecified);

    Options id;
    CHECK(ParseArgs({"\\\\host", "-u", "admin", "-p", "pw", "42", "-c"}, id));
    CHECK(id.computer == "host" && id.haveId && id.fileId == 42 && id.closeFile);
    CHECK(id.user == "admin" && id.password == "pw");

    Options path;
    CHECK(ParseArgs({"C:\\Data"}, path));
    CHECK(path.havePath && path.path == "C:\\Data" && !path.closeFile);

    Options dash;
    CHECK(ParseArgs({"-", "C:\\Data"}, dash));
    CHECK(dash.havePath);

    return rews::test::Report("PsFileTests");
}
