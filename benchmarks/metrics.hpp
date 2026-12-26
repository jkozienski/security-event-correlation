#pragma once
#include "correlation/common.hpp"

namespace correlation {
double percentile_nearest_rank(std::vector<double> samples, double percent);

struct Quality {
    std::size_t true_positives = 0, retrieved = 0, relevant = 0;
    double precision = 0, recall = 0, f1 = 0;
};
Quality evaluate_quality(const Results& results, const std::vector<std::vector<std::uint64_t>>& relevant);

std::size_t peak_memory_bytes();
}
