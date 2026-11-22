// PsPingTests -- the PsPing argument parser, compiled from the shipped headers.
// The expected results are what psping64.exe does on the same command lines
// (compared through quietrun on 2026-11-22, analysis\PsPing.md).
#include "PsPing/CommandLine.h"

#include <climits>
#include <string>
#include <vector>

#include "check.h"

namespace
{
    struct Parsed
    {
        bool ok = false;
        psping::Options options;
    };

    [[nodiscard]] Parsed Parse(std::vector<std::string> args)
    {
        args.insert(args.begin(), "psping");
        std::vector<char*> argv;
        for (auto& a : args)
        {
            argv.push_back(a.data());
        }
        argv.push_back(nullptr);
        Parsed p;
        int exitCode = 0;
        p.ok = psping::ParseArguments(static_cast<int>(args.size()), argv.data(), p.options, exitCode);
        return p;
    }

    void TestSpecRule()
    {
        CHECK(psping::IsHistogramSpec("127.0.0.1"));
        CHECK(psping::IsHistogramSpec(","));
        CHECK(psping::IsHistogramSpec("1.5.5,2"));
        CHECK(!psping::IsHistogramSpec("127.0.0.1:80"));
        CHECK(!psping::IsHistogramSpec("5x"));
        CHECK(!psping::IsHistogramSpec("-n"));
        CHECK(!psping::IsHistogramSpec(""));
        CHECK(!psping::IsHistogramSpec(nullptr));

        std::vector<float> v;
        psping::AppendHistogramValues("1.5.5,2", v);
        CHECK(v.size() == 2 && v[0] == 1.5f && v[1] == 2.0f);
        v.clear();
        psping::AppendHistogramValues(",5", v);
        CHECK(v.empty());
        psping::AppendHistogramValues("5,,6", v);
        CHECK(v.size() == 1 && v[0] == 5.0f);
        v.clear();
        psping::AppendHistogramValues("0.01,0.05,1", v);
        CHECK(v.size() == 3);

        CHECK(psping::TruncateToInt(4.9f) == 4);
        CHECK(psping::TruncateToInt(0.5f) == 0);
        CHECK(psping::TruncateToInt(1e11f) == INT_MIN);
    }

    void TestParse()
    {
        // G8-2: a destination with a port after -h is not a spec.
        Parsed p = Parse({"-h", "127.0.0.1:80"});
        CHECK(p.ok && p.options.histogram && p.options.buckets == 20);
        CHECK(p.options.destHost == "127.0.0.1" && p.options.destPort == "80");

        // One value below 1 is usage.
        CHECK(!Parse({"-h", "0.5", "127.0.0.1"}).ok);
        CHECK(!Parse({"-h", "0", "127.0.0.1"}).ok);

        // A spec with no number draws no histogram.
        p = Parse({"-h", ",", "127.0.0.1"});
        CHECK(p.ok && !p.options.histogram);

        // Lists are sorted. Two -h add to one list.
        p = Parse({"-h", "3,1", "127.0.0.1"});
        CHECK(p.ok && p.options.customBounds == std::vector<float>({1.0f, 3.0f}));
        CHECK(!Parse({"-h", "5", "-h", "127.0.0.1"}).ok);

        // -h with no spec after it keeps the default count.
        p = Parse({"-h", "-n", "3", "127.0.0.1"});
        CHECK(p.ok && p.options.histogram && p.options.buckets == 20 && p.options.count == 3);

        // The argument after the destination is skipped unread.
        p = Parse({"-n", "3", "127.0.0.1", "-h"});
        CHECK(p.ok && !p.options.histogram);
        CHECK(!Parse({"127.0.0.1", "-n", "2"}).ok);
        CHECK(!Parse({"-n", "2", "127.0.0.1", "x", "127.0.0.2"}).ok);
        p = Parse({"-n", "2", "127.0.0.1", "skipped"});
        CHECK(p.ok && p.options.destHost == "127.0.0.1");
    }
} // namespace

int main()
{
    TestSpecRule();
    TestParse();
    return rews::test::Report("PsPingTests");
}
