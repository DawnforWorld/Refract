#include "test.hpp"
#include <refract/experiments.hpp>

int main()
{
    return runTests([] {
        const auto results = refract::teachingExperiments();
        CHECK(results.size() == 5);
        for (std::size_t i = 0; i < results.size(); ++i) {
            const auto& r = results[i];
            std::cout << r.sample << "  " << r.explained << "/" << r.total
                      << "  " << r.expression << " -> " << r.simplified << "  " << r.unknown
                      << (r.compared ? "  differences=" + std::to_string(r.differences)
                           + "/" + std::to_string(r.compared) : "  not compared")
                      << "  " << r.firstDifference << '\n';
            if (i < 3) {
                CHECK(r.explained == r.total && r.unknown.empty());
                CHECK(r.compared == 256 && !r.differences && r.firstDifference.empty());
                CHECK(r.simplified == "(x + 7)" && r.expression != r.simplified);
            }
        }
        CHECK(results[3].explained == 3 && results[3].total == 8 && !results[3].unknown.empty());
        CHECK(results[3].compared == 0 && results[3].simplified.empty());
        CHECK(results[4].compared == 256 && results[4].differences == 256);
        CHECK(results[4].firstDifference == "x=0 expected=7 lifted=7 result=8");
    });
}
