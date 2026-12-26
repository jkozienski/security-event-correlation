#include "correlation/common.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_set>

namespace correlation {
namespace {
void validate_event(const Event& e, std::size_t count) {
    if (e.features.size() != count) throw std::invalid_argument("Inconsistent feature count");
    for (double v : e.features)
        if (!(v >= 0.0 && v <= 1.0)) throw std::invalid_argument("Features must be normalized to [0,1]");
}
}
void validate_events(const std::vector<Event>& events) {
    std::unordered_set<std::uint64_t> ids;
    for (const auto& e : events) {
        validate_event(e, events.front().features.size());
        if (!ids.insert(e.id).second) throw std::invalid_argument("Duplicate event ID");
    }
}
void validate_config(const SearchConfig& c, std::size_t count) {
    if (!(c.threshold >= 0.0 && c.threshold <= 1.0)) throw std::invalid_argument("Threshold must be in [0,1]");
    const auto& w = c.weights;
    for (double weight : {w.operation, w.device, w.account, w.source, w.destination, w.numeric})
        if (!std::isfinite(weight) || weight < 0.0) throw std::invalid_argument("Invalid similarity weight");
    const double total = w.operation + w.device + w.account + w.source + w.destination + (count ? w.numeric : 0.0);
    if (!std::isfinite(total) || total <= 0.0) throw std::invalid_argument("Weights must have a positive finite sum");
}
std::size_t feature_count(const std::vector<Event>& history, const std::vector<Event>& queries) {
    if (!history.empty()) return history.front().features.size();
    return queries.empty() ? 0 : queries.front().features.size();
}
void validate_batch(const std::vector<Event>& history, const std::vector<Event>& queries,
                    const SearchConfig& config) {
    const auto count = feature_count(history, queries);
    validate_events(history);
    for (const auto& query : queries) validate_event(query, count);
    validate_config(config, count);
}

bool in_history_window(const Event& q, const Event& e, std::uint64_t window) {
    return e.id != q.id && e.timestamp <= q.timestamp && q.timestamp - e.timestamp <= window;
}
double similarity(const Event& a, const Event& b, const Weights& w) {
    double sum = w.operation * (a.operation_id == b.operation_id)
               + w.device * (a.device_id == b.device_id)
               + w.account * (a.account_id == b.account_id)
               + w.source * (a.source_id == b.source_id)
               + w.destination * (a.destination_id == b.destination_id);
    double total = w.operation + w.device + w.account + w.source + w.destination;
    if (!a.features.empty()) {
        double distance = 0.0;
        for (std::size_t i = 0; i < a.features.size(); ++i)
            distance += std::abs(a.features[i] - b.features[i]);
        sum += w.numeric * (1.0 - distance / static_cast<double>(a.features.size()));
        total += w.numeric;
    }
    return std::clamp(sum / total, 0.0, 1.0);
}
bool better_match(const Match& a, const Match& b) {
    if (a.score != b.score) return a.score > b.score;
    if (a.timestamp != b.timestamp) return a.timestamp > b.timestamp;
    return a.event_id < b.event_id;
}
}
