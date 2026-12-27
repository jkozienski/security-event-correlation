#include "bench_common.hpp"
#include "correlation/generator.hpp"
#include "metrics.hpp"
#include <optional>
#include <random>

using namespace bench;

namespace {
struct Target {
    Engine engine;
    std::string scope;
    std::vector<double> samples;
    bool equal = true;
};
}

int main(int argc, char** argv) {
    std::optional<MpiSession> mpi;
    try {
        if (cli::wants_help(argc, argv)) {
            std::cout << "latency [--history 100000] [--samples 1000] (queries, >= 100) [--warmup 10]\n"
                         "  [--features 4] [--seed 1337] [--mode top-k|threshold] [--k 10] [--threshold 0.8]\n"
                         "  [--window 1000000000] [--backends sequential] (also openmp, mpi, opencl) [--threads 1]\n"
                         "  [--cl-query-tile 0] [--cl-history-tile 0] [--cl-work-group 0]\n"
                         "  [--output latency_results.csv] [--note \"CPU, system\"]\n"
                         "MPI: mpiexec -n 4 latency --backends mpi [options]\n";
            return 0;
        }
        const auto args = cli::parse(argc, argv, {{"--history", "100000"}, {"--samples", "1000"}, {"--warmup", "10"},
            {"--features", "4"}, {"--seed", "1337"}, {"--mode", "top-k"}, {"--k", "10"}, {"--threshold", "0.8"},
            {"--window", "1000000000"}, {"--backends", "sequential"}, {"--threads", "1"}, {"--cl-query-tile", "0"},
            {"--cl-history-tile", "0"}, {"--cl-work-group", "0"}, {"--output", "latency_results.csv"}, {"--note", ""}});
        const auto& session = mpi.emplace(args.at("--backends").find("mpi") != std::string::npos);
        const int rank = session.rank();
        std::vector<Target> targets;
        for (const auto& engine : make_engines(args, session)) {
            targets.push_back({engine, "call", {}});
            if (engine.backend != "sequential") continue;
            targets.push_back({engine, "core", {}});
            targets.back().engine.search = [](const auto& history, const auto& queries, const auto& config, auto&) {
                return Results{search_unchecked(history, queries.front(), config)};
            };
        }
        const auto config = cli::search_config(args);
        GeneratorConfig generator;
        generator.history_count = cli::parse_integer<std::size_t>(args.at("--history"));
        generator.query_count = cli::parse_integer<std::size_t>(args.at("--samples"));
        generator.feature_count = cli::parse_integer<std::size_t>(args.at("--features"));
        generator.seed = cli::parse_integer<std::uint32_t>(args.at("--seed"));
        const auto warmup = cli::parse_integer<std::size_t>(args.at("--warmup"));
        if (generator.query_count < 100 || warmup < 1)
            throw std::invalid_argument("Use at least 100 samples and 1 warm-up");

        Dataset data;
        Results reference;
        std::ofstream raw, summary;
        session.on_root([&] {
            raw = open_output(args.at("--output"));
            summary = open_output(args.at("--output") + ".summary.csv");
            data = generate_dataset(generator);
            reference = search_batch_sequential(data.history, data.queries, config);
        });

        const auto measure = [&](Target& target, std::size_t i, bool record) {
            std::vector<Event> query;
            if (rank == 0) query.push_back(data.queries[i]);
            OpenClStats gpu;
            session.barrier();
            const auto start = Clock::now();
            const auto results = target.engine.search(data.history, query, config, gpu);
            const auto end = Clock::now();
            if (rank != 0 || !record) return;
            target.samples.push_back(seconds(start, end));
            target.equal = target.equal && same_matches(results.front(), reference[i]);
        };
        for (std::size_t w = 0; w < warmup; ++w)
            for (auto& target : targets) measure(target, w % generator.query_count, false);
        std::vector<Target*> order;
        for (auto& target : targets) order.push_back(&target);
        std::mt19937 random(generator.seed);
        for (std::size_t i = 0; i < generator.query_count; ++i) {
            std::shuffle(order.begin(), order.end(), random);
            for (auto* target : order) measure(*target, i, true);
        }
        if (rank != 0) return 0;

        bool all_equal = true;
        raw << "backend,threads,processes,scope,sample,query_id,latency_s\n";
        summary << "backend,threads,processes,scope,history,samples,median_s,p95_s,p99_s,min_s,max_s,"
                   "percentile_method,setup_s,equal_to_reference\n";
        for (const auto& t : targets) {
            const auto& e = t.engine;
            const auto name = e.backend + ',' + std::to_string(e.threads) + ',' + std::to_string(e.processes) + ',' + t.scope;
            for (std::size_t i = 0; i < t.samples.size(); ++i)
                raw << name << ',' << i + 1 << ',' << data.queries[i].id << ',' << t.samples[i] << '\n';
            const auto percentile = [&](double p) { return percentile_nearest_rank(t.samples, p); };
            const auto [low, high] = std::minmax_element(t.samples.begin(), t.samples.end());
            summary << name << ',' << data.history.size() << ',' << t.samples.size() << ',' << percentile(50) << ','
                    << percentile(95) << ',' << percentile(99) << ',' << *low << ',' << *high << ",nearest-rank,"
                    << e.setup_s << ',' << t.equal << '\n';
            std::cerr << name << " median_s=" << percentile(50) << " p95_s=" << percentile(95)
                      << (t.equal ? "" : "  MISMATCH") << '\n';
            all_equal = all_equal && t.equal;
        }
        raw.close();
        summary.close();
        if (!raw || !summary) throw std::runtime_error("Failed writing results");
        write_metadata(args, session.size());
        return all_equal ? 0 : 2;
    } catch (const std::exception& e) {
        if (!mpi || mpi->rank() == 0) std::cerr << "Error: " + std::string(e.what()) + '\n';
        return 1;
    }
}
