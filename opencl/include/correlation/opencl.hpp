#pragma once
#include "correlation/common.hpp"
#include <memory>
#include <string>

namespace correlation {
struct OpenClOptions {
    std::size_t query_tile = 0;
    std::size_t history_tile = 0;
    std::size_t work_group = 0;
};
struct OpenClStats {
    double pack_s = 0, upload_s = 0, kernel_s = 0, download_s = 0, select_s = 0;
    std::size_t query_tile = 0, history_tile = 0, device_bytes = 0;
};

bool opencl_available();

class OpenClSearcher {
public:
    explicit OpenClSearcher(const OpenClOptions& options = {});
    ~OpenClSearcher();
    Results search(const std::vector<Event>& history, const std::vector<Event>& queries,
                   const SearchConfig& config, OpenClStats* stats = nullptr);
    std::string device_name() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
