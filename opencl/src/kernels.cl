#pragma OPENCL EXTENSION cl_khr_fp64 : enable
// Keep every multiplication and addition separately rounded, exactly as on the CPU.
#pragma OPENCL FP_CONTRACT OFF

// Data layout: one array per field; categories are 5 consecutive uints per event and
// features are `dims` consecutive doubles per event.
#define CATEGORIES 5

bool in_window(ulong q_id, ulong q_time, ulong h_id, ulong h_time, ulong window) {
    return h_id != q_id && h_time <= q_time && q_time - h_time <= window;
}

// Same operations in the same order as correlation::similarity. weights[5] is numeric.
double similarity(__global const uint* a, __global const uint* b,
                  __global const double* x, __global const double* y, uint dims,
                  __constant double* weights, double total) {
    double sum = weights[0] * (double)(a[0] == b[0]);
    for (uint i = 1; i < CATEGORIES; ++i) sum += weights[i] * (double)(a[i] == b[i]);
    if (dims) {
        double distance = 0.0;
        for (uint i = 0; i < dims; ++i) distance += fabs(x[i] - y[i]);
        sum += weights[CATEGORIES] * (1.0 - distance / (double)dims);
    }
    return clamp(sum / total, 0.0, 1.0);
}

// Same order as correlation::better_match; events are named by their history index.
bool better(double a_score, uint a, double b_score, uint b,
            __global const ulong* times, __global const ulong* ids) {
    if (a_score != b_score) return a_score > b_score;
    if (times[a] != times[b]) return times[a] > times[b];
    return ids[a] < ids[b];
}

// Bounded heap of the k best matches; the root is the worst kept match.
void heap_offer(__global double* scores, __global uint* events, __global uint* size, uint k,
                double score, uint event, __global const ulong* times, __global const ulong* ids) {
    uint n = *size;
    uint i;
    if (n < k) { // sift up
        *size = n + 1;
        i = n;
        while (i > 0) {
            const uint parent = (i - 1) / 2;
            if (!better(scores[parent], events[parent], score, event, times, ids)) break;
            scores[i] = scores[parent];
            events[i] = events[parent];
            i = parent;
        }
    } else { // replace the root and sift down
        if (!better(score, event, scores[0], events[0], times, ids)) return;
        i = 0;
        for (;;) {
            uint child = 2 * i + 1;
            if (child >= n) break;
            if (child + 1 < n &&
                better(scores[child], events[child], scores[child + 1], events[child + 1], times, ids))
                ++child; // the worse child
            if (!better(score, event, scores[child], events[child], times, ids)) break;
            scores[i] = scores[child];
            events[i] = events[child];
            i = child;
        }
    }
    scores[i] = score;
    events[i] = event;
}

// Work-item (lane, q) scans every lanes-th history event of the tile for one query and keeps
// its own heap, so no synchronisation is needed. Heaps persist between history tiles.
// The global size may be padded to a multiple of the work-group size.
__kernel void search_top_k(
    __global const ulong* h_ids, __global const ulong* h_times,
    __global const uint* h_categories, __global const double* h_features,
    __global const ulong* q_ids, __global const ulong* q_times,
    __global const uint* q_categories, __global const double* q_features,
    __constant double* weights, const double total, const uint dims, const ulong window,
    const uint q_begin, const uint q_count, const uint h_begin, const uint h_end, const uint lanes,
    const uint k, __global double* scores, __global uint* events, __global uint* sizes) {
    const size_t item = get_global_id(0);
    if (item >= (size_t)q_count * lanes) return;
    const uint q = q_begin + (uint)(item % q_count);
    const uint lane = (uint)(item / q_count);
    const ulong q_id = q_ids[q], q_time = q_times[q];
    __global double* heap_scores = scores + item * k;
    __global uint* heap_events = events + item * k;
    for (ulong h = (ulong)h_begin + lane; h < h_end; h += lanes) {
        if (!in_window(q_id, q_time, h_ids[h], h_times[h], window)) continue;
        const double score = similarity(q_categories + (size_t)q * CATEGORIES, h_categories + h * CATEGORIES,
                                        q_features + (size_t)q * dims, h_features + h * dims,
                                        dims, weights, total);
        heap_offer(heap_scores, heap_events, sizes + item, k, score, (uint)h, h_times, h_ids);
    }
}

// Merges the heaps of all lanes of a query into the heap of lane 0.
__kernel void merge_top_k(
    __global const ulong* h_ids, __global const ulong* h_times,
    const uint q_count, const uint lanes, const uint k,
    __global double* scores, __global uint* events, __global uint* sizes) {
    const size_t q = get_global_id(0);
    for (uint lane = 1; lane < lanes; ++lane) {
        const size_t source = (size_t)lane * q_count + q;
        const uint n = sizes[source];
        for (uint i = 0; i < n; ++i)
            heap_offer(scores + q * k, events + q * k, sizes + q, k,
                       scores[source * k + i], events[source * k + i], h_times, h_ids);
    }
}

// Appends matches to one shared buffer. `found` always counts all matches, so the host can
// detect an overflow and repeat the work on a smaller tile; nothing is lost silently.
__kernel void search_threshold(
    __global const ulong* h_ids, __global const ulong* h_times,
    __global const uint* h_categories, __global const double* h_features,
    __global const ulong* q_ids, __global const ulong* q_times,
    __global const uint* q_categories, __global const double* q_features,
    __constant double* weights, const double total, const uint dims, const ulong window,
    const uint q_begin, const uint q_count, const uint h_begin, const uint h_end, const uint lanes,
    const double threshold, const uint capacity, __global double* scores,
    __global uint* events, __global uint* queries, volatile __global uint* found) {
    const size_t item = get_global_id(0);
    if (item >= (size_t)q_count * lanes) return;
    const uint q = q_begin + (uint)(item % q_count);
    const uint lane = (uint)(item / q_count);
    const ulong q_id = q_ids[q], q_time = q_times[q];
    for (ulong h = (ulong)h_begin + lane; h < h_end; h += lanes) {
        if (!in_window(q_id, q_time, h_ids[h], h_times[h], window)) continue;
        const double score = similarity(q_categories + (size_t)q * CATEGORIES, h_categories + h * CATEGORIES,
                                        q_features + (size_t)q * dims, h_features + h * dims,
                                        dims, weights, total);
        if (score < threshold) continue;
        const uint slot = atomic_inc(found);
        if (slot < capacity) {
            scores[slot] = score;
            events[slot] = (uint)h;
            queries[slot] = q;
        }
    }
}
