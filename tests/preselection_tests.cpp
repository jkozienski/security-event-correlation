#include "check.hpp"
#include "correlation/generator.hpp"
#include "correlation/preselection.hpp"
#include "correlation/sequential.hpp"
#include <algorithm>
#include <cmath>

namespace {
using namespace correlation;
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
    auto data = generate_labeled_dataset(g);
    std::reverse(data.history.begin(), data.history.end());
    data.queries.push_back(data.history[700]);
    data.queries.back().features = data.queries[0].features;
    for (std::uint64_t window : {0, 200, 3600, 2000000000}) {
        for (auto mode : {SearchMode::TopK, SearchMode::Threshold}) {
            for (std::size_t k : {0, 1, 10, 5000}) {
                SearchConfig c;
                c.window_seconds = window; c.mode = mode; c.k = k; c.threshold = 0.6;
                const auto reference = search_batch_sequential(data.history, data.queries, c);
                for (unsigned keys = 0; keys < 32; ++keys) {
                    const CandidateIndex index(data.history, keys);
                    std::size_t expected_candidates = 0, candidates = 0;
                    Results result;
                    for (const auto& query : data.queries) result.push_back(index.search(query, c, candidates));
                    check_equal(result, filtered_reference(data, c, keys, expected_candidates));
                    check(candidates == expected_candidates, "Candidate count differs");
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
    const auto data = generate_labeled_dataset(g);
    SearchConfig c;
    c.mode = SearchMode::Threshold;
    c.threshold = 0.7;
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
}
void names_and_errors() {
    check(parse_preselection("time") == 0 && parse_preselection("operation+source") == (KeyOperation | KeySource), "Wrong keys");
    for (const char* bad : {"", "none", "operation+", "+device", "time+device"})
        rejects([&] { parse_preselection(bad); });
    const SearchConfig c;
    check(search_batch_preselected({}, {Event{}}, c, KeyDevice).at(0).empty(), "Empty history failed");
    check(search_batch_preselected({Event{}}, {}, c, KeyDevice).empty(), "Empty query set failed");
    rejects([&] { search_batch_preselected({Event{}, Event{}}, {}, c, 0); });
}
}
int main() { return run_tests([] { matches_definition(); loss_bound(); loss_counts(); names_and_errors(); }); }
