#include "correlation/preselection.hpp"
#include "correlation/parse.hpp"
#include <numeric>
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
}

unsigned parse_preselection(const std::string& text) {
    if (text == "time") return 0;
    unsigned keys = 0;
    for (const auto& name : split(text, '+')) {
        const auto* key = std::find_if(std::begin(key_info), std::end(key_info),
                                       [&](const KeyInfo& k) { return name == k.name; });
        if (key == std::end(key_info)) throw std::invalid_argument("Invalid preselection: " + text);
        keys |= key->bit;
    }
    return keys;
}

CandidateIndex::CandidateIndex(const std::vector<Event>& history, unsigned keys) : history_(history) {
    validate_events(history);
    Group order(history.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(),
              [&](std::size_t a, std::size_t b) { return history[a].timestamp < history[b].timestamp; });
    for (const auto& k : key_info) {
        if (!(keys & k.bit)) continue;
        Field field{k.member, {}};
        for (std::size_t i : order) field.groups[history[i].*k.member].push_back(i);
        fields_.push_back(std::move(field));
    }
    if (!keys) all_ = std::move(order);
}

std::vector<Match> CandidateIndex::search(const Event& query, const SearchConfig& config,
                                          std::size_t& candidates) const {
    std::vector<Match> matches;
    const bool top_k = config.mode == SearchMode::TopK;
    const std::uint64_t oldest = query.timestamp - std::min(query.timestamp, config.window_seconds);
    const auto scan = [&](const Group& group, std::size_t field) {
        auto it = std::lower_bound(group.begin(), group.end(), oldest,
                                   [&](std::size_t i, std::uint64_t time) { return history_[i].timestamp < time; });
        for (; it != group.end() && history_[*it].timestamp <= query.timestamp; ++it) {
            const Event& event = history_[*it];
            const bool seen = std::any_of(fields_.begin(), fields_.begin() + field,
                                          [&](const Field& f) { return event.*f.member == query.*f.member; });
            if (seen || event.id == query.id) continue;
            ++candidates;
            const double score = similarity(query, event, config.weights);
            if (top_k || score >= config.threshold) matches.push_back({event.id, event.timestamp, score});
        }
    };
    if (fields_.empty()) scan(all_, 0);
    for (std::size_t f = 0; f < fields_.size(); ++f) {
        const auto group = fields_[f].groups.find(query.*fields_[f].member);
        if (group != fields_[f].groups.end()) scan(group->second, f);
    }
    if (top_k && matches.size() > config.k) {
        std::partial_sort(matches.begin(), matches.begin() + config.k, matches.end(), better_match);
        matches.resize(config.k);
    } else {
        std::sort(matches.begin(), matches.end(), better_match);
    }
    return matches;
}

Results search_batch_preselected(const std::vector<Event>& history, const std::vector<Event>& queries,
                                 const SearchConfig& config, unsigned keys) {
    validate_batch(history, queries, config);
    const CandidateIndex index(history, keys);
    std::size_t candidates = 0;
    Results results;
    for (const auto& query : queries) results.push_back(index.search(query, config, candidates));
    return results;
}

double max_skipped_similarity(const Weights& w, std::size_t feature_count, unsigned keys) {
    if (!keys) return 0.0;
    double sum = feature_count ? w.numeric : 0.0, total = sum;
    for (const auto& k : key_info) {
        total += w.*k.weight;
        if (!(keys & k.bit)) sum += w.*k.weight;
    }
    return sum / total;
}

PreselectionLoss compare_with_reference(const Results& reference, const Results& preselected) {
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
}
