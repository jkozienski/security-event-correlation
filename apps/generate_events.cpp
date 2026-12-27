#include "cli.hpp"
#include "correlation/generator.hpp"
#include <fstream>
#include <iostream>

using namespace correlation;

int main(int argc, char** argv) {
    try {
        if (cli::wants_help(argc, argv)) {
            std::cout << "generate_events [--history history.csv] [--queries queries.csv] [--count 1000]\n"
                         "  [--query-count 10] [--features 4] [--seed 1337] [--start 1700000000] [--step 1]\n"
                         "Labelled series (used only with --labels):\n"
                         "  [--labels labels.csv] [--series 20] [--series-length 20] [--series-duration 600]\n"
                         "  [--related-queries 0.5] [--field-change 0.15] [--feature-noise 0.1]\n";
            return 0;
        }
        const auto args = cli::parse(argc, argv, {{"--history", "history.csv"}, {"--queries", "queries.csv"},
            {"--count", "1000"}, {"--query-count", "10"}, {"--features", "4"}, {"--seed", "1337"},
            {"--start", "1700000000"}, {"--step", "1"}, {"--labels", ""}, {"--series", "20"},
            {"--series-length", "20"}, {"--series-duration", "600"}, {"--related-queries", "0.5"},
            {"--field-change", "0.15"}, {"--feature-noise", "0.1"}});
        LabeledConfig c;
        c.history_count = cli::parse_integer<std::size_t>(args.at("--count"));
        c.query_count = cli::parse_integer<std::size_t>(args.at("--query-count"));
        c.feature_count = cli::parse_integer<std::size_t>(args.at("--features"));
        c.seed = cli::parse_integer<std::uint32_t>(args.at("--seed"));
        c.start_timestamp = cli::parse_integer<std::uint64_t>(args.at("--start"));
        c.step_seconds = cli::parse_integer<std::uint64_t>(args.at("--step"));
        c.series_count = cli::parse_integer<std::size_t>(args.at("--series"));
        c.series_length = cli::parse_integer<std::size_t>(args.at("--series-length"));
        c.series_duration_seconds = cli::parse_integer<std::uint64_t>(args.at("--series-duration"));
        c.related_query_ratio = cli::parse_real(args.at("--related-queries"));
        c.field_change_probability = cli::parse_real(args.at("--field-change"));
        c.feature_noise = cli::parse_real(args.at("--feature-noise"));

        const auto& labels = args.at("--labels");
        LabeledDataset data;
        if (labels.empty()) static_cast<Dataset&>(data) = generate_dataset(c);
        else data = generate_labeled_dataset(c);
        std::ofstream history_file(args.at("--history")), queries_file(args.at("--queries"));
        write_events_csv(history_file, data.history);
        write_events_csv(queries_file, data.queries);
        if (!labels.empty()) {
            std::ofstream labels_file(labels);
            write_labels_csv(labels_file, data);
        }
        std::cout << "Generated " << data.history.size() << " history events and " << data.queries.size() << " queries\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }
}
