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

- Follow C++ conventions for ownership, lifetimes and invalidation.
  Prefer borrowing during a call and owning retained data.
- Keep related APIs consistent and implementation details private.
  Prefer composable facilities when equally easy to use.
- Guarantee correctness under documented usage. Set reasonable preconditions
  and assume callers respect borrowing, lifetime, aliasing, callback and
  thread-safety requirements.
- Prevent common misuse where proportionate. Prefer detecting and reporting
  misuse over accommodating it when detection is simple, reliable and cheap.
  Diagnostics do not transfer responsibility for meeting preconditions.
- Reject invalid operations at compile time where practical. Use exceptions
  or assertions as appropriate, including debug assertions when release
  checks are unwarranted.
- Prefer checks using existing state that preserve ownership semantics,
  exception guarantees and usability. Weigh added state, complexity,
  compilation, runtime and maintenance costs. Avoid extra allocations,
  copies, synchronization or API restrictions solely for unusual misuse.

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

- Check contracts, call sites and tests. Explain how each defect arises
  and its observable consequences. State uncertainties and assumptions.
- Distinguish defects from documented limitations and design preferences.
  Distinguish library-caused invalidation from caller violations of
  documented lifetime requirements.
  Weigh remedies against the project priorities and their total cost.
- For reviews and design proposals, leave files unchanged unless explicitly
  asked to edit them.
- Discuss significant design decisions before implementation. Stay within
  the agreed scope and leave deferred work for later.
- Suggest a concise commit message after implementation. Do not commit,
  push or modify GitHub resources unless explicitly requested.
