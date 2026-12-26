#pragma once
#include "correlation/common.hpp"

namespace correlation {
std::vector<Match> search_unchecked(const std::vector<Event>& history, const Event& query,
                                    const SearchConfig& config);
Results search_batch_sequential(const std::vector<Event>& history, const std::vector<Event>& queries,
                                const SearchConfig& config);
}
