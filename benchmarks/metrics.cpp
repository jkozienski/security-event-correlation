#include "metrics.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_set>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <fstream>
#include <string>
#endif

namespace correlation {
double percentile_nearest_rank(std::vector<double> samples, double percent) {
    if (samples.empty() || !(percent > 0 && percent <= 100)) throw std::invalid_argument("Invalid percentile");
    std::sort(samples.begin(), samples.end());
    const double rank = std::ceil(percent * static_cast<double>(samples.size()) / 100.0);
    return samples[static_cast<std::size_t>(rank) - 1];
}

Quality evaluate_quality(const Results& results, const std::vector<std::vector<std::uint64_t>>& relevant) {
    Quality q;
    for (std::size_t i = 0; i < results.size(); ++i) {
        const std::unordered_set<std::uint64_t> truth(relevant[i].begin(), relevant[i].end());
        for (const auto& match : results[i]) q.true_positives += truth.count(match.event_id);
        q.retrieved += results[i].size();
        q.relevant += truth.size();
    }
    const auto ratio = [](std::size_t part, std::size_t whole) {
        return whole ? static_cast<double>(part) / static_cast<double>(whole) : std::nan("");
    };
    q.precision = ratio(q.true_positives, q.retrieved);
    q.recall = ratio(q.true_positives, q.relevant);
    q.f1 = q.retrieved && q.relevant ? ratio(2 * q.true_positives, q.retrieved + q.relevant) : std::nan("");
    return q;
}

std::size_t peak_memory_bytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters);
    return counters.PeakWorkingSetSize;
#else
    std::ifstream status("/proc/self/status");
    std::string key;
    std::size_t kib = 0;
    while (status >> key)
        if (key == "VmHWM:" && status >> kib) return kib * 1024;
    return 0;
#endif
}
}
