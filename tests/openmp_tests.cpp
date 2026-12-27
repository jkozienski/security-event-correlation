#include "check.hpp"
#include "correlation/generator.hpp"
#include "correlation/openmp.hpp"
#include "correlation/sequential.hpp"

namespace {
void matches_reference() {
    for (std::size_t features : {0, 3, 8}) {
        correlation::GeneratorConfig g;
        g.history_count = 600; g.query_count = 37; g.feature_count = features; g.seed = 1337;
        const auto data = correlation::generate_dataset(g);
        for (std::uint64_t window : {0, 30, 100000}) {
            for (auto mode : {correlation::SearchMode::TopK, correlation::SearchMode::Threshold}) {
                for (std::size_t k : {0, 1, 10, 5000}) {
                    correlation::SearchConfig c;
                    c.window_seconds = window; c.mode = mode; c.k = k; c.threshold = 0.8;
                    const auto expected = correlation::search_batch_sequential(data.history, data.queries, c);
                    for (int threads : {0, 1, 2, 4, 8, 64})
                        check_equal(correlation::search_batch_openmp(data.history, data.queries, c, threads), expected);
                }
            }
        }
    }
}
void edge_cases() {
    correlation::GeneratorConfig g;
    g.history_count = 50; g.query_count = 3;
    const auto data = correlation::generate_dataset(g);
    const correlation::SearchConfig c;
    check(correlation::search_batch_openmp(data.history, {}, c, 4).empty(), "Empty query set failed");
    const auto no_history = correlation::search_batch_openmp({}, data.queries, c, 4);
    check(no_history.size() == 3 && no_history[0].empty(), "Empty history failed");
    check_equal(correlation::search_batch_openmp(data.history, {data.queries[0]}, c, 16),
                correlation::search_batch_sequential(data.history, {data.queries[0]}, c));
    rejects([&] { correlation::search_batch_openmp(data.history, data.queries, c, -1); });
    auto bad = data.queries;
    bad[1].features.push_back(0.5);
    rejects([&] { correlation::search_batch_openmp(data.history, bad, c, 4); });
    correlation::SearchConfig invalid;
    invalid.threshold = 2.0;
    rejects([&] { correlation::search_batch_openmp(data.history, data.queries, invalid, 4); });
}
}
int main() { return run_tests([] { matches_reference(); edge_cases(); }); }
