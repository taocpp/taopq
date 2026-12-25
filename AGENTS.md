# taoPQ Development Guidelines

taoPQ is a lightweight, modern C++ client library for PostgreSQL.
Its goal is to provide a simple, safe and predictable C++ interface
to PostgreSQL while retaining access to its native functionality.

## Priorities

When evaluating competing design and implementation choices,
apply the following priorities in order.

1. Correctness
2. Simple, safe, consistent and predictable APIs
3. Simple and straightforward design and implementation
4. Functionality
5. Readability and maintainability
6. Performance

Higher priorities take precedence over lower priorities.
Every additional abstraction, optimization and feature should justify
the complexity it introduces.

## Correctness

- Avoid undefined behavior, resource leaks and dangling references.
- Establish clear ownership and lifetime semantics.
- When reviewing ownership, distinguish invalidation caused by
  the library itself from invalidation caused by callers violating
  reasonable, documented lifetime requirements.
- Prefer RAII and value semantics where appropriate.
- Preserve invariants, including during exception handling.
- Provide the strong exception guarantee where practical.
- Reject invalid operations at compile time where practical.
- Handle errors explicitly and predictably.
- Avoid silent data loss, truncation and unintended conversions.
- Respect PostgreSQL and libpq semantics.

## Defensive Programming

- Guarantee correctness under documented usage.
- Follow conventional C++ ownership, lifetime and invalidation rules.
- Prefer borrowing for the duration of a call and ownership when
  data must be retained.
- Set reasonable preconditions and document them clearly.
- Assume callers respect documented borrowing, lifetime, aliasing,
  callback and thread-safety requirements.
- Prevent common and realistic misuse where doing so is
  straightforward and proportionate.
- Prefer detecting and reporting misuse over accommodating it
  when detection is straightforward, reliable and inexpensive.
- Prefer checks that use existing state and preserve natural
  ownership semantics, exception guarantees and API usability.
- Use appropriate compile-time diagnostics, exceptions or assertions.
  Consider debug assertions for precondition violations that do not
  warrant runtime checks in release builds.
- A documented precondition can remain the caller's responsibility
  even when the library provides diagnostics for its violation.
- Avoid additional allocations, copies, synchronization, abstractions
  or API restrictions solely to accommodate unusual misuse.
- Assess the total cost of detection, including additional state,
  implementation complexity, runtime overhead, compilation and
  maintenance costs, and effects on the public API.

## API Design

- Make interfaces easy to use correctly and difficult to misuse.
- Follow established C++ conventions.
- Keep related interfaces consistent.
- Minimize surprising behavior and implicit lifetime dependencies.
- Keep implementation details out of the public API.
- Introduce customization points only for concrete use cases.
- Consider the impact on users and their existing code.

## Design and Implementation

- Prefer the simplest solution that satisfies the requirements.
- Avoid unnecessary abstractions and speculative generalization.
- Avoid cleverness when straightforward code is sufficient.
- Prefer standard C++ facilities and idioms.
- Use the project's supported C++ standard.
- Keep dependencies minimal.
- Preserve the lightweight, PostgreSQL-specific nature of taoPQ.
- Follow the existing coding style and project conventions.
- Keep changes focused on the task at hand.

## Functionality

- Prioritize existing functionality and its correctness.
- Evaluate new features against their complexity and maintenance cost.
- Avoid adding functionality without a concrete use case.
- Prefer composable facilities over specialized convenience APIs
  when they provide comparable usability.

## Readability and Maintainability

- Use clear and consistent names.
- Keep responsibilities and invariants easy to understand.
- Avoid unnecessary duplication.
- Prefer self-explanatory code.
- Use comments to explain non-obvious decisions, constraints and
  invariants.
- Remove obsolete workarounds when they are no longer required.

## Performance

- Write naturally efficient code.
- Choose appropriate algorithms and data structures.
- Avoid unnecessary allocations, copies and database round trips
  when doing so is straightforward.
- Measure before introducing performance-driven complexity.
- Preserve correctness, safety and simplicity when optimizing.

## Testing and Documentation

- Include regression tests for bug fixes.
- Include appropriate tests for new functionality.
- Cover relevant failure paths and boundary conditions.
- Use compile-time tests for compile-time guarantees.
- Use PostgreSQL integration tests when database behavior matters.
- Compare static analysis findings against the existing baseline
  and report new findings separately.
- Update documentation alongside changes to public behavior.
- Document ownership, lifetimes, exception guarantees and limitations.
- State explicitly whether APIs borrow, copy or consume their arguments.
- Follow the development and testing instructions in
  [doc/Development.md](doc/Development.md).

## Compatibility

Before version 1.0, prefer correcting design and API issues over
preserving backwards compatibility.

From version 1.0 onwards, preserve documented public API and
behavioral compatibility within a major release.

Implementation details in `tao::pq::internal` are excluded from
compatibility guarantees.

## Working with the Maintainer

- Discuss significant design decisions before implementing them.
- When asked for a review or design proposal, do not modify files
  unless explicitly requested.
- Implement only the agreed scope.
- Leave explicitly deferred work for later.
- Include relevant tests and documentation with implementation changes.
- Verify changes locally where possible.
- Report remaining limitations and unverified assumptions.
- Suggest a concise commit message after implementation.
- Do not commit, push or modify GitHub resources unless explicitly
  requested.
