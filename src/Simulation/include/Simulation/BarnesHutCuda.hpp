#pragma once

#include "Simulation/Simulation.hpp"

// CUDA types, defined by the CUDA headers which host only translation units including this header
// can't see
struct double3;
struct float4;
struct CUstream_st;
struct CUevent_st;


// Barnes-Hut on the GPU. A universe with at most DIRECT_MASSIVE_MAX bodies with a mass, however
// many without one (a few planets and moons among a million ring and belt particles), needs no
// tree: every body sums the pulls of those few directly, with no sort and no build, the bodies
// with a mass in double precision, as All Pairs does.
class BarnesHutCuda : public Simulation {
public:
    // With more bodies with a mass than this, the tree: a block's threads, each of which sums one
    // pull on a body with a mass. With as many, direct summation still makes 2.1 to 3.8 times the
    // tree's steps, among a thousand to a million bodies (with 44, the Solar System's, 5.3 to
    // 10.4 times).
    static constexpr uint32_t DIRECT_MASSIVE_MAX = Constants::Simulation::GPU_DIRECT_MASSIVE_MAX;

    // Defined in BarnesHutCuda.cu
    struct Frame;
    struct Counters;
    struct TreeNode;
    struct NodeChildren;
    struct Arrival;
    struct Seed;

    BarnesHutCuda(const Config::Simulation& sim_cfg, Bodies& bodies,
            const std::vector<Config::IndexedBodyData>& body_data);
    ~BarnesHutCuda() override;
    bool uses_tree() const override;

private:
    const uint32_t n;
    const double inv_theta_sq;
    double total_mass = 0.0;
    // Direct summation instead of the tree, see DIRECT_MASSIVE_MAX: the bodies then stay in their
    // original order, and nothing of the sort and the tree is allocated
    bool direct = false;
    uint32_t massive_count = 0;  // bodies with a mass
    bool host_bodies_pinned = false;
    uint32_t force_blocks = 0;
    CUstream_st* stream = nullptr;
    CUstream_st* copy_stream = nullptr;
    CUevent_st* copy_done = nullptr;
    CUevent_st* step_done[2] = {};
    uint64_t queued_steps = 0;

    // Bodies in Hilbert order, re-sorted every iteration into the `_alt` buffers (direct: in
    // their original order)
    double3* pos_d = nullptr;
    double3* vel_d = nullptr;
    float* mass_d = nullptr;  // in units of the total mass
    uint32_t* id_d = nullptr;  // index in `bodies`
    double3* pos_alt_d = nullptr;
    double3* vel_alt_d = nullptr;
    float* mass_alt_d = nullptr;
    uint32_t* id_alt_d = nullptr;

    // Hilbert sort
    uint64_t* keys_d = nullptr;
    uint64_t* keys_alt_d = nullptr;
    uint32_t* order_d = nullptr;
    uint32_t* order_alt_d = nullptr;
    void* sort_temp_d = nullptr;
    size_t sort_temp_bytes = 0;

    // Single precision coordinates of the sorted bodies in units of the root cell, two-floats: the
    // high parts with the mass (hi.x, hi.y, hi.z, mass), the low parts (lo.x, lo.y, lo.z, 0)
    float4* body_hi_d = nullptr;
    float4* body_lo_d = nullptr;
    uint8_t* key_delta_d = nullptr;  // common prefix length of neighbouring keys

    // Tree: one node per binary radix tree split, octree nodes get a TreeNode and their children
    Seed* seeds_d = nullptr;
    Arrival* arrivals_d = nullptr;  // two per radix tree node, see build_upper_nodes
    int32_t* merge_bound_d = nullptr;
    TreeNode* nodes_d = nullptr;
    NodeChildren* children_d = nullptr;
    int32_t* root_d = nullptr;
    float* open_sq_by_level_d = nullptr;

    Frame* frame_d = nullptr;
    Counters* counters_d = nullptr;
    uint32_t* retry_bodies_d = nullptr;  // bodies of abandoned groups
    int32_t* stacks_d = nullptr;         // traversal stacks that outgrow shared memory

    // The extra forces, only if there are extra sources: the sources by index in `bodies`, where
    // they are among the sorted bodies (found by locate_sources whenever they are evaluated), the
    // bodies' masses in kg in their original order, the sorted bodies' extra accelerations, and
    // the reactions on the sources by source and block of compute_extra_forces
    ExtraForces::Source* sources_d = nullptr;
    int32_t* source_slot_d = nullptr;
    double* mass_kg_d = nullptr;
    double3* extra_acc_d = nullptr;
    double3* reaction_sums_d = nullptr;

    // Direct summation: the bodies with a mass (their indices and G m), and as each iteration
    // starts their positions, as two-floats in tree units with their masses
    uint32_t* massive_index_d = nullptr;
    double* massive_mu_d = nullptr;
    float4* massive_hi_d = nullptr;
    float4* massive_lo_d = nullptr;

    // Bodies in their original order, staged for the copy back to `bodies`
    double3* pos_out_d = nullptr;
    double3* vel_out_d = nullptr;

    void init_device_resources();
    void release_device_resources();
    void queue_extra_forces();
    void step(double kick, double drift, const Cadence::Kick& extra) override;
    void copy_bodies_to_host_async();
    void sync_bodies_to_host() override;
    void on_pause() override;
};
