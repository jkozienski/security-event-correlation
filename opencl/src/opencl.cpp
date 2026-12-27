#include "correlation/opencl.hpp"
#include "correlation/sequential.hpp"
#define CL_TARGET_OPENCL_VERSION 120
#include <CL/cl.h>
#include "opencl_kernels.hpp"
#include <algorithm>
#include <chrono>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace correlation {
namespace {
using Clock = std::chrono::steady_clock;

void check(cl_int code, const char* action) {
    if (code != CL_SUCCESS)
        throw std::runtime_error("OpenCL error " + std::to_string(code) + ": " + action);
}
struct Release {
    void operator()(cl_context p) const { clReleaseContext(p); }
    void operator()(cl_command_queue p) const { clReleaseCommandQueue(p); }
    void operator()(cl_program p) const { clReleaseProgram(p); }
    void operator()(cl_kernel p) const { clReleaseKernel(p); }
    void operator()(cl_mem p) const { clReleaseMemObject(p); }
};
template<class T> using Handle = std::unique_ptr<std::remove_pointer_t<T>, Release>;

cl_device_id find_device() {
    cl_uint platform_count = 0;
    clGetPlatformIDs(0, nullptr, &platform_count);
    std::vector<cl_platform_id> platforms(platform_count);
    if (platform_count) clGetPlatformIDs(platform_count, platforms.data(), nullptr);
    for (const cl_device_type type : std::vector<cl_device_type>{CL_DEVICE_TYPE_GPU, CL_DEVICE_TYPE_ALL}) {
        for (auto platform : platforms) {
            cl_uint count = 0;
            if (clGetDeviceIDs(platform, type, 0, nullptr, &count) != CL_SUCCESS) continue;
            std::vector<cl_device_id> devices(count);
            check(clGetDeviceIDs(platform, type, count, devices.data(), nullptr), "listing devices");
            for (auto device : devices) {
                cl_device_fp_config fp64 = 0;
                clGetDeviceInfo(device, CL_DEVICE_DOUBLE_FP_CONFIG, sizeof fp64, &fp64, nullptr);
                if (fp64) return device;
            }
        }
    }
    return nullptr;
}

struct PackedEvents {
    std::vector<cl_ulong> ids, times;
    std::vector<cl_uint> categories;
    std::vector<cl_double> features;
    explicit PackedEvents(const std::vector<Event>& events) {
        for (const auto& e : events) {
            ids.push_back(e.id);
            times.push_back(e.timestamp);
            for (auto code : {e.operation_id, e.device_id, e.account_id, e.source_id, e.destination_id})
                categories.push_back(code);
            features.insert(features.end(), e.features.begin(), e.features.end());
        }
    }
};
struct DeviceEvents { Handle<cl_mem> ids, times, categories, features; };

void set_arg(cl_kernel kernel, cl_uint index, const Handle<cl_mem>& buffer) {
    const cl_mem memory = buffer.get();
    check(clSetKernelArg(kernel, index, sizeof memory, &memory), "setting a kernel argument");
}
template<class T> void set_arg(cl_kernel kernel, cl_uint index, const T& value) {
    check(clSetKernelArg(kernel, index, sizeof value, &value), "setting a kernel argument");
}
template<class... Args> void set_args(cl_kernel kernel, cl_uint first, const Args&... args) {
    (set_arg(kernel, first++, args), ...);
}
cl_uint to_uint(std::size_t value) { return static_cast<cl_uint>(value); }
}

bool opencl_available() { return find_device() != nullptr; }

struct OpenClSearcher::Impl {
    OpenClOptions options;
    cl_device_id device;
    Handle<cl_context> context;
    Handle<cl_command_queue> queue;
    Handle<cl_program> program;
    Handle<cl_kernel> top_k, merge, threshold;
    OpenClStats stats;
    Clock::time_point mark;

    explicit Impl(const OpenClOptions& o) : options(o), device(find_device()) {
        if (!device) throw std::runtime_error("No OpenCL device with fp64 support");
        cl_int code = CL_SUCCESS;
        context.reset(clCreateContext(nullptr, 1, &device, nullptr, nullptr, &code));
        check(code, "creating the context");
        queue.reset(clCreateCommandQueue(context.get(), device, 0, &code));
        check(code, "creating the command queue");
        const char* source = kernel_source;
        program.reset(clCreateProgramWithSource(context.get(), 1, &source, nullptr, &code));
        check(code, "creating the program");
        check(clBuildProgram(program.get(), 1, &device, "-cl-std=CL1.2", nullptr, nullptr), "compiling the kernels");
        top_k = kernel("search_top_k");
        merge = kernel("merge_top_k");
        threshold = kernel("search_threshold");
    }

    Handle<cl_kernel> kernel(const char* name) {
        cl_int code = CL_SUCCESS;
        Handle<cl_kernel> result(clCreateKernel(program.get(), name, &code));
        check(code, "creating a kernel");
        return result;
    }
    template<class T> Handle<cl_mem> buffer(std::size_t count) {
        const auto bytes = std::max<std::size_t>(count, 1) * sizeof(T);
        cl_int code = CL_SUCCESS;
        Handle<cl_mem> result(clCreateBuffer(context.get(), CL_MEM_READ_WRITE, bytes, nullptr, &code));
        check(code, "allocating a device buffer");
        stats.device_bytes += bytes;
        return result;
    }
    template<class T> void write(const Handle<cl_mem>& target, const std::vector<T>& data) {
        if (!data.empty())
            check(clEnqueueWriteBuffer(queue.get(), target.get(), CL_TRUE, 0, data.size() * sizeof(T), data.data(),
                                       0, nullptr, nullptr), "sending data to the device");
    }
    template<class T> Handle<cl_mem> upload(const std::vector<T>& data) {
        auto result = buffer<T>(data.size());
        write(result, data);
        return result;
    }
    DeviceEvents upload(const PackedEvents& p) {
        return {upload(p.ids), upload(p.times), upload(p.categories), upload(p.features)};
    }
    template<class T> void read(const Handle<cl_mem>& source, std::vector<T>& data, std::size_t count) {
        data.resize(count);
        if (count)
            check(clEnqueueReadBuffer(queue.get(), source.get(), CL_TRUE, 0, count * sizeof(T), data.data(),
                                      0, nullptr, nullptr), "reading data from the device");
    }
    void run(const Handle<cl_kernel>& k, std::size_t items, std::size_t local) {
        const std::size_t global = local ? (items + local - 1) / local * local : items;
        check(clEnqueueNDRangeKernel(queue.get(), k.get(), 1, nullptr, &global, local ? &local : nullptr,
                                     0, nullptr, nullptr), "starting a kernel");
        check(clFinish(queue.get()), "running a kernel");
    }
    void lap(double& part) {
        const auto now = Clock::now();
        part += std::chrono::duration<double>(now - mark).count();
        mark = now;
    }

    Results search(const std::vector<Event>& history, const std::vector<Event>& queries, const SearchConfig& config);
    void search_top_k(const std::vector<Event>& history, const DeviceEvents& h, std::size_t k, std::size_t lanes,
                      Results& results);
    void search_threshold(const std::vector<Event>& history, double limit, std::size_t lanes, Results& results);
};

Results OpenClSearcher::Impl::search(const std::vector<Event>& history, const std::vector<Event>& queries,
                                     const SearchConfig& config) {
    stats = {};
    Results results(queries.size());
    const bool use_top_k = config.mode == SearchMode::TopK;
    if (history.empty() || queries.empty() || (use_top_k && config.k == 0)) return results;

    mark = Clock::now();
    const PackedEvents packed_history(history), packed_queries(queries);
    lap(stats.pack_s);
    const auto h = upload(packed_history), q = upload(packed_queries);
    const auto& w = config.weights;
    const auto weights = upload(std::vector<cl_double>{w.operation, w.device, w.account, w.source, w.destination, w.numeric});
    lap(stats.upload_s);

    const auto dimension = to_uint(history.front().features.size());
    const cl_double total = w.operation + w.device + w.account + w.source + w.destination + (dimension ? w.numeric : 0.0);
    const cl_ulong window = config.window_seconds;
    set_args((use_top_k ? top_k : threshold).get(), 0, h.ids, h.times, h.categories, h.features,
             q.ids, q.times, q.categories, q.features, weights, total, dimension, window);

    stats.history_tile = std::min(options.history_tile ? options.history_tile : 65536, history.size());
    stats.query_tile = std::min(options.query_tile ? options.query_tile : 1024, queries.size());
    const std::size_t max_pairs = std::numeric_limits<cl_uint>::max();
    stats.query_tile = std::clamp<std::size_t>(max_pairs / stats.history_tile, 1, stats.query_tile);
    std::size_t lanes = std::clamp<std::size_t>(16384 / stats.query_tile, 1, stats.history_tile);
    if (use_top_k) {
        const auto k = std::min(config.k, history.size());
        const std::size_t max_heaps = std::max<std::size_t>(1, (std::size_t{128} << 20) / sizeof(cl_double) / k);
        stats.query_tile = std::min(stats.query_tile, max_heaps);
        lanes = std::min(lanes, max_heaps / stats.query_tile);
        search_top_k(history, h, k, lanes, results);
    } else {
        search_threshold(history, config.threshold, lanes, results);
    }
    return results;
}

void OpenClSearcher::Impl::search_top_k(const std::vector<Event>& history, const DeviceEvents& h, std::size_t k,
                                        std::size_t lanes, Results& results) {
    const auto heaps = stats.query_tile * lanes;
    const auto score_buffer = buffer<cl_double>(heaps * k);
    const auto event_buffer = buffer<cl_uint>(heaps * k);
    const auto size_buffer = buffer<cl_uint>(heaps);
    std::vector<cl_double> scores;
    std::vector<cl_uint> events, sizes;
    for (std::size_t q0 = 0; q0 < results.size(); q0 += stats.query_tile) {
        const auto count = std::min(stats.query_tile, results.size() - q0);
        mark = Clock::now();
        write(size_buffer, std::vector<cl_uint>(count * lanes, 0));
        lap(stats.upload_s);
        for (std::size_t h0 = 0; h0 < history.size(); h0 += stats.history_tile) {
            const auto h1 = std::min(h0 + stats.history_tile, history.size());
            set_args(top_k.get(), 12, to_uint(q0), to_uint(count), to_uint(h0), to_uint(h1), to_uint(lanes),
                     to_uint(k), score_buffer, event_buffer, size_buffer);
            run(top_k, count * lanes, options.work_group);
        }
        set_args(merge.get(), 0, h.ids, h.times, to_uint(count), to_uint(lanes), to_uint(k),
                 score_buffer, event_buffer, size_buffer);
        run(merge, count, 0);
        lap(stats.kernel_s);
        read(score_buffer, scores, count * k);
        read(event_buffer, events, count * k);
        read(size_buffer, sizes, count);
        lap(stats.download_s);
        for (std::size_t i = 0; i < count; ++i) {
            auto& out = results[q0 + i];
            for (std::size_t j = i * k; j < i * k + sizes[i]; ++j)
                out.push_back({history[events[j]].id, history[events[j]].timestamp, scores[j]});
            std::sort(out.begin(), out.end(), better_match);
        }
        lap(stats.select_s);
    }
}

void OpenClSearcher::Impl::search_threshold(const std::vector<Event>& history, double limit, std::size_t lanes,
                                            Results& results) {
    const std::size_t capacity = std::max<std::size_t>(std::size_t{1} << 20, stats.history_tile);
    const auto score_buffer = buffer<cl_double>(capacity);
    const auto event_buffer = buffer<cl_uint>(capacity);
    const auto query_buffer = buffer<cl_uint>(capacity);
    const auto found_buffer = buffer<cl_uint>(1);
    std::vector<cl_double> scores;
    std::vector<cl_uint> events, owners, found;
    for (std::size_t h0 = 0; h0 < history.size(); h0 += stats.history_tile) {
        const auto h1 = std::min(h0 + stats.history_tile, history.size());
        auto tile = stats.query_tile;
        for (std::size_t q0 = 0; q0 < results.size();) {
            const auto count = std::min(tile, results.size() - q0);
            mark = Clock::now();
            write(found_buffer, std::vector<cl_uint>{0});
            lap(stats.upload_s);
            set_args(threshold.get(), 12, to_uint(q0), to_uint(count), to_uint(h0), to_uint(h1), to_uint(lanes),
                     cl_double{limit}, to_uint(capacity), score_buffer, event_buffer, query_buffer, found_buffer);
            run(threshold, count * lanes, options.work_group);
            lap(stats.kernel_s);
            read(found_buffer, found, 1);
            if (found[0] > capacity) {
                tile = (count + 1) / 2;
                continue;
            }
            read(score_buffer, scores, found[0]);
            read(event_buffer, events, found[0]);
            read(query_buffer, owners, found[0]);
            lap(stats.download_s);
            for (std::size_t i = 0; i < found[0]; ++i)
                results[owners[i]].push_back({history[events[i]].id, history[events[i]].timestamp, scores[i]});
            lap(stats.select_s);
            q0 += count;
        }
    }
    for (auto& matches : results) std::sort(matches.begin(), matches.end(), better_match);
    lap(stats.select_s);
}

OpenClSearcher::OpenClSearcher(const OpenClOptions& options) : impl_(std::make_unique<Impl>(options)) {}
OpenClSearcher::~OpenClSearcher() = default;

std::string OpenClSearcher::device_name() const {
    char name[256] = {};
    clGetDeviceInfo(impl_->device, CL_DEVICE_NAME, sizeof name, name, nullptr);
    return name;
}
Results OpenClSearcher::search(const std::vector<Event>& history, const std::vector<Event>& queries,
                               const SearchConfig& config, OpenClStats* stats) {
    validate_batch(history, queries, config);
    auto results = impl_->search(history, queries, config);
    if (stats) *stats = impl_->stats;
    return results;
}
}
