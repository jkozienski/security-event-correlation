#include "correlation/search.hpp"
#include "correlation/sequential.hpp"
#ifdef CORRELATION_HAS_OPENMP
#include "correlation/openmp.hpp"
#endif
#ifdef CORRELATION_HAS_MPI
#include "correlation/mpi.hpp"
#endif
#ifdef CORRELATION_HAS_OPENCL
#include "correlation/opencl.hpp"
#endif
#include <stdexcept>
#include <string>

namespace correlation {
namespace {
std::runtime_error unavailable(const char* backend, const char* reason) {
    std::string available = "sequential";
#ifdef CORRELATION_HAS_OPENMP
    available += ", openmp";
#endif
#ifdef CORRELATION_HAS_MPI
    available += ", mpi";
#endif
#ifdef CORRELATION_HAS_OPENCL
    if (opencl_available()) available += ", opencl";
#endif
    return std::runtime_error(std::string("Backend ") + backend + " is not available: " + reason
                              + ". Available backend: " + available + ".");
}

std::vector<std::vector<Match>> run_sequential(const std::vector<Event>& history,
                                               const std::vector<Event>& queries,
                                               const SearchConfig& config, const RunOptions&) {
    return search_batch_sequential(history, queries, config);
}
#ifdef CORRELATION_HAS_OPENMP
std::vector<std::vector<Match>> run_openmp(const std::vector<Event>& history,
                                           const std::vector<Event>& queries,
                                           const SearchConfig& config, const RunOptions& options) {
    return search_batch_openmp(history, queries, config, options.threads);
}
#endif
#ifdef CORRELATION_HAS_MPI
std::vector<std::vector<Match>> run_mpi(const std::vector<Event>& history,
                                       const std::vector<Event>& queries,
                                       const SearchConfig& config, const RunOptions&) {
    return search_batch_mpi(history, queries, config);
}
#endif
#ifdef CORRELATION_HAS_OPENCL
std::vector<std::vector<Match>> run_opencl(const std::vector<Event>& history,
                                           const std::vector<Event>& queries,
                                           const SearchConfig& config, const RunOptions& options) {
    OpenClOptions cl;
    cl.device = options.opencl_device;
    cl.query_tile = options.opencl_query_tile;
    cl.history_tile = options.opencl_history_tile;
    cl.work_group = options.opencl_work_group;
    return search_batch_opencl(history, queries, config, cl);
}
#endif
}

Backend parse_backend(std::string_view name) {
    if (name == "sequential") return Backend::Sequential;
    if (name == "openmp") return Backend::OpenMP;
    if (name == "mpi") return Backend::MPI;
    if (name == "opencl") return Backend::OpenCL;
    throw std::invalid_argument("Unknown backend: " + std::string(name) +
                                ". Choose sequential, openmp, mpi or opencl.");
}

BatchSearchFunction resolve_backend(Backend backend) {
    switch (backend) {
    case Backend::Sequential:
        return &run_sequential;
    case Backend::OpenMP:
#ifdef CORRELATION_HAS_OPENMP
        return &run_openmp;
#else
        throw unavailable("openmp", "this build has no OpenMP support");
#endif
    case Backend::MPI:
#ifdef CORRELATION_HAS_MPI
        return &run_mpi;
#else
        throw unavailable("mpi", "this build has no MPI support");
#endif
    case Backend::OpenCL:
#ifdef CORRELATION_HAS_OPENCL
        if (!opencl_available()) throw unavailable("opencl", "no device with fp64 support found");
        return &run_opencl;
#else
        throw unavailable("opencl", "this build has no OpenCL support");
#endif
    }
    throw std::invalid_argument("Invalid backend value");
}
} // namespace correlation
