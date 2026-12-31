#include "test.hpp"
#include <refract/trace.hpp>

#include <fstream>
#include <sstream>

using namespace refract;

namespace {
void checkTrace()
{
    const auto f = decode(examplePe(Architecture::x86));
    std::ifstream file("data/diamond.trace.json");
    CHECK(file.good());
    std::ostringstream buffer;
    buffer << file.rdbuf();
    const auto text = buffer.str();
    const auto trace = parseTrace(text, f);
    CHECK(trace.run == "demo-01" && trace.events.size() == 11);
    CHECK(!trace.find({7, 4}) && trace.find({7, 5}) == 5 && trace.find({8, 1}) == 2);
    const auto& events = trace.events;
    CHECK(events[0].instruction == f.entry && events[0].mapping == "bytes match");
    CHECK(events[1].mapping == "address only" && events[1].instruction == f.entry + 2);
    CHECK(!events[2].instruction && events[2].mapping == "unmapped");
    CHECK(!events.back().instruction && events.back().mapping == "code mismatch" && !events.back().complete);
    CHECK(events[1].dependencies[0].writer == events[0].id);
    CHECK(events[1].dependencies[0].certainty == Certainty::initialUnknown);
    CHECK(events[5].missingBefore == 1 && !events[5].dependencies[0].writer);
    CHECK(events[5].dependencies[0].certainty == Certainty::missing);
    CHECK(events[6].dependencies[0].certainty == Certainty::missing);
    CHECK(events[6].dependencies[2].writer == events[2].id);
    CHECK(events[7].dependencies[0].writer == events[5].id);
    CHECK(events[7].dependencies[0].certainty == Certainty::missing);
    CHECK(events[9].dependencies[0].writer == events[8].id);
    CHECK(events[9].dependencies[0].certainty == Certainty::observed);
    CHECK(events[9].dependencies[1].certainty == Certainty::missing);
    const auto replace = [&](const std::string& from, const std::string& to) {
        auto copy = text;
        copy.replace(copy.find(from), from.size(), to);
        return parseTrace(copy, f);
    };
    const auto continuous = replace("\"seq\": 5", "\"seq\": 4");
    CHECK(continuous.events[6].dependencies[0].writer == events[2].id);
    CHECK(continuous.events[6].dependencies[1].writer == events[4].id);
    CHECK(continuous.events[5].dependencies[0].writer == events[3].id);
    rejects([&] { replace("\"seq\": 2", "\"seq\": 1"); });
    rejects([&] { replace("\"size\":2", "\"size\":0"); });
    rejects([&] { replace("\"size\":2", "\"size\":1"); });
    rejects([&] { replace("\"memory\":64", "\"memory\":18446744073709551615"); });
    rejects([&] { parseTrace(text, integerExample()); });
}
} // namespace

int main() { return runTests(checkTrace); }
