#include "correlation/generator.hpp"
#include "correlation/preselection.hpp"
#include "correlation/sequential.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace {
using namespace correlation;
using Results = std::vector<std::vector<Match>>;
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
void check_equal(const Results& a, const Results& b) {
    check(a.size() == b.size(), "Query count differs");
    for (std::size_t q = 0; q < a.size(); ++q)
        check(std::equal(a[q].begin(), a[q].end(), b[q].begin(), b[q].end(), [](const Match& x, const Match& y) {
            return x.event_id == y.event_id && x.timestamp == y.timestamp && x.score == y.score;
        }), "Results differ");
}
// Independent definition: filter the history by the keys, then run the plain reference.
Results filtered_reference(const Dataset& d, const SearchConfig& c, unsigned keys, std::size_t& candidates) {
    Results expected;
    for (const auto& q : d.queries) {
        std::vector<Event> kept;
        for (const auto& e : d.history) {
            const bool shares = !keys || ((keys & KeyOperation) && e.operation_id == q.operation_id)
                || ((keys & KeyDevice) && e.device_id == q.device_id) || ((keys & KeyAccount) && e.account_id == q.account_id)
                || ((keys & KeySource) && e.source_id == q.source_id)
                || ((keys & KeyDestination) && e.destination_id == q.destination_id);
            if (shares) {
                kept.push_back(e);
                candidates += in_history_window(q, e, c.window_seconds);
            }
        }
        expected.push_back(search_unchecked(kept, q, c));
    }
    return expected;
}
void matches_definition() {
    LabeledConfig g;
    g.history_count = 1500; g.query_count = 30;
    auto data = generate_labeled_dataset(g).data;
    std::reverse(data.history.begin(), data.history.end()); // the index must not assume time order
    data.queries.push_back(data.history[700]);              // own ID in the history
    data.queries.back().features = data.queries[0].features;
    for (std::uint64_t window : {0, 200, 3600, 2000000000}) {
        for (auto mode : {SearchMode::TopK, SearchMode::Threshold}) {
            for (std::size_t k : {0, 1, 10, 5000}) {
                SearchConfig c;
                c.window_seconds = window; c.mode = mode; c.k = k; c.threshold = 0.6;
                const auto reference = search_batch_sequential(data.history, data.queries, c);
                for (unsigned keys = 0; keys < 32; keys += (keys == 3 ? 4 : 1)) {
                    std::size_t candidates = 0;
                    PreselectionStats stats;
                    const auto result = search_batch_preselected(data.history, data.queries, c, keys, &stats);
                    check_equal(result, filtered_reference(data, c, keys, candidates));
                    if (mode == SearchMode::Threshold || k) check(stats.candidates == candidates, "Candidate count differs");
                    if (!keys) check_equal(result, reference);
                }
            }
        }
    }
}
void loss_bound() {
    const Weights equal;
    check(std::abs(max_skipped_similarity(equal, 4, KeyOperation) - 5.0 / 6.0) < 1e-12, "Wrong bound");
    check(std::abs(max_skipped_similarity(equal, 0, KeyOperation | KeyDevice) - 3.0 / 5.0) < 1e-12, "Wrong bound");
    check(max_skipped_similarity(equal, 4, 0) == 0.0, "Time index skips nothing");
    LabeledConfig g;
    g.history_count = 5000; g.query_count = 100;
    const auto data = generate_labeled_dataset(g).data;
    SearchConfig c;
    c.mode = SearchMode::Threshold;
    c.threshold = 0.7; // above 4/6: two keys cannot lose a match, one key can
    const auto reference = search_batch_sequential(data.history, data.queries, c);
    const auto two = compare_with_reference(reference, search_batch_preselected(data.history, data.queries, c, KeyOperation | KeyDevice));
    check(two.lost_matches == 0 && two.changed_queries == 0 && two.reference_matches > 0, "Guaranteed threshold lost a match");
    const auto one = compare_with_reference(reference, search_batch_preselected(data.history, data.queries, c, KeyOperation));
    check(one.lost_matches > 0 && one.lost_matches < one.reference_matches, "Expected a partial loss with one key");
}
void loss_counts() {
    const Match a{1, 10, 0.9}, b{2, 9, 0.8}, x{3, 8, 0.7};
    const auto loss = compare_with_reference({{a, b}, {a}, {}, {a, b}}, {{a, x}, {a}, {}, {b, a}});
    check(loss.reference_matches == 5 && loss.lost_matches == 1 && loss.changed_queries == 2, "Wrong loss");
    rejects([] { compare_with_reference({{}}, {}); });
}
void names_and_errors() {
    for (unsigned keys = 0; keys < 32; ++keys) check(parse_preselection(preselection_name(keys)) == keys, "Name round trip failed");
    for (const char* bad : {"", "none", "operation+", "+device", "operation+operation", "time+device"})
        rejects([&] { parse_preselection(bad); });
    const SearchConfig c;
    check(search_batch_preselected({}, {Event{}}, c, KeyDevice).at(0).empty(), "Empty history failed");
    check(search_batch_preselected({Event{}}, {}, c, KeyDevice).empty(), "Empty query set failed");
    rejects([&] { search_batch_preselected({}, {}, c, 32); });
    rejects([&] { search_batch_preselected({Event{}, Event{}}, {}, c, 0); }); // duplicate ID
}
}
int main() {
    try {
        matches_definition(); loss_bound(); loss_counts(); names_and_errors();
        std::cout << "Passed " << checks << " preselection checks\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAILED after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
