#include "bench_common.hpp"
#include "correlation/generator.hpp"
#include "correlation/preselection.hpp"
#include "metrics.hpp"

using namespace bench;

namespace {
struct Variant { std::string name; bool full; unsigned keys; };
struct Run { double index_s = 0, query_s = 0; std::size_t candidates = 0; Results results; };

Run run(const Variant& variant, const Dataset& data, const SearchConfig& config) {
    Run r;
    const auto start = Clock::now();
    if (variant.full) {
        validate_batch(data.history, data.queries, config);
        const auto ready = Clock::now();
        for (const auto& q : data.queries) r.results.push_back(search_unchecked(data.history, q, config));
        r.index_s = seconds(start, ready);
        r.query_s = seconds(ready, Clock::now());
    } else {
        const CandidateIndex index(data.history, variant.keys);
        const auto ready = Clock::now();
        for (const auto& q : data.queries) r.results.push_back(index.search(q, config, r.candidates));
        r.index_s = seconds(start, ready);
        r.query_s = seconds(ready, Clock::now());
    }
    return r;
}
}

int main(int argc, char** argv) {
    try {
        if (cli::wants_help(argc, argv)) {
            std::cout << "preselection_benchmark [--history 100000] [--queries 1000] [--features 4] [--seed 1337]\n"
                         "  [--series 200] [--window 3600,1000000000] [--k 10] [--thresholds 0.6,0.7,0.8,0.9]\n"
                         "  [--keys time,operation,source,operation+device,operation+device+account]\n"
                         "  [--repeats 5] [--warmup 1] [--output preselection.csv] [--note \"CPU, system\"]\n";
            return 0;
        }
        const auto args = cli::parse(argc, argv, {{"--history", "100000"}, {"--queries", "1000"}, {"--features", "4"},
            {"--seed", "1337"}, {"--series", "200"}, {"--window", "3600,1000000000"}, {"--k", "10"},
            {"--thresholds", "0.6,0.7,0.8,0.9"}, {"--keys", "time,operation,source,operation+device,operation+device+account"},
            {"--repeats", "5"}, {"--warmup", "1"}, {"--output", "preselection.csv"}, {"--note", ""}});
        LabeledConfig generator;
        generator.history_count = cli::parse_integer<std::size_t>(args.at("--history"));
        generator.query_count = cli::parse_integer<std::size_t>(args.at("--queries"));
        generator.feature_count = cli::parse_integer<std::size_t>(args.at("--features"));
        generator.seed = cli::parse_integer<std::uint32_t>(args.at("--seed"));
        generator.series_count = cli::parse_integer<std::size_t>(args.at("--series"));
        const int repeats = cli::parse_integer<int>(args.at("--repeats"));
        const int warmup = cli::parse_integer<int>(args.at("--warmup"));
        if (repeats < 5 || warmup < 1) throw std::invalid_argument("Use at least 5 repeats and 1 warm-up");

        std::vector<Variant> variants{{"full", true, 0}};
        for (const auto& name : split(args.at("--keys"), ',')) variants.push_back({name, false, parse_preselection(name)});
        std::vector<SearchConfig> configs;
        for (auto window : integers<std::uint64_t>(args.at("--window"))) {
            SearchConfig config;
            config.window_seconds = window;
            config.k = cli::parse_integer<std::size_t>(args.at("--k"));
            configs.push_back(config);
            config.mode = SearchMode::Threshold;
            for (const auto& threshold : split(args.at("--thresholds"), ',')) {
                config.threshold = cli::parse_real(threshold);
                configs.push_back(config);
            }
        }

        const auto data = generate_labeled_dataset(generator);
        auto csv = open_output(args.at("--output"));
        csv << "variant,repeat,history,queries,features,seed,series,window,mode,k,threshold,index_s,query_s,"
               "candidates,reference_matches,lost_matches,changed_queries,max_skipped_similarity,"
               "true_positives,retrieved,relevant\n";
        for (const auto& config : configs) {
            const auto reference = search_batch_sequential(data.history, data.queries, config);
            const auto relevant = relevant_events(data, config.window_seconds);
            for (int repeat = 1 - warmup; repeat <= repeats; ++repeat) {
                for (const auto& v : variants) {
                    const auto r = run(v, data, config);
                    if (repeat < 1) continue;
                    const auto loss = compare_with_reference(reference, r.results);
                    const auto quality = evaluate_quality(r.results, relevant);
                    csv << v.name << ',' << repeat << ',' << data.history.size() << ',' << data.queries.size() << ','
                        << generator.feature_count << ',' << generator.seed << ',' << generator.series_count << ','
                        << config.window_seconds << ',';
                    if (config.mode == SearchMode::TopK) csv << "top-k," << config.k << ",,";
                    else csv << "threshold,," << config.threshold << ',';
                    csv << r.index_s << ',' << r.query_s << ',';
                    if (!v.full) csv << r.candidates;
                    csv << ',' << loss.reference_matches << ',' << loss.lost_matches << ',' << loss.changed_queries << ',';
                    if (!v.full) csv << max_skipped_similarity(config.weights, generator.feature_count, v.keys);
                    csv << ',' << quality.true_positives << ',' << quality.retrieved << ',' << quality.relevant << '\n';
                }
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
