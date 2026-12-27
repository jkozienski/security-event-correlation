#include "check.hpp"
#include "correlation/generator.hpp"
#include "correlation/sequential.hpp"
#include "metrics.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <sstream>

namespace {
using correlation::LabeledConfig;
using correlation::LabeledDataset;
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
    return csv(d.history) + csv(d.queries) + labels_csv(d);
}
std::uint64_t fnv(const std::string& text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : text) { hash ^= c; hash *= 1099511628211ULL; }
    return hash;
}
void unchanged_generator_test() {
    const auto d = correlation::generate_dataset();
    check(fnv(csv(d.history)) == 12139117632948768846ULL, "Default history changed");
    check(fnv(csv(d.queries)) == 10340456419595569227ULL, "Default queries changed");
}
void structure_tests(const LabeledConfig& c) {
    const auto d = correlation::generate_labeled_dataset(c);
    check(snapshot(d) == snapshot(correlation::generate_labeled_dataset(c)), "Not repeatable");
    check(d.history.size() == c.history_count && d.queries.size() == c.query_count, "Wrong counts");
    check(d.history_series.size() == c.history_count && d.query_series.size() == c.query_count, "Wrong label counts");
    std::set<std::uint64_t> ids;
    std::map<std::uint64_t, std::vector<std::uint64_t>> series;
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
    collect(d.history, d.history_series);
    collect(d.queries, d.query_series);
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
    c = {};
    c.history_count = 90; c.query_count = 10; c.series_count = 10; c.series_length = 10;
    c.series_duration_seconds = 99; c.related_query_ratio = 1; structure_tests(c);
    c.series_count = 3; c.series_duration_seconds = 9; structure_tests(c);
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
    LabeledDataset d;
    d.history = {event(1, 399), event(2, 400), event(3, 4000), event(4, 4001), event(100, 3000), event(5, 3000), event(6, 3000)};
    d.history_series = {1, 1, 1, 1, 1, 2, 0};
    d.queries = {event(100, 4000), event(101, 4000), event(102, 4000)};
    d.query_series = {1, 2, 0};
    check(correlation::relevant_events(d, 3600) == std::vector<std::vector<std::uint64_t>>{{2, 3}, {5}, {}},
          "Wrong relevant events");
    check(labels_csv(d) == "event_id,series_id\n1,1\n2,1\n3,1\n4,1\n100,1\n5,2\n6,0\n100,1\n101,2\n102,0\n",
          "Wrong labels CSV");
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
    invalid([](auto& c) { c.series_count = 51; });
    invalid([](auto& c) { c.series_duration_seconds = 18; });
    invalid([](auto& c) { c.series_count = 0; });
    invalid([](auto& c) { c.series_count = 1; c.series_length = 4; });
    invalid([](auto& c) { c.history_count = 0; c.series_count = 1; c.series_length = 10;
                          c.related_query_ratio = 0; });
}
void quality_test() {
    LabeledConfig c;
    c.history_count = 20000; c.query_count = 200;
    const auto d = correlation::generate_labeled_dataset(c);
    correlation::SearchConfig search;
    search.mode = correlation::SearchMode::Threshold;
    const auto quality = correlation::evaluate_quality(correlation::search_batch_sequential(d.history, d.queries, search),
                                                       correlation::relevant_events(d, search.window_seconds));
    check(quality.recall > 0 && quality.recall < 1, "Recall is trivial");
    check(quality.precision > 0 && quality.precision < 1, "Precision is trivial");
}
}

int main() {
    return run_tests([] {
        unchanged_generator_test(); generator_tests(); relevance_tests(); config_tests(); quality_test();
    });
}
