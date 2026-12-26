#pragma once
#include "correlation/common.hpp"
#include <cstring>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>

inline int checks = 0;
inline void check(bool condition, const std::string& message) {
    ++checks;
    if (!condition) throw std::runtime_error(message);
}
inline void rejects(const std::function<void()>& action) {
    bool rejected = false;
    try { action(); } catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "Invalid input was accepted");
}
inline void check_equal(const correlation::Results& a, const correlation::Results& b) {
    check(a.size() == b.size(), "Query count differs");
    for (std::size_t q = 0; q < a.size(); ++q) {
        check(a[q].size() == b[q].size(), "Match count differs");
        for (std::size_t i = 0; i < a[q].size(); ++i)
            check(a[q][i].event_id == b[q][i].event_id && a[q][i].timestamp == b[q][i].timestamp
                      && std::memcmp(&a[q][i].score, &b[q][i].score, sizeof(double)) == 0, "Match differs");
    }
}
inline int run_tests(const std::function<void()>& tests) {
    try {
        tests();
        std::cout << "Passed " << checks << " checks\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAILED after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
