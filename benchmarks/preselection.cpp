// Preselection experiment: time saved and matches lost against the full sequential
// reference, on labelled data. Everything runs on one thread.
#include "cli.hpp"
#include "correlation/generator.hpp"
#include "correlation/preselection.hpp"
#include "correlation/sequential.hpp"
#include <chrono>
#include <fstream>
#include <unordered_set>

namespace {
using namespace correlation;
using Clock = std::chrono::steady_clock;
using Results = std::vector<std::vector<Match>>;
double seconds(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double>(b - a).count(); }

std::vector<std::string> split(const std::string& text) {
    std::vector<std::string> parts;
    std::istringstream stream(text);
    for (std::string part; std::getline(stream, part, ',');) parts.push_back(part);
    if (parts.empty()) throw std::invalid_argument("A list must not be empty");
    return parts;
}
struct Variant { std::string name; bool full; unsigned keys; };
struct Run { double index_s = 0, query_s = 0; std::size_t candidates = 0; Results results; };

// index_s: building the index, including validation of the history. query_s: all queries.
// The full reference has no index; its validation is timed as index_s for the same scope.
Run run(const Variant& v, const Dataset& data, const SearchConfig& c) {
    Run r;
    r.results.reserve(data.queries.size());
    const auto t0 = Clock::now();
    if (v.full) {
        validate_batch(data.history, data.queries, c);
        const auto t1 = Clock::now();
        for (const auto& q : data.queries) r.results.push_back(search_unchecked(data.history, q, c));
        r.index_s = seconds(t0, t1);
        r.query_s = seconds(t1, Clock::now());
    } else {
        const CandidateIndex index(data.history, v.keys);
        const auto t1 = Clock::now();
        PreselectionStats stats;
        for (const auto& q : data.queries) r.results.push_back(index.search_unchecked(q, c, &stats));
        r.index_s = seconds(t0, t1);
        r.query_s = seconds(t1, Clock::now());
        r.candidates = stats.candidates;
    }
    return r;
}
}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--help") {
            std::cout << "preselection_benchmark [--history 100000] [--queries 1000] [--features 4] [--seed 1337]\n"
                         "  [--series 200] [--window 3600,1000000000] [--k 10] [--thresholds 0.6,0.7,0.8,0.9]\n"
                         "  [--keys time,operation,source,operation+device,operation+device+account]\n"
                         "  [--repeats 5] [--warmup 1] [--output preselection.csv] [--note \"CPU, system\"]\n"
                         "Compares each preselection with the full sequential search (top-k and thresholds).\n";
            return 0;
        }
        const auto args = cli::parse(argc, argv, {{"--history", "100000"}, {"--queries", "1000"}, {"--features", "4"},
            {"--seed", "1337"}, {"--series", "200"}, {"--window", "3600,1000000000"}, {"--k", "10"},
            {"--thresholds", "0.6,0.7,0.8,0.9"}, {"--keys", "time,operation,source,operation+device,operation+device+account"},
            {"--repeats", "5"}, {"--warmup", "1"}, {"--output", "preselection.csv"}, {"--note", ""}});
        LabeledConfig g;
        g.history_count = cli::number<std::size_t>(args.at("--history"));
        g.query_count = cli::number<std::size_t>(args.at("--queries"));
        g.feature_count = cli::number<std::size_t>(args.at("--features"));
        g.seed = cli::number<std::uint32_t>(args.at("--seed"));
        g.series_count = cli::number<std::size_t>(args.at("--series"));
        const auto repeats = cli::number<int>(args.at("--repeats")), warmup = cli::number<int>(args.at("--warmup"));
        if (repeats < 5 || warmup < 1) throw std::invalid_argument("Use at least 5 repeats and 1 warm-up");

        std::vector<Variant> variants{{"full", true, 0}};
        for (const auto& name : split(args.at("--keys"))) variants.push_back({name, false, parse_preselection(name)});
        std::vector<SearchConfig> configs;
        for (const auto& window : split(args.at("--window"))) {
            SearchConfig c;
            c.window_seconds = cli::number<std::uint64_t>(window);
            c.k = cli::number<std::size_t>(args.at("--k"));
            configs.push_back(c);
            c.mode = SearchMode::Threshold;
            for (const auto& threshold : split(args.at("--thresholds"))) {
                c.threshold = cli::real(threshold);
                configs.push_back(c);
            }
        }
        const auto labeled = generate_labeled_dataset(g);
        const auto& data = labeled.data;
        for (const auto& c : configs) validate_batch(data.history, data.queries, c);

        std::ofstream csv(args.at("--output"));
        if (!csv) throw std::runtime_error("Cannot open output file");
        csv.precision(9);
        csv << "variant,repeat,history,queries,features,seed,series,window,mode,k,threshold,index_s,query_s,"
               "candidates,reference_matches,lost_matches,changed_queries,max_skipped_similarity,"
               "true_positives,retrieved,relevant\n";
        for (const auto& c : configs) {
            const Results reference = run(variants[0], data, c).results;
            std::vector<std::unordered_set<std::uint64_t>> relevant;
            std::size_t relevant_count = 0;
            for (std::size_t q = 0; q < data.queries.size(); ++q) {
                const auto ids = relevant_events(data.queries[q], labeled.query_series[q], data.history,
                                                 labeled.history_series, c.window_seconds);
                relevant.emplace_back(ids.begin(), ids.end());
                relevant_count += ids.size();
            }
            for (int w = 0; w < warmup; ++w) for (const auto& v : variants) run(v, data, c);
            for (int repeat = 1; repeat <= repeats; ++repeat) {
                for (const auto& v : variants) { // interleaved: drift affects every variant equally
                    const auto r = run(v, data, c);
                    const auto loss = compare_with_reference(reference, r.results);
                    std::size_t positives = 0, retrieved = 0;
                    for (std::size_t q = 0; q < r.results.size(); ++q) {
                        retrieved += r.results[q].size();
                        for (const auto& m : r.results[q]) positives += relevant[q].count(m.event_id);
                    }
                    const bool top_k = c.mode == SearchMode::TopK;
                    csv << v.name << ',' << repeat << ',' << data.history.size() << ',' << data.queries.size() << ','
                        << g.feature_count << ',' << g.seed << ',' << g.series_count << ',' << c.window_seconds << ','
                        << (top_k ? "top-k," : "threshold,");
                    if (top_k) csv << c.k << ",,"; else csv << ',' << c.threshold << ',';
                    csv << r.index_s << ',' << r.query_s << ',';
                    if (!v.full) csv << r.candidates;
                    csv << ',' << loss.reference_matches << ',' << loss.lost_matches << ',' << loss.changed_queries << ',';
                    if (!v.full) csv << max_skipped_similarity(c.weights, g.feature_count, v.keys);
                    csv << ',' << positives << ',' << retrieved << ',' << relevant_count << '\n';
                }
            }
        }
        csv.flush();
        std::ofstream meta(args.at("--output") + ".meta.txt");
        meta << "compiler=" <<
#ifdef __VERSION__
            __VERSION__
#else
            "unknown"
#endif
             << "\nbuild_type=" << BENCH_BUILD_TYPE << "\nthreads=1\nseries_length=" << g.series_length
             << "\nseries_duration_seconds=" << g.series_duration_seconds << "\nrelated_query_ratio=" << g.related_query_ratio
             << "\nfield_change_probability=" << g.field_change_probability << "\nfeature_noise=" << g.feature_noise
             << "\nrepeats=" << repeats << "\nwarmup=" << warmup << "\nweights=all 1\nnote=" << args.at("--note")
             << "\n# index_s = index construction with validation (full: validation only); query_s = whole query set.\n"
                "# lost_matches = matches of the full reference missing after preselection.\n"
                "# changed_queries = queries whose result list or ranking differs from the reference.\n"
                "# relevant = labelled events of the query's series inside the window.\n";
        if (!csv || !meta) throw std::runtime_error("Failed writing results");
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }
}
