# Aurora owns a retained scene; no ECS

Aurora exposes a retained scene: a hierarchy of nodes with local transforms and typed components (mesh, material binding, light, camera), mutated by users through opaque handles. The renderer extracts draw data from this scene each frame. There is no ECS, and users are not required to maintain a separate scene representation.

The alternative was a renderer-only design where users own the scene and submit draw items. We chose a retained scene because the library is the product: one shared scene model lets the viewer, user applications, and future tools speak the same language. An ECS was rejected for v1.0 as machinery the rendering problem does not need; a lower-level submission path can be added later without breaking the scene API.
