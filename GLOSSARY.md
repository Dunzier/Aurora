# Aurora

Aurora is a modern real-time rendering engine built in this repository as an open-source, MIT-licensed product.

## Language

**Aurora**:
The real-time rendering engine this repository builds, shipped as a C++ library.

**Scene**:
The retained hierarchy of nodes owned by Aurora and rendered by it. Users build and mutate scenes through the public API.
_Avoid_: World, level

**Node**:
An element of a Scene with a parent, a local transform, and zero or more components.
_Avoid_: Entity, object

**Component**:
Typed data attached to a Node: a mesh, a material binding, a light, or a camera.
_Avoid_: Behavior, system

**Handle**:
An opaque, user-facing reference to an engine-owned object such as a node, mesh, material, or texture.
_Avoid_: Pointer, ID

**Frame graph**:
The per-frame declaration of passes and the resources they read and write. Aurora derives execution order and barriers from it.
_Avoid_: Render graph, pipeline

**Pass**:
A unit of work declared to the frame graph that reads and writes resources.
_Avoid_: Stage, job

**Transient resource**:
A resource whose lifetime is limited to one frame.
_Avoid_: Temporary buffer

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

**Smoke run**:
The non-interactive `aurora-smoke` executable. It opens a native window, initializes the engine, renders a fixed number of frames, resizes the window once, renders again, and completes a second initialize/shutdown cycle, reporting success through its exit code.
_Avoid_: Test app, demo

**Window**:
An operating-system window owned by the host application. The window helper creates it, pumps its events, reports resizes (including a zero size while minimized), sets its client size on request, and exposes its native handle; the engine renders into it but never creates it.
_Avoid_: Surface (the Vulkan presentation object), canvas
