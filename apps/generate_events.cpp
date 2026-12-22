#include "cli.hpp"
#include "correlation/generator.hpp"
#include <filesystem>
#include <fstream>

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--help") {
            std::cout << "generate_events [--history history.csv] [--queries queries.csv] [--count 1000]\n"
                         "  [--query-count 10] [--features 4] [--seed 1337] [--start 1700000000] [--step 1]\n"
                         "Labelled series (the options below require --labels):\n"
                         "  [--labels labels.csv] [--series 20] [--series-length 20] [--series-duration 600]\n"
                         "  [--related-queries 0.5] [--field-change 0.15] [--feature-noise 0.1]\n";
            return 0;
        }
        const auto args = cli::parse(argc, argv, {{"--history", "history.csv"}, {"--queries", "queries.csv"},
            {"--count", "1000"}, {"--query-count", "10"}, {"--features", "4"}, {"--seed", "1337"},
            {"--start", "1700000000"}, {"--step", "1"}, {"--labels", ""}, {"--series", ""},
            {"--series-length", ""}, {"--series-duration", ""}, {"--related-queries", ""},
            {"--field-change", ""}, {"--feature-noise", ""}});
        correlation::LabeledConfig c;
        c.history_count = cli::number<std::size_t>(args.at("--count"));
        c.query_count = cli::number<std::size_t>(args.at("--query-count"));
        c.feature_count = cli::number<std::size_t>(args.at("--features"));
        c.seed = cli::number<std::uint32_t>(args.at("--seed"));
        c.start_timestamp = cli::number<std::uint64_t>(args.at("--start"));
        c.step_seconds = cli::number<std::uint64_t>(args.at("--step"));
        const bool labeled = !args.at("--labels").empty();
        // cli::parse guarantees option/value pairs; only explicitly given series options override defaults.
        for (int i = 1; i < argc; i += 2) {
            const std::string key = argv[i], value = argv[i + 1];
            if (key == "--series") c.series_count = cli::number<std::size_t>(value);
            else if (key == "--series-length") c.series_length = cli::number<std::size_t>(value);
            else if (key == "--series-duration") c.series_duration_seconds = cli::number<std::uint64_t>(value);
            else if (key == "--related-queries") c.related_query_ratio = cli::real(value);
            else if (key == "--field-change") c.field_change_probability = cli::real(value);
            else if (key == "--feature-noise") c.feature_noise = cli::real(value);
            else continue;
            if (!labeled) throw std::invalid_argument(key + " requires --labels");
        }
        const auto hpath = std::filesystem::weakly_canonical(args.at("--history"));
        const auto qpath = std::filesystem::weakly_canonical(args.at("--queries"));
        const auto same = [](const std::filesystem::path& a, const std::filesystem::path& b) {
            return a == b || (std::filesystem::exists(a) && std::filesystem::exists(b) &&
                              std::filesystem::equivalent(a, b));
        };
        if (same(hpath, qpath))
            throw std::invalid_argument("History and queries require different output files");
        std::filesystem::path lpath;
        if (labeled) {
            lpath = std::filesystem::weakly_canonical(args.at("--labels"));
            if (same(lpath, hpath) || same(lpath, qpath))
                throw std::invalid_argument("Labels require a different output file than events");
        }
        correlation::LabeledDataset result;
        if (labeled) result = correlation::generate_labeled_dataset(c);
        else result.data = correlation::generate_dataset(
            {c.history_count, c.query_count, c.feature_count, c.seed, c.start_timestamp, c.step_seconds});
        const auto& data = result.data;
        std::ofstream history(hpath), queries(qpath), labels;
        if (labeled) labels.open(lpath);
        if (!history || !queries || (labeled && !labels)) throw std::runtime_error("Cannot open output files");
        correlation::write_events_csv(history, data.history);
        correlation::write_events_csv(queries, data.queries);
        if (labeled) correlation::write_labels_csv(labels, result);
        history.close(); queries.close();
        if (labeled) labels.close();
        if (!history || !queries || (labeled && !labels)) throw std::runtime_error("Cannot close output files");
        std::cout << "Generated " << data.history.size() << " history events and " << data.queries.size() << " queries\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }
}
