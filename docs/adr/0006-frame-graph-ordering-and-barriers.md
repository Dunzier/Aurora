# The frame graph owns pass ordering and barriers; aliasing and async are deferred

Aurora's frame graph is the per-frame scheduler. Passes declare the resources they read and write; the frame graph derives execution order and inserts barriers automatically. It is internal to the engine in v1.0; users do not declare passes. Transient memory aliasing, async compute, and multi-queue overlap are out of scope for v1.0.

The alternative was a full scheduler with aliasing and queue overlap. We rejected it because the v1.0 feature set has no meaningful per-frame compute work to overlap, and aliasing is a memory optimization the baseline does not need. The cost is that the resource model must be structured so aliasing can be added later without rewriting passes; we will revisit if profiling shows idle queues or memory pressure.

Passes may also open their own dynamic-rendering scopes when the graph's single color/depth attachment model does not fit, as the shadow pass does to render one cascaded shadow-map array layer per scope. The graph still owns the pass's ordering and the image's barriers; only the attachment plumbing moves into the pass. This is an internal escape hatch, not a stable API for users.
