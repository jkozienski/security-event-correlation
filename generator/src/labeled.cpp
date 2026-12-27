#include "correlation/generator.hpp"
#include <algorithm>
#include <cmath>
#include <ostream>
#include <random>
#include <stdexcept>

namespace correlation {
namespace {
constexpr std::uint32_t operations = 16, devices = 200, accounts = 500, sources = 1000, destinations = 1000;
constexpr std::size_t stages = 4;
constexpr std::size_t normal_profiles = 256;
constexpr double lookalike_share = 0.05;

struct Random {
    std::mt19937 engine;
    double unit() { return static_cast<double>(engine()) / 4294967296.0; }
    std::size_t index(std::size_t n) {
        const std::uint64_t high = engine();
        const std::uint64_t low = engine();
        return static_cast<std::size_t>(((high << 32) | low) % n);
    }
    std::uint32_t id(std::uint32_t pool) { return static_cast<std::uint32_t>(index(pool)); }
};
struct Profile {
    std::uint32_t operation = 0, device = 0, account = 0, source = 0, destination = 0;
    std::vector<double> centre;
};
Profile make_profile(Random& random, std::size_t feature_count) {
    Profile p;
    p.operation = random.id(operations);
    p.device = random.id(devices);
    p.account = random.id(accounts);
    p.source = random.id(sources);
    p.destination = random.id(destinations);
    p.centre.reserve(feature_count);
    for (std::size_t j = 0; j < feature_count; ++j) p.centre.push_back(random.unit());
    return p;
}
std::uint32_t changed(Random& random, std::uint32_t value, std::uint32_t pool, double probability) {
    if (random.unit() >= probability) return value;
    return (value + 1 + random.id(pool - 1)) % pool;
}
Event make_event(Random& random, const Profile& p, const LabeledConfig& c) {
    Event e;
    e.operation_id = changed(random, p.operation, operations, c.field_change_probability);
    e.device_id = changed(random, p.device, devices, c.field_change_probability);
    e.account_id = changed(random, p.account, accounts, c.field_change_probability);
    e.source_id = changed(random, p.source, sources, c.field_change_probability);
    e.destination_id = changed(random, p.destination, destinations, c.field_change_probability);
    e.features.reserve(p.centre.size());
    for (double centre : p.centre) {
        const double offset = (2.0 * random.unit() - 1.0) * c.feature_noise;
        e.features.push_back(std::clamp(centre + offset, 0.0, 1.0));
    }
    return e;
}
void pick(Random& random, std::vector<std::size_t>& items, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) std::swap(items[i], items[i + random.index(items.size() - i)]);
}
bool ratio(double value) { return value >= 0.0 && value <= 1.0; }
}

LabeledDataset generate_labeled_dataset(const LabeledConfig& c) {
    if (!ratio(c.related_query_ratio) || !ratio(c.field_change_probability) || !ratio(c.feature_noise))
        throw std::invalid_argument("Ratios, probabilities and noise must be in [0,1]");
    const std::size_t total = c.history_count + c.query_count;
    std::size_t window = total;
    if (c.step_seconds) window = std::min<std::uint64_t>(total, c.series_duration_seconds / c.step_seconds + 1);
    if (c.series_count && (!c.series_length || c.series_length > window ||
                           c.series_count > total / c.series_length))
        throw std::invalid_argument("Series do not fit in the timeline");
    const std::size_t series_slots = c.series_count * c.series_length;
    const auto related = static_cast<std::size_t>(c.related_query_ratio * static_cast<double>(c.query_count) + 0.5);
    if (related > series_slots || c.query_count - related > total - series_slots)
        throw std::invalid_argument("Requested share of related queries is impossible");

    Random random{std::mt19937(c.seed)};
    std::vector<Profile> normal, lookalikes;
    for (std::size_t i = 0; i < normal_profiles; ++i) normal.push_back(make_profile(random, c.feature_count));

    std::vector<Event> events(total);
    std::vector<std::uint64_t> series(total, 0);
    std::vector<std::size_t> first, later, free;
    for (std::size_t s = 0; s < c.series_count; ++s) {
        Profile base = make_profile(random, c.feature_count);
        const std::uint32_t step = 1 + random.id(operations / stages);

        const std::size_t starts = total - window + 1;
        std::size_t start = random.index(starts);
        const auto available = [&] {
            return static_cast<std::size_t>(std::count(series.begin() + start, series.begin() + start + window, 0));
        };
        for (std::size_t tried = 1; available() < c.series_length; ++tried) {
            if (tried == starts) throw std::invalid_argument("Series do not fit in the timeline");
            start = (start + 1) % starts;
        }
        free.clear();
        for (std::size_t i = start; i < start + window; ++i)
            if (!series[i]) free.push_back(i);
        pick(random, free, c.series_length);
        std::sort(free.begin(), free.begin() + c.series_length);

        for (std::size_t m = 0; m < c.series_length; ++m) {
            const auto stage = static_cast<std::uint32_t>(m * stages / c.series_length);
            Profile current = base;
            current.operation = (base.operation + stage * step) % operations;
            events[free[m]] = make_event(random, current, c);
            series[free[m]] = s + 1;
            (m ? later : first).push_back(free[m]);
        }
        Profile routine = base;
        routine.destination = random.id(destinations);
        for (double& centre : routine.centre)
            centre = std::clamp(centre + (random.unit() - 0.5) * 0.4, 0.0, 1.0);
        lookalikes.push_back(std::move(routine));
    }

    std::vector<std::size_t> background;
    for (std::size_t i = 0; i < total; ++i) {
        if (series[i]) continue;
        const bool similar = !lookalikes.empty() && random.unit() < lookalike_share;
        const auto& pool = similar ? lookalikes : normal;
        const std::size_t chosen = random.index(pool.size());
        events[i] = make_event(random, pool[chosen], c);
        background.push_back(i);
    }

    std::vector<bool> is_query(total, false);
    const std::size_t from_later = std::min(related, later.size());
    pick(random, later, from_later);
    for (std::size_t i = 0; i < from_later; ++i) is_query[later[i]] = true;
    pick(random, first, related - from_later);
    for (std::size_t i = 0; i < related - from_later; ++i) is_query[first[i]] = true;
    pick(random, background, c.query_count - related);
    for (std::size_t i = 0; i < c.query_count - related; ++i) is_query[background[i]] = true;

    LabeledDataset result;
    for (std::size_t i = 0; i < total; ++i) {
        events[i].id = i + 1;
        events[i].timestamp = c.start_timestamp + i * c.step_seconds;
        (is_query[i] ? result.queries : result.history).push_back(std::move(events[i]));
        (is_query[i] ? result.query_series : result.history_series).push_back(series[i]);
    }
    return result;
}

std::vector<std::vector<std::uint64_t>> relevant_events(const LabeledDataset& d, std::uint64_t window_seconds) {
    std::vector<std::vector<std::uint64_t>> relevant(d.queries.size());
    for (std::size_t q = 0; q < d.queries.size(); ++q) {
        if (!d.query_series[q]) continue;
        for (std::size_t i = 0; i < d.history.size(); ++i)
            if (d.history_series[i] == d.query_series[q] && in_history_window(d.queries[q], d.history[i], window_seconds))
                relevant[q].push_back(d.history[i].id);
    }
    return relevant;
}

void write_labels_csv(std::ostream& output, const LabeledDataset& d) {
    output << "event_id,series_id\n";
    for (std::size_t i = 0; i < d.history.size(); ++i) output << d.history[i].id << ',' << d.history_series[i] << '\n';
    for (std::size_t i = 0; i < d.queries.size(); ++i) output << d.queries[i].id << ',' << d.query_series[i] << '\n';
    output.flush();
    if (!output) throw std::runtime_error("Failed writing labels CSV");
}
}
