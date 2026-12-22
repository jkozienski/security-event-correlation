#pragma once
#include "correlation/common.hpp"
#include <iosfwd>
#include <unordered_map>

namespace correlation {
struct GeneratorConfig {
    std::size_t history_count = 1000;
    std::size_t query_count = 10;
    std::size_t feature_count = 4;
    std::uint32_t seed = 1337;
    std::uint64_t start_timestamp = 1700000000;
    std::uint64_t step_seconds = 1;
};
struct Dataset { std::vector<Event> history; std::vector<Event> queries; };
Dataset generate_dataset(const GeneratorConfig& config = {});

// Labelled scenario: series of related events hidden in background activity.
struct LabeledConfig {
    std::size_t history_count = 1000;
    std::size_t query_count = 10;
    std::size_t feature_count = 4;
    std::uint32_t seed = 1337;
    std::uint64_t start_timestamp = 1700000000;
    std::uint64_t step_seconds = 1;
    std::size_t series_count = 20;
    std::size_t series_length = 20;               // events in every series
    std::uint64_t series_duration_seconds = 600;  // max time between members of a series
    double related_query_ratio = 0.5;             // share of queries taken from series
    double field_change_probability = 0.15;       // per categorical field of every event
    double feature_noise = 0.1;                   // max absolute deviation from the centre
};
struct LabeledDataset {
    Dataset data;
    // Parallel to data.history / data.queries. 0 = background, series ids start at 1.
    std::vector<std::uint64_t> history_series, query_series;
};
LabeledDataset generate_labeled_dataset(const LabeledConfig& config = {});

// Ground truth: IDs of history events of the query's series that pass in_history_window,
// in history order. A background query (series 0) has no relevant events.
std::vector<std::uint64_t> relevant_events(const Event& query, std::uint64_t query_series,
    const std::vector<Event>& history, const std::vector<std::uint64_t>& history_series,
    std::uint64_t window_seconds);

// Ground truth CSV (event_id,series_id), one row for every history and query event.
void write_labels_csv(std::ostream& output, const LabeledDataset& dataset);
std::unordered_map<std::uint64_t, std::uint64_t> read_labels_csv(std::istream& input);
}
