#pragma once
#include "correlation/common.hpp"
#include <string>
#include <unordered_map>

namespace correlation {
enum PreselectionKey : unsigned {
    KeyOperation = 1, KeyDevice = 2, KeyAccount = 4, KeySource = 8, KeyDestination = 16
};
unsigned parse_preselection(const std::string& text);

class CandidateIndex {
public:
    CandidateIndex(const std::vector<Event>& history, unsigned keys);
    std::vector<Match> search(const Event& query, const SearchConfig& config, std::size_t& candidates) const;
private:
    using Group = std::vector<std::size_t>;
    struct Field {
        std::uint32_t Event::*member;
        std::unordered_map<std::uint32_t, Group> groups;
    };
    const std::vector<Event>& history_;
    Group all_;
    std::vector<Field> fields_;
};

Results search_batch_preselected(const std::vector<Event>& history, const std::vector<Event>& queries,
                                 const SearchConfig& config, unsigned keys);

double max_skipped_similarity(const Weights& weights, std::size_t feature_count, unsigned keys);

struct PreselectionLoss {
    std::size_t reference_matches = 0, lost_matches = 0, changed_queries = 0;
};
PreselectionLoss compare_with_reference(const Results& reference, const Results& preselected);
}
