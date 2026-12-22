#include "metrics.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_set>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__linux__)
#include <fstream>
#include <string>
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace correlation {
namespace {
double ratio(std::size_t part, std::size_t whole) {
    return whole ? static_cast<double>(part) / static_cast<double>(whole)
                 : std::numeric_limits<double>::quiet_NaN();
}
} // namespace

double percentile_nearest_rank(std::vector<double> samples, double percent) {
    if (samples.empty()) throw std::invalid_argument("Percentile of an empty sample");
    if (!(percent > 0 && percent <= 100)) throw std::invalid_argument("Percentile must be in (0, 100]");
    // The small margin keeps exact ranks exact despite rounding (e.g. 95% of 20 is rank 19).
    const double exact = percent * static_cast<double>(samples.size()) / 100.0;
    const auto rank = std::clamp<std::size_t>(static_cast<std::size_t>(std::ceil(exact - 1e-9)), 1, samples.size());
    std::nth_element(samples.begin(), samples.begin() + (rank - 1), samples.end());
    return samples[rank - 1];
}

Quality evaluate_quality(const std::vector<std::vector<Match>>& results,
                         const std::vector<std::vector<std::uint64_t>>& relevant) {
    if (results.size() != relevant.size())
        throw std::invalid_argument("Results and ground truth describe different query counts");
    Quality q;
    double recall_sum = 0;
    for (std::size_t i = 0; i < results.size(); ++i) {
        const std::unordered_set<std::uint64_t> truth(relevant[i].begin(), relevant[i].end());
        std::size_t hits = 0;
        for (const auto& match : results[i]) hits += truth.count(match.event_id);
        q.true_positives += hits;
        q.retrieved += results[i].size();
        q.relevant += truth.size();
        q.queries_without_results += results[i].empty();
        q.queries_without_relevant += truth.empty();
        if (!truth.empty()) recall_sum += ratio(hits, truth.size());
    }
    q.precision = ratio(q.true_positives, q.retrieved);
    q.recall = ratio(q.true_positives, q.relevant);
    if (std::isnan(q.precision) || std::isnan(q.recall)) q.f1 = std::numeric_limits<double>::quiet_NaN();
    else q.f1 = q.true_positives ? 2 * q.precision * q.recall / (q.precision + q.recall) : 0.0;
    const auto with_truth = results.size() - q.queries_without_relevant;
    q.macro_recall = with_truth ? recall_sum / static_cast<double>(with_truth)
                                : std::numeric_limits<double>::quiet_NaN();
    return q;
}

#if defined(_WIN32)
namespace {
PROCESS_MEMORY_COUNTERS memory_counters() {
    PROCESS_MEMORY_COUNTERS counters{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters)) return {};
    return counters;
}
} // namespace
std::size_t peak_memory_bytes() { return memory_counters().PeakWorkingSetSize; }
std::size_t current_memory_bytes() { return memory_counters().WorkingSetSize; }
#elif defined(__linux__)
std::size_t peak_memory_bytes() {
    // VmHWM belongs to this program image; ru_maxrss (fallback) survives exec from the parent.
    std::ifstream status("/proc/self/status");
    for (std::string key; status >> key;) {
        std::size_t kib = 0;
        if (key == "VmHWM:" && status >> kib) return kib * 1024;
    }
    rusage usage{};
    return getrusage(RUSAGE_SELF, &usage) == 0 ? static_cast<std::size_t>(usage.ru_maxrss) * 1024 : 0;
}
std::size_t current_memory_bytes() {
    std::ifstream statm("/proc/self/statm");
    std::size_t total = 0, resident = 0;
    if (!(statm >> total >> resident)) return 0;
    return resident * static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
}
#else
std::size_t peak_memory_bytes() { return 0; }
std::size_t current_memory_bytes() { return 0; }
#endif
} // namespace correlation
