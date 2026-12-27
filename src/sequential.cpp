#include "correlation/sequential.hpp"
#include <algorithm>

namespace correlation {
std::vector<Match> search_unchecked(const std::vector<Event>& history, const Event& query,
                                    const SearchConfig& config) {
    std::vector<Match> matches;
    if (config.mode == SearchMode::Threshold) {
        for (const auto& event : history) {
            if (!in_history_window(query, event, config.window_seconds)) continue;
            const double score = similarity(query, event, config.weights);
            if (score >= config.threshold) matches.push_back({event.id, event.timestamp, score});
        }
        std::sort(matches.begin(), matches.end(), better_match);
        return matches;
    }
    if (config.k == 0) return matches;
    matches.reserve(std::min(config.k, history.size()));
    for (const auto& event : history) {
        if (!in_history_window(query, event, config.window_seconds)) continue;
        const Match candidate{event.id, event.timestamp, similarity(query, event, config.weights)};
        if (matches.size() < config.k) {
            matches.push_back(candidate);
            std::push_heap(matches.begin(), matches.end(), better_match);
        } else if (better_match(candidate, matches.front())) {
            std::pop_heap(matches.begin(), matches.end(), better_match);
            matches.back() = candidate;
            std::push_heap(matches.begin(), matches.end(), better_match);
        }
    }
    std::sort_heap(matches.begin(), matches.end(), better_match);
    return matches;
}

Results search_batch_sequential(const std::vector<Event>& history, const std::vector<Event>& queries,
                                const SearchConfig& config) {
    validate_batch(history, queries, config);
    Results results;
    for (const auto& query : queries) results.push_back(search_unchecked(history, query, config));
    return results;
}
}
