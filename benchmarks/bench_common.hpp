#pragma once
#include "cli.hpp"
#include "correlation/search.hpp"
#include "correlation/sequential.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <thread>

namespace bench {
using namespace correlation;
using Clock = std::chrono::steady_clock;

inline double seconds(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double>(b - a).count(); }

template<class T> std::vector<T> integers(const std::string& text) {
    std::vector<T> values;
    for (const auto& part : split(text, ',')) values.push_back(parse_integer<T>(part));
    return values;
}
inline std::ofstream open_output(const std::string& path) {
    std::ofstream file(path);
    if (!file) throw std::runtime_error("Cannot open output file");
    file.precision(9);
    return file;
}
inline bool same_matches(const std::vector<Match>& a, const std::vector<Match>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Match& x, const Match& y) {
        return x.event_id == y.event_id && x.timestamp == y.timestamp && x.score == y.score;
    });
}
inline bool same_results(const Results& a, const Results& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), same_matches);
}

struct Engine {
    std::string backend;
    int threads = 1, processes = 1;
    std::size_t work_group = 0;
    double setup_s = 0;
    std::function<Results(const std::vector<Event>&, const std::vector<Event>&, const SearchConfig&, OpenClStats&)> search;
};

inline std::vector<Engine> make_engines(const cli::Options& args, const MpiSession& session) {
    const auto names = split(args.at("--backends"), ',');
    if (session.size() > 1 && names.size() > 1)
        throw std::invalid_argument("With several MPI processes only the mpi backend can be measured");
    std::vector<Engine> engines;
    for (const auto& name : names) {
        const auto search = resolve_backend(name);
        Engine engine;
        engine.backend = name;
        if (name == "opencl") {
#ifdef CORRELATION_HAS_OPENCL
            for (auto query_tile : integers<std::size_t>(args.at("--cl-query-tile")))
                for (auto history_tile : integers<std::size_t>(args.at("--cl-history-tile")))
                    for (auto work_group : integers<std::size_t>(args.at("--cl-work-group"))) {
                        const auto start = Clock::now();
                        const auto searcher = std::make_shared<OpenClSearcher>(
                            OpenClOptions{query_tile, history_tile, work_group});
                        engine.setup_s = seconds(start, Clock::now());
                        engine.work_group = work_group;
                        engine.search = [searcher](const auto& history, const auto& queries, const auto& config, auto& stats) {
                            return searcher->search(history, queries, config, &stats);
                        };
                        engines.push_back(engine);
                    }
#endif
            continue;
        }
        engine.processes = session.size();
        for (int threads : name == "openmp" ? integers<int>(args.at("--threads")) : std::vector<int>{1}) {
            engine.threads = threads;
            engine.search = [search, threads](const auto& history, const auto& queries, const auto& config, auto&) {
                RunOptions options;
                options.threads = threads;
                return search(history, queries, config, options);
            };
            engines.push_back(engine);
        }
    }
    return engines;
}

inline void write_metadata(const cli::Options& args, int processes = 1) {
    auto meta = open_output(args.at("--output") + ".meta.txt");
#ifdef __VERSION__
    meta << "compiler=" << __VERSION__ << '\n';
#endif
    meta << "build_type=" << BENCH_BUILD_TYPE << "\nhardware_concurrency=" << std::thread::hardware_concurrency()
         << "\nmpi_processes=" << processes << '\n';
    for (const char* name : {"OMP_PROC_BIND", "OMP_PLACES", "OMP_SCHEDULE"})
        if (const char* value = std::getenv(name)) meta << name << '=' << value << '\n';
    for (const auto& [key, value] : args) meta << key.substr(2) << '=' << value << '\n';
}
}
