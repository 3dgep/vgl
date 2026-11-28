# Render interface specification

**Status: accepted on 15 October 2026; the core side is implemented (`vgl/render.h`), and so is the OpenGL / OpenGL ES backend (`vgl/gl.h`), with imagery.** This document specifies the render interface, as the [C API conventions](c-api.md) and the [pack format](pack-format.md) specify theirs. The core, the built-in backends and third-party consumers follow it, and a change to the interface updates this document. Section 12 records the decisions and the alternatives that were considered.

This document specifies the contract between the vgl core and whatever draws the globe: the built-in OpenGL / OpenGL ES, Direct3D 11 and Ogre backends, third-party backends, and hosts that render the tiles themselves (FR-10).

## Contents

1. Requirements
2. Summary
3. Frame flow
4. Resources
5. Draw list
6. Vertex and index formats
7. Textures and format negotiation
8. Depth conventions
9. Threading
10. Fitting the consumers
11. Not covered
12. Decisions

---

## 1. Requirements

From the design document:

- **Resource-oriented** (section 7.6). The core says when a tile's mesh or texture becomes available, changes or is evicted; each frame it hands over the visible set with per-tile transforms and parameters.
- **One interface for raw APIs, scene graphs and hosts** (section 7.6, FR-10). It must suit Direct3D 11 and OpenGL draw calls, renderables in classic Ogre's scene graph, and a host engine that draws the tiles itself.
- **No jitter** (NFR-09). Vertex positions are single precision relative to each tile's centre; each tile's model-view matrix is composed in double precision and converted to single precision only at the end.
- **Budgets** (NFR-04). GPU residency is bounded by a budget set when the context is created.
- **GPU work on the render thread only** (section 7.5), in a budgeted upload step at the start of each frame. The render path performs no allocations (section 7.4).
- **Texture formats negotiated per backend** (section 7.6), so that BC1, BC7, ETC2 and ASTC can be added later without changing the interface.
- **The depth convention is exposed to the host** (section 7.6), so that host geometry depth-tests correctly against the globe.
- **State hygiene** (NFR-08). The raw backends restore every piece of graphics state they change.
- **C first** (section 13.2). It has to read naturally from C; the pure-C sample is the test.

## 2. Summary

The render interface is **pulled, not pushed**. The core never calls into a backend. Instead, the consumer brackets each frame on the render thread:

1. `vgl_context_frame_begin` returns a frame. The frame carries lists that point into library memory and stay valid until the frame ends (C API conventions, section 6.4):
   - **resources**: those to destroy, then the index lists, meshes and textures to create
   - the **draw list**: for each tile to draw, its resources and its model-view matrix
2. The consumer applies the resource lists (destroying and creating its GPU objects) and draws, or hands the list to its scene graph.
3. `vgl_frame_end` closes the frame. After it, the core frees the CPU copies of what was uploaded.

The built-in backends are consumers of exactly this API, so a host that renders by itself uses the same, tested path (design document, section 13.1).

Why pull rather than a table of callbacks (the usual extension interface, C API conventions section 9.2):

- **Scene graphs.** Ogre wants to create its objects inside its own frame callbacks, not whenever the core decides. A list it can walk when it is ready fits that; callbacks would arrive at the wrong time.
- **No re-entrancy rules.** Callbacks must not call back into the context (section 9.3). A consumer that walks a list can call anything it likes.
- **C.** A loop over an array is the most natural thing in C; a table of callbacks with `user_data` casts is less so.
- **Batching.** A backend sees all of a frame's resources at once, and can, for example, upload them with one staging buffer.

The cost is that the consumer must call `vgl_context_frame_begin` and `vgl_frame_end` every frame, even when nothing changed. The built-in backends do this inside their draw function, so the four-step integration of section 13.2 stays four steps.

## 3. Frame flow

```mermaid
sequenceDiagram
    participant H as Host
    participant C as vgl context
    participant B as Backend (or host renderer)
    H->>C: vgl_context_view_set(view)
    H->>C: vgl_context_update()
    Note over C: loading, decoding, selection,<br/>mesh building (tasks)
    H->>B: draw (render thread)
    B->>C: vgl_context_frame_begin(info)
    C-->>B: frame: resource lists, draw list
    Note over B: destroy, then create GPU objects<br/>(index lists, meshes, textures)
    Note over B: draw the list
    B->>C: vgl_frame_end(frame)
    Note over C: free CPU copies of uploads
```

The declarations, from `vgl/render.h`:

```c
typedef struct vgl_frame vgl_frame;

typedef struct vgl_frame_begin_info
{
    uint32_t struct_size;
    /* The sizes of the frame's structures in the consumer's header: the frame's lists are
     * written at these strides (section 5). 0 selects the size in this header, which is
     * also the smallest accepted. */
    uint32_t draw_item_size;       /* sizeof(vgl_draw_item) */
    uint32_t draw_layer_size;      /* sizeof(vgl_draw_layer) */
    uint32_t index_list_data_size; /* sizeof(vgl_index_list_data) */
    uint32_t mesh_data_size;       /* sizeof(vgl_mesh_data) */
    uint32_t texture_data_size;    /* sizeof(vgl_texture_data) */
    /* Bytes of resources the consumer may create in this frame. 0 selects 16 MiB. At
     * least one resource is always offered, so a large one cannot stall forever. */
    uint64_t upload_budget;
    /* Optional. The camera to compose model-view matrices for, when it differs from the
     * view of the last update (for example, the host updates at 20 Hz and draws at
     * 60 Hz). Null uses the view set with vgl_context_view_set. */
    const vgl_dmat4* view_matrix;
    VGL_POINTER_PADDING(view_matrix_padding)
} vgl_frame_begin_info;

vgl_result vgl_context_frame_begin(vgl_context* context,
                                   const vgl_frame_begin_info* info,
                                   vgl_frame** out_frame);

/* The lists, in the order to apply them: views into library memory, valid until
 * vgl_frame_end. */
vgl_result vgl_frame_destroys_get(const vgl_frame* frame,
                                  const uint64_t** out_resources, uint32_t* out_count);
vgl_result vgl_frame_index_lists_get(const vgl_frame* frame,
                                     const vgl_index_list_data** out_index_lists,
                                     uint32_t* out_count);
vgl_result vgl_frame_meshes_get(const vgl_frame* frame,
                                const vgl_mesh_data** out_meshes, uint32_t* out_count);
vgl_result vgl_frame_textures_get(const vgl_frame* frame,
                                  const vgl_texture_data** out_textures, uint32_t* out_count);
vgl_result vgl_frame_draw_list_get(const vgl_frame* frame,
                                   const vgl_draw_item** out_items, uint32_t* out_count);
vgl_result vgl_frame_draw_layers_get(const vgl_frame* frame,
                                     const vgl_draw_layer** out_layers, uint32_t* out_count);

/* Optional: a handle the consumer wants back in later draw items, for example a
 * pointer to its own buffer object, to avoid a lookup per draw. */
vgl_result vgl_frame_resource_handle_set(vgl_frame* frame, uint64_t resource, uint64_t handle);

/* Optional: the consumer could not create a resource (for example, out of GPU memory). */
vgl_result vgl_frame_resource_failed(vgl_frame* frame, uint64_t resource, vgl_result reason);

vgl_result vgl_frame_end(vgl_frame* frame);
```

## 4. Resources

### 4.1 Kinds and identity

There are three kinds of resource:

| Kind | Contents | Shared |
|---|---|---|
| Mesh | A tile's vertices, and the samples it was built from (section 6) | No: one per tile and data source |
| Index list | The triangle list of one grid size | Yes: by every mesh of that grid size |
| Texture | One imagery tile, in a negotiated format (section 7) | Yes: by every tile drawn with that imagery tile, its own or an ancestor's |

Each resource has a 64-bit identifier, unique within the context and never reused. The consumer maps identifiers to its own objects, or sets a handle (section 3) that the core echoes in later draw items.

### 4.2 Resource lists

Each kind of resource has its own list, with its own data structure:

```c
typedef struct vgl_index_list_data
{
    uint64_t resource;
    const void* indices;             /* index_count indices of index_size bytes */
    VGL_POINTER_PADDING(indices_padding)
    uint32_t index_count;
    uint32_t index_size;             /* 2 or 4 */
} vgl_index_list_data;

typedef struct vgl_mesh_data
{
    uint64_t resource;
    uint64_t index_list;             /* the index list it is drawn with */
    const void* vertices;            /* vertex_count vertices of vertex_size bytes */
    VGL_POINTER_PADDING(vertices_padding)
    uint32_t vertex_count;
    uint32_t vertex_size;            /* VGL_TERRAIN_VERTEX_SIZE */
    vgl_tile_id tile;
    vgl_dvec3 centre;                /* ECEF origin of the vertex positions */
    double min_height;               /* the terrain's range; the skirts hang below it */
    double max_height;
    const void* samples;             /* sample_grid² samples of sample_size bytes */
    VGL_POINTER_PADDING(samples_padding)
    uint32_t sample_grid;
    uint32_t sample_size;            /* VGL_TERRAIN_SAMPLE_SIZE */
} vgl_mesh_data;

typedef struct vgl_texture_data
{
    uint64_t resource;
    vgl_texture_format format;
    uint32_t width;
    uint32_t height;
    uint32_t mip_count;
    const void* const* mip_data;     /* mip_count levels, largest first */
    VGL_POINTER_PADDING(mip_data_padding)
    const size_t* mip_sizes;
    VGL_POINTER_PADDING(mip_sizes_padding)
} vgl_texture_data;
```

- The consumer applies the lists in a fixed order: destroys, index lists, meshes, textures. Memory is therefore freed before anything new is created, and a mesh's index list exists before the mesh. Separate lists also spare C consumers a switch over event types.
- A mesh's index list is created in the same frame or an earlier one. If the consumer cannot create an index list, it cannot create the meshes that use it either, and reports both as failed.
- A resource appears in the draw list from the frame that offers it for creation on, and never after its destroy. The consumer therefore applies the lists before it draws, and reads the draw list and layers after its creates: they carry the handles set in the frame (`vgl_frame_resource_handle_set`), including those of resources created in it. A draw item whose mesh or index list the consumer could not create in that frame is skipped. Drawing what a frame creates means a region is never empty while its first meshes upload: a newly selected tile's placeholder, offered first (section 4.3), is drawn in the very frame that creates it.
- After `vgl_frame_end`, the core treats every create as done, unless the consumer called `vgl_frame_resource_failed`. A failed resource is offered again in a later frame, and the failure is logged.
- Destroying the context destroys none of the consumer's objects; the consumer frees them itself.
- Pointers in these structures are followed by `VGL_POINTER_PADDING`, so that every structure has the same layout, without implicit padding, on 32-bit and 64-bit targets (C API conventions, section 8.2).

### 4.3 Upload budget and the GPU budget

- **Upload budget.** A frame offers resources to create up to `upload_budget` bytes, so a large view change spreads its uploads over several frames instead of one long one. Placeholders come first, outside the budget: a few kilobytes each (design document, section 7.3). Then come the meshes of tiles that have nothing of their own to draw but a placeholder, so that a stream of finer data elsewhere cannot keep them waiting, and then the rest, coarsest tiles first.
- **GPU budget.** `vgl_context_create_info` has a `gpu_budget` (0 selects 512 MiB). The core adds up the sizes of the resources it has asked the consumer to create. While the total exceeds the budget, it destroys meshes and textures not drawn in the current frame, least recently drawn first. Meshes of selected tiles and of the coarser tiles waiting to replace them (design document, section 7.3), and the textures selected tiles want, are exempt even when they are not drawn yet: they are waiting for the rest of their region, and evicting them would keep it from ever arriving. Index lists are small, and stay until a reset. The consumer never decides what to evict; it only applies the destroy list.
- **No holes.** A region keeps what it drew last frame until all the resources that replace it are resident or created in the frame, the same rule selection follows for loading (design document, section 7.3); a tile drawn last frame whose mesh has since been replaced by a newer one of its own keeps drawing with that. A region that drew nothing last frame is drawn with its tiles' placeholders.

### 4.4 CPU copies and device loss

Once a mesh or texture has been uploaded, the core frees its CPU copy, and only its GPU copy counts, against the GPU budget. This is what keeps memory in check: a mesh of 129 × 129 vertices takes about 400 KB with its samples, so a view with 550 tiles would fill the default CPU budget with meshes alone.

The price is device loss. If the consumer loses its GPU objects (a lost Direct3D device, a destroyed OpenGL context, an Android app sent to the background), it calls:

```c
/* Forget every resource: the consumer has lost them all. They are rebuilt from the
 * decoded tiles and offered again for creation, within the upload budget. */
vgl_result vgl_context_resources_reset(vgl_context* context);
```

Rebuilding takes a few frames, during which coarser tiles are drawn, and longer if the decoded tiles were evicted too.

## 5. Draw list

```c
typedef struct vgl_tile_id
{
    uint32_t level;
    uint32_t x;
    uint32_t y;
    uint32_t reserved;
} vgl_tile_id;

typedef struct vgl_draw_layer
{
    uint64_t texture;          /* Resource. */
    uint64_t texture_handle;   /* As set by vgl_frame_resource_handle_set, or 0. */
    float uv_scale_offset[4];  /* Maps the mesh's texture coordinates into the texture,
                                  for a tile drawn with an ancestor's imagery. */
    float opacity;
    uint32_t reserved;
} vgl_draw_layer;

typedef struct vgl_draw_item
{
    vgl_tile_id tile;
    uint64_t mesh;
    uint64_t mesh_handle;
    uint64_t index_list;
    uint64_t index_list_handle;
    uint32_t index_count;
    uint32_t index_size;           /* 2 or 4, as in the index list */
    uint32_t first_layer;          /* the item's layers in the frame's layer list, */
    uint32_t layer_count;          /* bottom first */
    float model_view[16];          /* Mesh coordinates to camera space, column-major;
                                      composed in double, rounded at the end. */
    vgl_dvec3 centre;              /* ECEF origin of the mesh coordinates, for consumers
                                      that compose their own transforms. */
    double min_height;             /* the terrain's range */
    double max_height;
    float geoid_heights[4];        /* The geoid at the corners: north-west, north-east,
                                      south-west, south-east. */
    vgl_bool has_geoid;            /* VGL_FALSE without a geoid pack, or before it loads */
    uint32_t reserved;
} vgl_draw_item;
```

- **Transforms.** The core composes `view × translate(centre)` in double precision and rounds the result to `float`, so consumers get jitter-free matrices without doing any double-precision work. The projection stays with the consumer, since only the consumer knows its depth convention (section 8). An engine that composes transforms itself uses `centre`.
- **Order.** Items are sorted by distance from the camera, nearest first, which helps early depth rejection. Consumers may reorder them.
- **Layers.** The material model is the design's narrow one: a terrain tile with imagery layers blended bottom to top. An item's layers are `layer_count` entries of the frame's layer list (`vgl_frame_draw_layers_get`), from `first_layer`; an index rather than a pointer keeps the item free of padding. Each imagery pack gives a layer, from the lowest priority at the bottom to the highest at the top, with the deepest resident texture over the tile: its own imagery tile, or an ancestor's while its own is loading or where the pack has nothing finer. `uv_scale_offset` maps the mesh's texture coordinates into that texture: into the part of the ancestor the tile covers, and inside the texture's border (section 7). Layers blend by the texture's alpha times `opacity`, which the host sets for each imagery pack (`vgl_pack_opacity_set`); hidden layers, at opacity 0, are left out of the list, so `opacity` is always greater than 0. A tile with no imagery has no layers; backends then shade by height and normal. The OpenGL backend blends the top four layers of an item.
- **Mean sea level and the sea surface.** Vertex heights are above the ellipsoid. For heights above mean sea level, and for a sea surface over the ocean floor (design document, section 7.6), an item carries the geoid's height at the tile's four corners, sampled from the context's geoid pack at the corners themselves, so that neighbouring tiles share them. Consumers interpolate them bilinearly over the mesh's texture coordinates: a vertex's height above mean sea level is its height minus that value, and a sea surface lies at it, along the local vertical. Over a tile of a few degrees, as close views draw, the geoid barely varies, so the corners are enough; over a coarse tile seen from afar, the error of tens of metres does not show. Without a geoid pack, or before it has a tile there, `has_geoid` is `VGL_FALSE` and the heights are zero, which makes the ellipsoid sea level. A mesh built before the geoid loaded gets its corners when it does. A consumer that raises terrain to the sea surface tells the skirts by their height, below the mesh's `min_height`, raises them only as far as the mesh's lowest point, so that they still hang below the raised surface, and shades them as the edge above rather than as water.
- **Growth.** The frame's lists are arrays in the core's memory, so consumers step through them by the sizes of the structures in the header they were compiled against. To keep that safe as the structures grow, `vgl_frame_begin_info` has a field for each in which the consumer states that size: `draw_item_size`, `draw_layer_size`, `index_list_data_size`, `mesh_data_size` and `texture_data_size`, with 0 for the size in its header. The core writes each list at the stated stride: a consumer built against a later minor version, whose structures are larger, gets zeros in the fields the core does not know, and a later core writes only the fields an earlier consumer knows. Fields are only ever appended, and no stride below the 1.0 sizes is accepted.

## 6. Vertex and index formats

Meshes use the layout the mesh builder already produces (design document, section 7.3, "Tile meshes"), fixed for the major version and described by constants rather than a runtime query:

| Offset | Attribute | Format |
|---|---|---|
| 0 | Position relative to the tile's centre, along the ECEF axes | 3 × `float` |
| 12 | Height above the ellipsoid | `float` |
| 16 | Texture coordinates over the tile (*u* east, *v* south) | 2 × unsigned 16-bit normalized |
| 20 | Normal, octahedral encoding | 2 × signed 16-bit normalized |

The stride is 24 bytes. Every one of these formats exists in OpenGL ES 3.0 and Direct3D 11, and in recent classic Ogre releases as `VET_FLOAT3`, `VET_FLOAT1`, `VET_USHORT2_NORM` and `VET_SHORT2_NORM`, including Ogre 14 (design document, section 16, question 1).

A mesh is a square grid of *g* × *g* vertices, in rows from the north, with texture coordinates *i* / (*g* − 1) and *j* / (*g* − 1), followed by the 4 (*g* − 1) vertices of its skirts, which hang from the tile's edges with the texture coordinates of the edge vertices above them. Its vertex count, *g*² + 4 (*g* − 1), therefore gives *g*, which consumers that need the grid recover from it: the OpenGL backend's wireframe draws the cells' edges at multiples of 1 / (*g* − 1).

**Samples.** A mesh's grid may be coarser than the data it was built from, where the coarser surface lies within a pixel or so of it (design document, section 7.3). Its samples are that data at full resolution: `sample_grid` × `sample_grid` of them, in rows from the north, each from the west, at texture coordinates *i* / (`sample_grid` − 1) and *j* / (`sample_grid` − 1), so that every vertex of the grid lies on a sample, at a whole stride (`sample_grid` − 1) / (*g* − 1). Each sample is 8 bytes:

| Offset | Field | Format |
|---|---|---|
| 0 | Height above the ellipsoid | `float` |
| 4 | Normal, octahedral encoding | 2 × signed 16-bit normalized |

Consumers shade from the samples rather than from the vertices: height colours, contours, the boundary of a sea surface and lighting, interpolated bilinearly over the texture coordinates, keep the full detail however coarse the grid. The skirts' texture coordinates lie on the tile's edges, so they shade as the edge above them. A consumer that shades from the vertices sees coarser detail on coarse grids, but is otherwise correct. How a consumer stores the samples is its own choice: the OpenGL backend uploads them as they are, as a texture of two 32-bit unsigned integers per texel, and reads the height's bits and the normal's halves back in the shader.

Index lists are 16-bit when the mesh has at most 65,536 vertices (grids up to 254 × 254 with their skirts, which covers the 129-sample tiles of the test bake), and 32-bit above that; the index list's data says which. Triangles are counter-clockwise seen from outside the ellipsoid, in right-handed ECEF. A consumer whose camera space is left-handed, as is common with Direct3D, sees them clockwise and sets its culling mode to match; the backend knows its convention, so the data does not need to say.

## 7. Textures and format negotiation

The consumer states once, when its backend is created, which formats it can sample:

```c
typedef enum vgl_texture_format
{
    VGL_TEXTURE_FORMAT_RGBA8 = 1,       /* Always supported. */
    VGL_TEXTURE_FORMAT_RGBA8_SRGB = 2,
    VGL_TEXTURE_FORMAT_BC1 = 3,
    VGL_TEXTURE_FORMAT_BC7 = 4,
    VGL_TEXTURE_FORMAT_ETC2_RGB8 = 5,
    VGL_TEXTURE_FORMAT_ASTC_4X4 = 6,
    VGL_TEXTURE_FORMAT_MAX_ENUM = 0x7FFFFFFF
} vgl_texture_format;

vgl_result vgl_context_texture_formats_set(vgl_context* context,
                                           const vgl_texture_format* formats,
                                           uint32_t format_count);
```

For each imagery tile, the core picks the first of the consumer's formats it can produce, in the order the consumer listed them: the pack's own pre-encoded format if the consumer lists it (the baker can pre-encode BC1 or BC7, design document section 8.4), and otherwise RGBA8 or RGBA8_SRGB, decoded from JPEG or PNG. The two hold the same bytes, sRGB-encoded as imagery is; RGBA8_SRGB asks the consumer to sample them as sRGB. The compressed formats are later work that needs no interface change.

Texture data carries the format, the size, the mip level count and a pointer per mip level, largest first, rows from the north, four bytes per pixel without padding. A texture is the imagery tile with its border (pack format, section 2.4): 258 × 258 pixels for the default 256-pixel tiles, so not a power of two, which OpenGL ES 3.0 and Direct3D 11 sample with mipmaps. The mip chain goes down to one pixel. Each level is a 2 × 2 box filter of the one above, with colour weighted by alpha, so that pixels without data do not darken their neighbours. Consumers clamp texture coordinates to the edge: the border holds the neighbouring tiles' pixels, so filtering across a tile edge needs no wrap.

**Where the work happens.** The core keeps imagery tiles encoded, as read: a few kilobytes each, against about 350 KB decoded with mipmaps. When a selected tile wants a texture, a task decodes the tile with stb_image and builds the mip levels, which is also where they are generated, because OpenGL ES 3.0 cannot generate mipmaps for every format and because generating them on the render thread would cost frame time. The frame then offers the texture, within the upload budget and coarsest first like meshes, and frees the pixels once it is created. A texture destroyed under the GPU budget, or lost with the device, is decoded again from the cached tile when it is next wanted.

## 8. Depth conventions

The consumer owns the depth buffer, its clearing and the projection matrix, so it chooses the convention, and every backend supports all three:

| Convention | Projection | Depth buffer | Where |
|---|---|---|---|
| Logarithmic (the default) | The host's, conventional; its near and far planes do not matter | Any, cleared to 1, compare `LESS`; the shader writes depth from the camera distance | Everywhere, including OpenGL ES and macOS |
| Reversed-Z | The host's, reversed (near to 1, far to 0), ideally with an infinite far plane | 32-bit float, cleared to 0, compare `GREATER` | Direct3D 11; OpenGL 4.5, `ARB_clip_control`, or `EXT_clip_control` on OpenGL ES |
| Conventional | The host's | Any, cleared to 1, compare `LESS` | Small scenes only; z-fighting at planetary scale |

`vgl/render.h` names them, for every backend:

```c
typedef enum vgl_depth_convention
{
    VGL_DEPTH_CONVENTION_LOGARITHMIC = 0,
    VGL_DEPTH_CONVENTION_REVERSED_Z = 1,
    VGL_DEPTH_CONVENTION_CONVENTIONAL = 2,
    VGL_DEPTH_CONVENTION_MAX_ENUM = 0x7FFFFFFF
} vgl_depth_convention;

#define VGL_LOGARITHMIC_DEPTH_FAR_DEFAULT 1.0e8 /* metres */
```

The logarithmic convention is the zero value, and so the default, because it is the one that works on every device with an ordinary depth buffer. The backend states the convention when it is created, and fails if the device cannot do it: reversed-Z needs clip control under OpenGL, and the OpenGL backend sets the clip control depth mode while it draws, keeping the host's origin.

For the logarithmic convention, the host passes the far distance in each backend's draw parameters (`VGL_LOGARITHMIC_DEPTH_FAR_DEFAULT`, 100,000 km, when it passes none), so it knows the coefficient the shaders use, and the getting-started guides give the matching snippet in GLSL and HLSL, so that host geometry, such as an aircraft on the terrain, writes the same depths. The vertex shader sets the clip-space depth to 0, inside the clip volume of OpenGL and Direct3D wherever *w* is positive, so that the projection's near and far planes clip nothing in front of the camera, and triangles clip at the camera's own plane:

```glsl
// Vertex shader, with p the camera-space position:
v_log_depth = 1.0 - p.z;
gl_Position.z = 0.0;
// Fragment shader:
gl_FragDepth = log2(max(v_log_depth, 1.0)) * log_depth_coefficient * 0.5;
// with log_depth_coefficient = 2.0 / log2(far + 1.0)
```

Both the clip-space depth and the varying stay linear in clip space, so that a triangle that reaches behind the camera, such as a coarse tile's under a camera at the ground, clips and interpolates correctly. An earlier form set the clip-space depth to the logarithm per vertex, which put vertices behind the camera on the near plane and left the view below the horizon empty where such triangles cover it.

The distance along the view axis, rather than the clip-space *w*, keeps the convention working with orthographic projections. With a 24-bit depth buffer and the default far distance, the depth resolves about a millimetre at 1 km and a centimetre at 10 km.

## 9. Threading

- `vgl_context_frame_begin`, the frame functions and `vgl_frame_end` are in the **render thread** category (C API conventions, section 11): context-synchronized, and on the thread that owns the graphics device.
- They must not overlap with `vgl_context_update`, which is context-synchronized too. A host that updates on another thread than it renders must serialize the two. This keeps the MVP simple; a later version could let the update run while the previous frame is drawn, by double-buffering the draw list, without changing these declarations.
- The frame's lists belong to the context and keep their capacity from frame to frame, so frames allocate only while the lists grow, and not at all once they have reached the size of the view.

## 10. Fitting the consumers

| | Direct3D 11 / OpenGL backend | Ogre backend | Host renderer |
|---|---|---|---|
| Where the frame is | Inside `vgl_gl_backend_draw` / `vgl_d3d11_backend_draw`, called by the host in its render pass | In a `RenderQueueListener` or a custom `MovableObject`'s `_updateRenderQueue`, once per Ogre frame | Wherever the host draws |
| Destroy and create lists | Buffers and textures from a pool; a staging buffer per frame | `HardwareVertexBuffer`, `HardwareIndexBuffer` and `Texture` objects through Ogre's managers | Its own objects |
| Draw list | One draw call per item, with a per-item constant buffer or uniform block | A pool of renderables, one per item, added to the render queue. Each reports `model_view` with `getUseIdentityView` set, so Ogre multiplies only the projection and the precision survives. | Its own draws |
| Precision | `model_view` as is | `model_view` as is; an Ogre build with `OGRE_DOUBLE_PRECISION` is not needed | `model_view`, or its own composition from `centre` |
| State | Saves and restores what it changes (NFR-08), documented per backend | Ogre's pass state; nothing to restore | Its own |

The Ogre column follows Ogre 14 and its render systems (design document, section 16, question 1).

## 11. Not covered

- **Shaders and lighting.** Each backend's material and its parameters (sun direction, the atmosphere, the stars) belong to that backend, not to the interface (design document, section 7.6). `vgl_star` sits in `vgl/render.h` only so that the backends share one type for the stars a host gives them; the core does not use it.
- **Picking** (FR-07) uses the decoded tiles on the CPU and needs nothing from the GPU.
- **Several views**, such as shadow maps or stereo, would need one draw list per view; the frame API can take a view index later.
- **Overlap between update and draw** (section 9).

## 12. Decisions

All seven were accepted as proposed.

| # | Decision | Chosen | Alternative considered |
|---|---|---|---|
| 1 | How the core and a consumer talk | Pull: per-frame lists the consumer walks (section 2) | Push: a table of callbacks, as for I/O and tasks |
| 2 | CPU copies after upload | Freed; device loss is recovered with `vgl_context_resources_reset` (section 4.4) | Kept, for instant recovery, at about twice the memory |
| 3 | Who composes transforms | The core composes `float` model-view matrices in double precision; `centre` is there as well (section 5) | Only `centre`, with every consumer doing double-precision work itself |
| 4 | Who decides the depth convention | The consumer, from three that every backend supports (section 8) | The backend picks the best the device allows |
| 5 | Update and draw on different threads | Serialized by the host in the MVP (section 9) | Overlapping from the start, with a double-buffered draw list |
| 6 | Index width | 16-bit up to 65,536 vertices, 32-bit above (section 6) | Always 32-bit, simpler but larger |
| 7 | Mip levels | Generated by the core on task threads (section 7) | Generated by each backend on the GPU |

### Changes during implementation

Implementing the core side changed some details of the accepted proposal, without touching the seven decisions:

- One list per kind of resource replaced a single list of events with a type field (section 4.2). An event holding one pointer per kind needed implicit padding on 32-bit targets, which the C API conventions forbid.
- Draw items name their layers by index into a frame-wide list instead of a pointer, and say their index size (section 5), for the same reason and to spare a lookup.
- At first a resource was drawn only from the frame after the one that created it, so that a create the consumer reported as failed was never in the same frame's draw list. Draw items now draw resources created in their own frame, and consumers skip an item whose mesh or index list they could not create (section 4.2), so that a new region appears without a frame's delay.
- Meshes of selected tiles are exempt from GPU eviction (section 4.3); without that, a region waiting for its last tiles could evict the others forever.
- Frames allocate only while their lists grow (section 9), instead of never.

Implementing the OpenGL backend added what a consumer built on the public API needs, again without touching the seven decisions:

- `vgl_context_view_get`, so that a backend can use the projection the host already set; `vgl_context_allocator_get` and `vgl_context_log`, so that a backend in its own library allocates through the context's allocator and logs through its log (C API conventions, sections 10.1 and 13).
- The depth conventions became an enumeration in `vgl/render.h`, with the logarithmic one as the default (section 8).
- For the logarithmic convention, the host passes the far distance when it draws, instead of the frame reporting a coefficient: the host then knows it without asking, and it can change from frame to frame.
- Destroying a built-in backend resets the context's resources (`vgl_context_resources_reset`), so that a consumer created later receives every resource again.

Coarser meshes at globe scale added samples to meshes, without touching the decisions:

- A tile that can refine takes a coarser grid where the coarser surface stays within half its geometric error (design document, section 7.3), which cut the triangles of a view from orbit fiftyfold. Interpolated from fewer vertices, height colours, the sea's coastline and lighting lost their detail, so each mesh carries its full-resolution samples, appended to `vgl_mesh_data` (section 6). They are part of the mesh rather than a texture resource of their own: a mesh and its samples are created, counted and destroyed together, and each consumer stores them as suits it. Before version 1.0, `vgl_mesh_data` grew without a size field for the consumer to state, as draw items had; when the interface was frozen, every list of the frame got one (section 5).

Imagery filled in what sections 5 and 7 had left open, again without touching the decisions:

- Textures are shared: one per imagery tile and pack, drawn by every tile that uses it, rather than one per drawn tile (section 4.1).
- The core keeps imagery encoded and decodes it into a texture when one is wanted, so that a texture evicted from the GPU or lost with the device costs a decode, not a read (section 7).
- Textures that selected tiles want are exempt from GPU eviction, as their meshes are (section 4.3).
- The consumer's formats are kept in the order it listed them, so that it can prefer RGBA8_SRGB to RGBA8 or the other way round (section 7).
- Draw items carry the geoid at the tile's corners, appended to the item (section 5), so that consumers can show heights above mean sea level and draw the sea surface: the specification the design document had left to the first backend.
