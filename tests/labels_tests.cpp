#include "correlation/generator.hpp"
#include "correlation/sequential.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace {
using correlation::LabeledConfig;
using correlation::LabeledDataset;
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
std::string csv(const std::vector<correlation::Event>& events) {
    std::ostringstream stream;
    correlation::write_events_csv(stream, events);
    return stream.str();
}
std::string labels_csv(const LabeledDataset& d) {
    std::ostringstream stream;
    correlation::write_labels_csv(stream, d);
    return stream.str();
}
std::string snapshot(const LabeledDataset& d) {
    return csv(d.data.history) + csv(d.data.queries) + labels_csv(d);
}
std::uint64_t fnv(const std::string& text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : text) { hash ^= c; hash *= 1099511628211ULL; }
    return hash;
}
// Hashes of the default output computed before the labelled generator was added.
void unchanged_generator_test() {
    const auto d = correlation::generate_dataset();
    check(fnv(csv(d.history)) == 12139117632948768846ULL, "Default history changed");
    check(fnv(csv(d.queries)) == 10340456419595569227ULL, "Default queries changed");
}
void structure_tests(const LabeledConfig& c) {
    const auto d = correlation::generate_labeled_dataset(c);
    check(snapshot(d) == snapshot(correlation::generate_labeled_dataset(c)), "Not repeatable");
    check(d.data.history.size() == c.history_count && d.data.queries.size() == c.query_count, "Wrong counts");
    check(d.history_series.size() == c.history_count && d.query_series.size() == c.query_count, "Wrong label counts");
    std::set<std::uint64_t> ids;
    std::map<std::uint64_t, std::vector<std::uint64_t>> series; // series id -> member timestamps
    const auto collect = [&](const std::vector<correlation::Event>& events, const std::vector<std::uint64_t>& labels) {
        std::uint64_t previous = 0;
        for (std::size_t i = 0; i < events.size(); ++i) {
            const auto& e = events[i];
            check(ids.insert(e.id).second, "Duplicate ID");
            check(e.timestamp >= previous, "Events are not ordered by time");
            previous = e.timestamp;
            check(e.features.size() == c.feature_count, "Wrong feature count");
            for (double v : e.features) check(v >= 0.0 && v <= 1.0, "Feature out of range");
            check(labels[i] <= c.series_count, "Unknown series");
            if (labels[i]) series[labels[i]].push_back(e.timestamp);
        }
    };
    collect(d.data.history, d.history_series);
    collect(d.data.queries, d.query_series);
    check(series.size() == c.series_count, "Wrong series count");
    for (const auto& item : series) {
        const auto range = std::minmax_element(item.second.begin(), item.second.end());
        check(item.second.size() == c.series_length, "Wrong series length");
        check(*range.second - *range.first <= c.series_duration_seconds, "Series too long");
    }
    const auto related = std::count_if(d.query_series.begin(), d.query_series.end(), [](auto s) { return s != 0; });
    const auto expected = static_cast<long long>(c.related_query_ratio * static_cast<double>(c.query_count) + 0.5);
    check(related == expected, "Wrong share of related queries");
}
void generator_tests() {
    LabeledConfig c;
    structure_tests(c);
    c.history_count = 20000; c.query_count = 200;
    structure_tests(c);
    auto other = c;
    other.seed = 7;
    check(snapshot(correlation::generate_labeled_dataset(c)) != snapshot(correlation::generate_labeled_dataset(other)),
          "Seed has no effect");
    // Dense and degenerate timelines.
    c = {};
    c.history_count = 90; c.query_count = 10; c.series_count = 10; c.series_length = 10;
    c.series_duration_seconds = 99; c.related_query_ratio = 1; structure_tests(c);
    c.series_count = 3; c.series_duration_seconds = 9; structure_tests(c); // window == series length
    c.series_count = 10;
    c.step_seconds = 0; c.series_duration_seconds = 0; structure_tests(c);
    c.step_seconds = 5; c.series_duration_seconds = 1000000; c.feature_count = 0;
    c.field_change_probability = 1; c.feature_noise = 1; structure_tests(c);
    c = {};
    c.series_count = 0; c.related_query_ratio = 0; structure_tests(c);
    c = {};
    c.history_count = 0; c.query_count = 0; c.series_count = 0; structure_tests(c);
}
void relevance_tests() {
    const auto event = [](std::uint64_t id, std::uint64_t time) {
        return correlation::Event{id, time, 0, 0, 0, 0, 0, {}};
    };
    const auto q = event(100, 4000);
    const std::vector<correlation::Event> history{event(1, 399), event(2, 400), event(3, 4000),
        event(4, 4001), event(100, 3000), event(5, 3000), event(6, 3000)};
    const std::vector<std::uint64_t> series{1, 1, 1, 1, 1, 2, 0};
    check(correlation::relevant_events(q, 1, history, series, 3600) == std::vector<std::uint64_t>{2, 3},
          "Wrong relevant events");
    check(correlation::relevant_events(q, 2, history, series, 3600) == std::vector<std::uint64_t>{5},
          "Wrong second series");
    check(correlation::relevant_events(q, 0, history, series, 3600).empty(), "Background has relevant events");
    rejects([&] { correlation::relevant_events(q, 1, history, {}, 3600); });
}
void labels_csv_tests() {
    const auto d = correlation::generate_labeled_dataset();
    const auto text = labels_csv(d);
    std::istringstream input(text);
    const auto labels = correlation::read_labels_csv(input);
    check(labels.size() == d.data.history.size() + d.data.queries.size(), "Missing labels");
    for (std::size_t i = 0; i < d.data.history.size(); ++i)
        check(labels.at(d.data.history[i].id) == d.history_series[i], "History label lost");
    for (std::size_t i = 0; i < d.data.queries.size(); ++i)
        check(labels.at(d.data.queries[i].id) == d.query_series[i], "Query label lost");
    std::istringstream crlf("event_id,series_id\r\n1,0\r\n");
    check(correlation::read_labels_csv(crlf).at(1) == 0, "CRLF rejected");
    for (const char* bad : {"", "id,series\n", "event_id,series_id\n1\n", "event_id,series_id\n1,2,3\n",
                            "event_id,series_id\n\n", "event_id,series_id\n-1,0\n", "event_id,series_id\n1, 0\n",
                            "event_id,series_id\n1,x\n", "event_id,series_id\n,0\n", "event_id,series_id\n1,\n",
                            "event_id,series_id\n1,0\n1,1\n", "event_id,series_id\n18446744073709551616,0\n"})
        rejects([bad] { std::istringstream stream(bad); correlation::read_labels_csv(stream); });
    auto broken = d;
    broken.query_series.pop_back();
    rejects([&] { labels_csv(broken); });
    broken = d;
    broken.data.queries[0].id = broken.data.history[0].id;
    rejects([&] { labels_csv(broken); });
}
void config_tests() {
    const auto invalid = [](const std::function<void(LabeledConfig&)>& change) {
        LabeledConfig c;
        change(c);
        rejects([&] { correlation::generate_labeled_dataset(c); });
    };
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    for (auto field : {&LabeledConfig::related_query_ratio, &LabeledConfig::field_change_probability,
                       &LabeledConfig::feature_noise})
        for (double value : {nan, inf, -0.1, 1.1}) invalid([=](auto& c) { c.*field = value; });
    invalid([](auto& c) { c.series_length = 0; });
    invalid([](auto& c) { c.series_count = 51; });                                     // 1020 > 1010 slots
    invalid([](auto& c) { c.series_count = std::numeric_limits<std::size_t>::max(); }); // size overflow
    invalid([](auto& c) { c.series_duration_seconds = 18; });                          // 19 slots for 20 events
    invalid([](auto& c) { c.series_count = 0; });                                      // no series for queries
    invalid([](auto& c) { c.series_count = 1; c.series_length = 4; });                 // 5 related, 4 slots
    invalid([](auto& c) { c.history_count = 0; c.series_count = 1; c.series_length = 10;
                          c.related_query_ratio = 0; });                               // no background left
    invalid([](auto& c) { c.start_timestamp = std::numeric_limits<std::uint64_t>::max(); });
    invalid([](auto& c) { c.history_count = std::numeric_limits<std::size_t>::max(); });
}
// Labels must not be a restatement of the similarity measure.
void quality_test(std::size_t history, std::size_t queries) {
    LabeledConfig c;
    c.history_count = history; c.query_count = queries;
    const auto d = correlation::generate_labeled_dataset(c);
    correlation::SearchConfig search;
    search.mode = correlation::SearchMode::Threshold;
    std::size_t hits = 0, returned = 0, relevant = 0, related = 0, several = 0, not_first = 0;
    for (std::size_t q = 0; q < d.data.queries.size(); ++q) {
        const auto truth = correlation::relevant_events(d.data.queries[q], d.query_series[q],
            d.data.history, d.history_series, search.window_seconds);
        const std::set<std::uint64_t> expected(truth.begin(), truth.end());
        for (const auto& match : correlation::search_sequential(d.data.history, d.data.queries[q], search)) {
            ++returned;
            hits += expected.count(match.event_id);
        }
        relevant += truth.size();
        if (d.query_series[q]) {
            ++related;
            several += truth.size() >= 3;
            not_first += !truth.empty();
        }
    }
    check(hits > 0 && hits < relevant, "Recall is trivial");
    check(hits < returned, "Precision is trivial");
    check(2 * several > related, "Most related queries should have several relevant events");
    std::cout << "history " << history << ": precision " << static_cast<double>(hits) / returned << ", recall "
              << static_cast<double>(hits) / relevant << ", relevant per related query "
              << static_cast<double>(relevant) / related << ", with >=3 relevant " << several << '/' << related
              << ", with any " << not_first << '/' << related << '\n';
}
}

int main() {
    try {
        unchanged_generator_test();
        generator_tests();
        relevance_tests();
        labels_csv_tests();
        config_tests();
        quality_test(1000, 10);
        quality_test(20000, 200);
        std::cout << "Passed " << checks << " checks\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
}
