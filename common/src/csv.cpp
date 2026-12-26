#include "correlation/common.hpp"
#include "correlation/parse.hpp"
#include <iomanip>
#include <istream>
#include <limits>
#include <ostream>

namespace correlation {
namespace {
const std::string base_header = "id,timestamp,operation_id,device_id,account_id,source_id,destination_id";
constexpr std::size_t base_columns = 7;

std::string header(std::size_t feature_count) {
    std::string text = base_header;
    for (std::size_t i = 0; i < feature_count; ++i) text += ",f" + std::to_string(i);
    return text;
}
bool read_line(std::istream& input, std::string& line) {
    if (!std::getline(input, line)) return false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return true;
}
}
std::vector<Event> read_events_csv(std::istream& input) {
    std::string line;
    read_line(input, line);
    const auto columns = split(line, ',').size();
    if (columns < base_columns || line != header(columns - base_columns))
        throw std::invalid_argument("Invalid CSV header");
    std::vector<Event> events;
    for (std::size_t number = 2; read_line(input, line); ++number) {
        try {
            const auto cells = split(line, ',');
            if (cells.size() != columns) throw std::invalid_argument("Wrong column count");
            Event e;
            e.id = parse_integer<std::uint64_t>(cells[0]);
            e.timestamp = parse_integer<std::uint64_t>(cells[1]);
            e.operation_id = parse_integer<std::uint32_t>(cells[2]);
            e.device_id = parse_integer<std::uint32_t>(cells[3]);
            e.account_id = parse_integer<std::uint32_t>(cells[4]);
            e.source_id = parse_integer<std::uint32_t>(cells[5]);
            e.destination_id = parse_integer<std::uint32_t>(cells[6]);
            for (std::size_t i = base_columns; i < columns; ++i) e.features.push_back(parse_real(cells[i]));
            events.push_back(std::move(e));
        } catch (const std::exception& error) {
            throw std::invalid_argument("CSV line " + std::to_string(number) + ": " + error.what());
        }
    }
    if (input.bad()) throw std::runtime_error("Failed reading CSV");
    validate_events(events);
    return events;
}
void write_events_csv(std::ostream& output, const std::vector<Event>& events) {
    output << std::setprecision(std::numeric_limits<double>::max_digits10)
           << header(feature_count(events, {})) << '\n';
    for (const auto& e : events) {
        output << e.id << ',' << e.timestamp << ',' << e.operation_id << ',' << e.device_id << ',' << e.account_id
               << ',' << e.source_id << ',' << e.destination_id;
        for (double v : e.features) output << ',' << v;
        output << '\n';
    }
    output.flush();
    if (!output) throw std::runtime_error("Failed writing events CSV");
}
void write_results_csv(std::ostream& output, const std::vector<Event>& queries, const Results& results) {
    output << "query_id,event_id,timestamp,score\n";
    for (std::size_t i = 0; i < queries.size(); ++i) {
        std::ostringstream buffer;
        buffer << std::setprecision(std::numeric_limits<double>::max_digits10);
        for (const auto& m : results[i])
            buffer << queries[i].id << ',' << m.event_id << ',' << m.timestamp << ',' << m.score << '\n';
        output << buffer.str();
    }
    output.flush();
    if (!output) throw std::runtime_error("Failed writing results");
}
}
