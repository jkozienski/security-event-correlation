#include "correlation/mpi.hpp"
#include "correlation/sequential.hpp"
#include <algorithm>
#include <exception>
#include <iostream>
#include <mpi.h>
#include <stdexcept>

namespace correlation {
namespace {
constexpr int root = 0;
constexpr int tag = 0;
constexpr std::size_t field_count = 7;

struct PackedEvents {
    std::vector<std::uint64_t> fields;
    std::vector<double> features;
    PackedEvents(std::size_t count, std::size_t dimension)
        : fields(count * field_count), features(count * dimension) {}
};

std::size_t part_size(std::size_t count, std::size_t first, std::size_t step) {
    return count / step + (first < count % step ? 1 : 0);
}
PackedEvents pack(const std::vector<Event>& events, std::size_t first, std::size_t step, std::size_t dimension) {
    PackedEvents packed(part_size(events.size(), first, step), dimension);
    auto field = packed.fields.begin();
    auto feature = packed.features.begin();
    for (std::size_t i = first; i < events.size(); i += step) {
        const auto& e = events[i];
        for (std::uint64_t value : {e.id, e.timestamp, std::uint64_t{e.operation_id}, std::uint64_t{e.device_id},
                                    std::uint64_t{e.account_id}, std::uint64_t{e.source_id},
                                    std::uint64_t{e.destination_id}})
            *field++ = value;
        feature = std::copy(e.features.begin(), e.features.end(), feature);
    }
    return packed;
}
std::vector<Event> unpack(const PackedEvents& packed, std::size_t dimension) {
    std::vector<Event> events(packed.fields.size() / field_count);
    for (std::size_t i = 0; i < events.size(); ++i) {
        const auto* f = packed.fields.data() + i * field_count;
        const auto id = [&](std::size_t j) { return static_cast<std::uint32_t>(f[j]); };
        const auto features = packed.features.begin() + i * dimension;
        events[i] = {f[0], f[1], id(2), id(3), id(4), id(5), id(6), {features, features + dimension}};
    }
    return events;
}

template<class T> int size_of(const std::vector<T>& data) { return static_cast<int>(data.size()); }

std::vector<Event> share_queries(const std::vector<Event>& queries, std::size_t count, std::size_t dimension, int rank) {
    auto packed = rank == root ? pack(queries, 0, 1, dimension) : PackedEvents(count, dimension);
    MPI_Bcast(packed.fields.data(), size_of(packed.fields), MPI_UINT64_T, root, MPI_COMM_WORLD);
    MPI_Bcast(packed.features.data(), size_of(packed.features), MPI_DOUBLE, root, MPI_COMM_WORLD);
    return unpack(packed, dimension);
}
std::vector<Event> share_history(const std::vector<Event>& history, std::size_t count, std::size_t dimension,
                                 int rank, int size) {
    if (rank == root) {
        for (int peer = 1; peer < size; ++peer) {
            const auto packed = pack(history, peer, size, dimension);
            MPI_Send(packed.fields.data(), size_of(packed.fields), MPI_UINT64_T, peer, tag, MPI_COMM_WORLD);
            MPI_Send(packed.features.data(), size_of(packed.features), MPI_DOUBLE, peer, tag, MPI_COMM_WORLD);
        }
        std::vector<Event> part;
        part.reserve(part_size(count, root, size));
        for (std::size_t i = 0; i < count; i += size) part.push_back(history[i]);
        return part;
    }
    PackedEvents packed(part_size(count, rank, size), dimension);
    MPI_Recv(packed.fields.data(), size_of(packed.fields), MPI_UINT64_T, root, tag, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
    MPI_Recv(packed.features.data(), size_of(packed.features), MPI_DOUBLE, root, tag, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
    return unpack(packed, dimension);
}

Results gather(Results results, const SearchConfig& config, int rank, int size) {
    const auto queries = results.size();
    std::vector<int> local, counts(rank == root ? queries * size : 0);
    for (const auto& matches : results) local.push_back(size_of(matches));
    MPI_Gather(local.data(), size_of(local), MPI_INT, counts.data(), size_of(local), MPI_INT, root, MPI_COMM_WORLD);

    MPI_Datatype match_type;
    MPI_Type_contiguous(sizeof(Match), MPI_BYTE, &match_type);
    MPI_Type_commit(&match_type);
    for (std::size_t q = 0; q < queries; ++q) {
        auto& matches = results[q];
        if (rank != root) {
            MPI_Send(matches.data(), size_of(matches), match_type, root, tag, MPI_COMM_WORLD);
            continue;
        }
        std::size_t total = 0;
        for (int peer = 0; peer < size; ++peer) total += counts[peer * queries + q];
        matches.reserve(total);
        for (int peer = 1; peer < size; ++peer) {
            const auto middle = matches.size();
            const int count = counts[peer * queries + q];
            matches.resize(middle + count);
            MPI_Recv(matches.data() + middle, count, match_type, peer, tag, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
            std::inplace_merge(matches.begin(), matches.begin() + middle, matches.end(), better_match);
        }
        if (config.mode == SearchMode::TopK && matches.size() > config.k) matches.resize(config.k);
    }
    MPI_Type_free(&match_type);
    if (rank != root) results.clear();
    return results;
}

Results distributed_search(const std::vector<Event>& history, const std::vector<Event>& queries,
                           SearchConfig config, int rank, int size) {
    std::uint64_t shape[] = {history.size(), queries.size(), feature_count(history, queries)};
    MPI_Bcast(shape, 3, MPI_UINT64_T, root, MPI_COMM_WORLD);
    MPI_Bcast(&config, sizeof config, MPI_BYTE, root, MPI_COMM_WORLD);
    const auto local_queries = share_queries(queries, shape[1], shape[2], rank);
    const auto local_history = share_history(history, shape[0], shape[2], rank, size);
    Results results;
    for (const auto& query : local_queries) results.push_back(search_unchecked(local_history, query, config));
    return gather(std::move(results), config, rank, size);
}
}

void mpi_on_root(const std::function<void()>& action) {
    int rank = 0;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    std::exception_ptr failure;
    if (rank == root) {
        try { action(); } catch (...) { failure = std::current_exception(); }
    }
    int failed = failure != nullptr;
    MPI_Bcast(&failed, 1, MPI_INT, root, MPI_COMM_WORLD);
    if (failure) std::rethrow_exception(failure);
    if (failed) throw std::runtime_error("MPI rank 0 failed");
}

Results search_batch_mpi(const std::vector<Event>& history, const std::vector<Event>& queries,
                         const SearchConfig& config) {
    int rank = 0, size = 1;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);
    if (size == 1) return search_batch_sequential(history, queries, config);
    mpi_on_root([&] { validate_batch(history, queries, config); });
    try {
        return distributed_search(history, queries, config, rank, size);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        MPI_Abort(MPI_COMM_WORLD, 1);
        throw;
    }
}
}
