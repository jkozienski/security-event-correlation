#include "correlation/openmp.hpp"
#include "correlation/sequential.hpp"
#include <omp.h>
#include <stdexcept>

namespace correlation {
Results search_batch_openmp(const std::vector<Event>& history, const std::vector<Event>& queries,
                            const SearchConfig& config, int threads) {
    if (threads < 0) throw std::invalid_argument("Thread count must not be negative");
    if (threads == 0) threads = omp_get_max_threads();
    validate_batch(history, queries, config);
    Results results(queries.size());
    const auto count = static_cast<std::ptrdiff_t>(queries.size());
#pragma omp parallel for schedule(dynamic) num_threads(threads)
    for (std::ptrdiff_t i = 0; i < count; ++i)
        results[i] = search_unchecked(history, queries[i], config);
    return results;
}
}
