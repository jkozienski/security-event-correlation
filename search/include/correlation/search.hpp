#pragma once
#include "correlation/common.hpp"
#include "correlation/opencl.hpp"
#include <functional>
#include <string>
#include <utility>

namespace correlation {
struct RunOptions {
    int threads = 0;
    OpenClOptions opencl;
};
using BatchSearchFunction = std::function<Results(const std::vector<Event>& history, const std::vector<Event>& queries,
                                                  const SearchConfig& config, const RunOptions& options)>;

BatchSearchFunction resolve_backend(const std::string& name);

class MpiSession {
public:
    explicit MpiSession(bool enabled);
    ~MpiSession();
    MpiSession(const MpiSession&) = delete;
    MpiSession& operator=(const MpiSession&) = delete;
    int rank() const { return rank_; }
    int size() const { return size_; }
    void on_root(const std::function<void()>& action) const;
    void barrier() const;
    std::pair<std::uint64_t, std::uint64_t> sum_and_max(std::uint64_t value) const;
private:
    bool enabled_;
    int rank_ = 0, size_ = 1;
};
}
