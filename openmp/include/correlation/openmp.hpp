#pragma once
#include "correlation/common.hpp"

namespace correlation {
Results search_batch_openmp(const std::vector<Event>& history, const std::vector<Event>& queries,
                            const SearchConfig& config, int threads = 0);
}
