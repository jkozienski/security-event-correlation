#pragma once
#include <algorithm>
#include <charconv>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace correlation {
template<class T> T parse_integer(const std::string& text) {
    T value{};
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size())
        throw std::invalid_argument("Invalid integer: " + text);
    return value;
}
inline double parse_real(const std::string& text) {
    std::istringstream stream(text);
    double value;
    if (!(stream >> std::noskipws >> value) || stream.peek() != std::char_traits<char>::eof())
        throw std::invalid_argument("Invalid number: " + text);
    return value;
}
inline std::vector<std::string> split(const std::string& text, char separator) {
    std::vector<std::string> parts;
    for (std::size_t begin = 0; begin <= text.size();) {
        const auto end = std::min(text.find(separator, begin), text.size());
        parts.push_back(text.substr(begin, end - begin));
        begin = end + 1;
    }
    return parts;
}
}
