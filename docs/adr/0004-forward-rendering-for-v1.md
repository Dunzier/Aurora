# Forward rendering for v1.0; clustering deferred

Aurora renders with a forward pipeline and a per-view light list, built on the frame graph. Clustered light culling, deferred shading, and visibility-buffer shading are out of scope for v1.0, though the frame graph is structured so clustering can be added later without changing material interfaces.

The baseline feature set does not require clustering, and shipping the pipeline end-to-end matters more than scaling to thousands of lights. Deferred shading was rejected for its bandwidth cost on modest GPUs and the larger material system it demands.
