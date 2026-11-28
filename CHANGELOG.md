# Changelog

All notable changes to vgl are documented in this file. The project follows
[Semantic Versioning](https://semver.org): within a major version, the C ABI stays compatible
(C API conventions, section 14), and breaking changes are listed here under **Breaking**.

The pack format has its own version number, independent of the library version.

## [Unreleased]

### Added

- Other planets, first step (design document, section 7.7): the context's reference ellipsoid
  and the range of its terrain's heights (`vgl_context_ellipsoid_get`,
  `vgl_context_height_range_get`, `vgl::context::ellipsoid_get` and `height_range_get`).
  Selection, horizon culling and picking bound terrain not loaded yet by the range the packs
  declare, instead of the Earth's heights, and the backends' atmosphere and clouds take the
  planet's size from the ellipsoid.
- Pack format 1.1: elevation and geoid packs record the range of their heights in the `LAYER`
  section, which the baker writes and `vgl-bake validate` checks. Packs of format 1.0 keep the
  Earth's range, and readers of 1.0 read packs of 1.1.
- The baker's `ellipsoid` setting bakes packs of other planets, such as a sphere for Mars, from
  sources in their own geographic coordinates.
- Terrain generators (`vgl_generator_pack_create`, `vgl_generator_interface`, and in C++
  `vgl::generator` and `vgl::pack::create_generated`): elevation tiles that the host's code
  computes on the task interface instead of reading them from a pack, such as a procedural
  planet, down to level 28. A generator's pack is a layer like an elevation pack. Each request
  has its samples' positions from the global grid, so shared edges get the same inputs, and
  beyond level 0 the parent's heights, so that a generator can add only the finer detail.
- An atmosphere per planet (`vgl_atmosphere`, `vgl_atmosphere_earth_get`,
  `vgl_gl_backend_atmosphere_set`, `vgl_d3d11_backend_atmosphere_set`,
  `vgl::ogre::globe::atmosphere_set`, `vgl::atmosphere_earth_get`): its height, scattering,
  haze, ozone or another absorber, and the sun's colour, in SI units, with the transmittance at
  the zenith computed from them. The Earth's stays the default, drawn exactly as before. The
  planet sample switches between an Earth-like, a dusty and a thick atmosphere with T.
- Surface materials (`vgl_material`, `vgl_materials_info`, `vgl_gl_backend_materials_set`,
  `vgl_d3d11_backend_materials_set`, `vgl::ogre::globe::materials_set`): terrain without
  imagery is coloured by up to eight materials, chosen by height and slope with soft edges and
  painted in order, each shaded up close by a tileable detail texture, mapped in three planar
  projections along the ECEF axes from offsets reduced in double precision, so that it runs on
  across tiles at any level. Without materials, the height colours show as before.
- The procedural planet sample (`samples/planet`, `vgl-planet`): a planet of 1,000 km radius
  whose terrain a noise generator fills down to samples 19 cm apart, with continents, ridged
  mountain ranges, and hills from smooth plains to rough country, flown around with the
  shared navigation and walked on with G, coloured by surface materials (sand, grass, upland,
  rock, scree and snow, with detail textures it makes), with a check that lands on the ground,
  and checks of the materials in every backend's sample. The samples'
  camera takes its planet's ellipsoid (`sample::camera::planet`), and the GLFW controls have a
  walking mode and the sample's own keys.

### Fixed

- The logarithmic depth convention clips triangles that reach behind the camera at its plane:
  every backend set the clip-space depth to a logarithm per vertex, which put vertices behind
  the camera on the near plane, and left the view below the horizon empty where a large
  triangle passed under a camera near the ground, as a coarse tile's does under a walker
  while finer ones load. The clip-space depth is now 0, and the depth written is unchanged
  (render interface, section 8, and its snippets for host geometry).
- Selection bounds every tile up to mean sea level at least, where a backend's sea surface
  raises it, so that the water just ahead of a camera above deep sea is not culled.

## [1.1.0] - 2026-11-28

### Added

- The brand assets (`docs/assets/brand`): the logo, wordmark, icon, favicons, share images and
  design tokens, with compact horizontal and stacked logos without the subtitle for small
  sizes, SVG and PNG (`tools/make_compact_logo.py`), in the README's header and on the project site, which takes the brand's colours
  and type, with a switch between its light and dark themes.
- The project site on GitHub Pages (`site/`, <https://3dgep.github.io/vgl/>): a landing page,
  the OpenGL sample as a live WebGL demo on the sample packs, and the API reference generated
  with Doxygen, deployed by `.github/workflows/pages.yml`. A service worker makes the demo
  cross-origin isolated, since Pages cannot send headers, and `tests/browser/page_check.mjs`
  takes `--url` to check a page another server serves.
- Touch controls in the OpenGL sample's web page, such as on a phone: two fingers pinch to zoom
  and twist to turn around the point between them, or tilt the view when both move up or down
  together, and the page turns off the browser's own gestures on the canvas. The shared
  navigation has the two-finger gesture (`touch_press`, `touch_move`), and the sample's check
  and the browser page check cover it.
- The vcpkg registry port and the ConanCenter recipe, ready to submit
  (`packaging/vcpkg-registry`, `packaging/conan-center`; `packaging/README.md`).

### Fixed

- The `vgl-defaults` pkg-config module's description names the disk cache, and the HTTP
  reader as optional.
- The clouds fade out as the camera comes down to their shell from above, from twenty texels
  of the coverage image above it to one (200 km to 10 km for the samples' image), and back in
  just below it, where every backend filled the view with white before, the shell's blurred
  texels seen up close.
- The interactive samples' panel, once closed, can be brought back without F1, as on a phone:
  a button "vgl (F1)" takes its place in the corner.
- Two fingers moving up or down tilt the view also when one starts before the other, as
  fingers usually do: the gesture waits for both, where the first to move decided alone and
  nearly always made it a pinch.

## [1.0.0] - 2026-10-19

The first release. vgl is a lightweight library for rendering a virtual globe inside an
existing application, behind a C API with a header-only C++ wrapper. The development history
before it is in the repository's commits.

### Runtime

- **Context** (`vgl/context.h`): packs of elevation, imagery and the geoid, loaded through the
  host's I/O interface and layered by priority; imagery layers whose opacity and priority the
  host changes at run time; tile selection by screen-space error with frustum and horizon
  culling; tile meshes with skirts, built on the host's task interface; CPU, GPU and upload
  budgets; height queries above the ellipsoid or mean sea level; picking
  (`vgl_context_ray_query`); screen projection (`vgl_view_project`); statistics; and the
  attribution of the data in view.
- **Render interface** (`vgl/render.h`, `docs/render-interface.md`): frames of resources and
  draw lists with double-precision, camera-relative transforms, for the built-in backends and
  for hosts with their own renderer. Logarithmic, reversed-Z and conventional depth.
- **Foundation and geodesy** (`vgl/foundation.h`, `vgl/geodesy.h`): host allocators, logging,
  I/O and tasks; WGS84 and other ellipsoids, geodetic and ECEF conversions, local ENU frames and
  the Earth rotation angle, tested against GeographicLib.
- **Defaults module** (`vgl/defaults.h`, `vgl::defaults`): a thread pool, a file reader, an
  optional HTTP reader on libcurl (`VGL_DEFAULTS_HTTP`, the browser's fetch on WebAssembly), and
  a disk cache that keeps packs seen once available offline.
- **Library rules:** no exceptions across the API, buildable without exceptions and RTTI, no
  global state, no threads or connections created by the core, and every allocation through
  the host's allocator.

### Backends

- **OpenGL / OpenGL ES** (`vgl/gl.h`, `vgl::gl`): OpenGL 3.3, OpenGL ES 3.0 and WebGL 2.
- **Direct3D 11** (`vgl/d3d11.h`, `vgl::d3d11`): feature level 11_0, with shaders compiled at
  build time.
- **Ogre** (`vgl/ogre.hpp`, `vgl::ogre`): classic Ogre 14 on its OpenGL 3+ and Direct3D 11
  render systems, on Windows and Linux.
- Every backend draws up to four imagery layers per tile, an optional sea surface at the
  geoid, an atmosphere (sky, limb glow and haze), the host's stars and a cloud shell, with
  debug views (wireframe, level colours, imagery source, height colours) and contour lines.

### Data and tools

- **Pack format 1.0** (`docs/pack-format.md`): sharded, range-readable tile packs for
  elevation, imagery and the geoid, readable from local disk or any web server with HTTP range
  requests.
- **Baker** (`vgl-bake`, Windows and Linux, on GDAL 3.7 or later): deterministic, parallel and
  resumable bakes of elevation (with datum conversion and sea blending) and imagery, plus
  `inspect`, `validate`, `query` and `check`, which checks a hosted pack as vgl and browsers
  read it.
- **Reference server** (`tools/server`): a Caddy configuration for serving packs, with the
  hosting guide (`docs/hosting.md`). The project hosts no data: consumers bake and host their
  own packs.

### Platforms, samples and packaging

- Windows 10, Linux, macOS 11 (universal), Android 7.0 (API 24, arm64), iOS 15 and WebAssembly
  with threads (Emscripten).
- Samples: OpenGL (also as a web page), Direct3D 11, Ogre, pure C and headless, with
  Google Earth style navigation, on small sample packs of Blue Marble, Sentinel-2 cloudless
  2016, Copernicus GLO-30, GEBCO and EGM2008 (`samples/data`).
- Release archives for Windows, Linux and macOS, shared and static; a vcpkg port and a Conan
  recipe (`packaging`); a CMake package (`find_package(vgl)`) and pkg-config files.
- Documentation: the design document and specifications in `docs`, and an integrator's guide
  in the [wiki](https://github.com/3dgep/vgl/wiki).

### Known limitations

- The Ogre backend's Vulkan render system, macOS and the mobile platforms come after version 1
  (design document, milestone M3b).
- Imagery is stored as JPEG or PNG; WebP and compressed GPU textures (BC1, BC7) are reserved in
  the pack format but not supported yet.
- The Android and iOS builds are built in CI, but not yet run on a device, emulator or
  simulator.
- The release archives leave out the HTTP reader, which needs libcurl: use vcpkg, Conan or a
  source build for it. The static Windows archive links only into Release builds.
