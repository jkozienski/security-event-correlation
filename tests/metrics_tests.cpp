#include "check.hpp"
#include "metrics.hpp"
#include <cmath>

namespace {
bool near(double a, double b) { return std::abs(a - b) <= 1e-12; }

void percentiles() {
    using correlation::percentile_nearest_rank;
    std::vector<double> twenty, hundred;
    for (int i = 20; i >= 1; --i) twenty.push_back(i);
    for (int i = 100; i >= 1; --i) hundred.push_back(i);
    check(percentile_nearest_rank({7.0}, 50) == 7, "one sample");
    check(percentile_nearest_rank(twenty, 50) == 10, "n=20 p50");
    check(percentile_nearest_rank(twenty, 95) == 19, "n=20 p95");
    check(percentile_nearest_rank(twenty, 96) == 20, "rank rounds up");
    check(percentile_nearest_rank(hundred, 95) == 95 && percentile_nearest_rank(hundred, 99) == 99, "n=100");
    check(percentile_nearest_rank(hundred, 100) == 100, "n=100 p100");
    for (double p : {0.0, 100.5, std::nan("")}) rejects([&] { percentile_nearest_rank(twenty, p); });
    rejects([] { percentile_nearest_rank({}, 50); });
}

std::vector<correlation::Match> matches(std::initializer_list<std::uint64_t> ids) {
    std::vector<correlation::Match> result;
    for (auto id : ids) result.push_back({id, 0, 1.0});
    return result;
}
void quality() {
    using correlation::evaluate_quality;
    const auto q = evaluate_quality({matches({1, 2, 9}), matches({5}), {}}, {{1, 2, 3, 4}, {}, {7}});
    check(q.true_positives == 2 && q.retrieved == 4 && q.relevant == 5, "counts");
    check(near(q.precision, 0.5) && near(q.recall, 0.4) && near(q.f1, 0.4 / 0.9), "ratios");
    const auto wrong = evaluate_quality({matches({2})}, {{1}});
    check(wrong.precision == 0 && wrong.recall == 0 && wrong.f1 == 0, "all wrong");
    const auto nothing_retrieved = evaluate_quality({{}}, {{1}});
    check(std::isnan(nothing_retrieved.precision) && nothing_retrieved.recall == 0, "nothing retrieved");
    const auto nothing_relevant = evaluate_quality({matches({1})}, {{}});
    check(nothing_relevant.precision == 0 && std::isnan(nothing_relevant.recall), "nothing relevant");
}
void memory() {
    const std::vector<char> block(32u << 20, 1);
    const char* volatile keep = block.data();
    check(correlation::peak_memory_bytes() >= block.size() && keep[0] == 1, "memory includes the allocation");
}
}

int main() { return run_tests([] { percentiles(); quality(); memory(); }); }
