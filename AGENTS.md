# taoPQ Development Guidelines

taoPQ is a lightweight, modern C++ client library for PostgreSQL.
Preserve direct access to SQL and native PostgreSQL functionality.
Leave application policy and architecture to callers.

## Working with the Maintainer

- Leave files unchanged during reviews and design discussions unless
  explicitly asked to edit them. The report serves as the review record.
- Discuss significant design decisions before implementation. Respect the
  agreed scope and leave deferred work for later.
- Suggest a concise commit message after implementation. Do not commit,
  push or modify GitHub resources unless explicitly requested.

## Priorities

1. Correctness
2. Simple, safe, consistent and predictable APIs
3. Simple, readable and maintainable design and implementation
4. Useful functionality
5. Efficiency

Correctness under documented usage is mandatory. Honor public contracts
and explicit maintainer decisions. Weigh preferences in priority order,
allowing justified trade-offs and avoiding disproportionate costs.

## Design and Decision-Making

- Question requirements first. Does the problem need solving? Does it
  belong in taoPQ? Look for requirements, features, state, dependencies
  and restrictions to remove before refining what remains.
- Separate requirements from assumptions, preferences and incidental
  behavior. Investigate discrepancies among requirements, documentation,
  tests and implementation.
- Judge existing and proposed solutions by the same criteria. Require
  evidence that benefits justify costs and risks.
- Choose the simplest satisfactory solution. Explain what becomes easier
  for callers and maintainers. Account for complexity shifted to client
  code, tests or documentation. Line counts alone prove little.
- Prefer composing existing facilities when equally usable. Require concrete
  use cases for features and customization points. Avoid speculative design.
- Keep related logic, state and invariants together for local reasoning.
  Make control flow, dependencies, ordering and side effects clear.
- Prefer direct code. Use abstractions to improve usability, isolate
  complexity, enforce invariants or share rules. Allow repetition when
  sharing would obscure differences or couple independent changes.
- Preserve agreed functionality and contracts unless explicitly revised.
  Review and verify refactoring separately from fixes and behavior changes.
- Record reasons for significant decisions. When requirements, assumptions,
  evidence or guidelines change, revisit only affected conclusions.

## Public API Design

- Make correct use natural and discoverable. Follow applicable C++ and
  PostgreSQL conventions. Count preconditions, special cases and implicit
  dependencies as API complexity.
- Compare designs using representative calls, composition and failure paths.
  Justify convenience APIs with substantial gains in clarity, safety or
  discoverability for common tasks.
- Keep names, argument order, ownership, results and errors consistent for
  equivalent operations. Preserve meaningful differences. Avoid features
  added solely for symmetry.
- Keep each overload set focused on one operation. Clarify argument roles
  at the call site. Use predictable defaults or require an explicit choice.
- Use types to express invariants and ownership of results. Avoid surprising
  implicit conversions. Use `[[nodiscard]]` when ignoring a result is likely
  to be a mistake.
- Preserve distinctions between absence, empty values, SQL NULL, pending
  work, failure and unknown outcomes. Make blocking, database interaction,
  state changes and data consumption predictable.
- Preserve useful size and type information. Allow composition without
  needless conversions, intermediate storage or synchronization.
- Constrain templates to intended inputs. Require only operations they use.
  Make customization predictable and keep implementation details private.

## Ownership and Lifetime

- Follow C++ conventions. Distinguish object lifetime, storage validity,
  resource usability and permission to act.
- Prefer value semantics, direct ownership and RAII. Share ownership when
  independent lifetimes require it. Avoid cycles and needless retention.
- Prefer borrowing during calls and owning retained data. Allow longer
  borrows under clear, practical contracts and temporaries where safe.
- Define lifetimes, mutation, aliasing and invalidation across callbacks and
  conversions. Trace borrows inside returned values, containers and aggregates.
- For copies, moves and consumption, consider existing borrows, cleanup of
  replaced resources and resulting states, even on failure. Keep moved-from
  objects safe to destroy and, where supported, reassign.
- Trace ownership, invalidation and access to distinguish library defects
  from caller violations of documented lifetime requirements.

## Correctness and Failure Handling

- Respect PostgreSQL and libpq semantics. Avoid undefined behavior, leaks,
  dangling references, data loss, silent truncation and unintended conversions.
- Distinguish SQL statements, identifiers and parameter values. Clarify
  security assumptions and caller responsibilities. Prevent unintended
  disclosure of credentials or sensitive data through logs, diagnostics,
  examples or retained state.
- Minimize independently mutable state. Prefer one authoritative source
  per fact and derive values where practical. Make invalid states hard to
  represent. Limit transitions and make responsibility for each clear.
- Provide at least the basic exception guarantee. Preserve invariants and
  resource safety through failure, cancellation, abandonment and destruction.
  Specify which objects and arguments each guarantee covers.
- Where practical, provide the strong guarantee for local changes and
  complete fallible preparation before exposing changes or starting
  irreversible work.
- Assess local state, protocol state, transaction state and external effects
  separately. Trace failures before submission, while awaiting confirmation
  and after confirmation. Never infer rollback or safe retry from an exception.
- Distinguish confirmed, rejected and uncertain outcomes. Define error
  precedence, subsequent usability and recovery. Preserve confirmed outcomes
  and original diagnostics if cleanup fails.
- Account for conversions, allocation, cleanup and user code in `noexcept`
  decisions. Never let exceptions escape destructors, resource deleters or
  cleanup during unwinding. Offer explicit cleanup when failure must be visible.
- Honor nonblocking guarantees during cleanup and unwinding. Invalidate
  resources that cannot be safely reused or recovered.

## Defensive Programming

- Distinguish caller preconditions, guaranteed rejection and operational
  failures. Honor documented error behavior in all builds. Rely only on
  documented guarantees about external input.
- Set reasonable preconditions. Assume callers respect documented borrowing,
  lifetime, aliasing, callback and thread-safety requirements. Callers remain
  responsible even when taoPQ diagnoses violations.
- Avoid restricting valid uses solely to prevent misuse. Identify affected
  uses, costs to callers and whether a documented precondition suffices.
- Prevent common errors by design where practical. At comparable cost and
  restrictiveness, prefer compile-time checks, then runtime checks, then
  debug assertions. Rely on documented preconditions alone when enforcement
  would be disproportionate.
- Weigh the likelihood and consequences of misuse against implementation,
  build, runtime and maintenance costs. Prefer diagnosing misuse when simple,
  reliable and inexpensive. Favor checks that use existing state and preserve
  ownership and exception guarantees.
- Avoid extra ownership, allocations, copies, synchronization or abstractions
  solely to accommodate unusual misuse.

## Callbacks and Concurrency

- User code can throw, reenter the library, transfer ownership or invalidate
  borrows, even during construction, copying, replacement or destruction.
  Establish invariants before yielding control, preserve required lifetimes
  and recheck assumptions on return.
- Define exception handling for each callback role. Never let exceptions
  escape through native C callbacks.
- Keep critical sections short. Avoid invoking user code or destroying
  user-provided objects under internal locks.
- Distinguish ownership, reentrancy protection and synchronization.
  Document reentrancy and thread safety separately. Define ownership and
  access between calls. Release resources and exclusive access promptly.

## Implementation and Portability

- Follow project style. Use clear names. Prefer standard C++ and minimal
  dependencies.
- Use brief comments to explain non-obvious constraints and invariants,
  especially when correct code could look like a mistake. Avoid restating
  what the code already makes clear.
- Prefer ordinary functions and concrete types when equally expressive.
  Keep type-independent logic outside templates where practical. Consider
  readability, diagnostics, debugging, compile times and code size.
- Keep public headers self-contained and include dependencies directly.
  Preserve value categories and exception specifications where relevant.
- Follow [doc/Requirements.md](doc/Requirements.md). Distinguish language
  and standard library support, build-time and runtime libpq versions and
  server capabilities. Avoid assumptions about representation or locale.
- Prefer reliable feature detection. Isolate workarounds, document removal
  conditions and remove obsolete ones.

## Performance

- Eliminate unnecessary work first. Choose suitable algorithms and data
  structures. Avoid needless allocations, copies and database round trips.
  Minimize the cost of unused features.
- Identify the objective and workload. Check typical and worst-case scaling
  with input size and repetition, from connections to individual fields.
- Assess complete operations, including costs shifted to callers, libpq,
  the network or PostgreSQL. Consider latency, throughput, responsiveness,
  contention, peak memory and retained resources.
- Measure before adding complexity for performance. Distinguish expected
  gains from measured effects on callers. Keep evidence to reassess
  non-obvious optimizations.
- Document useful complexity and resource guarantees. Treat them as
  correctness requirements.

## Testing

- Test new behavior, boundaries and failure paths. Add regression tests for
  fixes and verify they reproduce the original defect where practical.
- Check state, resource release, recovery and reuse after failure. Inject
  failures where useful. Keep tests effective in release builds.
- Test static guarantees at compile time. Exercise representative template
  instantiations. Use PostgreSQL integration tests for database behavior.
- Prefer deterministic synchronization over sleeps and deterministic tests
  for allocation and round-trip guarantees. Keep timing benchmarks separate.

## Documentation

- Review structure and coverage before individual pages. Support lookup by
  task and API name. Reconsider APIs that make simple tasks hard to explain.
- Orient readers, teach through tutorials, solve tasks in how-to guides and
  explain design choices. Separate migration and contributor guidance from
  current usage.
- Write each section for its intended audience. Keep information that helps
  readers make decisions, perform tasks or diagnose problems. Put maintenance
  rationale and verification procedures in contributor documentation.
  Omit details that serve neither audience.
- Describe current behavior and its rationale in documentation and code
  comments. Avoid narrating implementation history. Keep comparisons with
  earlier taoPQ versions in the [migration guide](doc/Migration.md).
- Document the conclusions of experiments where they affect usage or
  maintenance. Leave discarded designs and one-off measurements in Git
  history or review reports.
- Keep the API reference authoritative and complete. Humans and AI assistants
  should be able to check client code without reading the implementation.
- Group related operations. Cover relevant inputs, defaults, preconditions,
  results, effects, blocking, availability and limitations. State what APIs
  borrow, copy, retain or consume. Define lifetimes and invalidation.
- Explain pending work, completion, cancellation and abandonment. Describe
  exception guarantees, what remains usable and how to recover.
- Link to shared rules and state exceptions locally. Distinguish taoPQ
  guarantees from implementation details and PostgreSQL or libpq behavior.
- Prefer short, active sentences with explicit subjects and consistent
  technical terms. Avoid idioms and ambiguous references.
- Use `must` and `must not` for obligations and prohibitions, `should` for
  advice, `may` for permission, `can` for capability and `might` for
  possibility. State guarantees in the present tense.
- Put conditions and warnings before actions. Explain restrictions and
  consequences. Prefer one instruction per step.
- Show recommended APIs in safe examples. State prerequisites, omissions
  and intentional misuse. Link to tested examples for complex workflows and
  recovery. Update documentation and examples with public behavior changes.
- Model how callers would write the query. Bind values that applications
  supply, such as names, IDs and timeouts, even when the example uses
  constants. Keep fixed parts of the operation in SQL, such as the setting
  name in `set_config('statement_timeout', $1, true)`.
- Never concatenate or format application values into SQL. Quote dynamic
  identifiers and choose keywords from a fixed set.
- Omit SQL casts unless needed for type resolution, the intended database
  type or the behavior being demonstrated.
- Express the operation directly in SQL. Explain the purpose and cost of
  extra round trips, client-side processing and retained results.
  Name the columns when an example depends on their order.
- Where practical, finish protocol work before unrelated conversions or
  callbacks can throw. Show how to recover or release the connection.
- Distinguish socket waits from deadlines for the entire operation. Check
  deadlines before submitting work and while processing buffered data.
- Use realistic examples. Simplify setup to focus on the lesson and
  explain where application code would differ.
- When reporting an exception, normally print `e.what()` so readers can
  diagnose failures. Avoid reporting the same error at every layer.
  Warn readers before sharing diagnostics or logging them in production.
  If a message is likely to expose sensitive data, omit it and explain
  why in a code comment.

## Compatibility

- Follow [Semantic Versioning](doc/Development.md#versioning). Before 1.0,
  favor design corrections over compatibility. Keep compatibility aliases
  only for concrete migration needs.
- From 1.0, preserve source, behavioral and build compatibility within each
  stable major version. Cover public headers, APIs, customization points,
  version macros and documented build interfaces.
- Exclude `tao::pq::internal` and internal headers. Transitive includes and
  exact diagnostic wording can change unless guaranteed. Investigate gaps
  before classifying undocumented interfaces as private.
- Documented public requirements and guarantees are commitments. Stronger
  preconditions, higher minimum requirements and dropped support break
  compatibility, even through documentation alone.
- Assess source, behavioral, binary and build effects separately. Check
  overload resolution, constraints, defaults, exception specifications,
  lifetimes and silent changes to data interpretation, even in fixes.
- Avoid needless ABI changes. We do not guarantee binary compatibility
  across versions. Rebuild taoPQ and dependent code with matching headers.
- Weigh migration costs. Prefer documented replacements and deprecation
  before removal. Consider builds that treat deprecation warnings as errors.
- If correctness conflicts with a public contract, prioritize correctness.
  Discuss alternatives, compatibility, migration and versioning with the
  maintainer before changing the contract. Never redefine valid usage as
  misuse to accommodate an implementation limitation.

## Verification

- Follow [doc/Development.md](doc/Development.md). Match checks to scope
  and risk. Where practical, run affected tests locally and the full suite
  for shared or wide-ranging changes.
- Check formatting and warnings. Test changed public headers independently.
  Use relevant sanitizers for lifetime, memory or concurrency changes.
- For documentation, check signatures, defaults and behavior against headers
  and tests. Verify links, navigation and snippets in context. Compile and
  run complete examples where practical.
- When assessing compatibility, build and run representative unchanged
  clients from a prior release, including generic code and customizations.
- Show work avoided through analysis or instrumentation. Verify speedups
  against equivalent baselines on representative workloads. Repeat runs in
  optimized builds. Report environment, absolute and relative results,
  variability and regressions.
- Report checks, results, material omissions, limitations and assumptions.
  Distinguish new failures and static analysis findings from the baseline.

## Reviews

- Use the [review roadmap](doc/Development.md#release-review-roadmap) to
  plan focused reviews. Report revision, scope, assumptions, decisions
  and deferred work separately for significant reviews.
- Check contracts, call sites and tests. Distinguish confirmed defects from
  ambiguities, documented limitations, optional improvements, preferences
  and unverified concerns.
- For substantive findings, give the location, requirement, evidence,
  impact, uncertainty and recommended remedy with trade-offs. For defects,
  show the triggering sequence, resulting state and violated guarantee.

## Release Readiness

- Follow the [release checklist](doc/Development.md#release-checklist).
  Resolve correctness defects under supported usage, contract violations
  and broken project packages before release.
- Settle API, ownership, compatibility and support decisions before 1.0.
- Decide whether significant regressions, limitations or verification gaps
  block release. Optional improvements and third-party packaging can wait.
