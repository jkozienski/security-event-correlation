#include "correlation/generator.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <istream>
#include <limits>
#include <ostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>

namespace correlation {
namespace {
// Entity pools shared by series and background.
constexpr std::uint32_t operations = 16, devices = 200, accounts = 500, sources = 1000, destinations = 1000;
constexpr std::size_t stages = 4;           // operation changes as an incident progresses
constexpr std::size_t normal_profiles = 256; // recurring background behaviour
constexpr double lookalike_share = 0.05;    // background that resembles a series (hard negatives)

// Only raw MT output and one draw per statement: identical results with every compiler.
struct Random {
    std::mt19937 engine;
    double unit() { return static_cast<double>(engine()) / 4294967296.0; } // [0,1)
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
    return (value + 1 + random.id(pool - 1)) % pool; // always a different value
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
// Moves `count` random elements to the front (partial Fisher-Yates).
void pick(Random& random, std::vector<std::size_t>& items, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) std::swap(items[i], items[i + random.index(items.size() - i)]);
}
bool ratio(double value) { return std::isfinite(value) && value >= 0.0 && value <= 1.0; }
std::uint64_t label(const char* begin, const char* end) {
    std::uint64_t value = 0;
    const auto parsed = std::from_chars(begin, end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end) throw std::invalid_argument("Invalid unsigned integer");
    return value;
}
}

LabeledDataset generate_labeled_dataset(const LabeledConfig& c) {
    const auto limit = std::numeric_limits<std::uint64_t>::max();
    if (!ratio(c.related_query_ratio) || !ratio(c.field_change_probability) || !ratio(c.feature_noise))
        throw std::invalid_argument("Ratios, probabilities and noise must be in [0,1]");
    const std::size_t max_events = std::vector<Event>().max_size();
    if (c.history_count > max_events || c.query_count > max_events - c.history_count)
        throw std::invalid_argument("Too many events");
    const std::size_t total = c.history_count + c.query_count;
    if (total && c.step_seconds && (total - 1) > (limit - c.start_timestamp) / c.step_seconds)
        throw std::invalid_argument("Generated timestamps overflow");
    // Members of one series occupy a window of consecutive slots.
    std::size_t window = total;
    if (c.step_seconds && c.series_duration_seconds / c.step_seconds < total)
        window = static_cast<std::size_t>(c.series_duration_seconds / c.step_seconds) + 1;
    window = std::min(window, total);
    if (c.series_count && (!c.series_length || c.series_length > window ||
                           c.series_count > total / c.series_length))
        throw std::invalid_argument("Series do not fit in the timeline");
    const std::size_t series_slots = c.series_count * c.series_length;
    const auto related = static_cast<std::size_t>(c.related_query_ratio * static_cast<double>(c.query_count) + 0.5);
    if (related > series_slots || related > c.query_count || c.query_count - related > total - series_slots)
        throw std::invalid_argument("Requested share of related queries is impossible");

    Random random{std::mt19937(c.seed)};
    std::vector<Profile> normal, lookalikes;
    for (std::size_t i = 0; i < normal_profiles; ++i) normal.push_back(make_profile(random, c.feature_count));

    std::vector<Event> events(total);
    std::vector<std::uint64_t> series(total, 0);
    std::vector<std::size_t> first, later, free; // slots of series members
    for (std::size_t s = 0; s < c.series_count; ++s) {
        Profile base = make_profile(random, c.feature_count);
        const std::uint32_t step = 1 + random.id(operations / stages); // distinct operations per stage

        // Random start, then the next window that still has enough free slots.
        const std::size_t starts = total - window + 1;
        std::size_t start = random.index(starts), available = 0, tried = 0;
        for (std::size_t i = start; i < start + window; ++i) available += !series[i];
        while (available < c.series_length) {
            if (++tried == starts) throw std::invalid_argument("Series do not fit in the timeline");
            if (++start == starts) {
                start = 0;
                available = 0;
                for (std::size_t i = 0; i < window; ++i) available += !series[i];
            } else {
                available -= !series[start - 1];
                available += !series[start + window - 1];
            }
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
        // Routine work of the same user and host: same entities, another destination and features.
        Profile routine = base;
        routine.destination = random.id(destinations);
        for (double& centre : routine.centre)
            centre = std::clamp(centre + (random.unit() - 0.5) * 0.4, 0.0, 1.0);
        lookalikes.push_back(std::move(routine));
    }

    std::vector<std::size_t> background;
    background.reserve(total - series_slots);
    for (std::size_t i = 0; i < total; ++i) {
        if (series[i]) continue;
        const bool similar = !lookalikes.empty() && random.unit() < lookalike_share;
        const auto& pool = similar ? lookalikes : normal;
        const std::size_t chosen = random.index(pool.size());
        events[i] = make_event(random, pool[chosen], c);
        background.push_back(i);
    }

    // Queries from series prefer members with an earlier event of the same series.
    std::vector<bool> is_query(total, false);
    const std::size_t from_later = std::min(related, later.size());
    pick(random, later, from_later);
    for (std::size_t i = 0; i < from_later; ++i) is_query[later[i]] = true;
    pick(random, first, related - from_later);
    for (std::size_t i = 0; i < related - from_later; ++i) is_query[first[i]] = true;
    pick(random, background, c.query_count - related);
    for (std::size_t i = 0; i < c.query_count - related; ++i) is_query[background[i]] = true;

    LabeledDataset result;
    result.data.history.reserve(c.history_count);
    result.data.queries.reserve(c.query_count);
    result.history_series.reserve(c.history_count);
    result.query_series.reserve(c.query_count);
    for (std::size_t i = 0; i < total; ++i) {
        events[i].id = i + 1;
        events[i].timestamp = c.start_timestamp + i * c.step_seconds;
        (is_query[i] ? result.data.queries : result.data.history).push_back(std::move(events[i]));
        (is_query[i] ? result.query_series : result.history_series).push_back(series[i]);
    }
    return result;
}

std::vector<std::uint64_t> relevant_events(const Event& query, std::uint64_t query_series,
    const std::vector<Event>& history, const std::vector<std::uint64_t>& history_series,
    std::uint64_t window_seconds) {
    if (history.size() != history_series.size()) throw std::invalid_argument("History/label size mismatch");
    std::vector<std::uint64_t> ids;
    if (!query_series) return ids;
    for (std::size_t i = 0; i < history.size(); ++i)
        if (history_series[i] == query_series && in_history_window(query, history[i], window_seconds))
            ids.push_back(history[i].id);
    return ids;
}

void write_labels_csv(std::ostream& output, const LabeledDataset& d) {
    if (d.data.history.size() != d.history_series.size() || d.data.queries.size() != d.query_series.size())
        throw std::invalid_argument("Event/label size mismatch");
    std::ostringstream buffer;
    buffer.imbue(std::locale::classic());
    buffer << "event_id,series_id\n";
    std::unordered_map<std::uint64_t, std::uint64_t> seen;
    const auto rows = [&](const std::vector<Event>& events, const std::vector<std::uint64_t>& series) {
        for (std::size_t i = 0; i < events.size(); ++i) {
            if (!seen.emplace(events[i].id, series[i]).second) throw std::invalid_argument("Duplicate event ID");
            buffer << events[i].id << ',' << series[i] << '\n';
        }
    };
    rows(d.data.history, d.history_series);
    rows(d.data.queries, d.query_series);
    output << buffer.str();
    if (!output) throw std::runtime_error("Failed writing labels CSV");
}

std::unordered_map<std::uint64_t, std::uint64_t> read_labels_csv(std::istream& input) {
    std::string line;
    if (!std::getline(input, line)) throw std::invalid_argument("Missing CSV header");
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line != "event_id,series_id") throw std::invalid_argument("Invalid labels CSV header");
    std::unordered_map<std::uint64_t, std::uint64_t> labels;
    std::size_t line_number = 1;
    while (std::getline(input, line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        try {
            const auto comma = line.find(',');
            if (comma == std::string::npos) throw std::invalid_argument("Wrong column count");
            const char* const begin = line.data();
            const auto id = label(begin, begin + comma);
            const auto series = label(begin + comma + 1, begin + line.size());
            if (!labels.emplace(id, series).second) throw std::invalid_argument("Duplicate event ID");
        } catch (const std::invalid_argument& error) {
            throw std::invalid_argument("CSV line " + std::to_string(line_number) + ": " + error.what());
        }
    }
    if (input.bad() || (!input.eof() && input.fail())) throw std::runtime_error("Failed reading CSV");
    return labels;
}
}
