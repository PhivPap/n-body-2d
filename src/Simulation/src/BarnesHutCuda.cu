#include "Simulation/BarnesHutCuda.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <cub/device/device_radix_sort.cuh>
#include <cuda/atomic>
#include <cuda_runtime.h>
#include <stdexcept>
#include <vector>

#include "Logger/Logger.hpp"


#define CUDA_CHECK(call)                                                                           \
    do {                                                                                           \
        cudaError_t err = (call);                                                                  \
        if (err != cudaSuccess) {                                                                  \
            throw std::runtime_error(fmt::format("CUDA error at {}:{}: {}", __FILE__, __LINE__,    \
                    cudaGetErrorString(err)));                                                     \
        }                                                                                          \
    } while (0)

// An iteration runs these kernels back to back on `stream`, without waiting on the host:
//  1. start_iteration:   cubes the bodies' bounding box (collected by the previous iteration) into
//                        the root cell of the octree
//  2. compute_keys:      Hilbert key of every body within the root cell
//  3. CUB radix sort of the keys, then reorder_bodies gathers the bodies into Hilbert order
//  4. locate_sources, compute_extra_forces, add_extra_reactions: only in iterations that evaluate
//                        the extra forces (Cadence::Kick::evaluate), of the relativistic or
//                        oblate bodies, which locate_sources finds among the sorted bodies: every
//                        body's acceleration by them, and theirs in return
//  5. build_lower_nodes, build_upper_nodes: the compressed octree of the sorted bodies, from their
//                        binary radix tree
//  6. compute_forces:    every warp walks the tree for a group of 32 consecutive bodies, then
//                        kicks them, by their extra forces too if evaluated, and drifts them (see
//                        Simulation::simulate). A second pass retries one by one the bodies of the
//                        rare groups that it was faster to give up on, or that are too spread out
//                        for their closest bodies.
//
// Precision: bodies stay in double precision while the tree and the forces use single precision,
// as consumer GPUs have a small fraction of their single precision throughput in double (the extra
// forces, a pass over the bodies for each of their few sources, are in double). Positions
// are in units of the root cell as two-floats (hi + lo, ~48 bits), and a group's interactions are
// taken relative to its first body, so a separation keeps single precision relative to the larger
// of itself and the group's size wherever the group is in the root cell. Groups much wider than
// the cell their closest consecutive bodies share are retried body by body, whose separations keep
// single precision relative to themselves (see SPREAD_FACTOR). Nodes keep their mass moments
// relative to one of their bodies, and forces are summed with compensation.
//
// Direct summation (BarnesHutCuda::direct, a universe with few bodies with a mass) replaces steps
// 2, 3, 5 and 6 by kick_massive and direct_forces: the bodies stay in their original order, the
// bodies with a mass sum each other's pulls in double precision, and those without one sum theirs
// in single precision.

namespace {
constexpr uint32_t BLOCK_SIZE = 256;
constexpr uint32_t WARP_SIZE = 32;
constexpr uint32_t FULL_MASK = 0xFFFFFFFF;

// Keys hold AXIS_BITS bits per axis, so cells can be split up to AXIS_BITS times (bodies in the
// same smallest cell still get separate leaves)
constexpr int32_t KEY_BITS = 63;
constexpr int32_t AXIS_BITS = KEY_BITS / 3;
// Equal keys are told apart by up to 32 index bits, so radix tree nodes have < KEY_BITS + 32
// common bits, i.e. the octree has at most (KEY_BITS + 32) / 3 levels below the root
constexpr int32_t MAX_TREE_DEPTH = (KEY_BITS + 32) / 3 + 1;

constexpr int32_t MAX_CHILDREN = 8;
constexpr int32_t EMPTY_CHILD = INT32_MIN;  // NodeChildren slot without a child
// An octree level spans 3 radix tree levels: a radix tree node at the level of its parent hands it
// at most this many children to adopt, see build_lower_nodes
constexpr int32_t MAX_ADOPTED = 4;

// compute_forces
constexpr uint32_t FORCE_WARPS = 4;  // warps per block
// Interactions are buffered per warp and evaluated once there are at least this many
constexpr int32_t INTERACTION_BATCH = 64;
// A traversal step adds at most one interaction per lane
constexpr int32_t INTERACTION_CAPACITY = INTERACTION_BATCH + WARP_SIZE;
// The stack is sorted by depth, and every traversal step pushes <= 8 * 32 items of the same or the
// next depth after popping all deeper ones, so it never holds more than 8 * 32 items per depth.
// It rarely holds more than a few hundred though, so it starts in shared memory and only moves to
// global memory if it might overflow.
constexpr int32_t STACK_CAPACITY = MAX_CHILDREN * WARP_SIZE * MAX_TREE_DEPTH;
constexpr int32_t SHARED_STACK_CAPACITY = 512;
// A group with more than this many times the previous iteration's average interactions is given
// up on and its bodies are retried one by one. The rare groups spread around unrelated dense
// regions would take long enough to stall the whole pass otherwise.
constexpr uint32_t ABANDON_FACTOR = 2;
constexpr uint32_t MIN_ABANDON_INTERACTIONS = 512;
// A group wider than this many times the cell that its closest consecutive bodies share (counting
// the bodies before and after it) is retried body by body. Its separations would only keep single
// precision relative to its size: in a sparse system that put the pull of a planet on its moon a
// few percent out (the Solar System's Deimos 2%). Retrying them costs 0-1%, 1-2% at 1.5k bodies.
constexpr float SPREAD_FACTOR = 1024.0f;
// Smallest squared softening length in units of the root cell. Keeps a body's interaction with
// itself (zero separation) finite without softening, and is far below any resolvable separation.
constexpr float MIN_SOFTENING_SQ = 1e-24f;
}  // namespace

// Root cell of the octree and the scales between SI and tree units, set by start_iteration
struct BarnesHutCuda::Frame {
    double origin_x, origin_y, origin_z;  // lowest corner of the root cell
    double scale;        // 1 / root cell size: body tree coordinates are in [0, 1]
    double acc_factor;   // tree unit accelerations to m/s^2: G * total mass * scale^2
    float softening_sq;  // in tree units
};

// Counters of an iteration, set up by start_iteration
struct BarnesHutCuda::Counters {
    // Bounding box of the bodies (x min, x max, y min, y max, z min, z max) as order preserving
    // integers (see Device::ordered), which compute_forces collects for the next iteration
    unsigned long long bounds[6];
    uint32_t seed_count;   // see build_upper_nodes
    uint32_t next_group;   // next group a compute_forces warp takes
    uint32_t retry_count;  // bodies of abandoned groups
    uint32_t next_retry;
    uint32_t abandon_at;  // interactions of a group, see ABANDON_FACTOR
    unsigned long long interactions;  // of the groups compute_forces completed
    unsigned long long groups_done;
};

// Octree node, stored at the index of its binary radix tree node. Its children are stored apart
// (NodeChildren), since only the nodes that the walk opens need them: a million 48-byte nodes about
// fit the GPU's L2 cache, where 80-byte ones made the walk 8-28% slower.
struct BarnesHutCuda::TreeNode {
    // Center of mass in two-float tree coordinates: the high parts with the mass (in units of the
    // total mass), the low parts with the squared distance from which the node can stand in for
    // its bodies
    float4 com_hi;
    float4 com_lo;
    int32_t first;  // bodies first..last (in Hilbert order) are in the node
    int32_t last;
    int32_t padding[2];
};
static_assert(sizeof(BarnesHutCuda::TreeNode) == 48);

// The children of the octree node of the same index: >= 0: tree node, < 0: ~body index,
// EMPTY_CHILD: none (always after the others)
struct BarnesHutCuda::NodeChildren {
    int4 lo;  // children 0-3
    int4 hi;  // children 4-7
};

// A radix tree node (or body) for the thread that completes its parent, see build_upper_nodes
struct BarnesHutCuda::Arrival {
    int32_t node;   // >= 0: radix tree node, < 0: ~body index
    int32_t delta;  // common prefix length of the node's keys
    int32_t child[MAX_ADOPTED];  // what its parent adopts at its level, see build_lower_nodes
    float mass;
    float d_x, d_y, d_z;  // first mass moment relative to the node's first body
    int32_t padding[2];
};
static_assert(sizeof(BarnesHutCuda::Arrival) == 48);

// A body or radix tree node whose parent isn't within its warp's bodies, see build_upper_nodes
struct BarnesHutCuda::Seed {
    Arrival arrival;
    int32_t first, last;  // its bodies
    int32_t padding[2];
};

using Frame = BarnesHutCuda::Frame;
using Counters = BarnesHutCuda::Counters;
using TreeNode = BarnesHutCuda::TreeNode;
using NodeChildren = BarnesHutCuda::NodeChildren;
using Arrival = BarnesHutCuda::Arrival;
using Seed = BarnesHutCuda::Seed;

// The tree is of two bodies at least: a universe with fewer bodies with a mass is summed directly,
// a thread of kick_massive's blocks a pull
static_assert(BarnesHutCuda::DIRECT_MASSIVE_MAX >= 1
              && BarnesHutCuda::DIRECT_MASSIVE_MAX <= BLOCK_SIZE);

// `bodies` is copied to and from double3 arrays
static_assert(sizeof(double3) == sizeof(sf::Vector3<double>)
              && offsetof(double3, y) == offsetof(sf::Vector3<double>, y)
              && offsetof(double3, z) == offsetof(sf::Vector3<double>, z));


// ---------------------------------------------------------------------------
// Device helpers
// ---------------------------------------------------------------------------
namespace Device {
template <typename T, typename Op>
__device__ __forceinline__ T warp_reduce(T value, Op op) {
    for (uint32_t offset = WARP_SIZE / 2; offset > 0; offset /= 2) {
        value = op(value, __shfl_xor_sync(FULL_MASK, value, offset));
    }
    return value;
}

// Bits of a double as an integer with the same order, for exact integer min/max reductions
__host__ __device__ __forceinline__ unsigned long long ordered(double x) {
    unsigned long long bits;
    memcpy(&bits, &x, sizeof(bits));
    return bits >> 63 ? ~bits : bits | (1ull << 63);
}

__host__ __device__ __forceinline__ double from_ordered(unsigned long long bits) {
    bits = bits >> 63 ? bits & ~(1ull << 63) : ~bits;
    double x;
    memcpy(&x, &bits, sizeof(x));
    return x;
}

// Hilbert key of tree coordinates in [0, 1]^3. Like a Morton key, every 3 bits pick one of the 8
// octants of the cell given by the previous bits (so key prefixes are octree cells), but the curve
// never jumps between distant cells, which keeps runs of consecutive bodies compact. Skilling's
// transform ("Programming the Hilbert curve", 2004) gives the bits without branches.
__device__ __forceinline__ uint64_t hilbert_key(double x, double y, double z) {
    constexpr double CELLS = static_cast<double>(1u << AXIS_BITS);  // per axis
    uint32_t axes[3] = {static_cast<uint32_t>(fmin(fmax(x * CELLS, 0.0), CELLS - 1.0)),
            static_cast<uint32_t>(fmin(fmax(y * CELLS, 0.0), CELLS - 1.0)),
            static_cast<uint32_t>(fmin(fmax(z * CELLS, 0.0), CELLS - 1.0))};
    // From the top bit down, the bits below it are inverted or exchanged between the axes, so that
    // the curve continues where it left off
    for (uint32_t bit = 1u << (AXIS_BITS - 1); bit > 1; bit >>= 1) {
        const uint32_t lower = bit - 1;
#pragma unroll
        for (int32_t i = 0; i < 3; i++) {
            const uint32_t invert = (axes[i] & bit) ? 0xFFFFFFFF : 0;
            const uint32_t exchange = (axes[0] ^ axes[i]) & lower & ~invert;
            axes[0] ^= (lower & invert) | exchange;
            axes[i] ^= exchange;
        }
    }
    // Gray code
    axes[1] ^= axes[0];
    axes[2] ^= axes[1];
    uint32_t flip = 0;
    for (uint32_t bit = 1u << (AXIS_BITS - 1); bit > 1; bit >>= 1) {
        flip ^= (axes[2] & bit) ? bit - 1 : 0;
    }
    // Every 3 bits hold a bit of each axis: x, y, z
    uint64_t key = 0;
    for (int32_t shift = AXIS_BITS - 1; shift >= 0; shift--) {
        key = (key << 3) | (((axes[0] ^ flip) >> shift & 1) << 2)
              | (((axes[1] ^ flip) >> shift & 1) << 1) | ((axes[2] ^ flip) >> shift & 1);
    }
    return key;
}

// Length of the common prefix of neighbouring sorted keys, equal keys are told apart by index
__device__ __forceinline__ uint8_t key_delta(uint64_t key, uint64_t next_key, uint32_t i) {
    return key != next_key ? __clzll(key ^ next_key) - (64 - KEY_BITS)
                           : KEY_BITS + __clz(i ^ (i + 1));
}

// Two-float coordinates of (x, y, z): the high parts with `mass`, and the low parts
__device__ __forceinline__ void to_two_float(double x, double y, double z, float mass, float4& hi,
        float4& lo) {
    hi = make_float4(__double2float_rn(x), __double2float_rn(y), __double2float_rn(z), mass);
    lo = make_float4(__double2float_rn(x - hi.x), __double2float_rn(y - hi.y),
            __double2float_rn(z - hi.z), 0.0f);
}

// Rounding error of the float sum s = a + b
__device__ __forceinline__ float sum_error(float a, float b, float s) {
    const float b_part = s - a;
    return (a - (s - b_part)) + (b - b_part);
}

// Two-float coordinates (hi, lo) moved by (x, y, z), without losing precision. The w components
// stay.
__device__ __forceinline__ void add_two_float(const float4& hi, const float4& lo, float x, float y,
        float z, float4& out_hi, float4& out_lo) {
    const float hi_x = hi.x + x;
    const float hi_y = hi.y + y;
    const float hi_z = hi.z + z;
    out_hi = make_float4(hi_x, hi_y, hi_z, hi.w);
    out_lo = make_float4(lo.x + sum_error(hi.x, x, hi_x), lo.y + sum_error(hi.y, y, hi_y),
            lo.z + sum_error(hi.z, z, hi_z), lo.w);
}

// Octree node of the radix tree node with bodies l..r, from its mass and first mass moment
// relative to its first body
__device__ __forceinline__ TreeNode oct_node(const float* __restrict__ open_sq_by_level,
        int32_t l, int32_t r, int32_t level, float m, float d_x, float d_y, float d_z,
        const float4& first_hi, const float4& first_lo) {
    TreeNode t;
    // A massless node keeps its first body as center of mass, any point of it does
    if (m > 0.0f) {
        add_two_float(first_hi, first_lo, d_x / m, d_y / m, d_z / m, t.com_hi, t.com_lo);
    }
    else {
        t.com_hi = first_hi;
        t.com_lo = first_lo;
    }
    t.com_hi.w = m;
    t.com_lo.w = open_sq_by_level[level];
    t.first = l;
    t.last = r;
    t.padding[0] = t.padding[1] = 0;
    return t;
}

__device__ __forceinline__ NodeChildren node_children(const int32_t (&child)[MAX_CHILDREN]) {
    return {make_int4(child[0], child[1], child[2], child[3]),
            make_int4(child[4], child[5], child[6], child[7])};
}

// The sum of `value` over the BLOCK_SIZE threads of the block, in thread 0, added in the same
// order every time
__device__ __forceinline__ double3 block_sum(double3 value,
        double3 (&warp_sums)[BLOCK_SIZE / WARP_SIZE]) {
    const auto plus = [](double a, double b) { return a + b; };
    value.x = warp_reduce(value.x, plus);
    value.y = warp_reduce(value.y, plus);
    value.z = warp_reduce(value.z, plus);
    if (threadIdx.x % WARP_SIZE == 0) {
        warp_sums[threadIdx.x / WARP_SIZE] = value;
    }
    __syncthreads();
    double3 sum = make_double3(0.0, 0.0, 0.0);
    if (threadIdx.x == 0) {
        for (const double3& warp_sum : warp_sums) {
            sum.x += warp_sum.x;
            sum.y += warp_sum.y;
            sum.z += warp_sum.z;
        }
    }
    __syncthreads();  // before warp_sums is written again
    return sum;
}

// The first of `count` sources, sorted by index in the universe, whose index isn't below `index`
__device__ __forceinline__ uint32_t first_source_from(const ExtraForces::Source* sources,
        uint32_t count, uint64_t index) {
    uint32_t first = 0;
    while (count > 0) {
        const uint32_t half = count / 2;
        if (sources[first + half].index < index) {
            first += half + 1;
            count -= half + 1;
        }
        else {
            count = half;
        }
    }
    return first;
}

// Compensated (Kahan) float sum, as accurate as a double for the few terms it gets
struct KahanSum {
    float sum = 0.0f;
    float compensation = 0.0f;

    __device__ __forceinline__ void add(float value) {
        const float y = value - compensation;
        const float t = sum + y;
        compensation = (t - sum) - y;
        sum = t;
    }
    __device__ __forceinline__ double value() const {
        return static_cast<double>(sum) - compensation;
    }
};

// Acceleration of a body at (x, y, z) by the buffered interactions (position and mass), positions
// relative to its group's first body, in tree units
__device__ __forceinline__ void interact(const float4* list, int32_t count, float x, float y,
        float z, float softening_sq, KahanSum& acc_x, KahanSum& acc_y, KahanSum& acc_z) {
    float sum_x = 0.0f, sum_y = 0.0f, sum_z = 0.0f;
#pragma unroll 4
    for (int32_t i = 0; i < count; i++) {
        const float4 item = list[i];
        const float dx = item.x - x;
        const float dy = item.y - y;
        const float dz = item.z - z;
        const float dist_sq = fmaf(dx, dx, fmaf(dy, dy, fmaf(dz, dz, softening_sq)));
        const float inv_dist = rsqrtf(dist_sq);
        const float f = item.w * inv_dist * inv_dist * inv_dist;
        sum_x = fmaf(dx, f, sum_x);
        sum_y = fmaf(dy, f, sum_y);
        sum_z = fmaf(dz, f, sum_z);
    }
    acc_x.add(sum_x);
    acc_y.add(sum_y);
    acc_z.add(sum_z);
}
}  // namespace Device


// ---------------------------------------------------------------------------
// Kernels
// ---------------------------------------------------------------------------
namespace Kernel {
// Cubes the bounding box of the bodies into the root cell and sets up the iteration's counters
__global__ void start_iteration(double softening_sq, double g_total_mass, Counters* counters,
        Frame* frame) {
    const double x_min = Device::from_ordered(counters->bounds[0]);
    const double x_max = Device::from_ordered(counters->bounds[1]);
    const double y_min = Device::from_ordered(counters->bounds[2]);
    const double y_max = Device::from_ordered(counters->bounds[3]);
    const double z_min = Device::from_ordered(counters->bounds[4]);
    const double z_max = Device::from_ordered(counters->bounds[5]);
    // A degenerate box gets an arbitrary size
    double size = fmax(fmax(x_max - x_min, y_max - y_min), z_max - z_min);
    if (!(size > 0.0)) {
        size = 1.0;
    }
    const double scale = 1.0 / size;
    frame->origin_x = 0.5 * (x_min + x_max - size);
    frame->origin_y = 0.5 * (y_min + y_max - size);
    frame->origin_z = 0.5 * (z_min + z_max - size);
    frame->scale = scale;
    frame->acc_factor = g_total_mass * scale * scale;
    frame->softening_sq = fmaxf(static_cast<float>(softening_sq * scale * scale), MIN_SOFTENING_SQ);

    counters->bounds[0] = counters->bounds[2] = counters->bounds[4] = UINT64_MAX;
    counters->bounds[1] = counters->bounds[3] = counters->bounds[5] = 0;
    counters->seed_count = 0;
    counters->next_group = 0;
    counters->retry_count = 0;
    counters->next_retry = 0;
    // The previous iteration's groups set the bar for this one's
    constexpr unsigned long long NEVER = UINT32_MAX;
    unsigned long long abandon_at = NEVER;
    if (counters->groups_done > 0) {
        abandon_at = max(ABANDON_FACTOR * counters->interactions / counters->groups_done,
                static_cast<unsigned long long>(MIN_ABANDON_INTERACTIONS));
    }
    counters->abandon_at = static_cast<uint32_t>(min(abandon_at, NEVER));
    counters->interactions = 0;
    counters->groups_done = 0;
}

__global__ void compute_keys(const double3* __restrict__ pos, uint32_t n,
        const Frame* __restrict__ frame, uint64_t* keys, uint32_t* order) {
    const uint32_t i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) {
        return;
    }
    const double3 p = pos[i];
    const double scale = frame->scale;
    keys[i] = Device::hilbert_key((p.x - frame->origin_x) * scale, (p.y - frame->origin_y) * scale,
            (p.z - frame->origin_z) * scale);
    order[i] = i;
}

// Gathers the bodies into Hilbert order and prepares the tree build
__global__ void reorder_bodies(const uint32_t* __restrict__ order,
        const uint64_t* __restrict__ keys, const Frame* __restrict__ frame, uint32_t n,
        const double3* __restrict__ pos, const double3* __restrict__ vel,
        const float* __restrict__ mass, const uint32_t* __restrict__ id, double3* pos_out,
        double3* vel_out, float* mass_out, uint32_t* id_out, float4* body_hi, float4* body_lo,
        uint8_t* key_delta, int32_t* merge_bound) {
    const uint32_t i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) {
        return;
    }
    const uint32_t src = order[i];
    const double3 p = pos[src];
    const float m = mass[src];
    pos_out[i] = p;
    vel_out[i] = vel[src];
    mass_out[i] = m;
    id_out[i] = id[src];

    const double scale = frame->scale;
    float4 hi, lo;
    Device::to_two_float((p.x - frame->origin_x) * scale, (p.y - frame->origin_y) * scale,
            (p.z - frame->origin_z) * scale, m, hi, lo);
    body_hi[i] = hi;
    body_lo[i] = lo;
    if (i + 1 < n) {
        key_delta[i] = Device::key_delta(keys[i], keys[i + 1], i);
        merge_bound[i] = -1;
    }
}

// Before compute_extra_forces, after reorder_bodies: every body that is one of the `source_count`
// sources (sorted by index) gives it its place among the sorted bodies. A kernel of its own: in
// reorder_bodies, even skipped, this made that 0.002 ms slower at 100k bodies (1.3% of a step).
__global__ void locate_sources(const uint32_t* __restrict__ id, uint32_t n,
        const ExtraForces::Source* __restrict__ sources, uint32_t source_count,
        int32_t* source_slot) {
    const uint32_t i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) {
        return;
    }
    const uint32_t index = id[i];
    for (uint32_t s = Device::first_source_from(sources, source_count, index);
            s < source_count && sources[s].index == index; s++) {
        source_slot[s] = i;
    }
}

// The extra forces' accelerations of the sorted bodies (ExtraForces::pull(), as on the CPU), from
// their positions and their velocities `lag` (and with EXTRA_LAG `extra_lag`, see
// ExtraForces::relativity()) behind before the iteration changes them, and each block's pull on
// every source, the sum of m a over its bodies, for add_extra_reactions. The masses in kg are in
// the bodies' original order. Without EXTRA_LAG the kernel has no second evaluation of the 1PN
// term, which, even skipped, changed how the first one's operations are fused: one of 100k bodies
// had a velocity an ulp different after 500 steps (binary-black-hole, both holes relativistic).
template <bool EXTRA_LAG>
__global__ void __launch_bounds__(BLOCK_SIZE)
        compute_extra_forces(const ExtraForces::Source* __restrict__ sources,
                const int32_t* __restrict__ source_slot, uint32_t source_count,
                const double3* __restrict__ pos, const double3* __restrict__ vel,
                const uint32_t* __restrict__ id, const double* __restrict__ mass_kg, uint32_t n,
                double lag, double extra_lag, double3* __restrict__ extra_acc,
                double3* __restrict__ reaction_sums) {
    __shared__ double3 warp_sums[BLOCK_SIZE / WARP_SIZE];
    const uint32_t i = blockIdx.x * blockDim.x + threadIdx.x;
    // Threads past the last body repeat it, and leave it out of the block's sums
    const uint32_t body = min(i, n - 1);
    const double3 p = pos[body];
    const double3 v = vel[body];
    const double m = mass_kg[id[body]];
    const double weight = i < n ? m : 0.0;
    ExtraForces::Vec acc{0.0, 0.0, 0.0};
    for (uint32_t s = 0; s < source_count; s++) {
        const ExtraForces::Source& source = sources[s];
        const int32_t slot = source_slot[s];
        const double3 at = pos[slot];
        const double3 moving = vel[slot];
        const ExtraForces::Vec a = ExtraForces::pull(source, {p.x - at.x, p.y - at.y, p.z - at.z},
                {v.x - moving.x, v.y - moving.y, v.z - moving.z}, m, lag,
                EXTRA_LAG ? extra_lag : 0.0);
        acc = acc + a;
        const double3 pull = make_double3(weight * a.x, weight * a.y, weight * a.z);
        const double3 block_pull = Device::block_sum(pull, warp_sums);
        if (threadIdx.x == 0) {
            reaction_sums[s * gridDim.x + blockIdx.x] = block_pull;
        }
    }
    if (i < n) {
        extra_acc[i] = make_double3(acc.x, acc.y, acc.z);
    }
}

// Adds to every source's extra acceleration the reactions of the bodies, -(1 / mass) sum(m a),
// one block per source, which adds the `blocks` sums of compute_extra_forces in the same order
// every time
__global__ void __launch_bounds__(BLOCK_SIZE)
        add_extra_reactions(const ExtraForces::Source* __restrict__ sources,
                const int32_t* __restrict__ source_slot,
                const double3* __restrict__ reaction_sums, uint32_t blocks, double3* extra_acc) {
    __shared__ double3 warp_sums[BLOCK_SIZE / WARP_SIZE];
    const uint32_t s = blockIdx.x;
    double3 pull = make_double3(0.0, 0.0, 0.0);
    for (uint32_t block = threadIdx.x; block < blocks; block += BLOCK_SIZE) {
        const double3 block_pull = reaction_sums[s * blocks + block];
        pull.x += block_pull.x;
        pull.y += block_pull.y;
        pull.z += block_pull.z;
    }
    pull = Device::block_sum(pull, warp_sums);
    if (threadIdx.x == 0) {
        const double inv_mass = sources[s].inv_mass;
        double3& acc = extra_acc[source_slot[s]];
        acc.x -= inv_mass * pull.x;
        acc.y -= inv_mass * pull.y;
        acc.z -= inv_mass * pull.z;
    }
}

// The octree comes from the binary radix tree of the sorted keys. Radix node p splits its bodies
// l..r between p and p + 1, so its common prefix length is key_delta[p], and l - 1 and r are the
// nearest bodies with smaller common prefix lengths with their next. A radix node is an octree
// node if its enclosing octree cell (level key_delta / 3) is smaller than its parent's, all others
// are parts of cells whose children their parent adopts. An octree level spans 3 radix tree
// levels, so a node at its parent's level hands over its children, those at its level replaced by
// theirs: at most MAX_ADOPTED, and an octree node gets at most 8. This gives the same compressed
// octree as a top-down build (without empty cells and single child chains).
// Nodes get their mass and first mass moment relative to their first body,
// d = sum(m * (u - u_first)), which stays as accurate as the node is small in single precision.
//
// Most nodes are within the 32 bodies of a warp, which builds them with shuffles here. The bodies
// and nodes whose parent isn't are the seeds of build_upper_nodes.
__global__ void build_lower_nodes(uint32_t n, const uint8_t* __restrict__ key_delta,
        const float4* __restrict__ body_hi, const float4* __restrict__ body_lo,
        const float* __restrict__ open_sq_by_level, Counters* counters, Seed* seeds,
        TreeNode* nodes, NodeChildren* children, int32_t* root) {
    __shared__ TreeNode block_nodes[BLOCK_SIZE];
    __shared__ NodeChildren block_children[BLOCK_SIZE];
    const int32_t lane = threadIdx.x % WARP_SIZE;
    const uint32_t lanes_before = (1u << lane) - 1;
    const int32_t first_body = blockIdx.x * blockDim.x + threadIdx.x - lane;
    if (first_body >= static_cast<int32_t>(n)) {
        return;
    }
    const int32_t last_body = n - 1;
    const auto delta_of = [&](int32_t i) -> int32_t {
        return i >= 0 && i < last_body ? key_delta[i] : -1;
    };
    const auto shfl_pos = [](const float4& p, int32_t src) {
        return make_float4(__shfl_sync(FULL_MASK, p.x, src), __shfl_sync(FULL_MASK, p.y, src),
                __shfl_sync(FULL_MASK, p.z, src), __shfl_sync(FULL_MASK, p.w, src));
    };
    // Every lane takes part in every shuffle below, branches only select from their results

    // Lane k has body first_body + k and the radix node that splits after it
    const int32_t body = first_body + lane;
    const int32_t delta = delta_of(body);
    const int32_t delta_before = delta_of(first_body - 1);
    const float4 zero = make_float4(0.0f, 0.0f, 0.0f, 0.0f);
    const float4 hi = body <= last_body ? body_hi[body] : zero;  // with the mass
    const float4 lo = body <= last_body ? body_lo[body] : zero;

    // The node is local if it is within the warp's bodies: lanes l..r (l = -1, r = WARP_SIZE if
    // it reaches past them)
    int32_t l = delta_before < delta ? 0 : -1;
    int32_t r = WARP_SIZE;
    for (int32_t k = 0; k < WARP_SIZE; k++) {
        const int32_t delta_k = __shfl_sync(FULL_MASK, delta, k);
        if (delta_k < delta) {
            if (k < lane) {
                l = k + 1;
            }
            else if (k > lane && r == WARP_SIZE) {
                r = k;
            }
        }
    }
    const bool local = body < last_body && l >= 0 && r < WARP_SIZE;

    // Local nodes' moments and radix children: their halves' radix nodes split where the common
    // prefix is shortest
    int32_t left_split = 0, right_split = 0;
    int32_t left_delta = INT32_MAX, right_delta = INT32_MAX;
    const float4 first_hi = shfl_pos(hi, max(l, 0));
    const float4 first_lo = shfl_pos(lo, max(l, 0));
    float m = 0.0f, d_x = 0.0f, d_y = 0.0f, d_z = 0.0f;
    for (int32_t k = 0; k < WARP_SIZE; k++) {
        const int32_t delta_k = __shfl_sync(FULL_MASK, delta, k);
        const float4 hi_k = shfl_pos(hi, k);
        const float4 lo_k = shfl_pos(lo, k);
        if (k >= l && k <= r) {
            m += hi_k.w;
            d_x += hi_k.w * ((hi_k.x - first_hi.x) + (lo_k.x - first_lo.x));
            d_y += hi_k.w * ((hi_k.y - first_hi.y) + (lo_k.y - first_lo.y));
            d_z += hi_k.w * ((hi_k.z - first_hi.z) + (lo_k.z - first_lo.z));
            if (k < lane && delta_k < left_delta) {
                left_delta = delta_k;
                left_split = k;
            }
            else if (k > lane && k < r && delta_k < right_delta) {
                right_delta = delta_k;
                right_split = k;
            }
        }
    }
    const int32_t left_child = l == lane ? ~body : first_body + left_split;
    const int32_t right_child = r == lane + 1 ? ~(body + 1) : first_body + right_split;
    // A child is kept if it is a body or at a deeper level, else its children are adopted
    const int32_t level = delta / 3;
    const bool left_kept = left_child < 0 || left_delta / 3 > level;
    const bool right_kept = right_child < 0 || right_delta / 3 > level;

    // What the lane's node hands its parent if they are at the same level: its kept children, and
    // the children of the others, which are at a deeper level (a node at its parent's level is a
    // radix tree level into it at least, so its children at that level are the level's last)
    const int32_t left_grandchildren[2] = {__shfl_sync(FULL_MASK, left_child, left_split),
            __shfl_sync(FULL_MASK, right_child, left_split)};
    const int32_t right_grandchildren[2] = {__shfl_sync(FULL_MASK, left_child, right_split),
            __shfl_sync(FULL_MASK, right_child, right_split)};
    int32_t adopted[MAX_ADOPTED] = {EMPTY_CHILD, EMPTY_CHILD, EMPTY_CHILD, EMPTY_CHILD};
    int32_t adopted_count = 0;
    if (left_kept) {
        adopted[adopted_count++] = left_child;
    }
    else {
        adopted[adopted_count++] = left_grandchildren[0];
        adopted[adopted_count++] = left_grandchildren[1];
    }
    if (right_kept) {
        adopted[adopted_count++] = right_child;
    }
    else {
        adopted[adopted_count++] = right_grandchildren[0];
        adopted[adopted_count++] = right_grandchildren[1];
    }
    // ... which the lane's octree node adopts from its children at its level
    int32_t left_adopted[MAX_ADOPTED], right_adopted[MAX_ADOPTED];
#pragma unroll
    for (int32_t j = 0; j < MAX_ADOPTED; j++) {
        left_adopted[j] = __shfl_sync(FULL_MASK, adopted[j], left_split);
        right_adopted[j] = __shfl_sync(FULL_MASK, adopted[j], right_split);
    }

    // The parent splits at the end with the longer common prefix
    const int32_t delta_end = __shfl_sync(FULL_MASK, delta, min(r, WARP_SIZE - 1));
    const int32_t delta_before_l = __shfl_sync(FULL_MASK, delta, max(l - 1, 0));
    const int32_t delta_start = l == 0 ? delta_before : delta_before_l;
    const int32_t parent_split = delta_end > delta_start ? r : l - 1;
    const bool parent_local = __shfl_sync(FULL_MASK, local, max(parent_split, 0))
                              && parent_split >= 0 && parent_split < WARP_SIZE;
    // Same for the lane's body, a leaf
    const int32_t delta_previous = __shfl_sync(FULL_MASK, delta, max(lane - 1, 0));
    const int32_t delta_left = lane == 0 ? delta_before : delta_previous;
    const int32_t leaf_parent_split = delta > delta_left ? lane : lane - 1;
    const bool leaf_parent_local = __shfl_sync(FULL_MASK, local, max(leaf_parent_split, 0))
                                   && leaf_parent_split >= 0;

    const bool is_root = first_body + l == 0 && first_body + r == last_body;
    if (local && (is_root || level > max(delta_start, delta_end) / 3)) {
        int32_t child[MAX_CHILDREN];
#pragma unroll
        for (int32_t j = 0; j < MAX_CHILDREN; j++) {
            child[j] = EMPTY_CHILD;
        }
        int32_t k = 0;
        if (left_kept) {
            child[k++] = left_child;
        }
        else {
#pragma unroll
            for (int32_t j = 0; j < MAX_ADOPTED; j++) {
                if (left_adopted[j] != EMPTY_CHILD) {
                    child[k++] = left_adopted[j];
                }
            }
        }
        if (right_kept) {
            child[k++] = right_child;
        }
        else {
#pragma unroll
            for (int32_t j = 0; j < MAX_ADOPTED; j++) {
                if (right_adopted[j] != EMPTY_CHILD) {
                    child[k++] = right_adopted[j];
                }
            }
        }
        block_nodes[threadIdx.x] = Device::oct_node(open_sq_by_level, first_body + l,
                first_body + r, level, m, d_x, d_y, d_z, first_hi, first_lo);
        block_children[threadIdx.x] = Device::node_children(child);
        if (is_root) {
            *root = body;
        }
    }
    // The warp's nodes and children are written together, which is much faster than each lane
    // writing its own. The slots of nodes that aren't local octree nodes get junk,
    // build_upper_nodes overwrites those it builds.
    __syncwarp();
    const auto warp_nodes = reinterpret_cast<const float4*>(&block_nodes[threadIdx.x - lane]);
    const auto nodes_out = reinterpret_cast<float4*>(&nodes[first_body]);
    const auto warp_children = reinterpret_cast<const int4*>(&block_children[threadIdx.x - lane]);
    const auto children_out = reinterpret_cast<int4*>(&children[first_body]);
    constexpr int32_t NODE_FLOAT4S = sizeof(TreeNode) / sizeof(float4);
    constexpr int32_t CHILDREN_INT4S = sizeof(NodeChildren) / sizeof(int4);
    // The last lane's node always reaches past the warp's bodies
    const int32_t node_count = min(static_cast<int32_t>(WARP_SIZE) - 1, last_body - first_body);
    for (int32_t k = lane; k < node_count * NODE_FLOAT4S; k += WARP_SIZE) {
        nodes_out[k] = warp_nodes[k];
    }
    for (int32_t k = lane; k < node_count * CHILDREN_INT4S; k += WARP_SIZE) {
        children_out[k] = warp_children[k];
    }

    const bool leaf_seed = body <= last_body && !leaf_parent_local;
    const bool node_seed = local && !is_root && !parent_local;
    const uint32_t leaf_seeds = __ballot_sync(FULL_MASK, leaf_seed);
    const uint32_t node_seeds = __ballot_sync(FULL_MASK, node_seed);
    uint32_t seed_at = 0;
    if (lane == 0) {
        seed_at = atomicAdd(&counters->seed_count, __popc(leaf_seeds) + __popc(node_seeds));
    }
    seed_at = __shfl_sync(FULL_MASK, seed_at, 0);
    if (leaf_seed) {
        seeds[seed_at + __popc(leaf_seeds & lanes_before)] = Seed{
                .arrival = {.node = ~body, .delta = INT32_MAX,
                        .child = {EMPTY_CHILD, EMPTY_CHILD, EMPTY_CHILD, EMPTY_CHILD},
                        .mass = hi.w},
                .first = body, .last = body};
    }
    if (node_seed) {
        seeds[seed_at + __popc(leaf_seeds) + __popc(node_seeds & lanes_before)] = Seed{
                .arrival = {.node = body, .delta = delta,
                        .child = {adopted[0], adopted[1], adopted[2], adopted[3]}, .mass = m,
                        .d_x = d_x, .d_y = d_y, .d_z = d_z},
                .first = first_body + l, .last = first_body + r};
    }
}

// The rest of the tree, built bottom-up from the seeds: each climbs to its parent, and the second
// child to reach a parent completes it from what the first one left there (Apetrei, "Fast and
// Simple Agglomerative LBVH Construction", 2014)
__global__ void build_upper_nodes(uint32_t n, const uint8_t* __restrict__ key_delta,
        const float4* __restrict__ body_hi, const float4* __restrict__ body_lo,
        const float* __restrict__ open_sq_by_level, const Counters* __restrict__ counters,
        const Seed* __restrict__ seeds, Arrival* arrivals, int32_t* merge_bound, TreeNode* nodes,
        NodeChildren* children, int32_t* root) {
    const uint32_t s = blockIdx.x * blockDim.x + threadIdx.x;
    if (s >= counters->seed_count) {
        return;
    }
    const int32_t last_body = n - 1;
    const auto parent_is_right = [&](int32_t l, int32_t r) {
        return l == 0 || (r != last_body && key_delta[r] > key_delta[l - 1]);
    };

    Arrival own = seeds[s].arrival;
    int32_t l = seeds[s].first;
    int32_t r = seeds[s].last;
    while (true) {
        const bool is_left_child = parent_is_right(l, r);
        const int32_t parent = is_left_child ? r : l - 1;
        const int32_t parent_delta = key_delta[parent];
        Arrival* const slots = &arrivals[2 * parent];
        slots[is_left_child ? 0 : 1] = own;
        // Releases this node to the sibling's thread, or acquires the sibling from it
        const int32_t other_bound =
                cuda::atomic_ref<int32_t, cuda::thread_scope_device>(merge_bound[parent])
                        .exchange(is_left_child ? l : r, cuda::memory_order_acq_rel);
        if (other_bound < 0) {
            return;  // the sibling's thread completes the parent
        }
        (is_left_child ? r : l) = other_bound;  // the parent's bodies, split after `parent`
        const Arrival sibling = slots[is_left_child ? 1 : 0];
        const Arrival& left = is_left_child ? own : sibling;
        const Arrival& right = is_left_child ? sibling : own;

        // The right child's moment is relative to its own first body
        const float4 first_hi = body_hi[l];
        const float4 first_lo = body_lo[l];
        const float4 split_hi = body_hi[parent + 1];
        const float4 split_lo = body_lo[parent + 1];
        Arrival completed{.node = parent, .delta = parent_delta, .mass = left.mass + right.mass};
        completed.d_x = left.d_x + right.d_x
                        + right.mass * ((split_hi.x - first_hi.x) + (split_lo.x - first_lo.x));
        completed.d_y = left.d_y + right.d_y
                        + right.mass * ((split_hi.y - first_hi.y) + (split_lo.y - first_lo.y));
        completed.d_z = left.d_z + right.d_z
                        + right.mass * ((split_hi.z - first_hi.z) + (split_lo.z - first_lo.z));

        // Its children if it is an octree node: the kept ones, and what the others hand over. If
        // it is at its parent's level, there are at most MAX_ADOPTED, which it hands over in turn.
        const int32_t level = parent_delta / 3;
        int32_t child[MAX_CHILDREN];
#pragma unroll
        for (int32_t j = 0; j < MAX_CHILDREN; j++) {
            child[j] = EMPTY_CHILD;
        }
        int32_t k = 0;
        for (const Arrival* c : {&left, &right}) {
            if (c->node < 0 || c->delta / 3 > level) {
                child[k++] = c->node;
            }
            else {
                for (int32_t j = 0; j < MAX_ADOPTED; j++) {
                    if (c->child[j] != EMPTY_CHILD) {
                        child[k++] = c->child[j];
                    }
                }
            }
        }
#pragma unroll
        for (int32_t j = 0; j < MAX_ADOPTED; j++) {
            completed.child[j] = child[j];
        }

        const bool is_root = l == 0 && r == last_body;
        if (is_root || level > key_delta[parent_is_right(l, r) ? r : l - 1] / 3) {
            nodes[parent] = Device::oct_node(open_sq_by_level, l, r, level, completed.mass,
                    completed.d_x, completed.d_y, completed.d_z, first_hi, first_lo);
            children[parent] = Device::node_children(child);
        }
        if (is_root) {
            *root = parent;
            return;
        }
        own = completed;
    }
}

// Each warp takes groups of 32 consecutive bodies (in Hilbert order) and walks the tree for all of
// them together. A node can stand in for its bodies if it is far enough from every body of the
// group, i.e. from the group's bounding box, and contains none of them, else it is opened. Massless
// nodes and bodies pull nothing and are skipped, so test particles cost a walk only through the
// cells of the massive bodies. The lanes test 32 items of the traversal stack at once, the accepted
// nodes and bodies are buffered in shared memory, and the whole warp evaluates the buffer once it
// fills up. Finally every lane integrates its body, kicked by its extra forces' acceleration times
// extra_kick too if extra_acc is given, and stages it for the copy to the host if pos_out is given.
__global__ void __launch_bounds__(FORCE_WARPS * WARP_SIZE)
        compute_forces(const TreeNode* __restrict__ nodes,
                const NodeChildren* __restrict__ children, const float4* __restrict__ body_hi,
                const float4* __restrict__ body_lo, const Frame* __restrict__ frame,
                const int32_t* __restrict__ root, const uint8_t* __restrict__ key_delta,
                const uint32_t* __restrict__ id, const double3* __restrict__ extra_acc,
                uint32_t n, double kick, double extra_kick, double drift, bool retry_pass,
                Counters* counters, uint32_t* retry_bodies, int32_t* stacks, double3* pos,
                double3* vel, double3* pos_out, double3* vel_out) {
    // Positions relative to the group's first body, and masses
    __shared__ float4 interaction_list[FORCE_WARPS][INTERACTION_CAPACITY];
    __shared__ int32_t shared_stacks[FORCE_WARPS][SHARED_STACK_CAPACITY];
    const uint32_t lane = threadIdx.x % WARP_SIZE;
    const uint32_t warp = threadIdx.x / WARP_SIZE;
    const uint32_t lanes_before = (1u << lane) - 1;
    float4* const list = interaction_list[warp];
    int32_t* const global_stack = stacks + (blockIdx.x * FORCE_WARPS + warp) * STACK_CAPACITY;

    const float softening_sq = frame->softening_sq;
    const double acc_kick = frame->acc_factor * kick;
    // A tree has two bodies at least (see DIRECT_MASSIVE_MAX). The check stays: without it the
    // kernel's registers fall otherwise, and tidal-disruption ran 0.5% slower.
    const int32_t root_node = n > 1 ? *root : -1;
    // The retry pass takes the bodies of abandoned and spread out groups one by one, and never
    // abandons them
    const uint32_t groups = retry_pass ? counters->retry_count : (n + WARP_SIZE - 1) / WARP_SIZE;
    uint32_t* const next_group = retry_pass ? &counters->next_retry : &counters->next_group;
    const uint32_t abandon_at = retry_pass ? UINT32_MAX : counters->abandon_at;
    unsigned long long warp_interactions = 0;
    uint32_t warp_groups = 0;

    while (true) {
        uint32_t group = 0;
        if (lane == 0) {
            group = atomicAdd(next_group, 1);
        }
        group = __shfl_sync(FULL_MASK, group, 0);
        if (group >= groups) {
            break;
        }
        const int32_t first = retry_pass ? retry_bodies[group] : group * WARP_SIZE;
        const int32_t last = retry_pass ? first : min(first + WARP_SIZE, n) - 1;
        // Lanes past the last body repeat it
        const int32_t body = min(first + static_cast<int32_t>(lane), last);
        const float4 b_hi = body_hi[body];
        const float4 b_lo = body_lo[body];

        // The group's bounding box, and its bodies and interactions, relative to its first body:
        // in single precision relative to the group's size
        const float ref_x_hi = __shfl_sync(FULL_MASK, b_hi.x, 0);
        const float ref_y_hi = __shfl_sync(FULL_MASK, b_hi.y, 0);
        const float ref_z_hi = __shfl_sync(FULL_MASK, b_hi.z, 0);
        const float ref_x_lo = __shfl_sync(FULL_MASK, b_lo.x, 0);
        const float ref_y_lo = __shfl_sync(FULL_MASK, b_lo.y, 0);
        const float ref_z_lo = __shfl_sync(FULL_MASK, b_lo.z, 0);
        const float rel_x = (b_hi.x - ref_x_hi) + (b_lo.x - ref_x_lo);
        const float rel_y = (b_hi.y - ref_y_hi) + (b_lo.y - ref_y_lo);
        const float rel_z = (b_hi.z - ref_z_hi) + (b_lo.z - ref_z_lo);
        const auto min_op = [](float a, float b) { return fminf(a, b); };
        const auto max_op = [](float a, float b) { return fmaxf(a, b); };
        const float box_min_x = Device::warp_reduce(rel_x, min_op);
        const float box_max_x = Device::warp_reduce(rel_x, max_op);
        const float box_min_y = Device::warp_reduce(rel_y, min_op);
        const float box_max_y = Device::warp_reduce(rel_y, max_op);
        const float box_min_z = Device::warp_reduce(rel_z, min_op);
        const float box_max_z = Device::warp_reduce(rel_z, max_op);
        const float box_center_x = 0.5f * (box_min_x + box_max_x);
        const float box_center_y = 0.5f * (box_min_y + box_max_y);
        const float box_center_z = 0.5f * (box_min_z + box_max_z);
        const float box_half_x = 0.5f * (box_max_x - box_min_x);
        const float box_half_y = 0.5f * (box_max_y - box_min_y);
        const float box_half_z = 0.5f * (box_max_z - box_min_z);
        // A group much wider than the cell that its closest consecutive bodies share (the longest
        // common prefix of consecutive keys from first - 1 to last + 1) is retried body by body
        bool spread = false;
        if (!retry_pass) {
            const int32_t pair = first - 1 + static_cast<int32_t>(lane);  // and the next body
            int32_t common = pair >= 0 && pair < last ? key_delta[pair] : 0;
            if (lane == 0 && last + 1 < static_cast<int32_t>(n)) {
                common = max(common, static_cast<int32_t>(key_delta[last]));
            }
            common = Device::warp_reduce(common, [](int32_t a, int32_t b) { return max(a, b); });
            const float box_size = 2.0f * fmaxf(fmaxf(box_half_x, box_half_y), box_half_z);
            spread = box_size > SPREAD_FACTOR * ldexpf(1.0f, -(min(common, KEY_BITS) / 3));
        }

        Device::KahanSum acc_x, acc_y, acc_z;
        int32_t* stack = shared_stacks[warp];
        int32_t stack_capacity = SHARED_STACK_CAPACITY;
        int32_t stack_size = 0;
        int32_t list_size = 0;
        uint32_t interactions = 0;
        if (root_node >= 0 && !spread) {
            if (lane == 0) {
                stack[0] = root_node;
            }
            stack_size = 1;
        }
        __syncwarp();

        while (stack_size > 0 && interactions <= abandon_at) {
            const int32_t popped = min(stack_size, static_cast<int32_t>(WARP_SIZE));
            // Every popped node pushes at most MAX_CHILDREN children
            if (stack_size + (MAX_CHILDREN - 1) * popped > stack_capacity) {
                for (int32_t k = lane; k < stack_size; k += WARP_SIZE) {
                    global_stack[k] = stack[k];
                }
                __syncwarp();
                stack = global_stack;
                stack_capacity = STACK_CAPACITY;
            }
            stack_size -= popped;

            // Stack items are tree nodes (>= 0) and bodies (~index), the latter always accepted
            const int32_t item =
                    static_cast<int32_t>(lane) < popped ? stack[stack_size + lane] : EMPTY_CHILD;
            __syncwarp();  // the pushes below overwrite the popped items
            bool accept = item < 0 && item != EMPTY_CHILD;
            bool open = item >= 0;
            // The item's center of mass and mass, and a node's opening distance and bodies
            float4 com_hi = make_float4(0.0f, 0.0f, 0.0f, 0.0f);
            float4 com_lo = com_hi;
            int32_t item_first = 0, item_last = -1;
            if (open) {
                const TreeNode t = nodes[item];
                com_hi = t.com_hi;
                com_lo = t.com_lo;
                item_first = t.first;
                item_last = t.last;
            }
            else if (accept) {
                com_hi = body_hi[~item];
                com_lo = body_lo[~item];
            }
            const float item_x = (com_hi.x - ref_x_hi) + (com_lo.x - ref_x_lo);
            const float item_y = (com_hi.y - ref_y_hi) + (com_lo.y - ref_y_lo);
            const float item_z = (com_hi.z - ref_z_hi) + (com_lo.z - ref_z_lo);
            const float dx = fmaxf(fabsf(item_x - box_center_x) - box_half_x, 0.0f);
            const float dy = fmaxf(fabsf(item_y - box_center_y) - box_half_y, 0.0f);
            const float dz = fmaxf(fabsf(item_z - box_center_z) - box_half_z, 0.0f);
            const bool disjoint = item_last < first || item_first > last;
            if (open && disjoint && dx * dx + dy * dy + dz * dz > com_lo.w) {
                accept = true;
                open = false;
            }
            if (com_hi.w == 0.0f) {  // massless
                accept = false;
                open = false;
            }

            // Accepted nodes and bodies go to the interaction list, the children of opened nodes
            // to the stack
            const uint32_t accepted = __ballot_sync(FULL_MASK, accept);
            if (accept) {
                const int32_t list_at = list_size + __popc(accepted & lanes_before);
                list[list_at] = make_float4(item_x, item_y, item_z, com_hi.w);
            }
            list_size += __popc(accepted);
            interactions += __popc(accepted);

            int4 children_lo = make_int4(EMPTY_CHILD, EMPTY_CHILD, EMPTY_CHILD, EMPTY_CHILD);
            int4 children_hi = children_lo;
            if (open) {
                const NodeChildren c = children[item];
                children_lo = c.lo;
                children_hi = c.hi;
            }
            const uint32_t push_count =
                    open ? (children_lo.x != EMPTY_CHILD) + (children_lo.y != EMPTY_CHILD)
                                   + (children_lo.z != EMPTY_CHILD) + (children_lo.w != EMPTY_CHILD)
                                   + (children_hi.x != EMPTY_CHILD) + (children_hi.y != EMPTY_CHILD)
                                   + (children_hi.z != EMPTY_CHILD) + (children_hi.w != EMPTY_CHILD)
                         : 0;
            // push_count is 0 or 2 to 8, sum its bits across the warp
            const uint32_t pushes_1 = __ballot_sync(FULL_MASK, push_count & 1);
            const uint32_t pushes_2 = __ballot_sync(FULL_MASK, push_count & 2);
            const uint32_t pushes_4 = __ballot_sync(FULL_MASK, push_count & 4);
            const uint32_t pushes_8 = __ballot_sync(FULL_MASK, push_count & 8);
            if (open) {
                int32_t* const push_at = stack + stack_size + __popc(pushes_1 & lanes_before)
                                         + 2 * __popc(pushes_2 & lanes_before)
                                         + 4 * __popc(pushes_4 & lanes_before)
                                         + 8 * __popc(pushes_8 & lanes_before);
                const int32_t child[MAX_CHILDREN] = {children_lo.x, children_lo.y, children_lo.z,
                        children_lo.w, children_hi.x, children_hi.y, children_hi.z, children_hi.w};
#pragma unroll
                for (int32_t j = 0; j < MAX_CHILDREN; j++) {
                    if (j < static_cast<int32_t>(push_count)) {
                        push_at[j] = child[j];
                    }
                }
            }
            stack_size += __popc(pushes_1) + 2 * __popc(pushes_2) + 4 * __popc(pushes_4)
                          + 8 * __popc(pushes_8);
            __syncwarp();

            if (list_size >= INTERACTION_BATCH) {
                Device::interact(list, list_size, rel_x, rel_y, rel_z, softening_sq, acc_x, acc_y,
                        acc_z);
                list_size = 0;
                __syncwarp();
            }
        }

        if (spread || interactions > abandon_at) {
            uint32_t retry_at = 0;
            if (lane == 0) {
                retry_at = atomicAdd(&counters->retry_count, last - first + 1);
            }
            retry_at = __shfl_sync(FULL_MASK, retry_at, 0);
            if (first + static_cast<int32_t>(lane) <= last) {
                retry_bodies[retry_at + lane] = first + lane;
            }
            continue;
        }
        warp_interactions += interactions;
        warp_groups++;
        Device::interact(list, list_size, rel_x, rel_y, rel_z, softening_sq, acc_x, acc_y, acc_z);
        __syncwarp();

        using Bits = unsigned long long;
        Bits x_min = UINT64_MAX, x_max = 0, y_min = UINT64_MAX, y_max = 0, z_min = UINT64_MAX,
             z_max = 0;
        if (first + static_cast<int32_t>(lane) <= last) {
            double3 v = vel[body];
            double3 x = pos[body];
            v.x += acc_x.value() * acc_kick;
            v.y += acc_y.value() * acc_kick;
            v.z += acc_z.value() * acc_kick;
            if (extra_acc) {
                const double3 extra = extra_acc[body];
                v.x += extra.x * extra_kick;
                v.y += extra.y * extra_kick;
                v.z += extra.z * extra_kick;
            }
            x.x += v.x * drift;
            x.y += v.y * drift;
            x.z += v.z * drift;
            vel[body] = v;
            pos[body] = x;
            if (pos_out) {
                pos_out[id[body]] = x;
                vel_out[id[body]] = v;
            }
            x_min = x_max = Device::ordered(x.x);
            y_min = y_max = Device::ordered(x.y);
            z_min = z_max = Device::ordered(x.z);
        }
        // Bounding box for the next iteration
        const auto bits_min = [](Bits a, Bits b) { return min(a, b); };
        const auto bits_max = [](Bits a, Bits b) { return max(a, b); };
        x_min = Device::warp_reduce(x_min, bits_min);
        x_max = Device::warp_reduce(x_max, bits_max);
        y_min = Device::warp_reduce(y_min, bits_min);
        y_max = Device::warp_reduce(y_max, bits_max);
        z_min = Device::warp_reduce(z_min, bits_min);
        z_max = Device::warp_reduce(z_max, bits_max);
        if (lane == 0) {
            atomicMin(&counters->bounds[0], x_min);
            atomicMax(&counters->bounds[1], x_max);
            atomicMin(&counters->bounds[2], y_min);
            atomicMax(&counters->bounds[3], y_max);
            atomicMin(&counters->bounds[4], z_min);
            atomicMax(&counters->bounds[5], z_max);
        }
    }
    // Retried bodies are cheaper than groups, they would lower the bar
    if (lane == 0 && !retry_pass) {
        atomicAdd(&counters->interactions, warp_interactions);
        atomicAdd(&counters->groups_done, static_cast<unsigned long long>(warp_groups));
    }
}

// Direct summation's bodies with a mass (`massive`, their indices, and `mu`, G times their
// masses), a block each: its threads sum the others' pulls on it, a pull each, in double
// precision, as All Pairs sums them with the softening in metres (`softening_sq`), and kick it,
// by its extra forces too if `extra_acc` is given: its velocity takes both kicks summed, as on the
// CPU (see AllPairsSim::kick_with_extra()). They are few, so that costs little, and the planets
// and moons among a million particles move as exactly as on the CPU (summed by each body's own
// thread, 64 pulls took 22 us, a tenth of a million bodies' step). Each block also notes where
// its body is as the iteration starts, as a two-float in tree units with its mass, for its pull
// on the bodies without one: direct_forces moves the bodies while it reads these.
__global__ void __launch_bounds__(BLOCK_SIZE)
        kick_massive(const uint32_t* __restrict__ massive, const double* __restrict__ mu,
                uint32_t count, const double3* __restrict__ pos, const float* __restrict__ mass,
                const Frame* __restrict__ frame, const double3* __restrict__ extra_acc,
                double softening_sq, double kick, double extra_kick, double3* vel,
                float4* massive_hi, float4* massive_lo) {
    __shared__ double3 warp_sums[BLOCK_SIZE / WARP_SIZE];
    const uint32_t body = massive[blockIdx.x];
    const double3 x = pos[body];
    double3 pull = make_double3(0.0, 0.0, 0.0);
    if (threadIdx.x < count) {
        // Itself among them: a separation of 0 pulls nothing, the softening having a floor
        const double3 at = pos[massive[threadIdx.x]];
        const double dx = at.x - x.x;
        const double dy = at.y - x.y;
        const double dz = at.z - x.z;
        const double inv_dist = rsqrt(dx * dx + dy * dy + dz * dz + softening_sq);
        const double f = mu[threadIdx.x] * inv_dist * inv_dist * inv_dist;
        pull = make_double3(dx * f, dy * f, dz * f);
    }
    const double3 sum = Device::block_sum(pull, warp_sums);
    if (threadIdx.x == 0) {
        double3 change = make_double3(sum.x * kick, sum.y * kick, sum.z * kick);
        if (extra_acc) {
            const double3 extra = extra_acc[body];
            change.x += extra.x * extra_kick;
            change.y += extra.y * extra_kick;
            change.z += extra.z * extra_kick;
        }
        double3 v = vel[body];
        v.x += change.x;
        v.y += change.y;
        v.z += change.z;
        vel[body] = v;
        const double scale = frame->scale;
        Device::to_two_float((x.x - frame->origin_x) * scale, (x.y - frame->origin_y) * scale,
                (x.z - frame->origin_z) * scale, mass[body], massive_hi[blockIdx.x],
                massive_lo[blockIdx.x]);
    }
}

// Without a tree: every body without a mass sums the pulls of the `massive_count` bodies with one
// (kick_massive has kicked those) and is kicked, by its extra forces too if `extra_acc` is given,
// and every body is drifted as compute_forces does, the bodies in their original order. The pulls
// are in single precision between two-float positions, so relative to each separation, as the
// tree's body by body retries are, and summed with compensation.
__global__ void __launch_bounds__(BLOCK_SIZE)
        direct_forces(const float4* __restrict__ massive_hi, const float4* __restrict__ massive_lo,
                uint32_t massive_count, const float* __restrict__ mass,
                const Frame* __restrict__ frame, const double3* __restrict__ extra_acc,
                uint32_t n, double kick, double extra_kick, double drift, Counters* counters,
                double3* pos, double3* vel, double3* pos_out, double3* vel_out) {
    using Bits = unsigned long long;
    const uint32_t i = blockIdx.x * blockDim.x + threadIdx.x;
    Bits x_min = UINT64_MAX, x_max = 0, y_min = UINT64_MAX, y_max = 0, z_min = UINT64_MAX,
         z_max = 0;
    if (i < n) {
        double3 x = pos[i];
        double3 v = vel[i];
        if (!(mass[i] > 0.0f)) {
            const double scale = frame->scale;
            const float softening = frame->softening_sq;
            float4 hi, lo;
            Device::to_two_float((x.x - frame->origin_x) * scale, (x.y - frame->origin_y) * scale,
                    (x.z - frame->origin_z) * scale, 0.0f, hi, lo);
            Device::KahanSum acc_x, acc_y, acc_z;
            for (uint32_t k = 0; k < massive_count; k++) {
                const float4 at_hi = massive_hi[k];
                const float4 at_lo = massive_lo[k];
                const float dx = (at_hi.x - hi.x) + (at_lo.x - lo.x);
                const float dy = (at_hi.y - hi.y) + (at_lo.y - lo.y);
                const float dz = (at_hi.z - hi.z) + (at_lo.z - lo.z);
                const float dist_sq = fmaf(dx, dx, fmaf(dy, dy, fmaf(dz, dz, softening)));
                const float inv_dist = rsqrtf(dist_sq);
                const float f = at_hi.w * inv_dist * inv_dist * inv_dist;
                acc_x.add(dx * f);
                acc_y.add(dy * f);
                acc_z.add(dz * f);
            }
            const double acc_kick = frame->acc_factor * kick;
            v.x += acc_x.value() * acc_kick;
            v.y += acc_y.value() * acc_kick;
            v.z += acc_z.value() * acc_kick;
            if (extra_acc) {
                const double3 extra = extra_acc[i];
                v.x += extra.x * extra_kick;
                v.y += extra.y * extra_kick;
                v.z += extra.z * extra_kick;
            }
        }
        x.x += v.x * drift;
        x.y += v.y * drift;
        x.z += v.z * drift;
        vel[i] = v;
        pos[i] = x;
        if (pos_out) {
            pos_out[i] = x;
            vel_out[i] = v;
        }
        x_min = x_max = Device::ordered(x.x);
        y_min = y_max = Device::ordered(x.y);
        z_min = z_max = Device::ordered(x.z);
    }
    // Bounding box for the next iteration's root cell, which the two-floats are in units of
    const auto bits_min = [](Bits a, Bits b) { return min(a, b); };
    const auto bits_max = [](Bits a, Bits b) { return max(a, b); };
    x_min = Device::warp_reduce(x_min, bits_min);
    x_max = Device::warp_reduce(x_max, bits_max);
    y_min = Device::warp_reduce(y_min, bits_min);
    y_max = Device::warp_reduce(y_max, bits_max);
    z_min = Device::warp_reduce(z_min, bits_min);
    z_max = Device::warp_reduce(z_max, bits_max);
    if (threadIdx.x % WARP_SIZE == 0) {
        atomicMin(&counters->bounds[0], x_min);
        atomicMax(&counters->bounds[1], x_max);
        atomicMin(&counters->bounds[2], y_min);
        atomicMax(&counters->bounds[3], y_max);
        atomicMin(&counters->bounds[4], z_min);
        atomicMax(&counters->bounds[5], z_max);
    }
}

// Scatters the sorted bodies back to their original order for the copy to the host
__global__ void unsort_bodies(const double3* __restrict__ pos, const double3* __restrict__ vel,
        const uint32_t* __restrict__ id, uint32_t n, double3* pos_out, double3* vel_out) {
    const uint32_t i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < n) {
        const uint32_t dst = id[i];
        pos_out[dst] = pos[i];
        vel_out[dst] = vel[i];
    }
}
}  // namespace Kernel


// ===========================================================================
// Host side
// ===========================================================================

// Device memory: 465 bytes per body. The bodies take 160 (in Hilbert order, in the previous order
// and staged for the copy back), the sort 24 (and CUB's temporary storage), two-float positions
// 32, the tree 80 (nodes and their children), its build 165 (seeds, arrivals, prefix lengths and
// merge bounds) and the retried bodies 4. The traversal stacks add 32 KB per resident warp. Extra
// forces add 32 bytes per body (the masses in kg, in the original order, and the extra
// accelerations), and 24 per source and BLOCK_SIZE bodies (the reactions by block). Direct
// summation takes 104 bytes per body: the bodies and their copy back.
void BarnesHutCuda::init_device_resources() {
    const auto alloc = [](auto*& ptr, size_t count) {
        CUDA_CHECK(cudaMalloc(&ptr, sizeof(*ptr) * std::max<size_t>(count, 1)));
    };

    // The masses in units of their total, as the tree takes them: a body pulls if its is above 0
    for (uint64_t i = 0; i < bodies.n; i++) {
        total_mass += bodies.mass(i);
    }
    if (!(total_mass > 0.0)) {
        total_mass = 1.0;  // no gravity at all, any scale works
    }
    std::vector<float> mass(n);
    std::vector<uint32_t> id(n);
    std::vector<uint32_t> massive_index;
    std::vector<double> massive_mu;
    for (uint32_t i = 0; i < n; i++) {
        mass[i] = static_cast<float>(bodies.mass(i) / total_mass);
        id[i] = i;
        if (mass[i] > 0.0f) {
            massive_index.push_back(i);
            massive_mu.push_back(Constants::Simulation::G * bodies.mass(i));
        }
    }
    massive_count = static_cast<uint32_t>(massive_index.size());
    direct = massive_count <= DIRECT_MASSIVE_MAX;
    Log::info("Barnes-Hut GPU: {} of {} bodies have a mass, {}", massive_count, n,
            direct ? "whose pulls are summed directly, without a tree" : "in a tree");

    if (!direct) {
        int device;
        CUDA_CHECK(cudaGetDevice(&device));
        int sm_count;
        CUDA_CHECK(cudaDeviceGetAttribute(&sm_count, cudaDevAttrMultiProcessorCount, device));
        int force_blocks_per_sm;
        CUDA_CHECK(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&force_blocks_per_sm,
                Kernel::compute_forces, FORCE_WARPS * WARP_SIZE, 0));
        force_blocks = force_blocks_per_sm * sm_count;
    }

    CUDA_CHECK(cudaStreamCreateWithFlags(&stream, cudaStreamNonBlocking));
    CUDA_CHECK(cudaStreamCreateWithFlags(&copy_stream, cudaStreamNonBlocking));
    CUDA_CHECK(cudaEventCreateWithFlags(&copy_done, cudaEventDisableTiming));
    for (CUevent_st*& event : step_done) {
        CUDA_CHECK(cudaEventCreateWithFlags(&event, cudaEventDisableTiming));
    }

    alloc(pos_d, n);
    alloc(vel_d, n);
    alloc(mass_d, n);
    alloc(id_d, n);
    alloc(frame_d, 1);
    alloc(counters_d, 1);
    alloc(pos_out_d, n);
    alloc(vel_out_d, n);
    if (direct) {
        alloc(massive_index_d, massive_count);
        alloc(massive_mu_d, massive_count);
        alloc(massive_hi_d, massive_count);
        alloc(massive_lo_d, massive_count);
        CUDA_CHECK(cudaMemcpy(massive_index_d, massive_index.data(),
                sizeof(uint32_t) * massive_count, cudaMemcpyHostToDevice));
        CUDA_CHECK(cudaMemcpy(massive_mu_d, massive_mu.data(), sizeof(double) * massive_count,
                cudaMemcpyHostToDevice));
    }
    else {
        alloc(pos_alt_d, n);
        alloc(vel_alt_d, n);
        alloc(mass_alt_d, n);
        alloc(id_alt_d, n);
        alloc(keys_d, n);
        alloc(keys_alt_d, n);
        alloc(order_d, n);
        alloc(order_alt_d, n);
        alloc(body_hi_d, n);
        alloc(body_lo_d, n);
        alloc(key_delta_d, n);
        alloc(seeds_d, n);
        alloc(arrivals_d, 2 * static_cast<size_t>(n));
        alloc(merge_bound_d, n);
        alloc(nodes_d, n);
        alloc(children_d, n);
        alloc(root_d, 1);
        alloc(open_sq_by_level_d, MAX_TREE_DEPTH);
        alloc(retry_bodies_d, n);
        alloc(stacks_d, static_cast<size_t>(force_blocks) * FORCE_WARPS * STACK_CAPACITY);
        CUDA_CHECK(cub::DeviceRadixSort::SortPairs(nullptr, sort_temp_bytes, keys_d, keys_alt_d,
                order_d, order_alt_d, n, 0, KEY_BITS));
        CUDA_CHECK(cudaMalloc(&sort_temp_d, sort_temp_bytes));

        // Nodes of level l have cells of side 2^-l, levels past AXIS_BITS only split equal keys
        float open_sq_by_level[MAX_TREE_DEPTH];
        for (int32_t level = 0; level < MAX_TREE_DEPTH; level++) {
            const double open_sq = std::ldexp(inv_theta_sq, -2 * std::min(level, AXIS_BITS));
            open_sq_by_level[level] = static_cast<float>(std::min<double>(open_sq, FLT_MAX));
        }
        CUDA_CHECK(cudaMemcpy(open_sq_by_level_d, open_sq_by_level, sizeof(open_sq_by_level),
                cudaMemcpyHostToDevice));
    }

    // The force kernel collects the bounding box for the next iteration, the first one's is set
    // here
    Counters counters{.bounds = {UINT64_MAX, 0, UINT64_MAX, 0, UINT64_MAX, 0}};
    for (uint64_t i = 0; i < bodies.n; i++) {
        const auto& p = bodies.pos(i);
        counters.bounds[0] = std::min(counters.bounds[0], Device::ordered(p.x));
        counters.bounds[1] = std::max(counters.bounds[1], Device::ordered(p.x));
        counters.bounds[2] = std::min(counters.bounds[2], Device::ordered(p.y));
        counters.bounds[3] = std::max(counters.bounds[3], Device::ordered(p.y));
        counters.bounds[4] = std::min(counters.bounds[4], Device::ordered(p.z));
        counters.bounds[5] = std::max(counters.bounds[5], Device::ordered(p.z));
    }
    CUDA_CHECK(cudaMemcpy(counters_d, &counters, sizeof(Counters), cudaMemcpyHostToDevice));

    CUDA_CHECK(cudaMemcpy(pos_d, bodies.pos_data(), sizeof(double3) * n, cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(vel_d, bodies.vel_data(), sizeof(double3) * n, cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(mass_d, mass.data(), sizeof(float) * n, cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(id_d, id.data(), sizeof(uint32_t) * n, cudaMemcpyHostToDevice));

    if (extra_forces.act()) {
        // By index, for locate_sources to find them
        std::vector<ExtraForces::Source> sources = extra_forces.get_sources();
        std::sort(sources.begin(), sources.end(),
                [](const ExtraForces::Source& a, const ExtraForces::Source& b) {
                    return a.index < b.index;
                });
        alloc(sources_d, sources.size());
        alloc(source_slot_d, sources.size());
        alloc(mass_kg_d, n);
        alloc(extra_acc_d, n);
        alloc(reaction_sums_d, sources.size() * ((n + BLOCK_SIZE - 1) / BLOCK_SIZE));
        CUDA_CHECK(cudaMemcpy(sources_d, sources.data(),
                sizeof(ExtraForces::Source) * sources.size(), cudaMemcpyHostToDevice));
        CUDA_CHECK(cudaMemcpy(mass_kg_d, bodies.mass_data(), sizeof(double) * n,
                cudaMemcpyHostToDevice));
    }

    if (n == 0) {
        return;  // nothing to copy back
    }
    // Page-locked `bodies` lets the copies back run alongside the simulation
    host_bodies_pinned =
            cudaHostRegister(bodies.pos_data(), sizeof(double3) * n, cudaHostRegisterDefault)
                    == cudaSuccess
            && cudaHostRegister(bodies.vel_data(), sizeof(double3) * n, cudaHostRegisterDefault)
                       == cudaSuccess;
    if (!host_bodies_pinned) {
        Log::warning("Could not page-lock the bodies, copying them back will stall the GPU");
        cudaHostUnregister(bodies.pos_data());
        cudaGetLastError();
    }
}

// Doesn't throw: it runs in the destructor, possibly after a CUDA error or a partial init
void BarnesHutCuda::release_device_resources() {
    cudaError_t first_error = cudaSuccess;
    const auto check = [&first_error](cudaError_t err) {
        if (first_error == cudaSuccess) {
            first_error = err;
        }
    };
    if (host_bodies_pinned) {
        check(cudaHostUnregister(bodies.pos_data()));
        check(cudaHostUnregister(bodies.vel_data()));
    }
    for (void* ptr : std::initializer_list<void*>{pos_d, vel_d, mass_d, id_d, pos_alt_d, vel_alt_d,
                 mass_alt_d, id_alt_d, keys_d, keys_alt_d, order_d, order_alt_d, sort_temp_d,
                 body_hi_d, body_lo_d, key_delta_d, seeds_d, arrivals_d, merge_bound_d, nodes_d,
                 children_d, root_d, open_sq_by_level_d, frame_d, counters_d, retry_bodies_d,
                 stacks_d, sources_d, source_slot_d, mass_kg_d, extra_acc_d, reaction_sums_d,
                 massive_index_d, massive_mu_d, massive_hi_d, massive_lo_d,
                 pos_out_d, vel_out_d}) {
        if (ptr) {
            check(cudaFree(ptr));
        }
    }
    for (CUevent_st* event : {step_done[0], step_done[1], copy_done}) {
        if (event) {
            check(cudaEventDestroy(event));
        }
    }
    for (CUstream_st* s : {copy_stream, stream}) {
        if (s) {
            check(cudaStreamDestroy(s));
        }
    }
    if (first_error != cudaSuccess) {
        Log::warning("Releasing GPU resources failed: {}", cudaGetErrorString(first_error));
    }
}

// The extra forces' accelerations of the bodies as they are on the device, sorted or not, and the
// sources' in return
void BarnesHutCuda::queue_extra_forces() {
    const uint32_t grid = (n + BLOCK_SIZE - 1) / BLOCK_SIZE;
    const uint32_t sources = static_cast<uint32_t>(extra_forces.get_sources().size());
    Kernel::locate_sources<<<grid, BLOCK_SIZE, 0, stream>>>(id_d, n, sources_d, sources,
            source_slot_d);
    const double lag = extra_forces.get_velocity_lag(), extra_lag = extra_forces.get_extra_lag();
    const auto extra_kernel = extra_lag != 0.0 ? Kernel::compute_extra_forces<true>
                                               : Kernel::compute_extra_forces<false>;
    extra_kernel<<<grid, BLOCK_SIZE, 0, stream>>>(sources_d, source_slot_d, sources, pos_d, vel_d,
            id_d, mass_kg_d, n, lag, extra_lag, extra_acc_d, reaction_sums_d);
    Kernel::add_extra_reactions<<<sources, BLOCK_SIZE, 0, stream>>>(sources_d, source_slot_d,
            reaction_sums_d, grid, extra_acc_d);
}

void BarnesHutCuda::step(double kick, double drift, const Cadence::Kick& extra) {
    if (n == 0) {
        return;
    }
    const uint32_t grid = (n + BLOCK_SIZE - 1) / BLOCK_SIZE;
    // Without an evaluation, the last one's accelerations are in the bodies' order still: they
    // haven't moved since, so the sorted ones keep their keys and order
    const double3* const extra_acc = extra.kick != 0.0 ? extra_acc_d : nullptr;

    Kernel::start_iteration<<<1, 1, 0, stream>>>(epsilon_squared,
            Constants::Simulation::G * total_mass, counters_d, frame_d);
    // Stage the bodies for the copy to the host, unless the previous copy is still in flight
    const bool copy = cudaEventQuery(copy_done) == cudaSuccess;
    if (direct) {
        if (extra.evaluate) {
            queue_extra_forces();
        }
        if (massive_count > 0) {
            Kernel::kick_massive<<<massive_count, BLOCK_SIZE, 0, stream>>>(massive_index_d,
                    massive_mu_d, massive_count, pos_d, mass_d, frame_d, extra_acc,
                    epsilon_squared, kick, extra.kick, vel_d, massive_hi_d, massive_lo_d);
        }
        Kernel::direct_forces<<<grid, BLOCK_SIZE, 0, stream>>>(massive_hi_d, massive_lo_d,
                massive_count, mass_d, frame_d, extra_acc, n, kick, extra.kick, drift, counters_d,
                pos_d, vel_d, copy ? pos_out_d : nullptr, copy ? vel_out_d : nullptr);
    }
    else {
        Kernel::compute_keys<<<grid, BLOCK_SIZE, 0, stream>>>(pos_d, n, frame_d, keys_d, order_d);
        CUDA_CHECK(cub::DeviceRadixSort::SortPairs(sort_temp_d, sort_temp_bytes, keys_d,
                keys_alt_d, order_d, order_alt_d, n, 0, KEY_BITS, stream));
        Kernel::reorder_bodies<<<grid, BLOCK_SIZE, 0, stream>>>(order_alt_d, keys_alt_d, frame_d,
                n, pos_d, vel_d, mass_d, id_d, pos_alt_d, vel_alt_d, mass_alt_d, id_alt_d,
                body_hi_d, body_lo_d, key_delta_d, merge_bound_d);
        std::swap(pos_d, pos_alt_d);
        std::swap(vel_d, vel_alt_d);
        std::swap(mass_d, mass_alt_d);
        std::swap(id_d, id_alt_d);

        if (extra.evaluate) {
            queue_extra_forces();
        }

        Kernel::build_lower_nodes<<<grid, BLOCK_SIZE, 0, stream>>>(n, key_delta_d, body_hi_d,
                body_lo_d, open_sq_by_level_d, counters_d, seeds_d, nodes_d, children_d, root_d);
        Kernel::build_upper_nodes<<<grid, BLOCK_SIZE, 0, stream>>>(n, key_delta_d, body_hi_d,
                body_lo_d, open_sq_by_level_d, counters_d, seeds_d, arrivals_d, merge_bound_d,
                nodes_d, children_d, root_d);
        for (const bool retry_pass : {false, true}) {
            Kernel::compute_forces<<<force_blocks, FORCE_WARPS * WARP_SIZE, 0, stream>>>(nodes_d,
                    children_d, body_hi_d, body_lo_d, frame_d, root_d, key_delta_d, id_d,
                    extra_acc, n, kick, extra.kick, drift, retry_pass, counters_d, retry_bodies_d,
                    stacks_d, pos_d, vel_d, copy ? pos_out_d : nullptr,
                    copy ? vel_out_d : nullptr);
        }
    }
    CUDA_CHECK(cudaGetLastError());
    if (copy) {
        copy_bodies_to_host_async();
    }

    // Keep one iteration queued behind the running one, so the GPU never waits for the host
    CUDA_CHECK(cudaEventRecord(step_done[queued_steps % 2], stream));
    if (queued_steps > 0) {
        CUDA_CHECK(cudaEventSynchronize(step_done[(queued_steps - 1) % 2]));
    }
    queued_steps++;
}

// Copies the bodies staged in their original order back to `bodies`, alongside the simulation
void BarnesHutCuda::copy_bodies_to_host_async() {
    CUDA_CHECK(cudaEventRecord(copy_done, stream));
    CUDA_CHECK(cudaStreamWaitEvent(copy_stream, copy_done));
    CUDA_CHECK(cudaMemcpyAsync(bodies.pos_data(), pos_out_d, sizeof(double3) * n,
            cudaMemcpyDeviceToHost, copy_stream));
    CUDA_CHECK(cudaMemcpyAsync(bodies.vel_data(), vel_out_d, sizeof(double3) * n,
            cudaMemcpyDeviceToHost, copy_stream));
    CUDA_CHECK(cudaEventRecord(copy_done, copy_stream));
}

// After an error, the simulation thread didn't sync the bodies: wait for any copy to them still in
// flight before they are read, ignoring errors
void BarnesHutCuda::on_pause() {
    cudaStreamSynchronize(copy_stream);
    cudaGetLastError();
}

void BarnesHutCuda::sync_bodies_to_host() {
    if (n == 0) {
        return;
    }
    CUDA_CHECK(cudaStreamSynchronize(copy_stream));
    Kernel::unsort_bodies<<<(n + BLOCK_SIZE - 1) / BLOCK_SIZE, BLOCK_SIZE, 0, stream>>>(pos_d,
            vel_d, id_d, n, pos_out_d, vel_out_d);
    CUDA_CHECK(cudaGetLastError());
    CUDA_CHECK(cudaMemcpyAsync(bodies.pos_data(), pos_out_d, sizeof(double3) * n,
            cudaMemcpyDeviceToHost, stream));
    CUDA_CHECK(cudaMemcpyAsync(bodies.vel_data(), vel_out_d, sizeof(double3) * n,
            cudaMemcpyDeviceToHost, stream));
    CUDA_CHECK(cudaStreamSynchronize(stream));
}
