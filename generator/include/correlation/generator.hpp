#pragma once
#include "correlation/common.hpp"

namespace correlation {
struct GeneratorConfig {
    std::size_t history_count = 1000;
    std::size_t query_count = 10;
    std::size_t feature_count = 4;
    std::uint32_t seed = 1337;
    std::uint64_t start_timestamp = 1700000000;
    std::uint64_t step_seconds = 1;
};
struct Dataset { std::vector<Event> history, queries; };
Dataset generate_dataset(const GeneratorConfig& config = {});

struct LabeledConfig : GeneratorConfig {
    std::size_t series_count = 20;
    std::size_t series_length = 20;
    std::uint64_t series_duration_seconds = 600;
    double related_query_ratio = 0.5;
    double field_change_probability = 0.15;
    double feature_noise = 0.1;
};
struct LabeledDataset : Dataset {
    std::vector<std::uint64_t> history_series, query_series;
};
LabeledDataset generate_labeled_dataset(const LabeledConfig& config = {});

std::vector<std::vector<std::uint64_t>> relevant_events(const LabeledDataset& data, std::uint64_t window_seconds);
void write_labels_csv(std::ostream& output, const LabeledDataset& data);
}
