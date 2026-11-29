#pragma once

#include <aurora/math.hpp>
#include <aurora/scene.hpp>
#include <aurora/window.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace aurora {

namespace asset {
struct FloatImage;
struct LoadedScene;
}  // namespace asset

namespace detail {
class SceneStore;

// The per-frame Scene settings the backend renders with. The engine fills
// this from the Scene's CPU state before rendering.
struct SceneRenderSettings {
    float exposure = 1.0f;
    float environment_intensity = 1.0f;
    float environment_rotation = 0.0f;
    float bloom_intensity = 0.0f;
};
}  // namespace detail

// Outcome of an engine lifecycle call. Operational failures are reported as
// statuses with a descriptive error string rather than signalled as exceptions.
// IoError marks a filesystem failure and AssetError a malformed or unsupported
// asset; both carry the detail in the error string.
enum class EngineStatus {
    Ok,
    InvalidArgument,
    NotInitialized,
    AlreadyInitialized,
    UnsupportedPlatform,
    VulkanError,
    IoError,
    AssetError,
};

[[nodiscard]] std::string_view to_string(EngineStatus status) noexcept;

// The kind of Vulkan physical device the engine selected.
enum class DeviceType {
    Other,
    IntegratedGpu,
    DiscreteGpu,
    VirtualGpu,
    Cpu,
};

[[nodiscard]] std::string_view to_string(DeviceType type) noexcept;

// The Vulkan physical device selected during initialization. The name and
// type are reported so hosts can log or display the active device.
struct DeviceInfo {
    std::string name;
    DeviceType type = DeviceType::Other;
    std::uint32_t vendor_id = 0;
    std::uint32_t device_id = 0;
};

// The GPU time one frame's pass spent, averaged over recent frames. `name` is
// the pass's stable label: "clear" for a frame without a scene, "shadow" for
// the cascaded shadow pass, "skybox" for a Scene's Skybox, "opaque" for the
// scene shading pass, "resolve" for resolving the multisampled scene image to
// the single-sample HDR image (only while multisampling), "bloom" for the
// bloom mip chain, and "tonemap" for the pass that resolves the scene to the
// swapchain.
struct GpuPassTiming {
    std::string name;
    double milliseconds = 0.0;
};

// The engine's GPU timing snapshot: the arithmetic mean of the total frame GPU
// time and each pass's time over the last 60 completed frames. `passes` keeps
// the order in which the passes first ran within that window, and each pass
// averages over the frames that recorded it. `available` is false when the
// queue family cannot timestamp GPU work or before the first frame's results
// have been read.
struct GpuTiming {
    bool available = false;
    double total_milliseconds = 0.0;
    std::vector<GpuPassTiming> passes;
};

// Everything the engine needs to initialize: the host-owned window to render
// into and its current client-area size. The window and its platform
// connection must stay valid until shutdown.
struct EngineDesc {
    NativeWindowHandle window;
    WindowSize size;
};

// The Aurora engine. Hosts own the Window; the engine creates the Vulkan
// objects that render into it.
//
// The lifecycle is create -> initialize -> (render_frame | render_scene |
// resize)* -> shutdown. Calls that return an EngineStatus fill `error` with a
// human-readable message on failure. A frame that fails stops rendering: later
// frames return the same VulkanError until shutdown, because the engine does not
// recover a lost device or an inconsistent swapchain. shutdown is idempotent,
// so hosts may call it after a failed initialize and more than once on the
// normal path. After shutdown the engine may be initialized again, which
// creates fresh Vulkan objects for the same or a different window.
//
// Scene settings — Exposure, Bloom intensity, Environment, and Environment
// intensity and rotation — belong to one Scene. The MSAA sample count is engine
// state and persists across shutdown.
//
// Every call that takes `error` clears it first and leaves it empty on success.
//
// The engine is single-threaded: call its functions from the thread that owns
// the window's platform connection.
//
// Vulkan types never appear in this interface.
class Engine {
public:
    Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    virtual ~Engine();

    // Creates an uninitialized engine. Returns nullptr and fills `error` when
    // no engine backend exists on this platform.
    [[nodiscard]] static std::unique_ptr<Engine> create(std::string& error);

    // Creates the Vulkan instance, surface, device, and graphics/present
    // queue. On failure the engine releases anything it created and remains
    // uninitialized. A loader older than Vulkan 1.3, or a device that lacks the
    // required 1.3 features, returns VulkanError with a descriptive message
    // before any frame is rendered; Windows also reports a missing loader this
    // way.
    [[nodiscard]] virtual EngineStatus initialize(const EngineDesc& desc, std::string& error) = 0;

    // Renders one frame: acquires a swapchain image, clears it, and presents
    // it. FIFO presentation paces the loop. Out-of-date and suboptimal results
    // are handled by recreating the swapchain. While the window is minimized
    // this does nothing and returns Ok, unless an earlier frame failed; a
    // latched failure is returned even while minimized. A Vulkan failure
    // returns a descriptive VulkanError and stops rendering: every later frame
    // returns that same failure until shutdown and initialize, so hosts
    // restart a failed engine.
    [[nodiscard]] virtual EngineStatus render_frame(std::string& error) = 0;

    // Tells the engine that the window's client area changed size. A zero size
    // means the window is minimized: the engine pauses rendering until a
    // non-zero size arrives, then recreates the swapchain before the next
    // frame. A negative dimension is invalid and returns InvalidArgument.
    [[nodiscard]] virtual EngineStatus resize(WindowSize size, std::string& error) = 0;

    // Sets the number of samples the scene path renders with. Accepted values
    // are 1, 2, 4, and 8; any other value returns InvalidArgument. The
    // setting is engine state, so it is legal before initialize and persists
    // across shutdown. The default is 4. The count is clamped to what the
    // device supports for the scene colour and depth targets, so an
    // unsupported request falls back to the highest supported count at or
    // below it; devices without multisampled rendering fall back to 1.
    //
    // While initialized, a change recreates the multisampled colour and depth
    // targets, the single-sample HDR image, and the affected pipelines before
    // the next frame; the device is made idle first. A failed recreation
    // returns VulkanError and stops rendering until shutdown and initialize.
    // While the window is minimized or its surface has no drawable area there
    // is no frame to prepare, so the change waits for the swapchain recreation
    // that follows the next restore.
    //
    // With more than one sample, the Skybox and opaque passes render into a
    // multisampled R16G16B16A16_SFLOAT colour image and multisampled depth,
    // and a resolve pass resolves them into the single-sample HDR image that
    // tone mapping consumes. The shadow pass stays single-sample. At one
    // sample the scene renders directly into the HDR image and no resolve
    // runs.
    [[nodiscard]] virtual EngineStatus set_msaa_samples(std::uint32_t samples, std::string& error);

    // The sample count the scene path renders with: the configured value
    // before initialize, and the requested value clamped to the device's
    // supported count afterwards. A change made while the surface had no
    // drawable area is not reported until it is applied.
    [[nodiscard]] virtual std::uint32_t msaa_samples() const noexcept;

    // Renders one imported scene: draws the scene's Environment behind its
    // meshes when one is attached, draws the meshes with the active camera
    // into an HDR target, builds the Scene's bloom from the resolved image,
    // applies the scene's exposure and the ACES tone-mapping curve to the
    // swapchain, and presents. While multisampling, the Skybox and meshes
    // render into a multisampled image that is resolved into the HDR target
    // first. It follows the same acquire/present, resize, minimize, and
    // failure behaviour as render_frame. It requires an initialized engine
    // (NotInitialized otherwise), and the scene must belong to this engine
    // (InvalidArgument otherwise); a scene without an active camera renders
    // only the clear colour.
    [[nodiscard]] virtual EngineStatus render_scene(SceneHandle scene, std::string& error);

    // Scene creation is CPU-side and legal before initialize. Each call
    // assigns a fresh scene ID; IDs are never reused.
    [[nodiscard]] virtual EngineStatus create_scene(SceneHandle& scene, std::string& error);

    // Releases a scene and makes its scene, node, mesh, and Environment handles
    // invalid. Legal before initialize and after initialize.
    [[nodiscard]] virtual EngineStatus destroy_scene(SceneHandle scene, std::string& error);

    // Sets the Scene's exposure: a finite, positive scale applied to the linear
    // scene image before tone mapping. The default is 1.0. Exposure is CPU-side
    // scene state, so it is legal before initialize; invalid, stale, and
    // foreign scene handles return InvalidArgument.
    [[nodiscard]] virtual EngineStatus set_scene_exposure(SceneHandle scene, float exposure,
                                                          std::string& error);

    // Sets the Scene's bloom intensity: a finite, non-negative scale applied to
    // the bloom the scene's bright highlights spread around themselves. The
    // default is 0, which leaves the tone-mapped image unchanged. It is CPU-side
    // scene state, so it is legal before initialize; invalid, stale, and foreign
    // scene handles return InvalidArgument. The threshold and radius of the
    // bloom are fixed engine constants.
    [[nodiscard]] virtual EngineStatus set_scene_bloom_intensity(SceneHandle scene, float intensity,
                                                                 std::string& error);

    // Loads a Radiance .hdr Environment for the Scene, replacing any Environment
    // already attached. Requires an initialized engine. Returns IoError for
    // filesystem failures and AssetError for malformed or unsupported images;
    // a failed replacement leaves the previous Environment attached and the
    // output handle invalid. On success the handle refers to the new
    // Environment, any previous Environment handle is stale, and the Scene's
    // Exposure, Environment intensity, and Environment rotation keep their
    // values. Loading prepares the image-based-lighting maps on the GPU and
    // blocks until they are ready.
    [[nodiscard]] virtual EngineStatus load_environment(SceneHandle scene, std::string_view path,
                                                        EnvironmentHandle& environment,
                                                        std::string& error);

    // Detaches the Scene's Environment and releases its GPU resources. A Scene
    // without an Environment returns Ok. Legal before initialize.
    [[nodiscard]] virtual EngineStatus clear_scene_environment(SceneHandle scene,
                                                               std::string& error);

    // The Scene's Environment, or an invalid handle when none is attached or
    // the scene handle is invalid.
    [[nodiscard]] virtual EnvironmentHandle environment(SceneHandle scene) const noexcept;

    // Sets the Scene's Environment intensity: a finite, non-negative scale for
    // image-based light and the Skybox. The default is 1.0. It is CPU-side
    // scene state, so it is legal before initialize, persists across
    // Environment replacement, and is stored with no Environment attached.
    [[nodiscard]] virtual EngineStatus
    set_scene_environment_intensity(SceneHandle scene, float intensity, std::string& error);

    // Sets the Scene's Environment rotation about +Y in radians: any finite
    // value. The default is 0. Like intensity it is CPU-side scene state, so it
    // is legal before initialize and persists across replacement and clear.
    [[nodiscard]] virtual EngineStatus
    set_scene_environment_rotation(SceneHandle scene, float rotation, std::string& error);

    // Loads a .gltf or .glb asset synchronously and adopts its default scene.
    // Requires an initialized engine. Returns IoError for filesystem failures
    // and AssetError for malformed or unsupported assets; a failed load leaves
    // the output handle invalid and allocates no scene.
    [[nodiscard]] virtual EngineStatus load_scene(std::string_view path, SceneHandle& scene,
                                                  std::string& error);

    // Creates a node under `parent`, or at the scene root when `parent` is
    // invalid. The new node handle is filled on success and cleared on failure.
    // This is CPU-side scene state, so it is legal before initialize.
    [[nodiscard]] virtual EngineStatus create_node(SceneHandle scene, NodeHandle parent,
                                                   NodeHandle& node, std::string& error);

    // Assigns a node's local TRS transform. Parent and child transforms compose
    // as parent * child. This is CPU-side scene state, so it is legal before
    // initialize; invalid, stale, and foreign node handles return
    // InvalidArgument.
    [[nodiscard]] virtual EngineStatus set_node_transform(SceneHandle scene, NodeHandle node,
                                                          const Transform& transform,
                                                          std::string& error);

    // Writes the node's world transform, composed from its parent chain. This
    // is CPU-side scene state, so it is legal before initialize; invalid,
    // stale, and foreign node handles return InvalidArgument.
    [[nodiscard]] virtual EngineStatus node_world_transform(SceneHandle scene, NodeHandle node,
                                                            Transform& transform,
                                                            std::string& error);

    // Assigns a node's world transform, recomputing its local TRS from the
    // parent chain so later parent changes still compose. The local TRS is the
    // T * R * S decomposition of the parent-relative matrix, so it is
    // approximate when a parent combines non-uniform scale with a rotated
    // child. Legal before initialize; invalid, stale, and foreign node handles
    // return InvalidArgument.
    [[nodiscard]] virtual EngineStatus set_node_world_transform(SceneHandle scene, NodeHandle node,
                                                                const Transform& transform,
                                                                std::string& error);

    // Attaches an imported mesh to a node, replacing any mesh already there.
    // Meshes and nodes must belong to the same scene. This is CPU-side scene
    // state, so it is legal before initialize.
    [[nodiscard]] virtual EngineStatus attach_mesh(SceneHandle scene, NodeHandle node,
                                                   MeshHandle mesh, std::string& error);

    // Attaches a directional light to a node, replacing any light already
    // there. Legal before initialize. Negative or non-finite intensity is
    // invalid.
    [[nodiscard]] virtual EngineStatus set_node_light(SceneHandle scene, NodeHandle node,
                                                      const DirectionalLight& light,
                                                      std::string& error);

    // Removes a node's light. A valid node without a light returns Ok. This is
    // CPU-side scene state, so it is legal before initialize.
    [[nodiscard]] virtual EngineStatus clear_node_light(SceneHandle scene, NodeHandle node,
                                                        std::string& error);

    // Every light-bearing node in node order. Invalid scenes return an empty
    // list. The returned vector is newly allocated.
    [[nodiscard]] virtual std::vector<NodeHandle> lights(SceneHandle scene) const;

    // Every mesh imported into the scene, including meshes no node uses yet.
    // Invalid scenes return an empty list. The returned vector is newly
    // allocated.
    [[nodiscard]] virtual std::vector<MeshHandle> meshes(SceneHandle scene) const;

    // The scene's active camera node, or an invalid handle when it has none or
    // the scene handle is invalid.
    [[nodiscard]] virtual NodeHandle active_camera(SceneHandle scene) const noexcept;

    // Releases every Vulkan object and every scene. Safe before initialize and
    // safe to call more than once. Scene, node, mesh, and Environment handles
    // become invalid.
    void shutdown() noexcept;

    // The device selected by initialize; empty until initialization succeeds.
    [[nodiscard]] virtual const DeviceInfo& device() const noexcept = 0;

    // The latest GPU timing snapshot. Timestamps are read only after the
    // frame's fence has signalled, so this never stalls the GPU; a snapshot
    // may still lag the frame that was just submitted.
    [[nodiscard]] virtual const GpuTiming& gpu_timing() const noexcept;

private:
    // Backend hooks. The CPU scene store stays private so consumers only see
    // opaque handles and the scene operations above.
    [[nodiscard]] virtual bool is_initialized() const noexcept;
    [[nodiscard]] virtual EngineStatus
    upload_scene(std::uint64_t scene_id, const asset::LoadedScene& scene, std::string& error);
    // Prepares an Environment's GPU maps. The previous Environment, if any,
    // stays intact when this fails.
    [[nodiscard]] virtual EngineStatus
    upload_environment(std::uint64_t scene_id, const asset::FloatImage& image, std::string& error);
    virtual void release_environment(std::uint64_t scene_id) noexcept;
    virtual void release_scene(std::uint64_t scene_id) noexcept;
    [[nodiscard]] virtual EngineStatus
    render_scene_data(std::uint64_t scene_id, const asset::LoadedScene& scene,
                      const detail::SceneRenderSettings& settings, std::string& error);
    virtual void shutdown_impl() noexcept;

    void release_all_scenes() noexcept;

    std::unique_ptr<detail::SceneStore> scenes_;
};

}  // namespace aurora
