/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Jeremiah van Oosten
 *
 * vgl context: the object that holds all library state (NFR-06), the packs it reads, and
 * height queries (FR-03, FR-05, FR-06).
 *
 * A minimal host creates a context with an I/O interface, adds packs, and calls
 * vgl_context_update once per frame. Packs load asynchronously; height queries start the loads
 * they need and report VGL_RESULT_NOT_READY until finer data has arrived.
 */
#ifndef VGL_CONTEXT_H
#define VGL_CONTEXT_H

#include <vgl/base.h>
#include <vgl/foundation.h>
#include <vgl/geodesy.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct vgl_context vgl_context;

/** Creation parameters of a context. Zero-initialize, set struct_size, then fill in. */
typedef struct vgl_context_create_info
{
    uint32_t struct_size;
    /** Minimum level of messages passed to log. VGL_LOG_LEVEL_DEFAULT is warnings. */
    vgl_log_level log_level;
    /** Memory for decoded tiles and pack metadata, in bytes. 0 selects 256 MiB. */
    uint64_t cpu_budget;
    /** Optional. Every allocation of the context goes through it; null uses the C heap. */
    const vgl_allocator_interface* allocator;
    VGL_POINTER_PADDING(allocator_padding)
    /** Optional. How the context reads packs. Without it, packs cannot be created. */
    const vgl_io_interface* io;
    VGL_POINTER_PADDING(io_padding)
    /** Optional. Where decoding runs. Without it, vgl_context_update decodes. */
    const vgl_task_interface* tasks;
    VGL_POINTER_PADDING(tasks_padding)
    /** Optional. Reference ellipsoid; null selects WGS84. Packs must use the same. */
    const vgl_ellipsoid* ellipsoid;
    VGL_POINTER_PADDING(ellipsoid_padding)
    /** Optional. Receives log messages; without it, the context is silent. */
    vgl_log_fn log;
    VGL_POINTER_PADDING(log_padding)
    void* log_user_data;
    VGL_POINTER_PADDING(log_user_data_padding)
    /** GPU memory for the resources of the render interface, in bytes. 0 selects 512 MiB
     * (docs/render-interface.md, section 4.3). */
    uint64_t gpu_budget;
} vgl_context_create_info;

/**
 * Creates a context.
 *
 * The interface tables are copied; their user_data pointers must stay valid until the context
 * is destroyed, and the allocator must outlive every request and task of the context.
 *
 * @param info         Optional. Null selects all defaults (and no I/O).
 * @param out_context  Receives the context.
 *
 * @retval VGL_RESULT_SUCCESS           The context was created.
 * @retval VGL_RESULT_INVALID_ARGUMENT  out_context is null, or info or one of its interfaces
 *                                      is invalid.
 * @retval VGL_RESULT_NOT_SUPPORTED     info uses fields of a newer version of vgl.
 * @retval VGL_RESULT_VERSION_MISMATCH  An interface has a version this vgl does not know.
 * @retval VGL_RESULT_OUT_OF_MEMORY     Allocation failed.
 *
 * @par Thread safety
 * Free-threaded.
 */
VGL_API vgl_result vgl_context_create(const vgl_context_create_info* info,
                                      vgl_context** out_context);

/**
 * Destroys a context, and every pack that remains in it (with a warning for each).
 *
 * Reads and tasks still outstanding are cancelled; when the host completes them later, the
 * completions are discarded. Tasks that are running are waited for.
 *
 * @param context  The context, or null.
 *
 * @retval VGL_RESULT_SUCCESS  Always.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_context_destroy(vgl_context* context);

/**
 * Gets the allocator of the context: the host's, or one that uses the C heap. Libraries that
 * work on behalf of a context, such as the backends, allocate through it, so that all of the
 * context's memory reaches the host's allocator (NFR-03). The table stays valid while the
 * context exists.
 *
 * @param context        The context.
 * @param out_allocator  Receives the allocator interface.
 *
 * @retval VGL_RESULT_SUCCESS           The interface was written.
 * @retval VGL_RESULT_INVALID_ARGUMENT  A pointer is null.
 *
 * @par Thread safety
 * Free-threaded.
 */
VGL_API vgl_result vgl_context_allocator_get(const vgl_context* context,
                                             vgl_allocator_interface* out_allocator);

/**
 * Gets the reference ellipsoid of a context, which its packs use and its heights are above:
 * the one it was created with, or WGS84. Backends take the planet's size from it, for the
 * atmosphere and the clouds.
 *
 * @param context        The context.
 * @param out_ellipsoid  Receives the ellipsoid.
 *
 * @retval VGL_RESULT_SUCCESS           The ellipsoid was written.
 * @retval VGL_RESULT_INVALID_ARGUMENT  A pointer is null.
 *
 * @par Thread safety
 * Free-threaded.
 */
VGL_API vgl_result vgl_context_ellipsoid_get(const vgl_context* context,
                                             vgl_ellipsoid* out_ellipsoid);

/**
 * Gets the heights between which the context's terrain lies, in metres above the ellipsoid:
 * the range that its ready elevation and geoid packs declare, together with the ellipsoid
 * itself, where no pack has data. Selection culls tiles not loaded yet by it, and backends
 * span their height colours over it. A pack of format 1.0, which declares no range, has the
 * Earth's, from -11,500 m to 9,000 m. Without packs, both are 0.
 *
 * @param context         The context.
 * @param out_min_height  Receives the lowest height.
 * @param out_max_height  Receives the highest height.
 *
 * @retval VGL_RESULT_SUCCESS           The heights were written.
 * @retval VGL_RESULT_INVALID_ARGUMENT  A pointer is null.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_context_height_range_get(const vgl_context* context,
                                                double* out_min_height,
                                                double* out_max_height);

/**
 * Passes a message to the context's log callback, if one is set and the level is enabled.
 * Libraries that work on behalf of a context, such as the backends, log through it, so that
 * their messages reach the host's log (docs/c-api.md, section 13).
 *
 * @param context  The context.
 * @param level    Severity: VGL_LOG_LEVEL_ERROR to VGL_LOG_LEVEL_DEBUG.
 * @param message  UTF-8 text without a trailing newline, starting with the name of the API
 *                 function involved.
 *
 * @retval VGL_RESULT_SUCCESS           The message was passed on, or the level is disabled.
 * @retval VGL_RESULT_INVALID_ARGUMENT  A pointer is null, or level is not a message level.
 *
 * @par Thread safety
 * Free-threaded. The log callback runs on the calling thread.
 */
VGL_API vgl_result vgl_context_log(const vgl_context* context,
                                   vgl_log_level level,
                                   const char* message);

/** Parameters of an update. Zero-initialize, set struct_size, then fill in. */
typedef struct vgl_update_info
{
    uint32_t struct_size;
    uint32_t reserved;
    /** Time the update may spend decoding, in seconds. 0 selects 2 ms. Completions are always
     * processed in full, and at least one decode runs if any is waiting. */
    double time_budget;
} vgl_update_info;

/* ---------------------------------------------------------------------------------------- */
/* View and update                                                                          */
/* ---------------------------------------------------------------------------------------- */

/**
 * A view of the globe, for tile selection (design document, section 7.3). Matrices are
 * column-major and multiply column vectors (vgl_dmat4). Hosts with row-major matrices that
 * multiply row vectors, as is common with Direct3D, pass theirs unchanged: the two differences
 * cancel out (docs/c-api.md, section 4.2). Any handedness and any depth mapping work: OpenGL
 * or Direct3D clip space, reversed or infinite projections.
 */
typedef struct vgl_view
{
    uint32_t struct_size;
    uint32_t reserved;
    /** From ECEF to camera space. Must be invertible. */
    vgl_dmat4 view_matrix;
    /** From camera space to clip space: perspective or orthographic. */
    vgl_dmat4 projection_matrix;
    /** Size of the render target in pixels. Both must be at least 1. */
    uint32_t viewport_width;
    uint32_t viewport_height;
    /** Largest screen-space error of a selected tile, in pixels. 0 selects 2. */
    double max_screen_space_error;
} vgl_view;

/**
 * Sets the view that vgl_context_update selects tiles for. The view is copied.
 *
 * @param context  The context.
 * @param view     The view, or null to stop selecting tiles.
 *
 * @retval VGL_RESULT_SUCCESS           The view was set.
 * @retval VGL_RESULT_INVALID_ARGUMENT  context is null, or view is invalid: a matrix element
 *                                      is not finite, the view matrix is not invertible, the
 *                                      viewport is empty, or the error is negative.
 * @retval VGL_RESULT_NOT_SUPPORTED     view has fields from a newer version set.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_context_view_set(vgl_context* context, const vgl_view* view);

/**
 * Projects a position to the viewport of a view: where it appears on the screen, as for a
 * label or a marker. The view is the same as for vgl_context_view_set, and any handedness and
 * depth mapping work. The position is ECEF; vgl_ellipsoid_geodetic_to_ecef turns a latitude,
 * longitude and height into one. The projection is composed in double precision.
 *
 * The result does not say whether the position is visible: it may lie outside the viewport,
 * beyond the far plane, or behind the terrain or the globe. vgl_context_ray_query from the
 * camera towards it tells whether something is in the way.
 *
 * @param view        The view.
 * @param position    The position, ECEF, in metres.
 * @param out_window  Receives the position in the viewport: x in pixels from its left edge, y
 *                    in pixels from its top edge, downwards, so pixel (i, j) has its centre at
 *                    (i + 0.5, j + 0.5); and z, the clip-space w, which a perspective
 *                    projection makes the distance from the camera along the view axis, in
 *                    metres. Unchanged when the position is behind the camera. OpenGL's window
 *                    coordinates count y upwards: they are (x, viewport_height - y).
 *
 * @retval VGL_RESULT_SUCCESS           The position is in front of the camera: its clip-space
 *                                      w is positive.
 * @retval VGL_RESULT_NOT_FOUND         The position is behind the camera, or on the plane
 *                                      through it, where it has no place on the screen.
 * @retval VGL_RESULT_INVALID_ARGUMENT  A pointer is null, the position is not finite, or the
 *                                      view is invalid, as for vgl_context_view_set.
 * @retval VGL_RESULT_NOT_SUPPORTED     view has fields from a newer version set.
 *
 * @par Thread safety
 * Free-threaded: it takes no context.
 */
VGL_API vgl_result vgl_view_project(const vgl_view* view,
                                    const vgl_dvec3* position,
                                    vgl_dvec3* out_window);

/**
 * Projects a geodetic position to the viewport of a view: vgl_ellipsoid_geodetic_to_ecef, then
 * vgl_view_project, which describes the result. The height is above the ellipsoid; for a height
 * above mean sea level, add the geoid's height there first (vgl_context_height_query gives both).
 *
 * @param view        The view.
 * @param ellipsoid   Optional. The reference ellipsoid; null selects WGS84.
 * @param geodetic    The position: latitude and longitude in radians, height in metres.
 * @param out_window  Receives x and y in pixels from the viewport's top left, y downwards, and
 *                    the clip-space w, as for vgl_view_project. Unchanged when the position is
 *                    behind the camera.
 *
 * @retval VGL_RESULT_SUCCESS           The position is in front of the camera.
 * @retval VGL_RESULT_NOT_FOUND         The position is behind the camera.
 * @retval VGL_RESULT_INVALID_ARGUMENT  A pointer other than ellipsoid is null, the ellipsoid or
 *                                      the view is invalid, or the position is not finite or its
 *                                      latitude is out of range.
 * @retval VGL_RESULT_NOT_SUPPORTED     view has fields from a newer version set.
 *
 * @par Thread safety
 * Free-threaded: it takes no context.
 */
VGL_API vgl_result vgl_view_geodetic_project(const vgl_view* view,
                                             const vgl_ellipsoid* ellipsoid,
                                             const vgl_geodetic* geodetic,
                                             vgl_dvec3* out_window);

/**
 * Gets the view set with vgl_context_view_set, for example for a backend that needs its
 * projection matrix.
 *
 * @param context   The context.
 * @param out_view  Receives the view, an output structure (docs/c-api.md, section 8.4): set its
 *                  struct_size, at least 8.
 *
 * @retval VGL_RESULT_SUCCESS           The view was written.
 * @retval VGL_RESULT_NOT_FOUND         No view is set; out_view is unchanged.
 * @retval VGL_RESULT_INVALID_ARGUMENT  A pointer is null, or out_view->struct_size is below 8.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_context_view_get(const vgl_context* context, vgl_view* out_view);

/**
 * Advances loading: processes completed reads and tasks, decodes (when there is no task
 * interface) within the time budget, selects tiles for the view and requests the ones that
 * are missing, and evicts decoded tiles beyond the CPU budget.
 *
 * @param context  The context.
 * @param info     Optional. Null selects the defaults.
 *
 * @retval VGL_RESULT_SUCCESS            The update ran.
 * @retval VGL_RESULT_INVALID_ARGUMENT   context is null or info is invalid.
 * @retval VGL_RESULT_NOT_SUPPORTED      info has fields from a newer version set.
 * @retval VGL_RESULT_INVALID_OPERATION  A frame is open (docs/render-interface.md, section 9).
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_context_update(vgl_context* context, const vgl_update_info* info);

/* ---------------------------------------------------------------------------------------- */
/* Packs                                                                                    */
/* ---------------------------------------------------------------------------------------- */

typedef struct vgl_pack vgl_pack;

/** Creation parameters of a pack. Zero-initialize, set struct_size, then fill in. */
typedef struct vgl_pack_create_info
{
    uint32_t struct_size;
    /** Packs with a higher priority win where they have data (FR-05). Among equal priorities,
     * the pack created later wins. Ignored for a geoid pack. */
    int32_t priority;
    /** Location of the pack's directory, passed to the I/O interface with the pack's file
     * names appended after a '/'. Required. Copied. */
    const char* uri;
    VGL_POINTER_PADDING(uri_padding)
} vgl_pack_create_info;

/** What a pack is doing. 0 is never written. */
typedef enum vgl_pack_state
{
    VGL_PACK_STATE_LOADING = 1, /**< The manifest is being read. */
    VGL_PACK_STATE_READY = 2,   /**< The pack is in use. */
    VGL_PACK_STATE_FAILED = 3,  /**< The pack could not be used; see the failure result. */
    VGL_PACK_STATE_MAX_ENUM = 0x7FFFFFFF
} vgl_pack_state;

/**
 * Adds a pack to a context, and starts reading its manifest (docs/pack-format.md). Once it is
 * ready, an elevation pack shapes the terrain and takes part in height queries, and an imagery
 * pack is an imagery layer, blended over the layers of lower priority. A geoid pack provides
 * heights above mean sea level; a context takes at most one.
 *
 * @param context   The context.
 * @param info      The pack's location and priority.
 * @param out_pack  Receives the pack, which belongs to the context.
 *
 * @retval VGL_RESULT_SUCCESS            The pack was added and is loading.
 * @retval VGL_RESULT_INVALID_ARGUMENT   A pointer is null, or info is invalid.
 * @retval VGL_RESULT_NOT_SUPPORTED      info has fields from a newer version set.
 * @retval VGL_RESULT_INVALID_OPERATION  The context has no I/O interface.
 * @retval VGL_RESULT_OUT_OF_MEMORY      Allocation failed.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_pack_create(vgl_context* context,
                                   const vgl_pack_create_info* info,
                                   vgl_pack** out_pack);

/**
 * Removes a pack from its context. Its outstanding reads are cancelled, and its decoded tiles
 * are freed.
 *
 * @param pack  The pack, or null.
 *
 * @retval VGL_RESULT_SUCCESS  Always.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_pack_destroy(vgl_pack* pack);

/**
 * Gets the state of a pack.
 *
 * @param pack         The pack.
 * @param out_state    Receives the state.
 * @param out_failure  Optional. Receives why the pack failed, or VGL_RESULT_SUCCESS if it has
 *                     not: for example VGL_RESULT_NOT_FOUND, VGL_RESULT_CORRUPT_DATA or
 *                     VGL_RESULT_VERSION_MISMATCH. The log has the details.
 *
 * @retval VGL_RESULT_SUCCESS           The state was written.
 * @retval VGL_RESULT_INVALID_ARGUMENT  pack or out_state is null.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_pack_state_get(const vgl_pack* pack,
                                      vgl_pack_state* out_state,
                                      vgl_result* out_failure);

/**
 * Changes a pack's priority, as set in vgl_pack_create_info. Among equal priorities, the pack
 * created later still wins. For elevation packs, the terrain is built again in the new order,
 * and drawn in the old one until it is. For imagery packs, the layers are drawn in the new
 * order from the next frame. Ignored for a geoid pack.
 *
 * @param pack      The pack.
 * @param priority  The new priority.
 *
 * @retval VGL_RESULT_SUCCESS           The priority was set.
 * @retval VGL_RESULT_INVALID_ARGUMENT  pack is null.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_pack_priority_set(vgl_pack* pack, int32_t priority);

/**
 * Gets a pack's priority.
 *
 * @param pack          The pack.
 * @param out_priority  Receives the priority.
 *
 * @retval VGL_RESULT_SUCCESS           The priority was written.
 * @retval VGL_RESULT_INVALID_ARGUMENT  pack or out_priority is null.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_pack_priority_get(const vgl_pack* pack, int32_t* out_priority);

/**
 * Sets the opacity of an imagery pack's layer: it is blended over the layers below it by its
 * imagery's alpha times the opacity (docs/render-interface.md, section 5). At 0 the layer is
 * hidden: its imagery is neither loaded nor drawn, and its attribution is not reported. New
 * packs have opacity 1. Ignored for elevation and geoid packs.
 *
 * @param pack     The pack.
 * @param opacity  From 0 (hidden) to 1 (opaque).
 *
 * @retval VGL_RESULT_SUCCESS           The opacity was set.
 * @retval VGL_RESULT_INVALID_ARGUMENT  pack is null, or opacity is not from 0 to 1.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_pack_opacity_set(vgl_pack* pack, float opacity);

/**
 * Gets the opacity of a pack's layer.
 *
 * @param pack         The pack.
 * @param out_opacity  Receives the opacity, from 0 to 1.
 *
 * @retval VGL_RESULT_SUCCESS           The opacity was written.
 * @retval VGL_RESULT_INVALID_ARGUMENT  pack or out_opacity is null.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_pack_opacity_get(const vgl_pack* pack, float* out_opacity);

/* ---------------------------------------------------------------------------------------- */
/* Terrain generators                                                                       */
/* ---------------------------------------------------------------------------------------- */

/**
 * One tile a terrain generator fills (design document, section 7.7). The library fills it in;
 * the generator reads it during the call only.
 *
 * The tile's samples, plus border samples around them on each side, form a grid of
 * samples_per_side × samples_per_side, rows from the north, each row from the west. Each
 * sample's position comes from its index in the level's global grid, so a sample that two
 * tiles share has exactly the same position in both, and longitude -180 stands for 180.
 */
typedef struct vgl_generator_request
{
    uint32_t struct_size; /**< Set by the library; fields beyond it are absent. */
    uint32_t level;       /**< The tile's level, column and row (docs/pack-format.md). */
    uint32_t x;
    uint32_t y;
    /** Samples per side of the grid: the tile's samples, plus twice the border. */
    uint32_t samples_per_side;
    /** Samples beyond the tile on each side. 0 in this version; later versions may ask for a
     * border, for normals at the tile's edges, so generators must honour it. */
    uint32_t border;
    /** Each sample's point on the ellipsoid, in ECEF metres. The poles are exactly on the axis,
     * so that every sample of a pole row has the same position. */
    const vgl_dvec3* positions;
    /** Each sample's latitude and longitude in radians, with a height of 0. */
    const vgl_geodetic* geodetic;
    /** The parent tile's heights, interpolated to each sample, in metres; null at level 0.
     * A generator may add only the detail finer than the parent's spacing to them, rather
     * than evaluate every scale again; along a shared edge they use only the parents' shared
     * edge, so edges still match. */
    const float* parent_heights;
} vgl_generator_request;

#define VGL_GENERATOR_INTERFACE_VERSION 1

/**
 * A host's terrain generator: elevation tiles computed in the host's code instead of read
 * from a pack, such as a procedural planet.
 */
typedef struct vgl_generator_interface
{
    uint32_t version; /**< VGL_GENERATOR_INTERFACE_VERSION */
    uint32_t reserved;
    void* user_data;

    /**
     * Fills out_heights with the height of each sample of the request, in metres above the
     * ellipsoid, finite and within the range the generator declared (heights outside it are
     * clamped to it). Returns VGL_RESULT_SUCCESS, or another result to fail the tile, which
     * is then drawn from its parent; VGL_RESULT_OUT_OF_MEMORY generates it again when next
     * needed.
     *
     * The same request must always give the same heights: tiles are generated again after
     * eviction, and neighbours must agree on their shared samples.
     *
     * Thread safety: task thread, several calls at once; or, without a task interface, inside
     * vgl_context_update. It must not call the library on the context.
     */
    vgl_result (*generate)(void* user_data,
                           const vgl_generator_request* request,
                           float* out_heights);

    /**
     * Optional. Called once, when the library no longer uses the generator: after its pack is
     * destroyed and its last call has returned, or while the context is destroyed.
     *
     * Thread safety: the context's thread, inside vgl_pack_destroy, vgl_context_update or
     * vgl_context_destroy.
     */
    void (*destroy)(void* user_data);
} vgl_generator_interface;

/** Creation parameters of a generator's pack. Zero-initialize, set struct_size, then fill in. */
typedef struct vgl_generator_pack_create_info
{
    uint32_t struct_size;
    /** As for vgl_pack_create_info: packs of higher priority win where they have data. */
    int32_t priority;
    /** The deepest level the generator fills, at most 28. It sets the detail on the ground:
     * with 129 samples per tile, an Earth-sized planet's samples are about 15 cm apart at level
     * 20. Required: 0 is valid, but coarse. */
    uint32_t max_level;
    /** Samples per tile side, 2^k + 1 from 17 to 1025; 0 selects 129. */
    uint32_t tile_size;
    /** The lowest and highest heights the generator returns, in metres above the ellipsoid.
     * Tiles not generated yet are culled by them, so they must hold every height. */
    double min_height;
    double max_height;
    /** Optional. A credit for the data, as vgl_context_attribution_get reports it. Copied. */
    const char* attribution;
    VGL_POINTER_PADDING(attribution_padding)
    /** The generator. Required. Copied; its user_data is kept. */
    const vgl_generator_interface* generator;
    VGL_POINTER_PADDING(generator_padding)
} vgl_generator_pack_create_info;

/**
 * Adds a terrain generator to a context, as an elevation pack whose tiles the generator fills
 * as they are wanted, on the task interface (design document, section 7.7). The pack is ready
 * at once, and works like an elevation pack of the whole globe from level 0 to max_level:
 * it has a priority, takes part in selection, meshes, height queries and picking, and is
 * removed with vgl_pack_destroy. Tiles are evicted under the CPU budget and generated again
 * when wanted. A tile deeper than level 0 is generated only once its parent is, so that every
 * request beyond level 0 has the parent's heights.
 *
 * @param context   The context.
 * @param info      The generator and its range.
 * @param out_pack  Receives the pack, which belongs to the context.
 *
 * @retval VGL_RESULT_SUCCESS            The pack was added and is ready.
 * @retval VGL_RESULT_INVALID_ARGUMENT   A pointer is null, or info is invalid: no generate
 *                                       entry, max_level above 28, an invalid tile size, or a
 *                                       height range that is not finite and ordered.
 * @retval VGL_RESULT_NOT_SUPPORTED      info has fields from a newer version set.
 * @retval VGL_RESULT_VERSION_MISMATCH   The generator interface has an unknown version.
 * @retval VGL_RESULT_OUT_OF_MEMORY      Allocation failed.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_generator_pack_create(vgl_context* context,
                                             const vgl_generator_pack_create_info* info,
                                             vgl_pack** out_pack);

/* ---------------------------------------------------------------------------------------- */
/* Height and ray queries                                                                   */
/* ---------------------------------------------------------------------------------------- */

typedef enum vgl_height_reference
{
    VGL_HEIGHT_REFERENCE_ELLIPSOID = 0,      /**< Height above the reference ellipsoid. */
    VGL_HEIGHT_REFERENCE_MEAN_SEA_LEVEL = 1, /**< Height above the geoid (needs a geoid pack). */
    VGL_HEIGHT_REFERENCE_MAX_ENUM = 0x7FFFFFFF
} vgl_height_reference;

/**
 * Queries the terrain height at a geodetic position (FR-06).
 *
 * The height comes from the highest-priority elevation pack with data at the position, at the
 * deepest level loaded so far, interpolated as docs/pack-format.md, section 6.4 describes.
 * A query starts reading whatever finer data it needs; call vgl_context_update to receive it.
 *
 * @param context     The context.
 * @param latitude    Geodetic latitude in radians, in [-pi/2, pi/2].
 * @param longitude   Longitude in radians.
 * @param reference   What the height is relative to.
 * @param out_height  Receives the height in metres. Unchanged on an error.
 *
 * @retval VGL_RESULT_SUCCESS            The height is final: it comes from the finest data the
 *                                       packs have at the position.
 * @retval VGL_RESULT_NOT_READY          Finer data, a pack's manifest, or the geoid is still
 *                                       loading, or a read of it could not start yet for lack
 *                                       of memory (logged); out_height holds the best current
 *                                       value, NaN while no data has loaded at all, and above
 *                                       the ellipsoid while the geoid has not.
 * @retval VGL_RESULT_NOT_FOUND          No ready elevation pack has data at the position.
 * @retval VGL_RESULT_INVALID_OPERATION  reference is VGL_HEIGHT_REFERENCE_MEAN_SEA_LEVEL, and
 *                                       the context has no geoid pack.
 * @retval VGL_RESULT_INVALID_ARGUMENT   context or out_height is null, an angle is not finite or
 *                                       out of range, or reference is unknown.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_context_height_query(vgl_context* context,
                                            double latitude,
                                            double longitude,
                                            vgl_height_reference reference,
                                            double* out_height);

/** Where a ray meets the terrain. Set struct_size; the library writes the fields that fit
 * within it. */
typedef struct vgl_ray_hit
{
    uint32_t struct_size;
    uint32_t reserved;
    double distance;       /**< Along the ray from its origin, in metres. */
    vgl_dvec3 position;    /**< ECEF, in metres. */
    vgl_geodetic geodetic; /**< The same position, with its height above the ellipsoid. */
} vgl_ray_hit;

/**
 * Intersects a ray with the terrain (FR-07): picking. The terrain is the one height queries
 * see, from the deepest data loaded so far, and the ellipsoid where no elevation pack has data.
 * It may lie a little off the drawn terrain, whose tiles are coarser where they are far from
 * the camera; under the cursor, by about the screen-space error. Ridges narrower than the
 * finest loaded sample spacing may be missed. Like a height query, it starts reading the finer
 * data the hit needs; call vgl_context_update to receive it, and query again.
 *
 * @param context    The context.
 * @param origin     The ray's origin in ECEF, in metres. It may lie anywhere, even under the
 *                   terrain, which then counts as hit at distance 0.
 * @param direction  The ray's direction in ECEF; any length but 0.
 * @param out_hit    Receives the nearest hit, an output structure (docs/c-api.md, section 8.4):
 *                   set its struct_size, at least 8. Unchanged when there is no hit.
 *
 * @retval VGL_RESULT_SUCCESS            The ray meets the terrain, from the finest data the
 *                                       packs have at the hit.
 * @retval VGL_RESULT_NOT_READY          The ray meets the terrain, but finer data at the hit,
 *                                       or a pack's manifest, is still loading, or a read of it
 *                                       could not start yet for lack of memory (logged);
 *                                       out_hit holds the best current hit.
 * @retval VGL_RESULT_NOT_FOUND          The ray misses the globe.
 * @retval VGL_RESULT_INVALID_ARGUMENT   A pointer is null, out_hit's struct_size is below 8,
 *                                       or origin or direction is not finite or direction is 0.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_context_ray_query(vgl_context* context,
                                         const vgl_dvec3* origin,
                                         const vgl_dvec3* direction,
                                         vgl_ray_hit* out_hit);

/* ---------------------------------------------------------------------------------------- */
/* Attribution                                                                              */
/* ---------------------------------------------------------------------------------------- */

/**
 * Gets the credits of the data in view (FR-08): the attribution lines of every pack whose tiles
 * the view selects or the last frame drew, in pack priority order, each distinct line once. A
 * geoid pack counts as in view whenever any terrain is, since it shapes every elevation tile.
 * Hosts display them while the data is visible, as the data's licenses require. Uses the
 * two-call pattern (docs/c-api.md, section 6.3).
 *
 * @param context      The context.
 * @param inout_count  In: the capacity of out_strings. Out: the number of lines written, or
 *                     available if out_strings is null.
 * @param out_strings  Optional. Receives UTF-8 lines, valid until the pack they come from is
 *                     destroyed.
 *
 * @retval VGL_RESULT_SUCCESS           All lines were written, or counted.
 * @retval VGL_RESULT_INCOMPLETE        out_strings was too small; *inout_count lines were
 *                                      written.
 * @retval VGL_RESULT_INVALID_ARGUMENT  context or inout_count is null.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_context_attribution_get(const vgl_context* context,
                                               uint32_t* inout_count,
                                               const char** out_strings);

/* ---------------------------------------------------------------------------------------- */
/* Statistics                                                                               */
/* ---------------------------------------------------------------------------------------- */

/**
 * What a context holds and does (design document, section 7.4). Set struct_size; the library
 * writes the fields that fit within it.
 */
typedef struct vgl_context_statistics
{
    uint32_t struct_size;
    uint32_t reserved;

    /** Memory, in bytes. */
    uint64_t cpu_used;
    uint64_t cpu_budget;
    uint64_t gpu_used; /**< Resources offered to or created by the consumer. */
    uint64_t gpu_budget;

    /** Packs. */
    uint32_t packs_loading;
    uint32_t packs_failed;

    /** Work under way and cached. */
    uint32_t reads_outstanding;
    uint32_t tiles_decoding; /**< Read, and waiting for or in decoding. */
    uint32_t tiles_decoded;  /**< In the CPU cache. */
    uint32_t meshes_building;
    uint32_t meshes_waiting;    /**< Built for selected tiles, and waiting to be created. */
    uint32_t textures_decoding; /**< Imagery tiles being decoded into textures. */
    uint32_t textures_waiting;  /**< Wanted by selected tiles, and not created by the consumer. */
    uint32_t resources_resident;

    /** The view. */
    uint32_t tiles_selected;

    /** The last frame. Vertices and triangles count the meshes drawn, skirts included. */
    uint32_t tiles_drawn;
    uint32_t resources_created;
    uint32_t resources_destroyed;
    uint64_t bytes_created;
    uint64_t vertices_drawn;
    uint64_t triangles_drawn;

    /** Totals since the context was created. */
    uint64_t reads_total;
    uint64_t bytes_read_total;
    uint64_t tiles_loaded_total;

    /** Times, in seconds. */
    double tile_load_time_mean; /**< From the start of a tile's read to its decoding. */
    double update_time;         /**< Of the last vgl_context_update. */
    double frame_time;          /**< Of the last vgl_context_frame_begin. */
} vgl_context_statistics;

/**
 * Gets the statistics of a context.
 *
 * @param context         The context.
 * @param out_statistics  Receives the statistics, an output structure (docs/c-api.md,
 *                        section 8.4): set its struct_size, at least 8.
 *
 * @retval VGL_RESULT_SUCCESS           The statistics were written.
 * @retval VGL_RESULT_INVALID_ARGUMENT  A pointer is null, or struct_size is below 8.
 *
 * @par Thread safety
 * Context-synchronized.
 */
VGL_API vgl_result vgl_context_statistics_get(const vgl_context* context,
                                              vgl_context_statistics* out_statistics);

#ifdef __cplusplus
}
#endif

#endif /* VGL_CONTEXT_H */
