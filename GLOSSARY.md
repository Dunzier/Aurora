# Aurora

Aurora is a modern real-time rendering engine built in this repository as an open-source, MIT-licensed product.

## Language

**Aurora**:
The real-time rendering engine this repository builds, shipped as a C++ library.

**Launch**:
The moment the Aurora repository becomes public. Launch precedes the v1.0 release.
_Avoid_: Release, publication

**Release**:
The tagged source distribution published on GitHub, starting at `v1.0.0`. Aurora ships no prebuilt binaries.
_Avoid_: Build, binary

**Scene**:
The retained hierarchy of nodes owned by Aurora and rendered by it. Users build and mutate scenes through the public API.
_Avoid_: World, level

**Asset**:
A glTF 2.0.1 document (GLB or .gltf with sidecar resources) that the importer validates and turns into a Scene's nodes, Meshes, Materials, Textures, and Cameras.
_Avoid_: Model, file

**Node**:
An element of a Scene with a parent, a local transform, and zero or more components.
_Avoid_: Entity, object

**World transform**:
A Node's transform in Scene space, composed from its local transform and every parent's.
_Avoid_: Global transform, model matrix

**Component**:
Typed data attached to a Node: a mesh, a camera, or a light. A Material is not a component; each Primitive binds one.
_Avoid_: Behavior, system

**Mesh**:
An engine-owned geometry asset made of one or more Primitives. A Node references a Mesh through a mesh Component.
_Avoid_: Model, object

**Primitive**:
A drawable piece of a Mesh: a single geometry stream with exactly one Material bound to it.
_Avoid_: Submesh, draw call

**Material**:
The surface appearance bound to a Primitive: base color, the other metallic-roughness inputs, and the Textures they reference.
_Avoid_: Shader, surface

**Texture**:
An Image together with the Sampler state used to read it. Materials reference Textures.
_Avoid_: Map, material

**Image**:
Decoded pixel data owned by the engine and referenced by a Texture.
_Avoid_: Bitmap, picture

**Sampler**:
The filtering and wrapping state a Texture applies when reading its Image.
_Avoid_: Filter, state

**Camera**:
A Node component describing a view: projection parameters and the Node transform that positions it. A Scene names one active Camera.
_Avoid_: View, viewpoint

**Light**:
A Node component that illuminates the Scene. A Light has a colour and an intensity, and the Node transform orients it.
_Avoid_: Lamp, light source

**Directional light**:
A Light whose rays are parallel and reach the whole Scene from one direction; the Node's forward axis is that direction.
_Avoid_: Sun, infinite light

**Key light**:
The Directional light that provides a Scene's primary illumination. An imported Asset that defines no lights receives a key light from Aurora.
_Avoid_: Main light, default light

**Environment**:
The HDR image a Scene uses for image-based lighting and as its Skybox. A Scene names at most one.
_Avoid_: HDRI, skybox map

**Image-based lighting (IBL)**:
Illumination a Scene receives from its Environment, in diffuse and specular parts, added to the light from its Lights.
_Avoid_: Ambient light, reflection mapping

**Environment map**:
The prepared form of an Environment that the renderer samples for image-based light.
_Avoid_: Cubemap, env cube

**Irradiance map**:
The part of an Environment map that supplies diffuse image-based light.
_Avoid_: Diffuse map

**Prefiltered environment map**:
The part of an Environment map that supplies specular image-based light at each roughness.
_Avoid_: Specular map, PMREM

**BRDF LUT**:
The engine-wide lookup that weights specular image-based light by a Material's reflectivity and the viewing geometry.
_Avoid_: DFG LUT, BRDF texture

**Skybox**:
The visible rendering of a Scene's Environment behind its geometry.
_Avoid_: Background, sky

**Environment intensity**:
The Scene setting that scales an Environment's light and the Skybox, independently of Exposure.
_Avoid_: Exposure, brightness

**Exposure**:
The Scene setting that linearly scales the whole frame before Tone mapping.
_Avoid_: Brightness, environment intensity

**Tone mapping**:
The step that maps a Scene's linear radiance to displayable values.
_Avoid_: Color grading, gamma correction

**Bloom**:
The glow that bright parts of a Scene spread around themselves in the rendered image.
_Avoid_: Glare, halo, light bleed

**Anti-aliasing**:
The reduction of jagged edges where geometry meets other geometry or the background in the rendered image.
_Avoid_: Edge smoothing, filtering

**Multisampling (MSAA)**:
Anti-aliasing that tests several coverage positions within each pixel and combines them into one colour.
_Avoid_: Supersampling, FXAA, TAA

**Handle**:
An opaque, user-facing reference to an engine-owned object such as a node, mesh, material, or texture.
_Avoid_: Pointer, ID

**Source compatibility**:
The v1.0 promise that code compiled against one 1.x release keeps compiling against later 1.x releases; removing or changing public API requires 2.0. No ABI (binary) compatibility is promised (ADR-0012).
_Avoid_: ABI stability, binary compatibility

**Frame graph**:
The per-frame declaration of passes and the resources they read and write. Aurora derives execution order and barriers from it.
_Avoid_: Render graph, pipeline

**Pass**:
A unit of work declared to the frame graph that reads and writes resources.
_Avoid_: Stage, job

**Transient resource**:
A resource whose lifetime is limited to one frame.
_Avoid_: Temporary buffer

**Shadow map**:
A depth image rendered from a Light's point of view, sampled while shading to decide whether a surface is visible from the light.
_Avoid_: Depth map, shadow texture

**Cascade**:
One depth range of the view frustum with its own Shadow map. Nearer cascades receive a larger share of the shadow resolution.
_Avoid_: Split, slice

**Cascaded shadow map (CSM)**:
The set of Shadow maps, one per Cascade, that shadows a Directional light across the view distance.
_Avoid_: Shadow cascade

**Cascade split**:
The view-depth distance that separates one Cascade from the next.
_Avoid_: Split distance, cascade boundary

**Shadow distance**:
The view distance covered by a Cascaded shadow map; geometry beyond it is not shadowed.
_Avoid_: Shadow far, shadow range

**Shadow caster**:
A Node whose Mesh renders into a Shadow map.
_Avoid_: Shadow object, cast node

**GPU time**:
The time the GPU spends executing a frame or one of its Passes, measured by timestamp queries.
_Avoid_: Frame time, render time

**Device**:
The Vulkan physical device Aurora selects during initialization and renders with. Its type distinguishes discrete, integrated, virtual, and CPU devices; Aurora prefers a discrete device when one satisfies the requirements.
_Avoid_: Adapter, card

**Swapchain**:
The set of images Aurora acquires, renders into, and presents in rotation. FIFO presentation paces the frame loop to the display.
_Avoid_: Back buffer, framebuffer

**Minimized**:
A window state with no drawable client area. The Window reports a zero size, and the engine pauses rendering until a non-zero size arrives.
_Avoid_: Iconic, hidden

**Viewer**:
The reference application that links Aurora and renders scenes through it. It is a consumer of the engine, not part of the engine itself.
_Avoid_: Demo app, editor

**Orbit**:
The Viewer's motion that turns the active Camera about a fixed vertical axis through the point it looks at. It is on by default for the Showcase and optional for a supplied Scene.
_Avoid_: Pan, spin, tumble

**Showcase**:
The generated Scene the Viewer presents with no arguments: a floor and four spheres spanning the metallic-roughness range, paired with the bundled Environment and its tuned Exposure, Environment intensity, Environment rotation, and Bloom, and orbited by default.
_Avoid_: Demo scene, sample scene

**Smoke run**:
The non-interactive `aurora-smoke` executable. It opens a native window, initializes the engine, loads a Scene, renders a fixed number of frames, drives a resize burst, reports the zero size a minimized window has and renders through it, restores the size, renders again, and completes a second initialize/load/render/shutdown cycle, reporting success through its exit code.
_Avoid_: Test app, demo

**Window**:
An operating-system window owned by the host application. The window helper creates it, pumps its events, reports resizes (including a zero size while minimized), sets its client size on request, and exposes its native handle; the engine renders into it but never creates it.
_Avoid_: Surface (the Vulkan presentation object), canvas
