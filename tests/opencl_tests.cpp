#include "check.hpp"
#include "correlation/generator.hpp"
#include "correlation/opencl.hpp"
#include "correlation/sequential.hpp"

namespace {
using correlation::OpenClOptions;
using correlation::OpenClSearcher;
using correlation::SearchMode;
void matches_reference() {
    const std::vector<OpenClOptions> settings{{}, {1, 1000, 1}, {5, 7, 8}, {64, 600, 32}, {37, 128, 16}};
    std::vector<std::unique_ptr<OpenClSearcher>> searchers;
    for (const auto& s : settings) searchers.push_back(std::make_unique<OpenClSearcher>(s));
    for (std::size_t features : {0, 3, 8}) {
        correlation::GeneratorConfig g;
        g.history_count = 300; g.query_count = 11; g.feature_count = features; g.seed = 1337;
        const auto data = correlation::generate_dataset(g);
        for (std::uint64_t window : {0, 30, 100000}) {
            for (bool uneven_weights : {false, true}) {
                correlation::SearchConfig c;
                c.window_seconds = window;
                c.threshold = 0.6;
                if (uneven_weights) c.weights = {0.1, 0.7, 1.3, 0.0, 2.9, 3.7};
                c.mode = SearchMode::Threshold;
                const auto expected = correlation::search_batch_sequential(data.history, data.queries, c);
                for (auto& s : searchers) check_equal(s->search(data.history, data.queries, c), expected);
                c.mode = SearchMode::TopK;
                for (std::size_t k : {0, 1, 10, 5000}) {
                    c.k = k;
                    const auto top = correlation::search_batch_sequential(data.history, data.queries, c);
                    for (auto& s : searchers) check_equal(s->search(data.history, data.queries, c), top);
                }
            }
        }
    }
}
void larger_run() {
    correlation::GeneratorConfig g;
    g.history_count = 70000; g.query_count = 1100;
    const auto data = correlation::generate_dataset(g);
    correlation::SearchConfig c;
    c.window_seconds = 20000;
    OpenClSearcher searcher;
    correlation::OpenClStats stats;
    check_equal(searcher.search(data.history, data.queries, c, &stats),
                correlation::search_batch_sequential(data.history, data.queries, c));
    check(stats.history_tile < g.history_count && stats.query_tile < g.query_count, "Expected several tiles");
    c.mode = SearchMode::Threshold; c.threshold = 0.99;
    check_equal(searcher.search(data.history, data.queries, c),
                correlation::search_batch_sequential(data.history, data.queries, c));
}
void result_buffer_overflow() {
    correlation::GeneratorConfig g;
    g.history_count = 5000; g.query_count = 600;
    const auto data = correlation::generate_dataset(g);
    correlation::SearchConfig c;
    c.window_seconds = 1000000; c.mode = SearchMode::Threshold; c.threshold = 0;
    check_equal(OpenClSearcher().search(data.history, data.queries, c),
                correlation::search_batch_sequential(data.history, data.queries, c));
}
void ties_and_boundaries() {
    std::vector<correlation::Event> history;
    for (std::uint64_t id : {9, 3, 7, 1, 5, 8, 2, 6, 4})
        history.push_back({id, 1000 + (id % 3) * 100, 1, 1, 1, 1, 1, {0.5}});
    history.push_back({20, 1500, 1, 1, 1, 1, 1, {0.5}});
    history.push_back({21, 1501, 1, 1, 1, 1, 1, {0.5}});
    history.push_back({22, 499, 1, 1, 1, 1, 1, {0.5}});
    history.push_back({23, 500, 1, 1, 1, 1, 1, {1.0}});
    const std::vector<correlation::Event> queries{{5, 1500, 1, 1, 1, 1, 1, {0.5}}, {100, 1500, 2, 1, 1, 1, 1, {0.25}},
                                                  {101, 0, 1, 1, 1, 1, 1, {0.5}}};
    correlation::SearchConfig c;
    c.window_seconds = 1000;
    for (std::size_t history_tile : {1, 5, 100}) {
        OpenClSearcher searcher({2, history_tile, 0});
        for (std::size_t k : {1, 4, 9, 50}) {
            c.mode = SearchMode::TopK; c.k = k;
            check_equal(searcher.search(history, queries, c), correlation::search_batch_sequential(history, queries, c));
        }
        c.mode = SearchMode::Threshold;
        const double exact = correlation::similarity(queries[1], history[0], c.weights);
        for (double threshold : {0.0, exact, 1.0}) {
            c.threshold = threshold;
            check_equal(searcher.search(history, queries, c), correlation::search_batch_sequential(history, queries, c));
        }
    }
}
void edge_cases() {
    correlation::GeneratorConfig g;
    g.history_count = 50; g.query_count = 3;
    const auto data = correlation::generate_dataset(g);
    const correlation::SearchConfig c;
    check(OpenClSearcher().search(data.history, {}, c).empty(), "Empty query set failed");
    const auto no_history = OpenClSearcher().search({}, data.queries, c);
    check(no_history.size() == 3 && no_history[0].empty(), "Empty history failed");
    check_equal(OpenClSearcher().search(data.history, data.queries, c),
                correlation::search_batch_sequential(data.history, data.queries, c));
    auto bad = data.queries;
    bad[1].features.push_back(0.5);
    rejects([&] { OpenClSearcher().search(data.history, bad, c); });
}
}
int main() {
    if (!correlation::opencl_available()) {
        std::cout << "SKIPPED: no OpenCL device with fp64 support\n";
        return 77;
    }
    return run_tests([] {
        ties_and_boundaries(); edge_cases(); matches_reference(); larger_run(); result_buffer_overflow();
    });
}
