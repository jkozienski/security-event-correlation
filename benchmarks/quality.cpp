#include "bench_common.hpp"
#include "correlation/generator.hpp"
#include "metrics.hpp"
#include <cmath>

using namespace bench;

int main(int argc, char** argv) {
    try {
        if (cli::wants_help(argc, argv)) {
            std::cout << "quality [--count 20000] [--query-count 200] [--features 4] [--seeds 1337] [--series 20]\n"
                         "  [--window 3600] [--thresholds 0.5,0.6,0.7,0.8,0.9] [--k 1,3,5,10,20]\n"
                         "  [--output quality_results.csv] [--note \"CPU, system\"]\n";
            return 0;
        }
        const auto args = cli::parse(argc, argv, {{"--count", "20000"}, {"--query-count", "200"}, {"--features", "4"},
            {"--seeds", "1337"}, {"--series", "20"}, {"--window", "3600"}, {"--thresholds", "0.5,0.6,0.7,0.8,0.9"},
            {"--k", "1,3,5,10,20"}, {"--output", "quality_results.csv"}, {"--note", ""}});
        LabeledConfig generator;
        generator.history_count = cli::parse_integer<std::size_t>(args.at("--count"));
        generator.query_count = cli::parse_integer<std::size_t>(args.at("--query-count"));
        generator.feature_count = cli::parse_integer<std::size_t>(args.at("--features"));
        generator.series_count = cli::parse_integer<std::size_t>(args.at("--series"));

        std::vector<SearchConfig> configs;
        SearchConfig config;
        config.window_seconds = cli::parse_integer<std::uint64_t>(args.at("--window"));
        config.mode = SearchMode::Threshold;
        for (const auto& threshold : split(args.at("--thresholds"), ',')) {
            config.threshold = cli::parse_real(threshold);
            configs.push_back(config);
        }
        SearchConfig top_k;
        top_k.window_seconds = config.window_seconds;
        for (auto k : integers<std::size_t>(args.at("--k"))) {
            top_k.k = k;
            configs.push_back(top_k);
        }

        auto csv = open_output(args.at("--output"));
        csv << "seed,history,queries,window,mode,k,threshold,tp,retrieved,relevant,precision,recall,f1\n";
        const auto write_ratio = [&](double value) {
            csv << ',';
            if (!std::isnan(value)) csv << value;
        };
        for (const auto seed : integers<std::uint32_t>(args.at("--seeds"))) {
            generator.seed = seed;
            const auto data = generate_labeled_dataset(generator);
            const auto relevant = relevant_events(data, config.window_seconds);
            for (const auto& c : configs) {
                const auto q = evaluate_quality(search_batch_sequential(data.history, data.queries, c), relevant);
                csv << seed << ',' << data.history.size() << ',' << data.queries.size() << ',' << c.window_seconds << ',';
                if (c.mode == SearchMode::TopK) csv << "top-k," << c.k << ',';
                else csv << "threshold,," << c.threshold;
                csv << ',' << q.true_positives << ',' << q.retrieved << ',' << q.relevant;
                write_ratio(q.precision);
                write_ratio(q.recall);
                write_ratio(q.f1);
                csv << '\n';
            }
        }
        csv.close();
        if (!csv) throw std::runtime_error("Failed writing results");
        write_metadata(args);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }
}
