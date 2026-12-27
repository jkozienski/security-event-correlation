#pragma once
#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <vector>

namespace correlation {
struct Event {
    std::uint64_t id = 0;
    std::uint64_t timestamp = 0;
    std::uint32_t operation_id = 0;
    std::uint32_t device_id = 0;
    std::uint32_t account_id = 0;
    std::uint32_t source_id = 0;
    std::uint32_t destination_id = 0;
    std::vector<double> features;
};
struct Weights {
    double operation = 1.0;
    double device = 1.0;
    double account = 1.0;
    double source = 1.0;
    double destination = 1.0;
    double numeric = 1.0;
};
enum class SearchMode { TopK, Threshold };
struct SearchConfig {
    std::uint64_t window_seconds = 3600;
    SearchMode mode = SearchMode::TopK;
    std::size_t k = 10;
    double threshold = 0.8;
    Weights weights;
};
struct Match {
    std::uint64_t event_id;
    std::uint64_t timestamp;
    double score;
};
using Results = std::vector<std::vector<Match>>;

void validate_events(const std::vector<Event>& events);
void validate_config(const SearchConfig& config, std::size_t feature_count);
std::size_t feature_count(const std::vector<Event>& history, const std::vector<Event>& queries);
void validate_batch(const std::vector<Event>& history, const std::vector<Event>& queries,
                    const SearchConfig& config);

bool in_history_window(const Event& query, const Event& candidate, std::uint64_t window_seconds);
double similarity(const Event& a, const Event& b, const Weights& weights);
bool better_match(const Match& a, const Match& b);

std::vector<Event> read_events_csv(std::istream& input);
void write_events_csv(std::ostream& output, const std::vector<Event>& events);
void write_results_csv(std::ostream& output, const std::vector<Event>& queries, const Results& results);
}
