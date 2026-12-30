# Release preparation

[Maintenance](README.md)

[Review roadmap](#release-review-roadmap) · [Release checklist](#release-checklist) · [Versioning](../doc/Development.md#versioning)

## Release review roadmap

Review one area at a time in the suggested order below.
Settle the public contracts and safety guarantees first so they guide simplification, documentation and performance work.
Keep findings and decisions in the review report. When assumptions, contracts, evidence or guidelines change, revisit only the conclusions they affect.

| # | Review | Focus |
|---|---|---|
| 1 | Public API consistency | Compare names, signatures, overloads, return types and ownership across related APIs. Flag surprising differences. |
| 2 | Lifetime and exception safety | Trace borrowed values, temporaries and callbacks across operations. Check invalidation, cleanup and observable state after failure. |
| 3 | Complexity and simplification | Identify redundant state, duplicated logic and unnecessary abstractions. Consider the cost to callers and maintainers. |
| 4 | Documentation | Check coverage, consistency and discoverability. Verify that examples use the recommended APIs and respect their contracts. |
| 5 | Performance | Identify unnecessary work, resource consumption and scaling problems. Assess complete operations and their costs to callers. Measure performance-sensitive trade-offs before accepting additional complexity. |
| 6 | Compatibility and release readiness | Assess source, behavioral, binary and build compatibility. Verify [supported environments, upgrades, release artifacts and independent consumers](#release-checklist). Resolve release blockers and document remaining limitations. |

## Assessing compatibility

Apply the [compatibility policy](../doc/Development.md#compatibility) and [versioning rules](../doc/Development.md#versioning) when classifying changes.

- Before 1.0, favor design corrections over compatibility. Keep compatibility aliases only for concrete migration needs.
- Investigate gaps before classifying undocumented interfaces as private.
- Assess source, behavioral, binary and build effects separately. Check overload resolution, constraints, defaults, exception specifications, lifetimes and silent changes to data interpretation, even in fixes.
- Avoid needless ABI changes. Weigh migration costs and prefer documented replacements and deprecation before removal. Consider builds that treat deprecation warnings as errors.
- If correctness conflicts with a public contract, prioritize correctness. Discuss alternatives, compatibility, migration and versioning with the maintainer before changing the contract. Never redefine valid usage as misuse to accommodate an implementation limitation.

## Release checklist

Distinguish development builds and prereleases from stable releases. Never replace a published release under the same version.
Before selecting the candidate, update the numeric `VERSION` in the top-level `project()` call.

1. Identify the candidate revision and the previous release used for comparison. [Assess changes](#assessing-compatibility) to public contracts and [requirements](../doc/Requirements.md) against the [compatibility policy](../doc/Development.md#compatibility).
2. [Build and test](../doc/Development.md#build-and-test) from a clean checkout. If distributing a source archive, verify its sources, build files and license and test the unpacked archive.
3. Check minimum and representative supported configurations. [Compile public headers independently](Testing.md#testing-public-headers).
   Record the [toolchain](Testing.md#checking-toolchain-versions), standard library, build-time and runtime libpq and [server versions](Testing.md#postgresql-version-coverage). Distinguish prerequisites, supported environments and actual test coverage.
4. [Install into a clean prefix](Testing.md#test-an-installation) and relocate it. Check the library, public and generated headers, license and dependency metadata.
   Build, link and run independent CMake and pkg-config consumers without relying on the source or build tree. Test [FetchContent](../doc/Installation.md#using-fetchcontent) pinned to the candidate's published commit hash.
5. Check the tag and release artifacts against the [version metadata](../doc/Development.md#versioning). Verify that CMake accepts compatible version requests and rejects incompatible ones.
6. Rebuild and run unchanged clients from the comparison release against the installed package. Include generic code and customizations.
   Check for silent changes in behavior or data interpretation. For intentional breaks, follow the [migration instructions](../doc/Migration.md) and verify the result.
7. Prepare version-specific release notes covering user-visible changes, fixes, deprecations, support changes, migration and rebuild steps, and known limitations.
8. Resolve defects affecting supported use, public contract violations and broken project packages before release.
   Settle API, ownership, compatibility and support decisions before 1.0 and confirm them for the 1.0 release.
9. For remaining regressions, limitations and verification gaps, base the release decision on the affected users, severity, available workarounds and uncertainty.
   Optional improvements and third-party packaging can wait. Record the decision and explain any accepted regressions, limitations or gaps in verification.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
