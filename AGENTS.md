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
- Keep related logic, state and invariants together so correctness can be
  checked locally. Make control flow, dependencies, ordering requirements
  and side effects clear.
- Prefer direct code. Introduce abstractions to improve usability, isolate
  complexity, enforce invariants or capture shared rules.
- Share logic that must stay consistent. Allow limited repetition when
  sharing would hide differences or couple otherwise independent changes.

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

## Ownership and Lifetime

- Follow C++ ownership, lifetime and invalidation conventions. Distinguish
  object lifetime, storage validity, resource usability and permission to act.
- Prefer value semantics, direct ownership and RAII. Share ownership when
  independent lifetimes require it. Avoid cycles and needless retention.
- Prefer borrowing during a call and owning retained data. Allow longer
  borrows when the contract is clear and practical.
- Define lifetime, mutation, aliasing and invalidation requirements across
  callbacks and conversions. Account for borrows nested in returned values,
  containers and aggregates. Support temporaries where lifetimes permit.
- When copying, moving or consuming values, account for existing borrows,
  cleanup of replaced resources and resulting object states, even on failure.
  Keep moved-from objects safe to destroy and, where supported, reassign.

## Correctness and Failure Handling

- Respect PostgreSQL and libpq semantics. Avoid undefined behavior,
  leaks, dangling references, silent truncation, data loss and unintended
  conversions.
- Minimize independently mutable state and make invalid states hard to
  represent. Limit state transitions and make their ownership explicit.
- Keep one authoritative source for each fact where practical. Derive
  values from existing state when simple and reliable.
- Provide at least the basic exception guarantee. Preserve invariants and
  resource safety through failure, cancellation, abandonment and destruction.
- Specify which objects and arguments each guarantee covers. Where practical,
  provide the strong guarantee for local changes and complete fallible
  preparation before exposing changes or starting irreversible work.
- Assess local state, protocol state, transaction state and external effects
  separately. Consider failures before submission, while awaiting confirmation
  and after confirmation. Never infer rollback or safe retry from an exception.
- Handle errors explicitly. Distinguish confirmed, rejected and uncertain
  outcomes. Define error precedence, subsequent usability and recovery.
  Preserve confirmed outcomes and original diagnostics if cleanup fails.
- Account for conversions, allocation, cleanup and user code when specifying
  `noexcept`. Never let exceptions escape destructors, resource deleters or
  cleanup during unwinding. Offer explicit cleanup when failure must be visible.
- Honor nonblocking guarantees during cleanup and unwinding. Invalidate
  resources that cannot be safely reused or recovered.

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
- Convey ownership through return types. Use `[[nodiscard]]` when ignoring
  a result is likely to be a mistake.
- Preserve distinctions callers need to act on, including absence, empty
  values, SQL NULL, pending work, failure and unknown outcomes.
- Make blocking, database interaction, state changes and data consumption
  predictable from the interface and its contract.
- Preserve useful size and type information. Let callers compose operations
  without unnecessary conversions, intermediate storage or synchronization.
- Constrain templates to intended inputs and require only the operations
  they need. Make customization rules predictable and keep implementation
  details private.

## Defensive Programming

- Avoid restricting legitimate uses solely to prevent misuse.
- Distinguish preconditions, guaranteed rejection and operational failures.
  Honor documented error behavior in all builds. Rely only on documented
  guarantees about external input.
- Set reasonable, practical preconditions. Assume callers respect documented
  borrowing, lifetime, aliasing, callback and thread-safety requirements.
  Callers remain responsible even when the library diagnoses violations.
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

- User code can throw, reenter the library, transfer ownership or invalidate
  borrows, even during construction, copying, replacement or destruction.
  Establish invariants before yielding control, preserve required lifetimes
  and recheck assumptions on return.
- Define how to handle exceptions for each callback role. Never let
  exceptions escape through native C callbacks.
- Keep critical sections short. Avoid invoking user code or destroying
  user-provided objects under internal locks.
- Distinguish ownership, reentrancy protection and synchronization.
  Document reentrancy and thread-safety requirements separately.
- Define ownership and access for the entire operation, including between
  calls. Release retained resources and exclusive access when no longer needed.

## Implementation and Portability

- Follow project style. Use clear names and explain non-obvious constraints
  and invariants in comments.
- Prefer ordinary functions and concrete types when equally expressive.
  Keep type-independent logic outside templates where practical. Weigh
  the benefits of generic code against its impact on readability, diagnostics,
  debugging, compile times and code size.
- Prefer standard C++ facilities and minimal dependencies.
- Keep public headers self-contained and include dependencies directly.
  Preserve value categories and exception specifications where relevant.
- Follow [doc/Requirements.md](doc/Requirements.md). Distinguish language
  and standard library support, and build-time libpq, runtime libpq and
  server capabilities. Avoid assumptions about data representation or locale.
- Prefer reliable feature detection. Isolate workarounds, document when
  they can be removed and remove them when obsolete.

## Performance

- Eliminate unnecessary work before optimizing what remains. Choose suitable
  algorithms and data structures. Avoid needless allocations, copies and
  database round trips. Minimize the cost of unused features.
- Check how typical and worst-case costs scale with input size and repeated
  calls. Distinguish work per connection, statement, row, field or byte.
- Assess complete operations, including costs shifted to callers, libpq,
  the network or PostgreSQL. Evaluate latency, throughput and responsiveness
  separately. Account for contention, peak memory and retained resources.
- Measure trade-offs before adding complexity for performance. Keep enough
  evidence to reassess non-obvious optimizations.
- Document useful complexity and resource guarantees. Treat them as
  correctness requirements.

## Testing

- Test new behavior, boundaries and failure paths. Add focused regression
  tests for fixes and verify they reproduce the original defect where practical.
- Verify observable guarantees after failure, including resource release,
  state preservation, recovery and reuse. Inject failures where useful.
- Keep tests effective in release builds. Prefer deterministic
  synchronization over arbitrary sleeps.
- Use compile-time tests for constraints and other static guarantees.
  Exercise representative template instantiations. Use PostgreSQL integration
  tests when database behavior matters.
- Prefer deterministic tests for allocation and round-trip guarantees.
  Keep timing benchmarks separate from correctness tests.

## Documentation

- Orient readers in introductions. Teach recommended usage step by step
  in tutorials. Use how-to guides for specific tasks and explanations for
  concepts and design choices. Keep migration and contributor guidance
  separate from current usage.
- Make the API reference authoritative and complete. Keep contracts simple,
  consistent and precise enough for humans and AI assistants to check client
  code without consulting the implementation.
- Group related operations. Cover relevant inputs, defaults, preconditions,
  results, side effects, blocking, availability and limitations.
- State which arguments APIs borrow, copy, retain or consume. Specify how
  long borrows last and what invalidates views and references.
- Explain how APIs interact while work is pending and on completion,
  cancellation or abandonment. Cover exception guarantees, what remains
  usable after failure and how to recover.
- Explain shared rules once, link to them and state exceptions locally.
  Distinguish taoPQ guarantees from implementation details and behavior
  provided by PostgreSQL or libpq.
- Prefer short, active sentences with explicit subjects. Use established
  technical terms consistently. Avoid idioms and ambiguous references.
- Use `must` and `must not` for requirements and prohibitions, `should` for
  recommendations, `may` for permission, `can` for capability and `might` for
  possibility. State guarantees in the present tense.
- Give one instruction per step where practical. Put conditions and warnings
  before the action. Explain important restrictions and the consequences
  of ignoring them.
- Show recommended APIs in realistic examples that are safe to run under
  the stated prerequisites. Mark incomplete snippets and intentional misuse.
  Link to complete, tested examples for complex workflows and recovery.
- Update affected documentation and examples alongside public behavior changes.

## Verification

- Follow [doc/Development.md](doc/Development.md). Build and run affected
  tests locally where possible. Run the full suite for shared or wide-ranging
  changes where practical.
- Check formatting and warnings. Test changed public headers independently
  and use relevant sanitizers for lifetime, memory or concurrency changes.
- Check documented signatures, defaults and behavior against public headers
  and tests. Verify links and navigation. Check snippets in context and
  compile and run complete examples where practical.
- Verify upgrades by building and running unchanged clients from a relevant
  prior release. Include representative generic code and customizations.
- Use analysis or instrumentation to show which work a change eliminates.
  Verify speedups against a baseline with equivalent behavior. Benchmark
  optimized builds repeatedly on representative workloads. Report the
  environment, absolute and relative results, variability and regressions.
- Report checks run, results, relevant omissions, limitations and unverified
  assumptions. Distinguish new failures and static analysis findings from
  the baseline.

## Compatibility

- Follow [Semantic Versioning](doc/Development.md#versioning). Before 1.0,
  prefer correcting design and API issues over compatibility. Keep
  compatibility aliases only for concrete migration needs.
- From 1.0, preserve source, behavioral and build compatibility within
  each stable major version. Include public headers, APIs, customization
  points, version macros and documented build interfaces.
- Exclude `tao::pq::internal` and internal headers. Transitive includes and
  exact diagnostic wording can change unless explicitly guaranteed.
  Investigate documentation gaps before assuming an interface is private.
- Treat documented requirements and guarantees as public contracts, even
  in documentation-only changes. Raising minimum requirements or dropping
  support for an environment breaks compatibility.
- Assess source, behavioral, binary and build compatibility separately.
  Check overload resolution, constraints, defaults, exception specifications
  and lifetimes. Look for silent changes in behavior or data interpretation,
  even in bug fixes.
- Avoid unnecessary ABI changes. Cross-version binary compatibility is
  unsupported. Rebuild taoPQ and dependent code together with matching
  headers on upgrade.
- Account for user investment and migration costs. For stable APIs, prefer
  documenting a replacement and deprecating the old interface before removal.
  Consider builds that treat warnings as errors when using `[[deprecated]]`.

## Release Readiness

- Follow the [release checklist](doc/Development.md#release-checklist).
  Resolve correctness defects under supported usage, contract violations
  and broken project packages before release.
- For 1.0, settle outstanding questions about public interfaces, ownership,
  long-term compatibility and supported environments.
- Decide explicitly whether significant regressions, limitations or gaps
  in verification block release. Optional improvements and third-party
  package updates need not delay a release.

## Reviews and Collaboration

- Use the [release review roadmap](doc/Development.md#release-review-roadmap)
  to plan focused reviews. Keep each review within the requested area.
- For significant reviews, record the revision, scope, assumptions, findings,
  decisions, evidence and deferred work separately from the roadmap.
- Check contracts, call sites and tests. Explain how each defect arises
  and its observable consequences. State uncertainties and assumptions.
- Compare significant API alternatives using representative client code,
  including common operations, composition and relevant failure paths.
- Distinguish defects from documented limitations and design preferences.
- Trace ownership, invalidation and access to determine whether the library
  or caller violated the lifetime contract. For exception safety defects,
  identify the failure point, resulting state and violated guarantee.
- For proposed restrictions, identify valid uses they would prevent, what
  callers would have to do instead and whether a documented precondition
  would suffice.
- Show how a simplification helps callers or maintainers. Account for
  complexity removed, added or shifted elsewhere. Fewer lines alone
  do not establish an improvement.
- Preserve observable behavior and guarantees when refactoring. Review
  and verify refactorings independently of fixes and design changes.
- Review documentation structure and coverage before individual pages.
  Check that callers can find guidance by task and API name. Reconsider
  APIs that require extensive explanation for simple tasks.
- For performance proposals, state the objective and workload. Distinguish
  expected gains from measured results. Explain the impact on callers.
- For reviews and design proposals, leave files unchanged unless explicitly
  asked to edit them.
- Discuss significant design decisions before implementation. Stay within
  the agreed scope and leave deferred work for later.
- Suggest a concise commit message after implementation. Do not commit,
  push or modify GitHub resources unless explicitly requested.
