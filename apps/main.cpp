#include "cli.hpp"
#include "correlation/preselection.hpp"
#include "correlation/search.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <optional>

using namespace correlation;
using Clock = std::chrono::steady_clock;

int main(int argc, char** argv) {
    std::optional<MpiSession> mpi;
    try {
        if (cli::wants_help(argc, argv)) {
            std::cout << "main [--history history.csv] [--queries queries.csv]\n"
                         "  [--backend sequential|openmp|mpi|opencl]\n"
                         "  [--mode top-k|threshold] [--k 10] [--threshold 0.8] [--window 3600]\n"
                         "  [--weight-operation 1] [--weight-device 1] [--weight-account 1]\n"
                         "  [--weight-source 1] [--weight-destination 1] [--weight-numeric 1]\n"
                         "  [--threads 0] (openmp; 0 = default)\n"
                         "  [--cl-query-tile 0] [--cl-history-tile 0] [--cl-work-group 0] (opencl; 0 = automatic)\n"
                         "  [--preselect none|time|operation+device|...] (sequential only; keys may lose matches)\n"
                         "  [--timing 0|1] (1: print times to stderr)\n"
                         "MPI: mpiexec -n 4 main --backend mpi [options]\n";
            return 0;
        }
        const auto args = cli::parse(argc, argv, {{"--history", "history.csv"}, {"--queries", "queries.csv"},
            {"--backend", "sequential"}, {"--mode", "top-k"}, {"--k", "10"}, {"--threshold", "0.8"}, {"--window", "3600"},
            {"--weight-operation", "1"}, {"--weight-device", "1"}, {"--weight-account", "1"},
            {"--weight-source", "1"}, {"--weight-destination", "1"}, {"--weight-numeric", "1"},
            {"--threads", "0"}, {"--cl-query-tile", "0"}, {"--cl-history-tile", "0"}, {"--cl-work-group", "0"},
            {"--preselect", "none"}, {"--timing", "0"}});
        const auto total_start = Clock::now();
        const auto& backend = args.at("--backend");
        const auto search = resolve_backend(backend);
        const auto& session = mpi.emplace(backend == "mpi");
        const int rank = session.rank();

        auto config = cli::search_config(args);
        config.weights = {cli::parse_real(args.at("--weight-operation")), cli::parse_real(args.at("--weight-device")),
                          cli::parse_real(args.at("--weight-account")), cli::parse_real(args.at("--weight-source")),
                          cli::parse_real(args.at("--weight-destination")), cli::parse_real(args.at("--weight-numeric"))};
        RunOptions options;
        options.threads = cli::parse_integer<int>(args.at("--threads"));
        options.opencl = {cli::parse_integer<std::size_t>(args.at("--cl-query-tile")),
                          cli::parse_integer<std::size_t>(args.at("--cl-history-tile")),
                          cli::parse_integer<std::size_t>(args.at("--cl-work-group"))};
        const bool preselect = args.at("--preselect") != "none";
        const unsigned keys = preselect ? parse_preselection(args.at("--preselect")) : 0;
        if (preselect && backend != "sequential")
            throw std::invalid_argument("--preselect requires --backend sequential");

        std::vector<Event> history, queries;
        session.on_root([&] {
            std::ifstream history_file(args.at("--history")), queries_file(args.at("--queries"));
            if (!history_file || !queries_file) throw std::runtime_error("Cannot open input files");
            history = read_events_csv(history_file);
            queries = read_events_csv(queries_file);
        });
        const auto core_start = Clock::now();
        const auto results = preselect ? search_batch_preselected(history, queries, config, keys)
                                       : search(history, queries, config, options);
        const auto core_end = Clock::now();
        session.on_root([&] { write_results_csv(std::cout, queries, results); });

        if (rank == 0 && args.at("--timing") == "1") {
            const auto seconds = [](auto a, auto b) { return std::to_string(std::chrono::duration<double>(b - a).count()); };
            std::cerr << "backend=" + backend + " processes=" + std::to_string(session.size())
                             + " core_seconds=" + seconds(core_start, core_end)
                             + " total_seconds=" + seconds(total_start, Clock::now()) + '\n';
        }
        return 0;
    } catch (const std::exception& e) {
        if (!mpi || mpi->rank() == 0) std::cerr << "Error: " + std::string(e.what()) + '\n';
        return 1;
    }
}
