#pragma once
#include "correlation/common.hpp"
#include <cstddef>
#include <string>
#include <unordered_map>

namespace correlation {
// Cheap categorical fields used to group the history. Values are bits of a key set.
enum PreselectionKey : unsigned {
    KeyOperation = 1, KeyDevice = 2, KeyAccount = 4, KeySource = 8, KeyDestination = 16
};
// "time" (no keys) or names joined with '+', e.g. "operation+device".
unsigned parse_preselection(const std::string& text);
std::string preselection_name(unsigned keys);

struct PreselectionStats {
    std::size_t candidates = 0; // events for which the full similarity was computed
};

// Index of the history: every group (one value of one key) is ordered by time.
// A query fully scores only events of the time window which share at least one chosen key
// with it; without keys, all events of the window (no loss compared with the reference).
// The history must outlive the index. Read-only after construction, so searches may run
// in parallel.
class CandidateIndex {
public:
    CandidateIndex(const std::vector<Event>& history, unsigned keys); // validates the history
    // Precondition as for search_unchecked: query and config validated for this history.
    std::vector<Match> search_unchecked(const Event& query, const SearchConfig& config,
                                        PreselectionStats* stats = nullptr) const;
private:
    using Group = std::vector<std::size_t>; // history indices ordered by time
    struct Field { std::uint32_t Event::*member; std::unordered_map<std::uint32_t, Group> groups; };
    const std::vector<Event>& history_;
    Group all_;                 // used without keys
    std::vector<Field> fields_; // one per chosen key
};

std::vector<std::vector<Match>> search_batch_preselected(const std::vector<Event>& history,
                                                         const std::vector<Event>& queries,
                                                         const SearchConfig& config, unsigned keys,
                                                         PreselectionStats* stats = nullptr);

// Highest similarity an event skipped by the keys can have: it differs in every chosen
// field. A threshold above this bound guarantees that preselection loses nothing.
double max_skipped_similarity(const Weights& weights, std::size_t feature_count, unsigned keys);

// Loss against the full reference for the same queries.
struct PreselectionLoss {
    std::size_t reference_matches = 0;
    std::size_t lost_matches = 0;    // in the reference, missing after preselection
    std::size_t changed_queries = 0; // any difference in the result list or ranking
};
PreselectionLoss compare_with_reference(const std::vector<std::vector<Match>>& reference,
                                        const std::vector<std::vector<Match>>& preselected);
} // namespace correlation
