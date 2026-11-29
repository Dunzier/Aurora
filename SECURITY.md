# Security policy

## Supported versions

Aurora is pre-1.0. Security fixes land on `main` and in the latest released version. Older 0.x versions may not receive fixes.

## Reporting a vulnerability

Please do **not** open a public issue for a security problem. Report it privately through GitHub's private vulnerability reporting:

1. Open the repository's **Security** tab.
2. Choose **Report a vulnerability**.
3. Describe the issue in the private advisory form.

The direct link is <https://github.com/Dunzier/Aurora/security/advisories/new>.

A useful report includes:

- the affected commit or version, platform, and GPU/driver;
- a minimal scene, asset, or command line that reproduces the problem;
- what you expected and what happened, including any Vulkan validation output or crash text;
- the impact you believe the issue has.

## Scope

This policy covers Aurora's engine and Viewer code, the asset importer and its PNG, baseline JPEG, Radiance HDR, JSON, and GLB parsing, and the build and CI scripts. Vulnerabilities in the Vulkan driver, the Vulkan loader, the operating system, or third-party sample assets should be reported to the corresponding upstream project; committed sample assets are data, not linked code, and their provenance is recorded in [assets/ATTRIBUTION.md](assets/ATTRIBUTION.md).

## Disclosure

Reports are reviewed and investigated on a best-effort basis. Please give a reasonable amount of time for a fix before public disclosure, and say whether you would like to be credited in the advisory.
