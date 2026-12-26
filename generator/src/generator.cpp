#include "correlation/generator.hpp"
#include <random>

namespace correlation {
Dataset generate_dataset(const GeneratorConfig& c) {
    std::mt19937 random(c.seed);
    Dataset data;
    data.history.reserve(c.history_count);
    data.queries.reserve(c.query_count);
    for (std::size_t i = 0; i < c.history_count + c.query_count; ++i) {
        const auto profile = static_cast<std::uint32_t>(random() % 8);
        Event e{i + 1, c.start_timestamp + i * c.step_seconds, profile % 4, profile % 3, profile % 5, profile,
                (profile * 3) % 8, {}};
        e.features.reserve(c.feature_count);
        for (std::size_t j = 0; j < c.feature_count; ++j) {
            const double center = static_cast<double>((profile + j) % 8) / 8.0;
            const double noise = static_cast<double>(random()) / 4294967296.0 / 8.0;
            e.features.push_back(center + noise);
        }
        (i < c.history_count ? data.history : data.queries).push_back(std::move(e));
    }
    return data;
}
}
