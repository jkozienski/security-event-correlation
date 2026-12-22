// Latency of single queries: every query is a separate backend call (a batch of one).
// Output: all samples (CSV), a summary with percentiles and a metadata file.
#include "bench_common.hpp"
#include "correlation/generator.hpp"
#include "metrics.hpp"
#include <fstream>
#include <numeric>
#include <random>

namespace {
using bench::Clock;
using bench::Results;

// scope "call": the backend function as used in production, including its O(N) validation.
// scope "core": search_unchecked alone (sequential only).
struct Target {
    bench::Engine engine;
    bool core = false;
    std::vector<double> samples;
    bool equal = true;
};
} // namespace

int main(int argc, char** argv) {
    bench::Cluster cluster;
    bool measuring = false;
    try {
        if (argc == 2 && std::string(argv[1]) == "--help") {
            std::cout << "latency [--history 100000] [--samples 1000] (queries, >= 100) [--warmup 10]\n"
                         "  [--features 4] [--seed 1337] [--mode top-k|threshold] [--k 10] [--threshold 0.8]\n"
                         "  [--window 1000000000] [--backends sequential] (also openmp,mpi,opencl)\n"
                         "  [--threads 1] (OpenMP) [--cl-device -1] [--cl-query-tile 0] [--cl-history-tile 0]\n"
                         "  [--cl-work-group 0] [--output latency_results.csv] [--note \"...\"]\n"
                         "MPI: mpiexec -n 4 latency --backends mpi [options]\n"
                         "Writes samples to --output, percentiles to <output>.summary.csv and the setup to\n"
                         "<output>.meta.txt.\n";
            return 0;
        }
        cluster.start(argc, argv);
        const auto args = cli::parse(argc, argv, {{"--history", "100000"}, {"--samples", "1000"},
            {"--warmup", "10"}, {"--features", "4"}, {"--seed", "1337"}, {"--mode", "top-k"}, {"--k", "10"},
            {"--threshold", "0.8"}, {"--window", "1000000000"}, {"--backends", "sequential"}, {"--threads", "1"},
            {"--cl-device", "-1"}, {"--cl-query-tile", "0"}, {"--cl-history-tile", "0"}, {"--cl-work-group", "0"},
            {"--output", "latency_results.csv"}, {"--note", ""}});

        correlation::GeneratorConfig generator;
        generator.history_count = cli::number<std::size_t>(args.at("--history"));
        generator.query_count = cli::number<std::size_t>(args.at("--samples"));
        generator.feature_count = cli::number<std::size_t>(args.at("--features"));
        generator.seed = cli::number<std::uint32_t>(args.at("--seed"));
        if (generator.query_count < 100) throw std::invalid_argument("--samples must be at least 100");
        const auto warmup = cli::number<std::size_t>(args.at("--warmup"));
        if (warmup < 1) throw std::invalid_argument("--warmup must be at least 1");
        correlation::SearchConfig config;
        const auto mode = args.at("--mode");
        if (mode != "top-k" && mode != "threshold") throw std::invalid_argument("Mode must be top-k or threshold");
        config.mode = mode == "top-k" ? correlation::SearchMode::TopK : correlation::SearchMode::Threshold;
        config.k = cli::number<std::size_t>(args.at("--k"));
        config.threshold = cli::real(args.at("--threshold"));
        config.window_seconds = cli::number<std::uint64_t>(args.at("--window"));
        correlation::validate_config(config, generator.feature_count);

        std::vector<Target> targets;
        for (const auto& engine : bench::make_engines(args, cluster)) {
            targets.push_back({engine, false, {}, true});
            if (engine.backend == "sequential") targets.push_back({engine, true, {}, true});
        }

        const auto output = args.at("--output");
        correlation::Dataset data;
        Results reference;
        std::ofstream raw, summary;
        cluster.root_only([&] {
            if (cluster.rank != 0) return;
            raw.open(output);
            summary.open(output + ".summary.csv");
            if (!raw || !summary) throw std::runtime_error("Cannot open output file");
            data = correlation::generate_dataset(generator);
            reference = correlation::search_batch_sequential(data.history, data.queries, config);
        });

        // One call for one query; the other ranks only join the MPI search.
        const auto call = [&](Target& t, std::size_t i, bool record) {
            const bool root = cluster.rank == 0;
            if (!root && !t.engine.mpi()) return;
            std::vector<correlation::Event> one;
            if (root) one.push_back(data.queries[i]);
            if (t.engine.mpi()) cluster.align();
            Results results;
            const auto start = Clock::now();
            if (t.core) results.push_back(correlation::search_unchecked(data.history, one.front(), config));
            else results = t.engine.run(data.history, one, config);
            const auto end = Clock::now();
            if (!root || !record) return;
            t.samples.push_back(bench::seconds(start, end));
            t.equal = t.equal && results.size() == 1 && bench::same_matches(results.front(), reference[i]);
        };

        measuring = true;
        for (std::size_t w = 0; w < warmup; ++w)
            for (auto& t : targets) call(t, w % generator.query_count, false);
        // Interleaved: every query goes to all configurations before the next one. The order is
        // shuffled (same on every rank) so that no configuration always runs on a warm cache.
        std::vector<std::size_t> order(targets.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::mt19937 shuffle_engine(generator.seed);
        for (std::size_t i = 0; i < generator.query_count; ++i) {
            std::shuffle(order.begin(), order.end(), shuffle_engine);
            for (auto t : order) call(targets[t], i, true);
        }
        measuring = false;

        bool all_equal = true;
        cluster.root_only([&] {
            if (cluster.rank != 0) return;
            raw.precision(9);
            summary.precision(9);
            raw << "backend,threads,processes,scope,sample,query_id,latency_s\n";
            summary << "backend,threads,processes,scope,history,samples,median_s,p95_s,p99_s,min_s,max_s,"
                       "percentile_method,setup_s,equal_to_reference\n";
            for (const auto& t : targets) {
                const auto& e = t.engine;
                const char* scope = t.core ? "core" : "call";
                for (std::size_t i = 0; i < t.samples.size(); ++i)
                    raw << e.backend << ',' << e.threads << ',' << e.processes << ',' << scope << ',' << i + 1
                        << ',' << data.queries[i].id << ',' << t.samples[i] << '\n';
                const auto percentile = [&](double p) { return correlation::percentile_nearest_rank(t.samples, p); };
                const auto [low, high] = std::minmax_element(t.samples.begin(), t.samples.end());
                summary << e.backend << ',' << e.threads << ',' << e.processes << ',' << scope << ','
                        << data.history.size() << ',' << t.samples.size() << ',' << percentile(50) << ','
                        << percentile(95) << ',' << percentile(99) << ',' << *low << ',' << *high
                        << ",nearest-rank," << e.setup_s << ',' << t.equal << '\n';
                std::cerr << e.backend << " scope=" << scope << " threads=" << e.threads
                          << " processes=" << e.processes << " median_s=" << percentile(50)
                          << " p95_s=" << percentile(95) << (t.equal ? "" : "  MISMATCH") << '\n';
                all_equal = all_equal && t.equal;
            }
            std::ofstream meta(output + ".meta.txt");
            std::vector<bench::Engine> engines;
            for (const auto& t : targets) engines.push_back(t.engine);
            bench::write_environment(meta, cluster, BENCH_BUILD_TYPE);
            meta << "opencl_device=" << bench::device_names(engines)
                 << "\nhistory=" << data.history.size() << "\nsamples=" << data.queries.size()
                 << "\nfeatures=" << generator.feature_count << "\nseed=" << generator.seed
                 << "\nmode=" << mode << "\nk=" << config.k << "\nthreshold=" << config.threshold
                 << "\nwindow_seconds=" << config.window_seconds << "\nweights=all 1" << "\nwarmup=" << warmup
                 << "\nbackends=" << args.at("--backends") << "\nthreads=" << args.at("--threads")
                 << "\ncl_query_tile=" << args.at("--cl-query-tile")
                 << "\ncl_history_tile=" << args.at("--cl-history-tile")
                 << "\ncl_work_group=" << args.at("--cl-work-group") << "\nnote=" << args.at("--note") << '\n'
                 << "# latency_s = one call with one query (std::chrono::steady_clock), data already in memory.\n"
                    "# scope=call: the backend function including its O(N) validation; MPI also distributes\n"
                    "#   the history and OpenCL uploads it in every call. OpenCL setup_s is not included.\n"
                    "# scope=core: search_unchecked only (sequential).\n"
                    "# median = P50; percentiles use the nearest-rank method: rank ceil(p/100*n).\n";
            raw.flush();
            summary.flush();
            meta.flush();
            if (!raw || !summary || !meta) throw std::runtime_error("Failed writing results");
        });
        return all_equal ? 0 : 2;
    } catch (const std::exception& e) {
        cluster.fail(measuring, e.what());
        return 1;
    }
}
