#pragma once
#include "correlation/common.hpp"
#include "correlation/parse.hpp"
#include <map>

namespace cli {
using correlation::parse_integer;
using correlation::parse_real;
using Options = std::map<std::string, std::string>;

inline Options parse(int argc, char** argv, Options options) {
    for (int i = 1; i < argc; i += 2) {
        const std::string key = argv[i];
        if (!options.count(key)) throw std::invalid_argument("Unknown option: " + key);
        if (i + 1 == argc) throw std::invalid_argument("Missing value: " + key);
        options[key] = argv[i + 1];
    }
    return options;
}
inline bool wants_help(int argc, char** argv) { return argc == 2 && std::string(argv[1]) == "--help"; }

inline correlation::SearchConfig search_config(const Options& options) {
    correlation::SearchConfig config;
    const auto& mode = options.at("--mode");
    if (mode != "top-k" && mode != "threshold") throw std::invalid_argument("Mode must be top-k or threshold");
    config.mode = mode == "top-k" ? correlation::SearchMode::TopK : correlation::SearchMode::Threshold;
    config.k = parse_integer<std::size_t>(options.at("--k"));
    config.threshold = parse_real(options.at("--threshold"));
    config.window_seconds = parse_integer<std::uint64_t>(options.at("--window"));
    return config;
}
}
