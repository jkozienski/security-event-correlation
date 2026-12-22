#include "correlation/opencl.hpp"
#include "correlation/sequential.hpp"
#define CL_TARGET_OPENCL_VERSION 120
#ifdef __APPLE__
#include <OpenCL/opencl.h>
#else
#include <CL/cl.h>
#endif
#include "opencl_kernels.hpp"
#include <algorithm>
#include <chrono>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace correlation {
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t categories = 5;

void check(cl_int code, const char* action) {
    if (code != CL_SUCCESS)
        throw std::runtime_error(std::string("OpenCL error ") + std::to_string(code) + ": " + action);
}
struct Release {
    void operator()(cl_context p) const { clReleaseContext(p); }
    void operator()(cl_command_queue p) const { clReleaseCommandQueue(p); }
    void operator()(cl_program p) const { clReleaseProgram(p); }
    void operator()(cl_kernel p) const { clReleaseKernel(p); }
    void operator()(cl_mem p) const { clReleaseMemObject(p); }
};
template<class T> using Handle = std::unique_ptr<std::remove_pointer_t<T>, Release>;

std::string trimmed(std::string text) {
    while (!text.empty() && (text.back() == '\0' || text.back() == ' ')) text.pop_back();
    return text;
}
std::string device_text(cl_device_id id, cl_device_info info) {
    std::size_t size = 0;
    check(clGetDeviceInfo(id, info, 0, nullptr, &size), "device query");
    std::string text(size, '\0');
    check(clGetDeviceInfo(id, info, size, &text[0], nullptr), "device query");
    return trimmed(text);
}
template<class T> T device_value(cl_device_id id, cl_device_info info) {
    T value{};
    check(clGetDeviceInfo(id, info, sizeof value, &value, nullptr), "device query");
    return value;
}

struct FoundDevice { cl_device_id id; OpenClDevice info; };
std::vector<FoundDevice> find_devices() {
    std::vector<FoundDevice> found;
    cl_uint count = 0;
    // The ICD loader reports "no platform" as an error; for us it is an empty list.
    if (clGetPlatformIDs(0, nullptr, &count) != CL_SUCCESS || count == 0) return found;
    std::vector<cl_platform_id> platforms(count);
    check(clGetPlatformIDs(count, platforms.data(), nullptr), "listing platforms");
    for (auto platform : platforms) {
        cl_uint devices = 0;
        if (clGetDeviceIDs(platform, CL_DEVICE_TYPE_ALL, 0, nullptr, &devices) != CL_SUCCESS || !devices) continue;
        std::vector<cl_device_id> ids(devices);
        check(clGetDeviceIDs(platform, CL_DEVICE_TYPE_ALL, devices, ids.data(), nullptr), "listing devices");
        std::size_t size = 0;
        check(clGetPlatformInfo(platform, CL_PLATFORM_NAME, 0, nullptr, &size), "platform query");
        std::string name(size, '\0');
        check(clGetPlatformInfo(platform, CL_PLATFORM_NAME, size, &name[0], nullptr), "platform query");
        for (auto id : ids) {
            OpenClDevice info;
            info.platform = trimmed(name);
            info.name = device_text(id, CL_DEVICE_NAME);
            info.version = device_text(id, CL_DEVICE_VERSION);
            info.gpu = (device_value<cl_device_type>(id, CL_DEVICE_TYPE) & CL_DEVICE_TYPE_GPU) != 0;
            info.fp64 = device_value<cl_device_fp_config>(id, CL_DEVICE_DOUBLE_FP_CONFIG) != 0;
            found.push_back({id, info});
        }
    }
    return found;
}
FoundDevice choose_device(int index) {
    const auto devices = find_devices();
    if (index >= 0) {
        if (static_cast<std::size_t>(index) >= devices.size())
            throw std::invalid_argument("OpenCL device index out of range");
        const auto& chosen = devices[static_cast<std::size_t>(index)];
        if (!chosen.info.fp64) throw std::runtime_error("OpenCL device has no fp64 support: " + chosen.info.name);
        return chosen;
    }
    if (index != -1) throw std::invalid_argument("OpenCL device index must be -1 or greater");
    for (bool gpu : {true, false})
        for (const auto& d : devices)
            if (d.info.fp64 && d.info.gpu == gpu) return d;
    throw std::runtime_error("No OpenCL device with fp64 support");
}

// Host copy of the device layout. Event owns a vector, so it cannot be copied directly.
struct Packed {
    std::vector<cl_ulong> ids, times;
    std::vector<cl_uint> codes;
    std::vector<cl_double> features;
    Packed(const std::vector<Event>& events, std::size_t dims) {
        ids.reserve(events.size());
        times.reserve(events.size());
        codes.reserve(events.size() * categories);
        features.reserve(events.size() * dims);
        for (const auto& e : events) {
            ids.push_back(e.id);
            times.push_back(e.timestamp);
            for (auto code : {e.operation_id, e.device_id, e.account_id, e.source_id, e.destination_id})
                codes.push_back(code);
            features.insert(features.end(), e.features.begin(), e.features.end());
        }
    }
};
struct DeviceEvents { Handle<cl_mem> ids, times, codes, features; };

template<class... Args> void set_args(cl_kernel kernel, cl_uint first, const Args&... args) {
    (check(clSetKernelArg(kernel, first++, sizeof args, &args), "setting a kernel argument"), ...);
}
} // namespace

std::vector<OpenClDevice> opencl_devices() {
    std::vector<OpenClDevice> result;
    for (auto& d : find_devices()) result.push_back(std::move(d.info));
    return result;
}
bool opencl_available() {
    const auto devices = opencl_devices();
    return std::any_of(devices.begin(), devices.end(), [](const auto& d) { return d.fp64; });
}

struct OpenClSearcher::Impl {
    OpenClOptions options;
    FoundDevice device;
    Handle<cl_context> context;
    Handle<cl_command_queue> queue;
    Handle<cl_program> program;
    Handle<cl_kernel> top_k, merge, threshold;
    std::size_t max_alloc = 0;
    OpenClStats stats;

    explicit Impl(const OpenClOptions& o) : options(o), device(choose_device(o.device)) {
        cl_int code = CL_SUCCESS;
        context.reset(clCreateContext(nullptr, 1, &device.id, nullptr, nullptr, &code));
        check(code, "creating the context");
        queue.reset(clCreateCommandQueue(context.get(), device.id, 0, &code));
        check(code, "creating the command queue");
        const char* source = kernel_source;
        program.reset(clCreateProgramWithSource(context.get(), 1, &source, nullptr, &code));
        check(code, "creating the program");
        code = clBuildProgram(program.get(), 1, &device.id, "-cl-std=CL1.2", nullptr, nullptr);
        if (code != CL_SUCCESS) {
            std::size_t size = 0;
            clGetProgramBuildInfo(program.get(), device.id, CL_PROGRAM_BUILD_LOG, 0, nullptr, &size);
            std::string log(size, '\0');
            clGetProgramBuildInfo(program.get(), device.id, CL_PROGRAM_BUILD_LOG, size, &log[0], nullptr);
            throw std::runtime_error("OpenCL kernel compilation failed: " + trimmed(log));
        }
        top_k = kernel("search_top_k");
        merge = kernel("merge_top_k");
        threshold = kernel("search_threshold");
        max_alloc = static_cast<std::size_t>(device_value<cl_ulong>(device.id, CL_DEVICE_MAX_MEM_ALLOC_SIZE));
        if (options.work_group) {
            for (cl_kernel k : {top_k.get(), threshold.get()}) {
                std::size_t limit = 0;
                check(clGetKernelWorkGroupInfo(k, device.id, CL_KERNEL_WORK_GROUP_SIZE, sizeof limit, &limit, nullptr),
                      "work-group query");
                if (options.work_group > limit)
                    throw std::invalid_argument("OpenCL work-group size exceeds the device limit of " + std::to_string(limit));
            }
        }
    }

    Handle<cl_kernel> kernel(const char* name) {
        cl_int code = CL_SUCCESS;
        Handle<cl_kernel> result(clCreateKernel(program.get(), name, &code));
        check(code, "creating a kernel");
        return result;
    }
    template<class T> Handle<cl_mem> buffer(std::size_t count, cl_mem_flags flags) {
        count = std::max<std::size_t>(count, 1); // zero-sized buffers are not allowed
        if (count > max_alloc / sizeof(T))
            throw std::runtime_error("Data do not fit in one OpenCL buffer of the selected device");
        cl_int code = CL_SUCCESS;
        Handle<cl_mem> result(clCreateBuffer(context.get(), flags, count * sizeof(T), nullptr, &code));
        check(code, "allocating a device buffer");
        stats.device_bytes += count * sizeof(T);
        return result;
    }
    template<class T> void write(cl_mem target, const std::vector<T>& data) {
        if (!data.empty())
            check(clEnqueueWriteBuffer(queue.get(), target, CL_TRUE, 0, data.size() * sizeof(T), data.data(), 0, nullptr, nullptr),
                  "sending data to the device");
    }
    template<class T> void read(cl_mem source, std::vector<T>& data, std::size_t count) {
        data.resize(count);
        if (count)
            check(clEnqueueReadBuffer(queue.get(), source, CL_TRUE, 0, count * sizeof(T), data.data(), 0, nullptr, nullptr),
                  "reading data from the device");
    }
    DeviceEvents upload(const Packed& p) {
        DeviceEvents d{buffer<cl_ulong>(p.ids.size(), CL_MEM_READ_ONLY), buffer<cl_ulong>(p.times.size(), CL_MEM_READ_ONLY),
                       buffer<cl_uint>(p.codes.size(), CL_MEM_READ_ONLY), buffer<cl_double>(p.features.size(), CL_MEM_READ_ONLY)};
        write(d.ids.get(), p.ids);
        write(d.times.get(), p.times);
        write(d.codes.get(), p.codes);
        write(d.features.get(), p.features);
        return d;
    }
    // Waits for the result: launches stay short, so a display driver never hits its time limit.
    void run(cl_kernel k, std::size_t items, std::size_t local) {
        const std::size_t global = local ? (items + local - 1) / local * local : items;
        check(clEnqueueNDRangeKernel(queue.get(), k, 1, nullptr, &global, local ? &local : nullptr, 0, nullptr, nullptr),
              "starting a kernel");
        check(clFinish(queue.get()), "running a kernel");
        ++stats.launches;
    }
};

OpenClSearcher::OpenClSearcher(const OpenClOptions& options) : impl_(std::make_unique<Impl>(options)) {}
OpenClSearcher::~OpenClSearcher() = default;
const OpenClDevice& OpenClSearcher::device() const { return impl_->device.info; }

std::vector<std::vector<Match>> OpenClSearcher::search(const std::vector<Event>& history,
                                                       const std::vector<Event>& queries,
                                                       const SearchConfig& config, OpenClStats* stats) {
    validate_batch(history, queries, config);
    auto& cl = *impl_;
    cl.stats = {};
    std::vector<std::vector<Match>> results(queries.size());
    const bool top_k = config.mode == SearchMode::TopK;
    if (history.empty() || queries.empty() || (top_k && config.k == 0)) {
        if (stats) *stats = cl.stats;
        return results;
    }
    const std::size_t limit = std::numeric_limits<cl_uint>::max();
    if (history.size() >= limit || queries.size() >= limit) throw std::invalid_argument("Too many events for OpenCL");

    auto mark = Clock::now();
    const auto lap = [&](double& part) {
        const auto now = Clock::now();
        part += std::chrono::duration<double>(now - mark).count();
        mark = now;
    };
    const auto dims = static_cast<cl_uint>(history.front().features.size());
    const Packed packed_history(history, dims), packed_queries(queries, dims);
    const auto& w = config.weights;
    const std::vector<cl_double> weights{w.operation, w.device, w.account, w.source, w.destination, w.numeric};
    double total = w.operation + w.device + w.account + w.source + w.destination;
    if (dims) total += w.numeric;
    lap(cl.stats.pack_s);

    const auto h = cl.upload(packed_history), q = cl.upload(packed_queries);
    const auto weight_buffer = cl.buffer<cl_double>(weights.size(), CL_MEM_READ_ONLY);
    cl.write(weight_buffer.get(), weights);
    lap(cl.stats.upload_s);

    const auto& o = cl.options;
    const auto k = static_cast<cl_uint>(std::min(config.k, history.size()));
    const std::size_t history_tile = std::min(o.history_tile ? o.history_tile : 65536, history.size());
    std::size_t query_tile = std::min<std::size_t>(o.query_tile ? o.query_tile : 1024, queries.size());
    // The device counts matches of a launch in 32 bits, so a launch must have fewer pairs.
    query_tile = std::max<std::size_t>(1, std::min(query_tile, (limit - 1) / history_tile));
    // A GPU needs far more work-items than one per query, hence several lanes per query.
    std::size_t lanes = o.lanes ? o.lanes : std::max<std::size_t>(1, 16384 / query_tile);
    lanes = std::min(lanes, history_tile);
    if (top_k) { // every work-item owns a heap of k matches: stay within one buffer and 512 MiB
        const std::size_t heaps = std::max<std::size_t>(1, std::min<std::size_t>(cl.max_alloc, std::size_t{512} << 20) / sizeof(cl_double) / k);
        query_tile = std::min(query_tile, heaps);
        lanes = std::min(lanes, heaps / query_tile);
    }
    cl.stats.query_tile = query_tile;
    cl.stats.history_tile = history_tile;
    cl.stats.lanes = lanes;

    const cl_kernel search_kernel = top_k ? cl.top_k.get() : cl.threshold.get();
    const cl_ulong window = config.window_seconds;
    const auto lane_count = static_cast<cl_uint>(lanes);
    const auto as_uint = [](std::size_t value) { return static_cast<cl_uint>(value); };
    {
        const cl_mem hi = h.ids.get(), ht = h.times.get(), hc = h.codes.get(), hf = h.features.get();
        const cl_mem qi = q.ids.get(), qt = q.times.get(), qc = q.codes.get(), qf = q.features.get();
        const cl_mem wb = weight_buffer.get();
        set_args(search_kernel, 0, hi, ht, hc, hf, qi, qt, qc, qf, wb, total, dims, window);
    }
    const auto to_match = [&](cl_uint event, double score) {
        return Match{history[event].id, history[event].timestamp, score};
    };
    std::vector<cl_double> scores;
    std::vector<cl_uint> events;

    if (top_k) {
        const auto score_buffer = cl.buffer<cl_double>(query_tile * lanes * k, CL_MEM_READ_WRITE);
        const auto event_buffer = cl.buffer<cl_uint>(query_tile * lanes * k, CL_MEM_READ_WRITE);
        const auto size_buffer = cl.buffer<cl_uint>(query_tile * lanes, CL_MEM_READ_WRITE);
        const cl_mem sb = score_buffer.get(), eb = event_buffer.get(), nb = size_buffer.get();
        const cl_mem hi = h.ids.get(), ht = h.times.get();
        std::vector<cl_uint> sizes;
        for (std::size_t q0 = 0; q0 < queries.size(); q0 += query_tile) {
            const std::size_t count = std::min(query_tile, queries.size() - q0);
            mark = Clock::now();
            cl.write(nb, std::vector<cl_uint>(count * lanes, 0));
            lap(cl.stats.upload_s);
            for (std::size_t h0 = 0; h0 < history.size(); h0 += history_tile) {
                set_args(search_kernel, 12, as_uint(q0), as_uint(count), as_uint(h0),
                         as_uint(std::min(h0 + history_tile, history.size())), lane_count, k, sb, eb, nb);
                cl.run(search_kernel, count * lanes, o.work_group);
            }
            if (lanes > 1) {
                set_args(cl.merge.get(), 0, hi, ht, as_uint(count), lane_count, k, sb, eb, nb);
                cl.run(cl.merge.get(), count, 0);
            }
            lap(cl.stats.kernel_s);
            cl.read(sb, scores, count * k); // lane 0 holds the merged heaps
            cl.read(eb, events, count * k);
            cl.read(nb, sizes, count);
            lap(cl.stats.download_s);
            for (std::size_t i = 0; i < count; ++i) {
                auto& out = results[q0 + i];
                out.reserve(sizes[i]);
                for (std::size_t j = i * k; j < i * k + sizes[i]; ++j) out.push_back(to_match(events[j], scores[j]));
                std::sort(out.begin(), out.end(), better_match);
            }
            lap(cl.stats.select_s);
        }
    } else {
        const std::size_t capacity = std::min<std::size_t>(o.match_capacity ? o.match_capacity : std::size_t{1} << 20,
                                                           cl.max_alloc / sizeof(cl_double));
        const auto score_buffer = cl.buffer<cl_double>(capacity, CL_MEM_WRITE_ONLY);
        const auto event_buffer = cl.buffer<cl_uint>(capacity, CL_MEM_WRITE_ONLY);
        const auto query_buffer = cl.buffer<cl_uint>(capacity, CL_MEM_WRITE_ONLY);
        const auto found_buffer = cl.buffer<cl_uint>(1, CL_MEM_READ_WRITE);
        const cl_mem sb = score_buffer.get(), eb = event_buffer.get(), qb = query_buffer.get(), fb = found_buffer.get();
        std::vector<cl_uint> owners, found;
        struct Tile { std::size_t q0, q1, h0, h1; };
        std::vector<Tile> pending;
        for (std::size_t q0 = 0; q0 < queries.size(); q0 += query_tile) {
            for (std::size_t h0 = 0; h0 < history.size(); h0 += history_tile) {
                pending.push_back({q0, std::min(q0 + query_tile, queries.size()), h0, std::min(h0 + history_tile, history.size())});
                while (!pending.empty()) {
                    const Tile t = pending.back();
                    pending.pop_back();
                    mark = Clock::now();
                    cl.write(fb, std::vector<cl_uint>{0});
                    lap(cl.stats.upload_s);
                    set_args(search_kernel, 12, as_uint(t.q0), as_uint(t.q1 - t.q0), as_uint(t.h0), as_uint(t.h1),
                             lane_count, config.threshold, as_uint(capacity), sb, eb, qb, fb);
                    cl.run(search_kernel, (t.q1 - t.q0) * lanes, o.work_group);
                    lap(cl.stats.kernel_s);
                    cl.read(fb, found, 1);
                    if (found[0] > capacity) { // discard and split; one pair always fits
                        if (t.q1 - t.q0 > 1) {
                            const auto middle = t.q0 + (t.q1 - t.q0) / 2;
                            pending.push_back({t.q0, middle, t.h0, t.h1});
                            pending.push_back({middle, t.q1, t.h0, t.h1});
                        } else {
                            const auto middle = t.h0 + (t.h1 - t.h0) / 2;
                            pending.push_back({t.q0, t.q1, t.h0, middle});
                            pending.push_back({t.q0, t.q1, middle, t.h1});
                        }
                        lap(cl.stats.download_s);
                        continue;
                    }
                    cl.read(sb, scores, found[0]);
                    cl.read(eb, events, found[0]);
                    cl.read(qb, owners, found[0]);
                    lap(cl.stats.download_s);
                    for (std::size_t i = 0; i < found[0]; ++i)
                        results[owners[i]].push_back(to_match(events[i], scores[i]));
                    lap(cl.stats.select_s);
                }
            }
        }
        // Work-items append in no fixed order; the total order of matches makes it irrelevant.
        for (auto& matches : results) std::sort(matches.begin(), matches.end(), better_match);
        lap(cl.stats.select_s);
    }
    if (stats) *stats = cl.stats;
    return results;
}

std::vector<std::vector<Match>> search_batch_opencl(const std::vector<Event>& history,
                                                    const std::vector<Event>& queries,
                                                    const SearchConfig& config, const OpenClOptions& options) {
    validate_batch(history, queries, config); // reject bad input before touching the device
    return OpenClSearcher(options).search(history, queries, config);
}
} // namespace correlation
