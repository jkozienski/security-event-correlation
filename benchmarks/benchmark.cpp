#include "bench_common.hpp"
#include "correlation/generator.hpp"
#include "metrics.hpp"
#include <optional>

using namespace bench;

int main(int argc, char** argv) {
    std::optional<MpiSession> mpi;
    try {
        if (cli::wants_help(argc, argv)) {
            std::cout << "benchmark [--history 100000] [--queries 1000] [--features 4] [--seed 1337]\n"
                         "  [--mode top-k|threshold] [--k 10] [--threshold 0.8] [--window 1000000000]\n"
                         "  [--backends sequential,openmp] (also mpi, opencl) [--threads 1,2,4,8]\n"
                         "  [--repeats 7] [--warmup 1] [--verify 1] (0: no reference, to measure memory)\n"
                         "  [--cl-query-tile 0] [--cl-history-tile 0] [--cl-work-group 0] (lists; 0 = automatic)\n"
                         "  [--output benchmark_results.csv] [--note \"CPU, system\"]\n"
                         "MPI: mpiexec -n 4 benchmark --backends mpi [options]\n";
            return 0;
        }
        const auto args = cli::parse(argc, argv, {{"--history", "100000"}, {"--queries", "1000"}, {"--features", "4"},
            {"--seed", "1337"}, {"--mode", "top-k"}, {"--k", "10"}, {"--threshold", "0.8"}, {"--window", "1000000000"},
            {"--backends", "sequential,openmp"}, {"--threads", "1,2,4,8"}, {"--repeats", "7"}, {"--warmup", "1"},
            {"--verify", "1"}, {"--cl-query-tile", "0"}, {"--cl-history-tile", "0"}, {"--cl-work-group", "0"},
            {"--output", "benchmark_results.csv"}, {"--note", ""}});
        const auto& session = mpi.emplace(args.at("--backends").find("mpi") != std::string::npos);
        const int rank = session.rank();
        const auto engines = make_engines(args, session);
        const auto config = cli::search_config(args);
        const int repeats = cli::parse_integer<int>(args.at("--repeats"));
        const int warmup = cli::parse_integer<int>(args.at("--warmup"));
        if (repeats < 5 || warmup < 1) throw std::invalid_argument("Use at least 5 repeats and 1 warm-up");
        const bool verify = args.at("--verify") == "1";

        Dataset data;
        Results reference;
        std::ofstream csv;
        double read_s = 0;
        session.on_root([&] {
            csv = open_output(args.at("--output"));
            csv << "backend,threads,repeat,history,queries,features,seed,mode,k,threshold,window,"
                   "read_s,validate_s,core_s,write_s,total_s,matches,equal_to_reference,"
                   "processes,setup_s,pack_s,upload_s,kernel_s,download_s,select_s,query_tile,history_tile,"
                   "work_group,device_bytes,queries_per_s,peak_memory_bytes,peak_memory_max_rank_bytes\n";
            GeneratorConfig generator;
            generator.history_count = cli::parse_integer<std::size_t>(args.at("--history"));
            generator.query_count = cli::parse_integer<std::size_t>(args.at("--queries"));
            generator.feature_count = cli::parse_integer<std::size_t>(args.at("--features"));
            generator.seed = cli::parse_integer<std::uint32_t>(args.at("--seed"));
            data = generate_dataset(generator);
            std::stringstream history_csv, queries_csv;
            write_events_csv(history_csv, data.history);
            write_events_csv(queries_csv, data.queries);
            const auto start = Clock::now();
            data.history = read_events_csv(history_csv);
            data.queries = read_events_csv(queries_csv);
            read_s = seconds(start, Clock::now());
            if (verify) reference = search_batch_sequential(data.history, data.queries, config);
        });

        bool all_equal = true;
        for (int repeat = 1 - warmup; repeat <= repeats; ++repeat) {
            for (const auto& engine : engines) {
                const auto validate_start = Clock::now();
                if (rank == 0) validate_batch(data.history, data.queries, config);
                const double validate_s = seconds(validate_start, Clock::now());

                OpenClStats gpu;
                session.barrier();
                const auto core_start = Clock::now();
                const auto results = engine.search(data.history, data.queries, config, gpu);
                const auto core_end = Clock::now();
                const auto memory = session.sum_and_max(peak_memory_bytes());
                if (rank != 0) continue;

                std::ostringstream out;
                write_results_csv(out, data.queries, results);
                const double core_s = seconds(core_start, core_end), write_s = seconds(core_end, Clock::now());
                const bool equal = !verify || same_results(results, reference);
                all_equal = all_equal && equal;
                std::size_t matches = 0;
                for (const auto& r : results) matches += r.size();
                if (repeat < 1) continue;

                csv << engine.backend << ',' << engine.threads << ',' << repeat << ',' << data.history.size() << ','
                    << data.queries.size() << ',' << args.at("--features") << ',' << args.at("--seed") << ','
                    << args.at("--mode") << ',' << config.k << ',' << config.threshold << ',' << config.window_seconds << ','
                    << read_s << ',' << validate_s << ',' << core_s << ',' << write_s << ','
                    << engine.setup_s + read_s + core_s + write_s << ',' << matches << ','
                    << (verify ? (equal ? "1" : "0") : "") << ',' << engine.processes << ',' << engine.setup_s << ',';
                if (engine.backend == "opencl")
                    csv << gpu.pack_s << ',' << gpu.upload_s << ',' << gpu.kernel_s << ',' << gpu.download_s << ','
                        << gpu.select_s << ',' << gpu.query_tile << ',' << gpu.history_tile << ',' << engine.work_group
                        << ',' << gpu.device_bytes << ',';
                else
                    csv << ",,,,,,,,,";
                csv << static_cast<double>(data.queries.size()) / core_s << ',' << memory.first << ',' << memory.second << '\n';
                std::cerr << engine.backend << " threads=" << engine.threads << " processes=" << engine.processes
                          << " repeat=" << repeat << " core_s=" << core_s << (equal ? "" : "  MISMATCH") << '\n';
            }
        }
        if (rank != 0) return 0;
        csv.close();
        if (!csv) throw std::runtime_error("Failed writing results");
        write_metadata(args, session.size());
        if (verify)
            std::cerr << (all_equal ? "All results identical to the sequential reference.\n"
                                    : "WARNING: some results differ from the sequential reference!\n");
        return all_equal ? 0 : 2;
    } catch (const std::exception& e) {
        if (!mpi || mpi->rank() == 0) std::cerr << "Error: " + std::string(e.what()) + '\n';
        return 1;
    }
}
