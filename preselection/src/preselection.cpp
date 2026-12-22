#include "correlation/preselection.hpp"
#include "correlation/sequential.hpp"
#include <algorithm>
#include <stdexcept>
#include <unordered_set>

namespace correlation {
namespace {
struct KeyInfo { unsigned bit; const char* name; std::uint32_t Event::*member; double Weights::*weight; };
constexpr KeyInfo key_info[] = {
    {KeyOperation, "operation", &Event::operation_id, &Weights::operation},
    {KeyDevice, "device", &Event::device_id, &Weights::device},
    {KeyAccount, "account", &Event::account_id, &Weights::account},
    {KeySource, "source", &Event::source_id, &Weights::source},
    {KeyDestination, "destination", &Event::destination_id, &Weights::destination}};
constexpr unsigned all_keys = 31;
}

unsigned parse_preselection(const std::string& text) {
    if (text == "time") return 0;
    unsigned keys = 0;
    for (std::size_t begin = 0; begin <= text.size();) {
        const auto end = std::min(text.find('+', begin), text.size());
        const auto name = text.substr(begin, end - begin);
        const auto* key = std::find_if(std::begin(key_info), std::end(key_info),
                                       [&](const KeyInfo& k) { return name == k.name; });
        if (key == std::end(key_info) || (keys & key->bit))
            throw std::invalid_argument("Invalid preselection: " + text + ". Use time or distinct names from "
                                        "operation, device, account, source, destination joined with +.");
        keys |= key->bit;
        begin = end + 1;
    }
    return keys;
}
std::string preselection_name(unsigned keys) {
    std::string name;
    for (const auto& k : key_info)
        if (keys & k.bit) name += (name.empty() ? "" : "+") + std::string(k.name);
    return name.empty() ? "time" : name;
}

CandidateIndex::CandidateIndex(const std::vector<Event>& history, unsigned keys) : history_(history) {
    if (keys & ~all_keys) throw std::invalid_argument("Unknown preselection key");
    validate_events(history);
    Group order(history.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return history[a].timestamp != history[b].timestamp ? history[a].timestamp < history[b].timestamp : a < b;
    });
    for (const auto& k : key_info) {
        if (!(keys & k.bit)) continue;
        Field field{k.member, {}};
        for (std::size_t i : order) field.groups[history[i].*k.member].push_back(i); // keeps time order
        fields_.push_back(std::move(field));
    }
    if (!keys) all_ = std::move(order);
}

std::vector<Match> CandidateIndex::search_unchecked(const Event& query, const SearchConfig& config,
                                                    PreselectionStats* stats) const {
    std::vector<Match> matches;
    if (config.mode == SearchMode::TopK && config.k == 0) return matches;
    const std::uint64_t oldest = query.timestamp > config.window_seconds ? query.timestamp - config.window_seconds : 0;
    const auto scan = [&](const Group& group, std::size_t field) {
        auto it = std::lower_bound(group.begin(), group.end(), oldest,
                                   [&](std::size_t i, std::uint64_t time) { return history_[i].timestamp < time; });
        for (; it != group.end() && history_[*it].timestamp <= query.timestamp; ++it) {
            const Event& event = history_[*it];
            // An event sharing several keys is in several groups; only the first one scores it.
            const bool seen = std::any_of(fields_.begin(), fields_.begin() + static_cast<std::ptrdiff_t>(field),
                                          [&](const Field& f) { return event.*f.member == query.*f.member; });
            if (seen || !in_history_window(query, event, config.window_seconds)) continue;
            if (stats) ++stats->candidates;
            const double score = similarity(query, event, config.weights);
            if (config.mode == SearchMode::TopK || score >= config.threshold)
                matches.push_back({event.id, event.timestamp, score});
        }
    };
    if (fields_.empty()) scan(all_, 0);
    for (std::size_t f = 0; f < fields_.size(); ++f) {
        const auto group = fields_[f].groups.find(query.*fields_[f].member);
        if (group != fields_[f].groups.end()) scan(group->second, f);
    }
    select_matches(matches, config);
    return matches;
}

std::vector<std::vector<Match>> search_batch_preselected(const std::vector<Event>& history,
                                                         const std::vector<Event>& queries,
                                                         const SearchConfig& config, unsigned keys,
                                                         PreselectionStats* stats) {
    validate_batch(history, queries, config);
    const CandidateIndex index(history, keys);
    std::vector<std::vector<Match>> results;
    results.reserve(queries.size());
    for (const auto& query : queries) results.push_back(index.search_unchecked(query, config, stats));
    return results;
}

double max_skipped_similarity(const Weights& w, std::size_t feature_count, unsigned keys) {
    double sum = feature_count ? w.numeric : 0.0, total = sum;
    for (const auto& k : key_info) {
        total += w.*k.weight;
        if (!(keys & k.bit)) sum += w.*k.weight;
    }
    return keys ? sum / total : 0.0; // without keys nothing in the window is skipped
}

PreselectionLoss compare_with_reference(const std::vector<std::vector<Match>>& reference,
                                        const std::vector<std::vector<Match>>& preselected) {
    if (reference.size() != preselected.size()) throw std::invalid_argument("Query count differs");
    PreselectionLoss loss;
    for (std::size_t q = 0; q < reference.size(); ++q) {
        std::unordered_set<std::uint64_t> found;
        for (const auto& m : preselected[q]) found.insert(m.event_id);
        for (const auto& m : reference[q]) loss.lost_matches += !found.count(m.event_id);
        loss.reference_matches += reference[q].size();
        loss.changed_queries += !std::equal(reference[q].begin(), reference[q].end(),
                                            preselected[q].begin(), preselected[q].end(),
                                            [](const Match& a, const Match& b) { return a.event_id == b.event_id; });
    }
    return loss;
}
} // namespace correlation
