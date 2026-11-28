# The product is an embeddable library with a reference viewer

Aurora ships as a C++ engine library plus a thin reference viewer application. The library is the product; the viewer proves the integration and gives people something to run. An editor is out of scope for v1.0.

This makes the public API the primary design surface: users embed Aurora in their own applications rather than adopting a full engine and its toolchain. Every feature decision must be expressible through that API without requiring the viewer.
