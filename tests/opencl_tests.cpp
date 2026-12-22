#include "correlation/generator.hpp"
#include "correlation/opencl.hpp"
#include "correlation/sequential.hpp"
#include <cstring>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace {
using Results = std::vector<std::vector<correlation::Match>>;
using correlation::OpenClOptions;
using correlation::OpenClSearcher;
using correlation::SearchMode;
int checks = 0;
void check(bool condition, const char* message) {
    ++checks;
    if (!condition) throw std::runtime_error(message);
}
void rejects(const std::function<void()>& action) {
    bool rejected = false;
    try { action(); } catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "Invalid input was accepted");
}
bool same_bits(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }
// The device uses fp64 without contraction, so even scores must match bit for bit.
void check_equal(const Results& a, const Results& b) {
    check(a.size() == b.size(), "Query count differs");
    for (std::size_t q = 0; q < a.size(); ++q) {
        check(a[q].size() == b[q].size(), "Match count differs");
        for (std::size_t i = 0; i < a[q].size(); ++i) {
            check(a[q][i].event_id == b[q][i].event_id, "Event ID/order differs");
            check(a[q][i].timestamp == b[q][i].timestamp, "Timestamp differs");
            check(same_bits(a[q][i].score, b[q][i].score), "Score differs");
        }
    }
}
OpenClOptions tiles(std::size_t query, std::size_t history, std::size_t group, std::size_t lanes, std::size_t capacity) {
    OpenClOptions o;
    o.query_tile = query; o.history_tile = history; o.work_group = group; o.lanes = lanes; o.match_capacity = capacity;
    return o;
}
void matches_reference() {
    // Capacity 1 and 50 force the overflow path, which splits a launch down to single pairs.
    const std::vector<OpenClOptions> settings{{}, tiles(1, 1000, 1, 1, 0), tiles(5, 7, 8, 3, 50),
                                              tiles(64, 600, 32, 600, 1000), tiles(37, 128, 16, 5, 1)};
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
                if (uneven_weights) c.weights = {0.1, 0.7, 1.3, 0.0, 2.9, 3.7}; // inexact in binary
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
    g.history_count = 70000; g.query_count = 1100; // more than one automatic tile in both directions
    const auto data = correlation::generate_dataset(g);
    correlation::SearchConfig c;
    c.window_seconds = 20000;
    OpenClSearcher searcher;
    correlation::OpenClStats stats;
    check_equal(searcher.search(data.history, data.queries, c, &stats),
                correlation::search_batch_sequential(data.history, data.queries, c));
    check(stats.launches == 6 && stats.device_bytes > 0, "Unexpected number of tiles"); // 2 x (2 + merge)
    c.mode = SearchMode::Threshold; c.threshold = 0.99;
    check_equal(searcher.search(data.history, data.queries, c),
                correlation::search_batch_sequential(data.history, data.queries, c));
}
void ties_and_boundaries() {
    // Unsorted history, equal scores and times, own ID, future events and both window ends.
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
    for (std::size_t lanes : {1, 2, 4}) {
        OpenClSearcher searcher(tiles(2, 5, 0, lanes, 3));
        for (std::size_t k : {1, 4, 9, 50}) {
            c.mode = SearchMode::TopK; c.k = k;
            check_equal(searcher.search(history, queries, c), correlation::search_batch_sequential(history, queries, c));
        }
        c.mode = SearchMode::Threshold;
        const double exact = correlation::similarity(queries[1], history[0], c.weights);
        for (double threshold : {0.0, exact, 1.0}) { // the threshold is inclusive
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
    check(correlation::search_batch_opencl(data.history, {}, c).empty(), "Empty query set failed");
    const auto no_history = correlation::search_batch_opencl({}, data.queries, c);
    check(no_history.size() == 3 && no_history[0].empty(), "Empty history failed");
    check_equal(correlation::search_batch_opencl(data.history, data.queries, c),
                correlation::search_batch_sequential(data.history, data.queries, c));
    auto bad = data.queries;
    bad[1].features.push_back(0.5);
    rejects([&] { correlation::search_batch_opencl(data.history, bad, c); });
    OpenClOptions o;
    o.device = 1000;
    rejects([&] { OpenClSearcher searcher(o); });
    o.device = -2;
    rejects([&] { OpenClSearcher searcher(o); });
    o = {};
    o.work_group = std::size_t{1} << 40;
    rejects([&] { OpenClSearcher searcher(o); });
}
}
int main() {
    try {
        if (!correlation::opencl_available()) {
            std::cout << "SKIPPED: no OpenCL device with fp64 support\n";
            return 77;
        }
        std::cout << "Device: " << OpenClSearcher().device().name << '\n';
        ties_and_boundaries(); edge_cases(); matches_reference(); larger_run();
        std::cout << "Passed " << checks << " OpenCL checks\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAILED after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
