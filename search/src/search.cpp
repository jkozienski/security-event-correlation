#include "correlation/search.hpp"
#include "correlation/sequential.hpp"
#ifdef CORRELATION_HAS_OPENMP
#include "correlation/openmp.hpp"
#endif
#ifdef CORRELATION_HAS_MPI
#include "correlation/mpi.hpp"
#endif
#include <stdexcept>

namespace correlation {
BatchSearchFunction resolve_backend(const std::string& name) {
    if (name == "sequential")
        return [](const auto& history, const auto& queries, const auto& config, const auto&) {
            return search_batch_sequential(history, queries, config);
        };
#ifdef CORRELATION_HAS_OPENMP
    if (name == "openmp")
        return [](const auto& history, const auto& queries, const auto& config, const auto& options) {
            return search_batch_openmp(history, queries, config, options.threads);
        };
#endif
#ifdef CORRELATION_HAS_MPI
    if (name == "mpi")
        return [](const auto& history, const auto& queries, const auto& config, const auto&) {
            return search_batch_mpi(history, queries, config);
        };
#endif
#ifdef CORRELATION_HAS_OPENCL
    if (name == "opencl" && opencl_available())
        return [](const auto& history, const auto& queries, const auto& config, const auto& options) {
            return OpenClSearcher(options.opencl).search(history, queries, config);
        };
#endif
    if (name == "openmp" || name == "mpi" || name == "opencl")
        throw std::runtime_error("Backend " + name + " is not available in this build or on this computer");
    throw std::invalid_argument("Unknown backend: " + name);
}
}
