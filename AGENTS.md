# taoPQ Development Guidelines

taoPQ is a lightweight, modern C++ client library for PostgreSQL.
It aims to provide a simple, safe and predictable C++ interface
while retaining access to PostgreSQL's native functionality.

## Priorities

Resolve trade-offs in this order.

1. Correctness
2. Simple, safe, consistent and predictable APIs
3. Simple and straightforward design and implementation
4. Readability and maintainability
5. Functionality
6. Performance

## Correctness and Failure Handling

- Respect PostgreSQL and libpq semantics. Avoid undefined behavior,
  leaks, dangling references, silent truncation, data loss and unintended
  conversions.
- Prefer RAII and value semantics. Keep one authoritative representation
  of state where practical and make invalid states hard to represent.
- Preserve invariants through success, failure, cancellation, abandonment
  and destruction. Prevent exceptions from escaping cleanup during unwinding.
- Handle errors explicitly. Provide the strong exception guarantee where
  practical. Specify what remains usable after failure.
- Distinguish local state from database effects. Consider failures before
  submission, while awaiting confirmation and after confirmation.
  Preserve confirmed outcomes and original diagnostics if cleanup fails.

## API Design and Defensive Programming

- Make correct use natural. Avoid restricting legitimate uses solely
  to prevent misuse.
- Follow C++ conventions for ownership, lifetimes and invalidation.
  Prefer borrowing during a call and owning retained data.
- Keep related APIs consistent and implementation details private.
  Prefer composable facilities when equally easy to use.
- Guarantee correctness under documented usage. Set reasonable preconditions
  and assume callers respect borrowing, lifetime, aliasing, callback and
  thread-safety requirements. Callers remain responsible for meeting
  preconditions even when the library diagnoses violations.
- Prevent common errors by design where practical. For comparable costs
  and restrictions, prefer compile-time checks, then runtime checks, then
  debug assertions. Rely on documented preconditions alone when enforcement
  would be disproportionate.
- Weigh the likelihood and consequences of misuse against the burden on
  correct callers and the implementation, build, runtime and maintenance
  costs of enforcement.
- Prefer detecting and reporting misuse over accommodating it when detection
  is simple, reliable and inexpensive. Favor checks that use existing state
  and preserve ownership semantics and exception guarantees.
- Avoid extra ownership, allocations, copies, synchronization or abstractions
  solely for unusual misuse.

## Callbacks and Concurrency

- Establish invariants before invoking user code. Account for exceptions,
  reentrancy and changes in ownership. Preserve lifetimes required by the
  contract and recheck assumptions after callbacks or yielding control.
- Keep critical sections short. Avoid invoking user code or destroying
  user-provided objects under internal locks.
- Document reentrancy and thread-safety requirements separately.

## Implementation and Portability

- Prioritize existing behavior and prefer simplifying code over adding
  abstractions. Require concrete use cases for new features
  and customization points. Justify added complexity across implementation,
  callers and tests.
- Follow project style. Use clear names, avoid duplication and explain
  non-obvious decisions, constraints and invariants in comments.
- Prefer standard C++ facilities and minimal dependencies. Choose suitable
  algorithms and data structures. Avoid needless allocations, copies and
  database round trips. Measure before adding complexity for performance.
- Keep public headers self-contained and include dependencies directly.
  Require only the operations templates need. Preserve value categories
  and exception specifications where relevant.
- Follow [doc/Requirements.md](doc/Requirements.md). Distinguish language
  and standard library support, and build-time libpq, runtime libpq and
  server capabilities. Avoid assumptions about data representation or locale.
- Prefer reliable feature detection. Isolate workarounds, document when
  they can be removed and remove them when obsolete.

## Testing and Documentation

- Test new behavior, boundaries and failure paths. Add focused regression
  tests for fixes and verify they reproduce the original defect where practical.
- Test observable guarantees, including resource release, state preservation
  and subsequent usability after failure. Keep tests effective in release
  builds. Prefer deterministic synchronization over arbitrary sleeps.
- Use compile-time tests for constraints and other static guarantees.
  Exercise representative template instantiations. Use PostgreSQL integration
  tests when database behavior matters.
- Keep contracts simple and consistent. Count preconditions, exceptions
  to general rules and implicit dependencies as API complexity.
- Document requirements precisely enough for humans and AI assistants to
  check client code without consulting the library implementation.
- Update documentation with public behavior changes. Specify whether APIs
  borrow, copy or consume arguments, what invalidates views and references,
  exception guarantees and limitations.

## Verification

- Follow [doc/Development.md](doc/Development.md). Build and run affected
  tests locally where possible. Run the full suite for shared or wide-ranging
  changes where practical.
- Check formatting and warnings. Test changed public headers independently
  and use relevant sanitizers for lifetime, memory or concurrency changes.
- Report checks run, results, relevant omissions, limitations and unverified
  assumptions.
  Distinguish new failures and static analysis findings from the baseline.

## Compatibility

- Before 1.0, prefer correcting design and API issues over compatibility.
  From 1.0 onwards, preserve documented public API and behavior within
  a major release. Exclude `tao::pq::internal` from compatibility guarantees.
- Assess source, behavioral and binary compatibility separately. Consider
  existing callers, overload resolution, constraints, exception specifications
  and lifetime guarantees.

## Reviews and Collaboration

- Use the [release review roadmap](doc/Development.md#release-review-roadmap)
  to plan focused reviews. Keep each review within the requested area.
- Check contracts, call sites and tests. Explain how each defect arises
  and its observable consequences. State uncertainties and assumptions.
- Distinguish defects from documented limitations and design preferences.
  Distinguish library-caused invalidation from caller violations of
  documented lifetime requirements.
- Weigh remedies against project priorities and total cost. For proposed
  restrictions, identify valid uses they would prevent, what callers would
  have to do instead and whether a documented precondition would suffice.
- For reviews and design proposals, leave files unchanged unless explicitly
  asked to edit them.
- Discuss significant design decisions before implementation. Stay within
  the agreed scope and leave deferred work for later.
- Suggest a concise commit message after implementation. Do not commit,
  push or modify GitHub resources unless explicitly requested.
