// Benchmark of the batch search backends (sequential, OpenMP, MPI, OpenCL).
// Output: one CSV row per measurement (raw data) and a metadata file with the setup.
#include "bench_common.hpp"
#include "correlation/generator.hpp"
#include "metrics.hpp"
#include <fstream>

namespace {
using bench::Clock;
using bench::Results;
using bench::seconds;

struct Row {
    double read_s = 0, validate_s = 0, core_s = 0, write_s = 0;
    bool equal = true;
    std::size_t match_count = 0;
    bench::GpuStats gpu;
};

correlation::Dataset parse(const std::string& history_csv, const std::string& queries_csv, double& elapsed) {
    std::istringstream history_in(history_csv), queries_in(queries_csv);
    const auto start = Clock::now();
    correlation::Dataset data;
    data.history = correlation::read_events_csv(history_in);
    data.queries = correlation::read_events_csv(queries_in);
    elapsed = seconds(start, Clock::now());
    return data;
}

// One measurement on rank 0. Timed parts (same process, in-memory streams, so the numbers do
// not depend on disk speed):
//   read_s     - parsing history and queries from CSV text (with --parse-once: measured once)
//   validate_s - validate_batch alone (constant O(N) cost, also run inside the core call)
//   core_s     - one backend call over the whole query set (includes its own validation)
//   write_s    - writing all matches as CSV
struct Input {
    std::string history_csv, queries_csv;
    correlation::Dataset parsed; // --parse-once: used instead of parsing in every measurement
    double parse_s = -1;
};
Row measure(const bench::Engine& engine, bench::Cluster& cluster, const Input& input,
            const correlation::SearchConfig& config, const Results* reference) {
    Row row;
    correlation::Dataset local;
    if (input.parse_s < 0) local = parse(input.history_csv, input.queries_csv, row.read_s);
    else row.read_s = input.parse_s;
    const auto& history = input.parse_s < 0 ? local.history : input.parsed.history;
    const auto& queries = input.parse_s < 0 ? local.queries : input.parsed.queries;
    const auto t1 = Clock::now();
    correlation::validate_batch(history, queries, config);
    row.validate_s = seconds(t1, Clock::now());

    if (engine.mpi()) cluster.align();
    const auto t2 = Clock::now();
    const auto results = engine.run(history, queries, config, &row.gpu);
    const auto t3 = Clock::now();
    row.core_s = seconds(t2, t3);

    std::ostringstream out;
    correlation::write_matches_csv(out, 0, {});
    for (std::size_t i = 0; i < queries.size(); ++i)
        correlation::write_matches_csv(out, queries[i].id, results[i], false);
    row.write_s = seconds(t3, Clock::now());

    for (const auto& r : results) row.match_count += r.size();
    if (reference)
        row.equal = std::equal(results.begin(), results.end(), reference->begin(), reference->end(),
                               bench::same_matches);
    return row;
}

// The other ranks only take part in the collective MPI search.
void assist(const bench::Engine& engine, bench::Cluster& cluster, const correlation::SearchConfig& config) {
    if (!engine.mpi()) return;
    cluster.align();
    engine.run({}, {}, config);
}
} // namespace

int main(int argc, char** argv) {
    bench::Cluster cluster;
    bool measuring = false;
    try {
        if (argc == 2 && std::string(argv[1]) == "--help") {
            std::cout << "benchmark [--history 100000] [--queries 1000] [--features 4] [--seed 1337]\n"
                         "  [--mode top-k|threshold] [--k 10] [--threshold 0.8] [--window 1000000000]\n"
                         "  [--backends sequential,openmp,mpi,opencl] (default: sequential and openmp if built)\n"
                         "  [--threads 1,2,4,8] (OpenMP thread counts) [--repeats 7] [--warmup 1]\n"
                         "  [--verify 1] (0: no reference, to measure the memory of one backend alone)\n"
                         "  [--parse-once 0] (1: parse the CSV once, so measured calls follow each other closely)\n"
                         "  [--cl-device -1] [--cl-query-tile 0] [--cl-history-tile 0] [--cl-work-group 0]\n"
                         "  (the last three accept lists; every combination is measured; 0 = automatic)\n"
                         "  [--output benchmark_results.csv] [--note \"CPU, system, ...\"]\n"
                         "MPI: mpiexec -n 4 benchmark --backends sequential,mpi [options]\n"
                         "Writes raw rows to --output and the setup to <output>.meta.txt.\n";
            return 0;
        }
        cluster.start(argc, argv);
        auto args = cli::parse(argc, argv, {{"--history", "100000"}, {"--queries", "1000"},
            {"--features", "4"}, {"--seed", "1337"}, {"--mode", "top-k"}, {"--k", "10"},
            {"--threshold", "0.8"}, {"--window", "1000000000"}, {"--threads", "1,2,4,8"},
            {"--repeats", "7"}, {"--warmup", "1"}, {"--output", "benchmark_results.csv"},
            {"--note", ""}, {"--backends", ""}, {"--verify", "1"}, {"--parse-once", "0"}, {"--cl-device", "-1"},
            {"--cl-query-tile", "0"}, {"--cl-history-tile", "0"}, {"--cl-work-group", "0"}});
        if (args.at("--backends").empty()) {
            args["--backends"] = "sequential";
            try {
                correlation::resolve_backend(correlation::Backend::OpenMP);
                args["--backends"] += ",openmp";
            } catch (const std::exception& e) {
                if (cluster.rank == 0) std::cerr << "OpenMP backend skipped: " + std::string(e.what()) + '\n';
            }
        }

        correlation::GeneratorConfig generator;
        generator.history_count = cli::number<std::size_t>(args.at("--history"));
        generator.query_count = cli::number<std::size_t>(args.at("--queries"));
        generator.feature_count = cli::number<std::size_t>(args.at("--features"));
        generator.seed = cli::number<std::uint32_t>(args.at("--seed"));
        correlation::SearchConfig config;
        const auto mode = args.at("--mode");
        if (mode != "top-k" && mode != "threshold") throw std::invalid_argument("Mode must be top-k or threshold");
        config.mode = mode == "top-k" ? correlation::SearchMode::TopK : correlation::SearchMode::Threshold;
        config.k = cli::number<std::size_t>(args.at("--k"));
        config.threshold = cli::real(args.at("--threshold"));
        config.window_seconds = cli::number<std::uint64_t>(args.at("--window"));
        correlation::validate_config(config, generator.feature_count);
        const auto repeats = cli::number<int>(args.at("--repeats"));
        const auto warmup = cli::number<int>(args.at("--warmup"));
        if (repeats < 5) throw std::invalid_argument("--repeats must be at least 5");
        if (warmup < 1) throw std::invalid_argument("--warmup must be at least 1");
        if (args.at("--verify") != "0" && args.at("--verify") != "1")
            throw std::invalid_argument("--verify must be 0 or 1");
        if (args.at("--parse-once") != "0" && args.at("--parse-once") != "1")
            throw std::invalid_argument("--parse-once must be 0 or 1");
        const bool verify = args.at("--verify") == "1";
        const auto engines = bench::make_engines(args, cluster);

        // Data is generated once and serialized once; every measurement parses it again.
        Input input;
        std::size_t history_count = 0, query_count = 0;
        Results reference;
        std::ofstream csv;
        cluster.root_only([&] {
            if (cluster.rank != 0) return;
            csv.open(args.at("--output"));
            if (!csv) throw std::runtime_error("Cannot open output file");
            const auto data = correlation::generate_dataset(generator);
            history_count = data.history.size();
            query_count = data.queries.size();
            std::ostringstream history_out, queries_out;
            correlation::write_events_csv(history_out, data.history);
            correlation::write_events_csv(queries_out, data.queries);
            input.history_csv = history_out.str();
            input.queries_csv = queries_out.str();
            if (args.at("--parse-once") == "1") input.parsed = parse(input.history_csv, input.queries_csv, input.parse_s);
            if (verify) reference = correlation::search_batch_sequential(data.history, data.queries, config);
        });
        const Results* expected = verify ? &reference : nullptr;

        measuring = true;
        for (const auto& e : engines)  // warm-up: caches, thread pool, page faults
            for (int w = 0; w < warmup; ++w) {
                if (cluster.rank == 0) measure(e, cluster, input, config, expected);
                else assist(e, cluster, config);
            }

        csv.precision(9);
        csv << "backend,threads,repeat,history,queries,features,seed,mode,k,threshold,window,"
               "read_s,validate_s,core_s,write_s,total_s,matches,equal_to_reference,"
               "processes,setup_s,pack_s,upload_s,kernel_s,download_s,select_s,query_tile,history_tile,"
               "work_group,device_bytes,queries_per_s,peak_memory_bytes,peak_memory_max_rank_bytes\n";
        bool all_equal = true;
        // Interleaved order (repeat outer, configuration inner) spreads drift (thermal, other
        // load) over all configurations instead of biasing the one measured last.
        for (int r = 1; r <= repeats; ++r) {
            for (const auto& e : engines) {
                Row row;
                if (cluster.rank == 0) row = measure(e, cluster, input, config, expected);
                else assist(e, cluster, config);
                std::pair<std::uint64_t, std::uint64_t> memory{correlation::peak_memory_bytes(),
                                                               correlation::peak_memory_bytes()};
                if (e.mpi()) memory = cluster.sum_max(memory.first);
                if (cluster.rank != 0) continue;
                all_equal = all_equal && row.equal;
                csv << e.backend << ',' << e.threads << ',' << r << ',' << history_count << ','
                    << query_count << ',' << generator.feature_count << ',' << generator.seed << ','
                    << mode << ',' << config.k << ',' << config.threshold << ','
                    << config.window_seconds << ',' << row.read_s << ',' << row.validate_s << ','
                    << row.core_s << ',' << row.write_s << ','
                    << e.setup_s + row.read_s + row.core_s + row.write_s << ',' << row.match_count << ','
                    << (verify ? (row.equal ? "1" : "0") : "") << ',' << e.processes << ',' << e.setup_s << ',';
                if (e.opencl())
                    csv << row.gpu.pack_s << ',' << row.gpu.upload_s << ',' << row.gpu.kernel_s << ','
                        << row.gpu.download_s << ',' << row.gpu.select_s << ',' << row.gpu.query_tile << ','
                        << row.gpu.history_tile << ',' << e.work_group << ',' << row.gpu.device_bytes << ',';
                else
                    csv << ",,,,,,,,,";
                csv << static_cast<double>(query_count) / row.core_s << ',' << memory.first << ','
                    << memory.second << '\n';
                std::ostringstream line; // one write: mpiexec may merge streams
                line << e.backend << " threads=" << e.threads << " processes=" << e.processes
                     << " repeat=" << r << " core_s=" << row.core_s << (row.equal ? "" : "  MISMATCH") << '\n';
                std::cerr << line.str();
            }
        }
        measuring = false;

        cluster.root_only([&] {
            if (cluster.rank != 0) return;
            csv.flush();
            if (!csv) throw std::runtime_error("Failed writing results");
            std::ofstream meta(args.at("--output") + ".meta.txt");
            bench::write_environment(meta, cluster, BENCH_BUILD_TYPE);
            meta << "opencl_device=" << bench::device_names(engines)
                 << "\nhistory=" << history_count << "\nqueries=" << query_count
                 << "\nfeatures=" << generator.feature_count << "\nseed=" << generator.seed
                 << "\nmode=" << mode << "\nk=" << config.k << "\nthreshold=" << config.threshold
                 << "\nwindow_seconds=" << config.window_seconds << "\nweights=all 1"
                 << "\nrepeats=" << repeats << "\nwarmup=" << warmup << "\nbackends=" << args.at("--backends")
                 << "\nthreads=" << args.at("--threads") << "\nverify=" << verify
                 << "\nparse_once=" << args.at("--parse-once")
                 << "\ncl_device=" << args.at("--cl-device") << "\ncl_query_tile=" << args.at("--cl-query-tile")
                 << "\ncl_history_tile=" << args.at("--cl-history-tile")
                 << "\ncl_work_group=" << args.at("--cl-work-group")
                 << "\nnote=" << args.at("--note") << '\n'
                 << "# Times use std::chrono::steady_clock and in-memory CSV streams.\n"
                    "# core_s = one backend call for the whole query set; it includes the backend's own\n"
                    "#   validation of the history (constant O(N) cost, the same for every backend).\n"
                    "#   MPI: distribution, search and merge, without MPI_Init. OpenCL: packing, transfers,\n"
                    "#   kernels and final selection, without setup_s.\n"
                    "# validate_s = validate_batch alone, measured separately (already inside core_s).\n"
                    "# total_s = read_s + core_s + write_s, plus setup_s for opencl (a real run pays it once).\n"
                    "# peak_memory_bytes = peak resident memory since process start (monotonic, includes the\n"
                    "#   generated data and, with verify=1, the reference). MPI rows: sum over ranks and\n"
                    "#   peak_memory_max_rank_bytes; other rows: the rank 0 process.\n";
            meta.flush();
            if (!meta) throw std::runtime_error("Failed writing metadata");
            std::cerr << (!verify ? "Results not verified (--verify 0).\n"
                          : all_equal ? "All results identical to the sequential reference.\n"
                                      : "WARNING: some results differ from the sequential reference!\n");
        });
        return all_equal ? 0 : 2;
    } catch (const std::exception& e) {
        cluster.fail(measuring, e.what());
        return 1;
    }
}
