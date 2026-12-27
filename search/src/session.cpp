#include "correlation/search.hpp"
#ifdef CORRELATION_HAS_MPI
#include "correlation/mpi.hpp"
#include <mpi.h>
#endif

namespace correlation {
#ifdef CORRELATION_HAS_MPI
MpiSession::MpiSession(bool enabled) : enabled_(enabled) {
    if (!enabled_) return;
    MPI_Init(nullptr, nullptr);
    MPI_Comm_rank(MPI_COMM_WORLD, &rank_);
    MPI_Comm_size(MPI_COMM_WORLD, &size_);
}
MpiSession::~MpiSession() {
    if (enabled_) MPI_Finalize();
}
void MpiSession::on_root(const std::function<void()>& action) const {
    if (enabled_) mpi_on_root(action);
    else action();
}
void MpiSession::barrier() const {
    if (enabled_) MPI_Barrier(MPI_COMM_WORLD);
}
std::pair<std::uint64_t, std::uint64_t> MpiSession::sum_and_max(std::uint64_t value) const {
    std::uint64_t sum = value, max = value;
    if (enabled_) {
        MPI_Reduce(&value, &sum, 1, MPI_UINT64_T, MPI_SUM, 0, MPI_COMM_WORLD);
        MPI_Reduce(&value, &max, 1, MPI_UINT64_T, MPI_MAX, 0, MPI_COMM_WORLD);
    }
    return {sum, max};
}
#else
MpiSession::MpiSession(bool) : enabled_(false) {}
MpiSession::~MpiSession() = default;
void MpiSession::on_root(const std::function<void()>& action) const { action(); }
void MpiSession::barrier() const {}
std::pair<std::uint64_t, std::uint64_t> MpiSession::sum_and_max(std::uint64_t value) const { return {value, value}; }
#endif
}
