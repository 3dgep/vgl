// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeremiah van Oosten
//
// Terrain generators (vgl_generator_pack_create, design document, section 7.7): elevation
// packs whose tiles the host's generator fills on the task interface, instead of reads. A
// generated tile ends as a decoded one does, as 16-bit heights with a scale and offset, so
// that selection, meshes, queries and picking treat it like a pack's.

#include "context/context_impl.hpp"
#include "decoders/elevation_codec.hpp"
#include "foundation/versioned.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace vgl::internal
{

namespace
{

namespace pk = pack;

// The finest quantization step of a generated tile, for flat tiles: 2^-16 m.
constexpr double min_step = 1.0 / 65536.0;

bool is_elevation_tile_size(std::uint32_t n) noexcept
{
    return n >= 17 && n <= 1025 && ((n - 1) & (n - 2)) == 0;
}

// Rounds a bound to float away from the inside of the range.
float float_below(double v) noexcept
{
    const auto f = static_cast<float>(v);
    return static_cast<double>(f) > v ? std::nextafter(f, -std::numeric_limits<float>::infinity())
                                      : f;
}

float float_above(double v) noexcept
{
    const auto f = static_cast<float>(v);
    return static_cast<double>(f) < v ? std::nextafter(f, std::numeric_limits<float>::infinity())
                                      : f;
}

// The parent's heights at the samples of tile t, n per side, interpolated on the parent's
// grid: a child covers half of its parent, so each sample lies on a parent sample, or half
// way between two or four of them.
void interpolate_parent(const tile_state& parent,
                        const tile_id& t,
                        std::uint32_t n,
                        std::span<float> out) noexcept
{
    const std::uint32_t half = n - 1; // Half-sample steps of the parent over a child.
    const std::uint32_t x0 = (t.x & 1u) * half;
    const std::uint32_t y0 = (t.y & 1u) * half;
    for (std::uint32_t j = 0; j < n; ++j)
    {
        const std::uint32_t py = y0 + j; // In half samples of the parent.
        const std::uint32_t r0 = py / 2;
        const std::uint32_t r1 = r0 + (py & 1u);
        for (std::uint32_t i = 0; i < n; ++i)
        {
            const std::uint32_t px = x0 + i;
            const std::uint32_t c0 = px / 2;
            const std::uint32_t c1 = c0 + (px & 1u);
            const double h = 0.25 * (parent.height(static_cast<std::size_t>(r0) * n + c0) +
                                     parent.height(static_cast<std::size_t>(r0) * n + c1) +
                                     parent.height(static_cast<std::size_t>(r1) * n + c0) +
                                     parent.height(static_cast<std::size_t>(r1) * n + c1));
            out[static_cast<std::size_t>(j) * n + i] = static_cast<float>(h);
        }
    }
}

// Starts generating tile t of a generator's pack, with its parent's heights if it has a parent.
availability start_generation(vgl_context& ctx,
                              vgl_pack& p,
                              const tile_id& t,
                              const tile_state* parent,
                              vgl_result& error) noexcept
{
    const pk::layer_description& l = p.manifest.layer();
    const std::uint32_t n = l.tile_size;
    const std::size_t count = static_cast<std::size_t>(n) * n;
    const std::uint64_t key = tile_key(t);
    auto* job = ctx.memory.create<decode_job>();
    if (job == nullptr || !job->q.allocate(ctx.memory, count) ||
        !job->heights.allocate(ctx.memory, count) || !job->positions.allocate(ctx.memory, count) ||
        !job->latlon.allocate(ctx.memory, count) ||
        (parent != nullptr && !job->parent.allocate(ctx.memory, count)))
    {
        ctx.memory.destroy(job);
        error = VGL_RESULT_OUT_OF_MEMORY;
        return availability::pending;
    }
    // Before inserting the tile, which may move the parent's.
    if (parent != nullptr)
    {
        interpolate_parent(*parent, t, n, job->parent.span());
    }
    tile_state* tile = p.tiles.insert(key, tile_state{});
    if (tile == nullptr)
    {
        ctx.memory.destroy(job);
        error = VGL_RESULT_OUT_OF_MEMORY;
        return availability::pending;
    }
    tile->current = tile_state::state::decoding;
    tile->requested = std::chrono::steady_clock::now();
    job->core = ctx.core;
    ctx.core->retain();
    job->pack_id = p.id;
    job->tile_key = key;
    job->type = pk::layer_type::elevation;
    job->tile_size = n;
    job->generator = p.generator;
    job->table = p.generator->table;
    job->id = t;
    job->shape = ctx.shape;
    job->max_level = l.max_level;
    job->declared_min = l.min_height;
    job->declared_max = l.max_height;
    ++p.generator->jobs;
    ++ctx.generating;

    if (ctx.has_tasks &&
        ctx.tasks.submit(ctx.tasks.user_data, &decode_task, job) == VGL_RESULT_SUCCESS)
    {
        return availability::pending;
    }
    if (!ctx.pending.push_back(job))
    {
        generator_state* g = job->generator;
        free_job(ctx.memory, job);
        generator_job_done(ctx, g);
        static_cast<void>(p.tiles.erase(key));
        error = VGL_RESULT_OUT_OF_MEMORY;
    }
    return availability::pending;
}

} // namespace

availability find_generated(vgl_context& ctx,
                            vgl_pack& p,
                            const tile_id& t,
                            tile_state*& out,
                            vgl_result& error,
                            bool start) noexcept
{
    if (t.level > p.manifest.layer().max_level)
    {
        return availability::absent;
    }
    const std::uint64_t key = tile_key(t);
    tile_state* tile = p.tiles.find(key);
    if (tile != nullptr && tile->current == tile_state::state::failed &&
        tile->failure == VGL_RESULT_OUT_OF_MEMORY)
    {
        static_cast<void>(p.tiles.erase(key)); // Try again.
        tile = nullptr;
    }
    if (tile == nullptr)
    {
        if (!start)
        {
            return availability::wanted;
        }
        // The parent first, so that every request beyond level 0 has its heights, and the
        // same request always has the same inputs.
        tile_state* parent = nullptr;
        if (t.level > 0)
        {
            const availability a = find_generated(ctx, p, tile_parent(t), parent, error, true);
            if (a != availability::ready)
            {
                return a == availability::absent ? availability::absent : availability::pending;
            }
        }
        return start_generation(ctx, p, t, parent, error);
    }
    switch (tile->current)
    {
    case tile_state::state::loading:
    case tile_state::state::decoding:
        return availability::pending;
    case tile_state::state::failed:
        return availability::absent;
    case tile_state::state::ready:
        break;
    }
    tile->last_used = ctx.frame;
    out = tile;
    return availability::ready;
}

void decode_job::generate() noexcept
{
    const std::uint32_t n = tile_size;
    const std::size_t count = static_cast<std::size_t>(n) * n;

    // Each sample's position from its index in the level's global grid, so that a sample two
    // tiles share has the same inputs in both. Longitude 180 is -180, and the poles lie on the
    // axis.
    const std::uint64_t last_row = static_cast<std::uint64_t>(tile_rows(id.level)) * (n - 1);
    const std::uint64_t last_column = static_cast<std::uint64_t>(tile_columns(id.level)) * (n - 1);
    const double spacing = tile_span(id.level) / (n - 1);
    for (std::uint32_t j = 0; j < n; ++j)
    {
        const std::uint64_t gj = static_cast<std::uint64_t>(id.y) * (n - 1) + j;
        const double lat =
            gj == 0 ? 90.0 : (gj == last_row ? -90.0 : 90.0 - static_cast<double>(gj) * spacing);
        for (std::uint32_t i = 0; i < n; ++i)
        {
            const std::uint64_t gi = static_cast<std::uint64_t>(id.x) * (n - 1) + i;
            const double lon =
                gi == last_column ? -180.0 : -180.0 + static_cast<double>(gi) * spacing;
            const std::size_t k = static_cast<std::size_t>(j) * n + i;
            const vgl::internal::geodetic g{radians(lat), radians(lon), 0.0};
            latlon.data()[k] = g.to_c();
            if (gj == 0 || gj == last_row)
            {
                const double z = gj == 0 ? shape.semi_minor_axis() : -shape.semi_minor_axis();
                positions.data()[k] = {0.0, 0.0, z};
            }
            else
            {
                positions.data()[k] = shape.to_ecef(g).to_c();
            }
        }
    }

    vgl_generator_request request{};
    request.struct_size = sizeof(request);
    request.level = id.level;
    request.x = id.x;
    request.y = id.y;
    request.samples_per_side = n;
    request.border = 0;
    request.positions = positions.data();
    request.geodetic = latlon.data();
    request.parent_heights = parent.empty() ? nullptr : parent.data();
    result = table.generate(table.user_data, &request, heights.data());

    if (result == VGL_RESULT_SUCCESS)
    {
        // Clamp to the declared range, which culling relies on; refuse what is not a height.
        double lo = std::numeric_limits<double>::infinity();
        double hi = -std::numeric_limits<double>::infinity();
        for (std::size_t k = 0; k < count; ++k)
        {
            const double h = heights.data()[k];
            if (!std::isfinite(h))
            {
                result = VGL_RESULT_INVALID_ARGUMENT;
                break;
            }
            const double c = std::clamp(h, declared_min, declared_max);
            heights.data()[k] = static_cast<float>(c);
            lo = std::min(lo, c);
            hi = std::max(hi, c);
        }
        if (result == VGL_RESULT_SUCCESS)
        {
            // The finest power-of-two step that fits the tile's range into 16 bits, with the
            // offset a whole number of steps at the range's middle. Samples round on the
            // global grid of steps, as the baker rounds them, so that tiles with the same step
            // round a shared sample alike.
            double s = min_step;
            while ((hi - lo) / s > 65532.0)
            {
                s *= 2.0;
            }
            const double offset = std::floor(0.5 * (lo + hi) / s + 0.5) * s;
            std::int32_t qlo = std::numeric_limits<std::int32_t>::max();
            std::int32_t qhi = std::numeric_limits<std::int32_t>::min();
            for (std::size_t k = 0; k < count; ++k)
            {
                const double steps =
                    std::floor(static_cast<double>(heights.data()[k]) / s + 0.5) - offset / s;
                const auto v = static_cast<std::int32_t>(
                    std::clamp(steps,
                               -static_cast<double>(elevation_max_quantized),
                               static_cast<double>(elevation_max_quantized)));
                q.data()[k] = static_cast<std::int16_t>(v);
                qlo = std::min(qlo, v);
                qhi = std::max(qhi, v);
            }
            header = pk::tile_header{};
            header.type = pk::layer_type::elevation;
            header.offset = offset;
            header.scale = s;
            // Children's heights are not known before they are generated: the declared range
            // bounds them.
            if (id.level < max_level)
            {
                header.child_mask = 0xF;
                header.child_min.fill(float_below(declared_min));
                header.child_max.fill(float_above(declared_max));
            }
            min_height = offset + s * qlo;
            max_height = offset + s * qhi;
        }
    }
    heights = buffer<float>();
    parent = buffer<float>();
    positions = buffer<vgl_dvec3>();
    latlon = buffer<vgl_geodetic>();
}

void generator_job_done(vgl_context& ctx, generator_state* g) noexcept
{
    --g->jobs;
    --ctx.generating;
    if (g->orphaned && g->jobs == 0)
    {
        destroy_generator(ctx, g);
    }
}

void destroy_generator(vgl_context& ctx, generator_state* g) noexcept
{
    for (std::size_t i = 0; i < ctx.generators.size(); ++i)
    {
        if (ctx.generators[i] == g)
        {
            ctx.generators.erase_unordered(i);
            break;
        }
    }
    if (g->table.destroy != nullptr)
    {
        g->table.destroy(g->table.user_data);
    }
    ctx.memory.destroy(g);
}

} // namespace vgl::internal

using namespace vgl::internal;

extern "C" VGL_API vgl_result vgl_generator_pack_create(vgl_context* context,
                                                        const vgl_generator_pack_create_info* info,
                                                        vgl_pack** out_pack)
{
    if (out_pack == nullptr)
    {
        return VGL_RESULT_INVALID_ARGUMENT;
    }
    *out_pack = nullptr;
    if (context == nullptr || info == nullptr)
    {
        return VGL_RESULT_INVALID_ARGUMENT;
    }
    vgl_context& ctx = *context;
    vgl_generator_pack_create_info settings;
    const vgl_result r = read_versioned(info, sizeof(vgl_generator_pack_create_info), settings);
    if (r != VGL_RESULT_SUCCESS)
    {
        return r;
    }
    if (settings.generator == nullptr)
    {
        ctx.log.log(VGL_LOG_LEVEL_ERROR,
                    "vgl_generator_pack_create: info->generator is null; set it to the "
                    "generator's interface");
        return VGL_RESULT_INVALID_ARGUMENT;
    }
    if (settings.generator->version != VGL_GENERATOR_INTERFACE_VERSION)
    {
        ctx.log.log(VGL_LOG_LEVEL_ERROR,
                    "vgl_generator_pack_create: the generator interface has version %u; set it "
                    "to VGL_GENERATOR_INTERFACE_VERSION",
                    settings.generator->version);
        return VGL_RESULT_VERSION_MISMATCH;
    }
    const std::uint32_t tile_size = settings.tile_size == 0 ? 129u : settings.tile_size;
    if (settings.generator->generate == nullptr || settings.max_level > max_tile_level ||
        !is_elevation_tile_size(tile_size) || !std::isfinite(settings.min_height) ||
        !std::isfinite(settings.max_height) || settings.min_height > settings.max_height)
    {
        ctx.log.log(VGL_LOG_LEVEL_ERROR,
                    "vgl_generator_pack_create: info is invalid: it needs a generate entry, a "
                    "max_level of at most 28, a tile_size of 2^k + 1 from 17 to 1025 (or 0), "
                    "and a finite height range with min_height <= max_height");
        return VGL_RESULT_INVALID_ARGUMENT;
    }

    auto* g = ctx.memory.create<generator_state>();
    auto* p = ctx.memory.create<vgl_pack>(ctx.memory);
    constexpr std::string_view name = "generator";
    const char* credit = settings.attribution;
    const std::size_t credit_length = credit == nullptr ? 0 : std::strlen(credit);
    if (g == nullptr || p == nullptr ||
        !copy_string(ctx.memory, name.data(), name.size(), p->uri) ||
        (credit_length != 0 && !copy_string(ctx.memory, credit, credit_length, p->credits)) ||
        !ctx.generators.push_back(g))
    {
        ctx.memory.destroy(p);
        ctx.memory.destroy(g);
        return VGL_RESULT_OUT_OF_MEMORY;
    }
    g->table = *settings.generator;

    pk::layer_description l;
    l.type = pk::layer_type::elevation;
    l.tile_size = static_cast<std::uint16_t>(tile_size);
    l.min_level = 0;
    l.max_level = static_cast<std::uint8_t>(settings.max_level);
    l.shard_level = static_cast<std::uint8_t>(settings.max_level + 1);
    l.height_reference = pk::height_reference_ellipsoid;
    l.semi_major_axis = ctx.shape.semi_major_axis();
    l.inverse_flattening = ctx.shape.flattening() == 0.0 ? 0.0 : 1.0 / ctx.shape.flattening();
    l.west = -180.0;
    l.south = -90.0;
    l.east = 180.0;
    l.north = 90.0;
    l.min_height = settings.min_height;
    l.max_height = settings.max_height;

    p->context = &ctx;
    p->id = ctx.next_pack_id++;
    p->priority = settings.priority;
    p->order = ctx.next_order++;
    p->manifest = pk::manifest::generated(l);
    p->generator = g;
    p->credit_count = credit_length != 0 ? 1 : 0;
    p->state = VGL_PACK_STATE_READY;
    if (!insert_pack(ctx, p))
    {
        p->generator = nullptr;
        ctx.memory.destroy(p);
        g->table.destroy = nullptr; // The host keeps its generator when creation fails.
        destroy_generator(ctx, g);
        return VGL_RESULT_OUT_OF_MEMORY;
    }
    *out_pack = p;
    return VGL_RESULT_SUCCESS;
}
