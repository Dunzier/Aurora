# Coding standards

Judgement calls for reviewers. Mechanical rules are enforced by the build,
[`scripts/check-format.sh`](scripts/check-format.sh), CTest (including the
validation-output check), and
[`tests/public_headers_test.cpp`](tests/public_headers_test.cpp); do not
restate them here. Project conventions, math, and layout live in
[README.md](README.md), [GLOSSARY.md](GLOSSARY.md), and [docs/adr/](docs/adr/).

## Documentation

- Describe what the code does at HEAD. Ticket status, "not implemented yet",
  and "stays red until #N lands" claims belong in the issue tracker; a doc that
  states a future state goes stale the moment the ticket lands.

## Tests

- Exercise the public seam (engine facade, window helper) and let the test read
  like the behaviour. Repeat explicit setup when it keeps the scenario
  readable; extract a helper only when the logic would drift between copies
  (platform waits, protocol helpers, colour checks).
- Real-platform behaviour gets a real-window test behind
  `AURORA_WINDOW_TESTS` when the environment supports it; headless unit tests
  remain the CI default.
- Acceptance checks poll for observable state (a pixel, a resize, a log line)
  and fail on validation output from every stream.

## Engine internals

- Vulkan resources use explicit create/destroy wrappers owned by one internal
  class (`Swapchain`, `VulkanSurface`); callers make the device idle before
  destroying or recreating.
- Platform headers and platform types stay in the platform backend or the
  surface module; public headers expose opaque handles only.

## Scope

- Change what the ticket asks. Extra coverage or hardening is a judgement
  call: keep it when it protects the new work, and say so in the commit message
  rather than silently expanding the diff.
