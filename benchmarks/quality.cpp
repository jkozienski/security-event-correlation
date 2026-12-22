// Semantic quality (precision/recall) of the search on labelled data, computed with the
// sequential reference. Every backend returns the same results, so one is enough.
#include "bench_common.hpp"
#include "correlation/generator.hpp"
#include "metrics.hpp"
#include <fstream>

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--help") {
            std::cout << "quality [--count 20000] [--query-count 200] [--features 4] [--seed 1337] [--seeds 1337,1338]\n"
                         "  [--start 1700000000] [--step 1] [--series 20] [--series-length 20]\n"
                         "  [--series-duration 600] [--related-queries 0.5] [--field-change 0.15]\n"
                         "  [--feature-noise 0.1] [--window 3600] [--thresholds 0.5,0.6,0.7,0.8,0.9]\n"
                         "  [--k 1,3,5,10,20] [--output quality_results.csv] [--note \"...\"]\n"
                         "Every threshold and every k is one row per seed; --seeds replaces --seed.\n"
                         "Writes rows to --output and the setup to <output>.meta.txt.\n";
            return 0;
        }
        const auto args = cli::parse(argc, argv, {{"--count", "20000"}, {"--query-count", "200"}, {"--features", "4"},
            {"--seed", "1337"}, {"--seeds", ""}, {"--start", "1700000000"}, {"--step", "1"}, {"--series", "20"},
            {"--series-length", "20"}, {"--series-duration", "600"}, {"--related-queries", "0.5"},
            {"--field-change", "0.15"}, {"--feature-noise", "0.1"}, {"--window", "3600"},
            {"--thresholds", "0.5,0.6,0.7,0.8,0.9"}, {"--k", "1,3,5,10,20"},
            {"--output", "quality_results.csv"}, {"--note", ""}});

        correlation::LabeledConfig data;
        data.history_count = cli::number<std::size_t>(args.at("--count"));
        data.query_count = cli::number<std::size_t>(args.at("--query-count"));
        data.feature_count = cli::number<std::size_t>(args.at("--features"));
        data.start_timestamp = cli::number<std::uint64_t>(args.at("--start"));
        data.step_seconds = cli::number<std::uint64_t>(args.at("--step"));
        data.series_count = cli::number<std::size_t>(args.at("--series"));
        data.series_length = cli::number<std::size_t>(args.at("--series-length"));
        data.series_duration_seconds = cli::number<std::uint64_t>(args.at("--series-duration"));
        data.related_query_ratio = cli::real(args.at("--related-queries"));
        data.field_change_probability = cli::real(args.at("--field-change"));
        data.feature_noise = cli::real(args.at("--feature-noise"));
        const auto seed_text = args.at("--seeds").empty() ? args.at("--seed") : args.at("--seeds");
        const auto seeds = bench::numbers<std::uint32_t>(seed_text, "--seeds");
        const auto window = cli::number<std::uint64_t>(args.at("--window"));

        std::vector<correlation::SearchConfig> configs;
        correlation::SearchConfig base;
        base.window_seconds = window;
        for (const auto& text : bench::split(args.at("--thresholds"), "--thresholds")) {
            base.mode = correlation::SearchMode::Threshold;
            base.threshold = cli::real(text);
            configs.push_back(base);
        }
        for (auto k : bench::numbers<std::size_t>(args.at("--k"), "--k")) {
            base.mode = correlation::SearchMode::TopK;
            base.threshold = 0.8; // unused in top-k
            base.k = k;
            configs.push_back(base);
        }
        for (const auto& c : configs) correlation::validate_config(c, data.feature_count);

        std::ofstream csv(args.at("--output"));
        if (!csv) throw std::runtime_error("Cannot open output file");
        csv.precision(9);
        csv << "seed,history,queries,window,mode,k,threshold,tp,retrieved,relevant,precision,recall,f1,"
               "macro_recall,queries_without_results,queries_without_relevant\n";
        for (const auto seed : seeds) {
            data.seed = seed;
            const auto labeled = correlation::generate_labeled_dataset(data);
            const auto& history = labeled.data.history;
            const auto& queries = labeled.data.queries;
            std::vector<std::vector<std::uint64_t>> relevant;
            for (std::size_t i = 0; i < queries.size(); ++i)
                relevant.push_back(correlation::relevant_events(queries[i], labeled.query_series[i], history,
                                                                labeled.history_series, window));
            for (const auto& c : configs) {
                const bool top_k = c.mode == correlation::SearchMode::TopK;
                const auto q = correlation::evaluate_quality(
                    correlation::search_batch_sequential(history, queries, c), relevant);
                csv << seed << ',' << history.size() << ',' << queries.size() << ',' << window << ','
                    << (top_k ? "top-k" : "threshold") << ',';
                if (top_k) csv << c.k << ',';
                else csv << ',' << c.threshold;
                csv << ',' << q.true_positives << ',' << q.retrieved << ',' << q.relevant << ','
                    << bench::Optional{q.precision} << ',' << bench::Optional{q.recall} << ','
                    << bench::Optional{q.f1} << ',' << bench::Optional{q.macro_recall} << ','
                    << q.queries_without_results << ',' << q.queries_without_relevant << '\n';
            }
            std::cerr << "seed " << seed << " done\n";
        }
        csv.flush();
        std::ofstream meta(args.at("--output") + ".meta.txt");
        bench::write_environment(meta, bench::Cluster{}, BENCH_BUILD_TYPE);
        meta << "seeds=" << seed_text << "\nhistory=" << data.history_count << "\nqueries=" << data.query_count
             << "\nfeatures=" << data.feature_count << "\nstart=" << data.start_timestamp
             << "\nstep=" << data.step_seconds << "\nseries=" << data.series_count
             << "\nseries_length=" << data.series_length << "\nseries_duration=" << data.series_duration_seconds
             << "\nrelated_queries=" << data.related_query_ratio << "\nfield_change=" << data.field_change_probability
             << "\nfeature_noise=" << data.feature_noise << "\nwindow_seconds=" << window << "\nweights=all 1"
             << "\nthresholds=" << args.at("--thresholds") << "\nk=" << args.at("--k")
             << "\nnote=" << args.at("--note") << '\n'
             << "# Micro-averaged over all queries, including background queries (no relevant events).\n"
                "# precision = tp/retrieved, recall = tp/relevant; a zero denominator gives an empty field.\n"
                "# macro_recall = mean recall of the queries having relevant events.\n";
        meta.flush();
        if (!csv || !meta) throw std::runtime_error("Failed writing results");
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }
}
