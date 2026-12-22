#pragma once
#include "correlation/common.hpp"
#include <memory>
#include <string>

namespace correlation {
// 0 (or -1 for the device) selects an automatic value.
struct OpenClOptions {
    int device = -1;              // index in opencl_devices(); -1 = first GPU with fp64, else any fp64 device
    std::size_t query_tile = 0;   // queries per kernel launch
    std::size_t history_tile = 0; // history events per kernel launch
    std::size_t work_group = 0;   // local size; 0 = chosen by the driver
    std::size_t lanes = 0;        // work-items which share the history scan of one query
    std::size_t match_capacity = 0; // threshold mode: matches buffered on the device per launch
};
struct OpenClDevice {
    std::string platform, name, version;
    bool gpu = false;
    bool fp64 = false; // required: the project contract uses double precision
};
// Wall-clock parts of one search() call and the resolved settings. Memory is the sum of
// the device buffers allocated by us; the driver may use more.
struct OpenClStats {
    double pack_s = 0, upload_s = 0, kernel_s = 0, download_s = 0, select_s = 0;
    std::size_t query_tile = 0, history_tile = 0, lanes = 0, launches = 0, device_bytes = 0;
};

std::vector<OpenClDevice> opencl_devices();
bool opencl_available(); // at least one device supports fp64

// Owns the context, queue and compiled kernels, so repeated searches skip device setup.
class OpenClSearcher {
public:
    explicit OpenClSearcher(const OpenClOptions& options = {});
    ~OpenClSearcher();
    OpenClSearcher(const OpenClSearcher&) = delete;
    OpenClSearcher& operator=(const OpenClSearcher&) = delete;
    // Same contract and results as search_batch_sequential. Validates the batch first.
    std::vector<std::vector<Match>> search(const std::vector<Event>& history,
                                           const std::vector<Event>& queries,
                                           const SearchConfig& config, OpenClStats* stats = nullptr);
    const OpenClDevice& device() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// One-shot call: includes device setup and kernel compilation.
std::vector<std::vector<Match>> search_batch_opencl(const std::vector<Event>& history,
                                                    const std::vector<Event>& queries,
                                                    const SearchConfig& config,
                                                    const OpenClOptions& options = {});
} // namespace correlation
