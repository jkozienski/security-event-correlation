#pragma once
#include "correlation/common.hpp"
#include <functional>

namespace correlation {
void mpi_on_root(const std::function<void()>& action);
Results search_batch_mpi(const std::vector<Event>& history, const std::vector<Event>& queries,
                         const SearchConfig& config);
}
