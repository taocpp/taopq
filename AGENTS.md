# taoPQ agent instructions

taoPQ is a lightweight, modern C++ client library for PostgreSQL.
Preserve direct access to SQL and native PostgreSQL functionality.
Leave application policy and architecture to callers.

## Working with the Maintainer

- Leave files unchanged during reviews and design discussions unless
  explicitly asked to edit them. The report serves as the review record.
- Discuss significant design decisions, such as changes to public contracts
  or architecture, before implementation. Respect the agreed scope and
  leave deferred work for later.
- When asked to fix a problem, look for the same cause in related paths.
  Fix affected cases within scope and report any others separately.
- Suggest a concise commit message after implementation. Do not commit,
  push or modify GitHub resources unless explicitly requested.

## Priorities

1. Correctness under documented usage
2. Simple, safe, consistent and predictable APIs
3. Simple, readable and maintainable implementation
4. Efficiency
5. Additional functionality and convenience

Correctness is mandatory. Honor public contracts and explicit maintainer
decisions. Weigh preferences in priority order. Justify exceptions to that
order with evidence of the costs and benefits.

## Respect Users’ and Maintainers’ Time

- Consider who spends time learning, using, diagnosing, reviewing and
  changing a feature. Count repeated work and waiting, including builds
  and tests. Look for work that a design shifts to callers or maintainers.
- Spend time once to save recurring effort when the benefit justifies the
  ongoing cost. For example, a clear diagnostic can save every caller
  from tracing the same failure through the implementation.
- Make decisions and their consequences easy to find. In reviews, lead
  with what matters most and give enough evidence to act on it.

## Task instructions

Read and follow the relevant instructions before starting each task.
Combine them when a change spans several areas.

- [Development](agents/Development.md) for design, implementation,
  refactoring and code review.
- [Testing and verification](agents/Testing.md) for every change,
  including documentation, and for assessing test coverage.
- [Documentation and examples](agents/Documentation.md) when writing
  or reviewing documentation or examples.
- [Reviews](agents/Reviews.md) for focused reviews and release assessments.

Use the [maintenance notes](maintenance/README.md) for subsystem rationale,
specialized checks and release procedures.

## Documentation

- Check documentation with every change, including refactoring and changes
  to requirements, tests or tooling. Update all affected documentation,
  examples and comments in the same change, even when the API is unchanged.

## Compatibility

- Follow the [compatibility](doc/Development.md#compatibility) and
  [versioning](doc/Development.md#versioning) policies. Check for changes
  to public contracts even in fixes and documentation-only changes.

## Release Readiness

- Follow the [release checklist](maintenance/Release.md#release-checklist).
  Resolve blockers before release and record the release decision.
