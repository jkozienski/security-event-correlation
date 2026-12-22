#include "metrics.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
int checks = 0;
void expect(bool ok, const std::string& what) {
    ++checks;
    if (!ok) throw std::runtime_error("Failed: " + what);
}
bool near(double a, double b) { return std::abs(a - b) <= 1e-12; }

void percentiles() {
    using correlation::percentile_nearest_rank;
    for (double p : {0.001, 50.0, 95.0, 100.0}) expect(percentile_nearest_rank({7.0}, p) == 7.0, "n=1");
    std::vector<double> twenty, hundred;
    for (int i = 20; i >= 1; --i) twenty.push_back(i); // unsorted input
    for (int i = 100; i >= 1; --i) hundred.push_back(i);
    expect(percentile_nearest_rank(twenty, 50) == 10, "n=20 p50");
    expect(percentile_nearest_rank(twenty, 95) == 19, "n=20 p95 is an exact rank");
    expect(percentile_nearest_rank(twenty, 95.1) == 20, "n=20 rank rounds up");
    expect(percentile_nearest_rank(twenty, 100) == 20, "n=20 p100");
    expect(percentile_nearest_rank(hundred, 1) == 1, "n=100 p1");
    expect(percentile_nearest_rank(hundred, 7) == 7, "n=100 p7 is an exact rank");
    expect(percentile_nearest_rank(hundred, 95) == 95, "n=100 p95");
    expect(percentile_nearest_rank(hundred, 99) == 99, "n=100 p99");
    for (double p : {0.0, -1.0, 100.5, std::nan("")}) {
        try {
            percentile_nearest_rank(twenty, p);
            expect(false, "invalid percentile accepted");
        } catch (const std::invalid_argument&) { ++checks; }
    }
    try {
        percentile_nearest_rank({}, 50);
        expect(false, "empty sample accepted");
    } catch (const std::invalid_argument&) { ++checks; }
}

std::vector<correlation::Match> matches(std::initializer_list<std::uint64_t> ids) {
    std::vector<correlation::Match> result;
    for (auto id : ids) result.push_back({id, 0, 1.0});
    return result;
}

void quality() {
    using correlation::evaluate_quality;
    // Query 1: 2 of 3 retrieved are relevant, 2 of 4 found. Query 2: nothing relevant.
    // Query 3: nothing retrieved, 1 relevant.
    const auto q = evaluate_quality({matches({1, 2, 9}), matches({5}), {}}, {{1, 2, 3, 4}, {}, {7}});
    expect(q.true_positives == 2 && q.retrieved == 4 && q.relevant == 5, "counts");
    expect(q.queries_without_results == 1 && q.queries_without_relevant == 1, "empty query counts");
    expect(near(q.precision, 0.5) && near(q.recall, 0.4), "micro precision and recall");
    expect(near(q.f1, 2 * 0.5 * 0.4 / 0.9), "f1");
    expect(near(q.macro_recall, 0.25), "macro recall of queries 1 and 3");

    const auto perfect = evaluate_quality({matches({1})}, {{1}});
    expect(perfect.precision == 1 && perfect.recall == 1 && perfect.f1 == 1 && perfect.macro_recall == 1, "perfect");
    const auto wrong = evaluate_quality({matches({2})}, {{1}});
    expect(wrong.precision == 0 && wrong.recall == 0 && wrong.f1 == 0 && wrong.macro_recall == 0, "all wrong");
    const auto nothing_retrieved = evaluate_quality({{}}, {{1}});
    expect(std::isnan(nothing_retrieved.precision) && nothing_retrieved.recall == 0 &&
           std::isnan(nothing_retrieved.f1), "nothing retrieved");
    const auto nothing_relevant = evaluate_quality({matches({1})}, {{}});
    expect(nothing_relevant.precision == 0 && std::isnan(nothing_relevant.recall) &&
           std::isnan(nothing_relevant.f1) && std::isnan(nothing_relevant.macro_recall), "nothing relevant");
    for (const auto& empty : {evaluate_quality({}, {}), evaluate_quality({{}}, {{}})})
        expect(std::isnan(empty.precision) && std::isnan(empty.recall) && std::isnan(empty.f1) &&
               std::isnan(empty.macro_recall), "everything empty");
    try {
        evaluate_quality({{}}, {});
        expect(false, "size mismatch accepted");
    } catch (const std::invalid_argument&) { ++checks; }
}

void memory() {
#if defined(_WIN32) || defined(__linux__)
    const std::vector<char> block(32u << 20, 1); // touched, hence resident
    const char* volatile keep = block.data();  // keeps the optimizer from removing the block
    const auto current = correlation::current_memory_bytes();
    const auto peak = correlation::peak_memory_bytes();
    expect(current >= block.size() && peak >= block.size(), "memory includes the allocation");
    expect(keep[block.size() - 1] == 1, "block used");
#endif
}
} // namespace

int main() {
    try {
        percentiles();
        quality();
        memory();
        std::cout << checks << " metric checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
