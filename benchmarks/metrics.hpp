#pragma once
#include "correlation/common.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace correlation {
// Nearest-rank percentile: the sample of rank ceil(percent/100 * n), counted from 1.
// Throws std::invalid_argument for an empty input or percent outside (0, 100].
double percentile_nearest_rank(std::vector<double> samples, double percent);

// Quality against ground truth, micro-averaged: counts are summed over all queries first.
// A ratio with a zero denominator is NaN (undefined), never 0 or 1.
struct Quality {
    std::size_t true_positives = 0, retrieved = 0, relevant = 0;
    std::size_t queries_without_results = 0, queries_without_relevant = 0;
    double precision = 0;    // true_positives / retrieved
    double recall = 0;       // true_positives / relevant
    double f1 = 0;           // NaN if precision or recall is NaN; 0 if both are 0
    double macro_recall = 0; // mean recall of the queries having relevant events; NaN if none
};
// results[i] and relevant[i] belong to the same query; event IDs are unique within each list.
Quality evaluate_quality(const std::vector<std::vector<Match>>& results,
                         const std::vector<std::vector<std::uint64_t>>& relevant);

// Resident memory of this process in bytes; 0 if unknown (only Windows and Linux).
std::size_t peak_memory_bytes();    // maximum over the process lifetime, never decreases
std::size_t current_memory_bytes();
} // namespace correlation
