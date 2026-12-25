# taoPQ Development Guidelines

taoPQ is a lightweight, modern C++ client library for PostgreSQL.
Preserve direct access to SQL and native PostgreSQL functionality.
Leave application policy and architecture to callers.

## Priorities

1. Correctness
2. Simple, safe, consistent and predictable APIs
3. Simple, readable and maintainable design and implementation
4. Useful functionality
5. Efficiency

Correctness under documented usage is mandatory. Give higher priorities
greater weight, but avoid disproportionate sacrifices for marginal gains.

## Design Principles

- Question requirements first. Does the problem need solving? Does it
  belong in taoPQ?
- Look for requirements, features, state, dependencies and restrictions
  we can remove before refining or optimizing what remains.
- Prefer composing existing facilities when equally usable. Require concrete
  use cases for features and customization points. Avoid speculative design.
- Choose the simplest solution that meets the requirements. Count the effort
  to use, understand, verify and maintain it across the library, client code,
  tests and documentation.

## Decision-Making

- Distinguish requirements from assumptions, preferences and incidental
  behavior. Investigate discrepancies between requirements, documentation,
  tests and implementation.
- Preserve agreed functionality and public contracts unless explicitly
  revising them within compatibility guarantees. Stronger preconditions
  count as contract changes.
- Compare alternatives, including keeping the current solution, under the
  same assumptions and criteria. Support claims with appropriate evidence.
- Require concrete benefits to justify the cost and risk of change.
  Existing features, abstractions, restrictions and optimizations must
  continue to justify their cost.
- Record why significant decisions were made. Revisit those affected by
  changes in requirements, assumptions, evidence or guidelines.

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

## Public API Design

- Make correct use natural and easy to discover. Follow established C++
  and PostgreSQL conventions where their semantics apply. Count preconditions,
  special cases and implicit dependencies as API complexity.
- Give equivalent operations consistent names, argument order, ownership
  rules, results and error behavior. Preserve meaningful differences
  between abstractions. Avoid adding features solely for symmetry.
- Add convenience APIs when they substantially improve clarity, safety
  or discoverability in common use cases.
- Keep each overload set, including constrained variants, focused on one
  logical operation. Make intent and argument roles clear at the call site.
  Choose predictable defaults or require an explicit choice.
- Use types to express meaningful distinctions and invariants. Prefer
  explicit conversions when implicit ones could surprise callers.
- Follow C++ conventions for ownership, lifetimes and invalidation.
  Prefer borrowing during a call and owning retained data.
- Convey ownership through return types. Use `[[nodiscard]]` when ignoring
  a result is likely to be a mistake.
- Preserve distinctions callers need to act on, including absence, empty
  values, SQL NULL, pending work, failure and unknown outcomes.
- Make blocking, database interaction, state changes and data consumption
  predictable from the interface and its contract.
- Constrain templates to intended inputs and require only the operations
  they need. Make customization rules predictable and keep implementation
  details private.

## Defensive Programming

- Avoid restricting legitimate uses solely to prevent misuse.
- Set reasonable preconditions and assume callers respect borrowing,
  lifetime, aliasing, callback and thread-safety requirements. Callers
  remain responsible even when the library diagnoses violations.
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

- Follow project style. Use clear names, avoid duplication and explain
  non-obvious constraints and invariants in comments.
- Prefer standard C++ facilities and minimal dependencies. Choose suitable
  algorithms and data structures. Avoid needless allocations, copies and
  database round trips. Measure before adding complexity for performance.
- Keep public headers self-contained and include dependencies directly.
  Preserve value categories and exception specifications where relevant.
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
- Keep contracts simple, consistent and precise enough for humans and AI
  assistants to check client code without consulting the implementation.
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
  assumptions. Distinguish new failures and static analysis findings from
  the baseline.

## Compatibility

- Before 1.0, prefer correcting design and API issues over compatibility.
  Reconsider requirements and interfaces before committing to them long term.
- From 1.0 onwards, preserve documented public API and behavior within
  a major release. Give greater weight to user investment and migration
  costs. Exclude `tao::pq::internal` from compatibility guarantees.
- Assess source, behavioral and binary compatibility separately. Consider
  existing callers, overload resolution, constraints, exception specifications
  and lifetime guarantees.

## Reviews and Collaboration

- Use the [release review roadmap](doc/Development.md#release-review-roadmap)
  to plan focused reviews. Keep each review within the requested area.
- Check contracts, call sites and tests. Explain how each defect arises
  and its observable consequences. State uncertainties and assumptions.
- Compare significant API alternatives using representative client code,
  including common operations, composition and relevant failure paths.
- Distinguish defects from documented limitations and design preferences.
  Check whether the library caused invalidation or the caller violated
  a documented lifetime requirement.
- For proposed restrictions, identify valid uses they would prevent, what
  callers would have to do instead and whether a documented precondition
  would suffice.
- For reviews and design proposals, leave files unchanged unless explicitly
  asked to edit them.
- Discuss significant design decisions before implementation. Stay within
  the agreed scope and leave deferred work for later.
- Suggest a concise commit message after implementation. Do not commit,
  push or modify GitHub resources unless explicitly requested.
