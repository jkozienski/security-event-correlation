#pragma once
// Shared parts of the measurement programs: option lists, the MPI protocol, the measured
// backend configurations and the description of the environment.
#include "cli.hpp"
#include "correlation/search.hpp"
#include "correlation/sequential.hpp"
#ifdef CORRELATION_HAS_MPI
#include "correlation/mpi.hpp"
#include <optional>
#endif
#ifdef CORRELATION_HAS_OPENCL
#include "correlation/opencl.hpp"
#endif
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <memory>
#include <ostream>
#include <thread>
#include <utility>

namespace bench {
using Clock = std::chrono::steady_clock;
using Results = std::vector<std::vector<correlation::Match>>;

inline double seconds(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double>(b - a).count();
}

inline std::vector<std::string> split(const std::string& text, const char* option) {
    std::vector<std::string> parts;
    std::istringstream stream(text);
    for (std::string part; std::getline(stream, part, ',');) parts.push_back(part);
    if (parts.empty()) throw std::invalid_argument(std::string(option) + " must not be empty");
    return parts;
}
template<class T> std::vector<T> numbers(const std::string& text, const char* option) {
    std::vector<T> values;
    for (const auto& part : split(text, option)) values.push_back(cli::number<T>(part));
    return values;
}

// Undefined values are written as empty CSV fields.
struct Optional { double value; };
inline std::ostream& operator<<(std::ostream& out, Optional v) {
    if (!std::isnan(v.value)) out << v.value;
    return out;
}

// Exact comparison: the backends are expected to be bitwise identical to the reference.
inline bool same_matches(const std::vector<correlation::Match>& a, const std::vector<correlation::Match>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) {
        return x.event_id == y.event_id && x.timestamp == y.timestamp && x.score == y.score;
    });
}

inline std::string env(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "(unset)";
}

inline bool wants_mpi(int argc, char** argv) {
    for (int i = 1; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--backends" && std::string(argv[i + 1]).find("mpi") != std::string::npos)
            return true;
    return false;
}

// The MPI side of a measurement program. MPI is initialized only when the mpi backend is
// requested; then only rank 0 generates data, measures and writes files. Without MPI every
// function behaves as for a single process.
class Cluster {
public:
    int rank = 0, size = 1;

    void start([[maybe_unused]] int& argc, [[maybe_unused]] char**& argv) {
#ifdef CORRELATION_HAS_MPI
        if (wants_mpi(argc, argv)) {
            session_.emplace(argc, argv);
            rank = session_->rank();
            size = session_->size();
            return;
        }
#endif
        // Without MPI a launcher would silently start independent copies writing the same files.
        for (const auto& names : {std::pair{"OMPI_COMM_WORLD_SIZE", "OMPI_COMM_WORLD_RANK"},
                                  std::pair{"PMI_SIZE", "PMI_RANK"}}) {
            const char* count = std::getenv(names.first);
            if (!count || std::atoi(count) <= 1) continue;
            const char* id = std::getenv(names.second);
            rank = id ? std::atoi(id) : 0;
            throw std::runtime_error("Started by mpiexec with several processes, but the mpi backend was not "
                                     "requested with --backends");
        }
    }

    // Collective. Runs the action on rank 0 while the other ranks sleep (a blocking MPI wait
    // would keep their cores busy and disturb the measurement). Errors reach every rank.
    template<class Action> void root_only(Action action) {
#ifdef CORRELATION_HAS_MPI
        if (size > 1) {
            std::exception_ptr failure;
            if (rank == 0) {
                try { action(); } catch (...) { failure = std::current_exception(); }
            }
            wait_for_root();
            session_->on_root([&] { if (failure) std::rethrow_exception(failure); });
            return;
        }
#endif
        action();
    }

    // Collective, directly before a measured MPI call: all ranks start it together.
    void align() {
#ifdef CORRELATION_HAS_MPI
        if (size > 1) {
            wait_for_root();
            MPI_Barrier(MPI_COMM_WORLD);
        }
#endif
    }

    // Collective: sum and maximum over all ranks, valid on rank 0.
    std::pair<std::uint64_t, std::uint64_t> sum_max(std::uint64_t value) {
        std::uint64_t sum = value, max = value;
#ifdef CORRELATION_HAS_MPI
        if (size > 1) {
            MPI_Reduce(&value, &sum, 1, MPI_UINT64_T, MPI_SUM, 0, MPI_COMM_WORLD);
            MPI_Reduce(&value, &max, 1, MPI_UINT64_T, MPI_MAX, 0, MPI_COMM_WORLD);
        }
#endif
        return {sum, max};
    }

    // After a failure during the measurements the other ranks wait in a different place,
    // so the whole job has to be stopped. Rank 0 gets the time to report its error first.
    void fail([[maybe_unused]] bool measuring, const std::string& message) {
        if (rank != 0 && measuring) std::this_thread::sleep_for(std::chrono::seconds(2));
        if (rank == 0) std::cerr << "Error: " + message + '\n';
#ifdef CORRELATION_HAS_MPI
        if (measuring && size > 1) MPI_Abort(MPI_COMM_WORLD, 1);
#endif
    }

private:
#ifdef CORRELATION_HAS_MPI
    void wait_for_root() {
        constexpr int tag = 100; // not used by search_batch_mpi
        char token = 0;
        if (rank == 0) {
            for (int peer = 1; peer < size; ++peer) MPI_Send(&token, 1, MPI_CHAR, peer, tag, MPI_COMM_WORLD);
            return;
        }
        for (int ready = 0;;) {
            MPI_Iprobe(0, tag, MPI_COMM_WORLD, &ready, MPI_STATUS_IGNORE);
            if (ready) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        MPI_Recv(&token, 1, MPI_CHAR, 0, tag, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
    }
    std::optional<correlation::MpiSession> session_;
#endif
};

struct GpuStats {
    double pack_s = 0, upload_s = 0, kernel_s = 0, download_s = 0, select_s = 0;
    std::size_t query_tile = 0, history_tile = 0, device_bytes = 0;
};

// One measured configuration.
struct Engine {
    std::string backend;
    int threads = 1;    // OpenMP threads
    int processes = 1;  // MPI processes
    correlation::BatchSearchFunction search = nullptr;
    double setup_s = 0; // OpenCL: context creation and kernel compilation
    std::size_t work_group = 0;
    std::string device; // OpenCL device name (rank 0)
#ifdef CORRELATION_HAS_OPENCL
    std::shared_ptr<correlation::OpenClSearcher> searcher;
#endif
    bool mpi() const { return backend == "mpi"; }
    bool opencl() const { return backend == "opencl"; }

    Results run(const std::vector<correlation::Event>& history, const std::vector<correlation::Event>& queries,
                const correlation::SearchConfig& config, [[maybe_unused]] GpuStats* gpu = nullptr) const {
#ifdef CORRELATION_HAS_OPENCL
        if (opencl()) {
            correlation::OpenClStats s;
            auto results = searcher->search(history, queries, config, &s);
            if (gpu) *gpu = {s.pack_s, s.upload_s, s.kernel_s, s.download_s, s.select_s,
                             s.query_tile, s.history_tile, s.device_bytes};
            return results;
        }
#endif
        correlation::RunOptions options;
        options.threads = threads;
        return search(history, queries, config, options);
    }
};

// Builds the configurations for --backends. An unavailable backend is an error, never skipped.
// Collective when MPI is active: only rank 0 creates the OpenCL objects.
inline std::vector<Engine> make_engines(const cli::Options& args, Cluster& cluster) {
    const auto names = split(args.at("--backends"), "--backends");
    const auto threads = numbers<int>(args.at("--threads"), "--threads");
    for (int t : threads)
        if (t < 1) throw std::invalid_argument("--threads values must be >= 1");
    const auto has = [&](const char* name) { return std::count(names.begin(), names.end(), name); };
    if (cluster.size > 1 && has("openmp"))
        throw std::invalid_argument("openmp and mpi in one run require a single process: the other ranks would "
                                    "share the cores used by the OpenMP threads. Run openmp without mpiexec.");

    std::vector<Engine> engines;
    for (const auto& name : names) {
        if (has(name.c_str()) > 1) throw std::invalid_argument("Duplicate backend: " + name);
        const auto backend = correlation::parse_backend(name);
        Engine engine;
        engine.backend = name;
        if (backend != correlation::Backend::OpenCL) {
            engine.search = correlation::resolve_backend(backend);
            if (engine.mpi()) engine.processes = cluster.size;
            if (backend != correlation::Backend::OpenMP) {
                engines.push_back(engine);
                continue;
            }
            for (int t : threads) {
                engine.threads = t;
                engines.push_back(engine);
            }
            continue;
        }
#ifdef CORRELATION_HAS_OPENCL
        const auto device = cli::number<int>(args.at("--cl-device"));
        for (auto query_tile : numbers<std::size_t>(args.at("--cl-query-tile"), "--cl-query-tile"))
            for (auto history_tile : numbers<std::size_t>(args.at("--cl-history-tile"), "--cl-history-tile"))
                for (auto work_group : numbers<std::size_t>(args.at("--cl-work-group"), "--cl-work-group")) {
                    engine.work_group = work_group;
                    cluster.root_only([&] {
                        if (cluster.rank != 0) return;
                        correlation::OpenClOptions options;
                        options.device = device;
                        options.query_tile = query_tile;
                        options.history_tile = history_tile;
                        options.work_group = work_group;
                        const auto start = Clock::now();
                        try {
                            engine.searcher = std::make_shared<correlation::OpenClSearcher>(options);
                        } catch (...) {
                            if (!correlation::opencl_available()) correlation::resolve_backend(backend);
                            throw;
                        }
                        engine.setup_s = seconds(start, Clock::now());
                        engine.device = engine.searcher->device().name;
                    });
                    engines.push_back(engine);
                }
#else
        correlation::resolve_backend(backend); // throws: built without OpenCL
#endif
    }
    return engines;
}

inline void write_environment(std::ostream& meta, const Cluster& cluster, const char* build_type) {
    meta << "compiler=";
#if defined(__VERSION__)
    meta << __VERSION__;
#elif defined(_MSC_VER)
    meta << "MSVC " << _MSC_VER;
#else
    meta << "unknown";
#endif
    meta << "\nbuild_type=" << build_type;
#ifdef _OPENMP
    meta << "\nopenmp_version_macro=" << _OPENMP;
#else
    meta << "\nopenmp_version_macro=(not compiled with OpenMP in this file)";
#endif
#if defined(_WIN32)
    meta << "\nos=Windows";
#elif defined(__linux__)
    meta << "\nos=Linux";
#else
    meta << "\nos=other";
#endif
    meta << "\nhardware_concurrency=" << std::thread::hardware_concurrency()
         << "\nmpi_processes=" << cluster.size;
    for (const char* name : {"OMP_NUM_THREADS", "OMP_PROC_BIND", "OMP_PLACES", "OMP_SCHEDULE"})
        meta << '\n' << name << '=' << env(name);
    meta << '\n';
}

inline std::string device_names(const std::vector<Engine>& engines) {
    for (const auto& e : engines)
        if (e.opencl()) return e.device;
    return "(not used)";
}
} // namespace bench
