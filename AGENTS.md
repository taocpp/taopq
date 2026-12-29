# taoPQ Development Guidelines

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

## Design and Decision-Making

- Question requirements first. Does the problem need solving? Does it
  belong in taoPQ? Look for requirements, features, state, dependencies
  and restrictions to remove before refining what remains.
- Identify a concrete use case for each feature, customization point,
  guarantee, restriction and safeguard. Justify enforcement separately
  from the rule it protects. Defer speculative functionality. Avoid
  promising incidental behavior.
- Separate requirements from assumptions, preferences and incidental
  behavior. Investigate discrepancies among requirements, documentation,
  tests and implementation.
- Judge existing and proposed solutions by the same criteria on the same
  use cases. Require evidence that benefits justify costs and risks.
- Design for simplicity and efficiency from the outset. Choose the simplest
  satisfactory solution. Consider removal, composing existing facilities
  and relying on documented preconditions. Identify which work, state and
  failure paths disappear and which move to callers. Count the marginal
  cost to the API, implementation, tests, documentation and maintenance.
  Line counts alone prove little.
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
- Compare client code for a common task, composition with another API and
  recovery after failure. Justify convenience APIs by showing substantial
  gains in clarity, safety or discoverability over existing calls.
- Keep names, argument order, defaults, ownership, results and errors
  consistent for equivalent operations. Preserve meaningful differences.
  Avoid features added solely for symmetry.
- Keep each overload set focused on one operation. Clarify argument roles
  at the call site. Use predictable, safe defaults or require a choice.
- Check overload selection and implicit conversions in direct construction
  and wrapper calls. Avoid silent loss of information, changes in SQL
  meaning and borrows that outlive conversion temporaries.
- Use types to express invariants and ownership of results. Use
  `[[nodiscard]]` when ignoring a result is likely to be a mistake.
- Preserve distinctions between absence, empty values, SQL NULL, pending
  work, failure and unknown outcomes. Make blocking, database interaction,
  state changes and data consumption predictable.
- Preserve type and size information needed to select conversions, check
  bounds or avoid extra work. Allow composition without needless conversions,
  intermediate storage or synchronization.
- Constrain templates to intended inputs. Require only operations they use.
  Check which overloads remain viable when a constraint fails. Define
  customization precedence. Keep implementation details private.

## Ownership and Lifetime

- Follow C++ conventions. Distinguish object lifetime, storage validity,
  resource usability and permission to act.
- Prefer value semantics, direct ownership and RAII. Share ownership when
  independent lifetimes require it. Avoid cycles and needless retention.
- Prefer borrowing during calls and owning retained data. Allow longer
  borrows when callers can tell how long to keep the storage valid.
  Identify the owner, permitted mutations and aliases, and invalidation.
- Trace borrows through conversions, nested and returned values, callbacks
  and cleanup. Allow temporaries that survive the last use. Include
  resources needed to destroy retained values.
- For copies, moves and consumption, consider existing borrows, cleanup of
  replaced resources and resulting states, even on failure. Keep moved-from
  objects safe to destroy and, where supported, reassign.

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
  complete fallible preparation before the first observable change or
  irreversible step. Otherwise identify what can change on failure.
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
- Assume callers honor documented preconditions. For obligations callers
  can readily meet without knowing library internals, documentation alone
  is sufficient by default. This includes lifetime, aliasing, mutation,
  reentrancy, threading and customization requirements.
- Prefer preventing mistakes through API design and compile-time constraints.
  Check which valid uses a restriction would exclude. Consider inexpensive
  debug assertions for diagnosing precondition violations.
- Justify runtime enforcement of preconditions by the likelihood and impact
  of accidental misuse, the reliability of detection and the implementation,
  build and runtime costs to correct callers. Prefer checks using existing
  state that preserve ownership and exception guarantees.
- Avoid extra state, ownership, allocations, copies, synchronization,
  validation passes and control flow solely to protect against violations
  of clear preconditions.

## Callbacks and Concurrency

- Specify when each callback runs, which operations it may perform on
  the objects involved and how exceptions are handled. Never let exceptions
  escape through native C callbacks.
- Account for actions the contract permits, including exceptions, reentry,
  ownership transfers and invalidation during construction, copying,
  replacement or destruction. Establish invariants before yielding control,
  preserve required lifetimes and recheck only what could have changed.
- Limit critical sections to work that needs synchronization. Keep blocking
  I/O, calls to user code and destruction of user-provided objects outside
  internal locks where possible.
- Distinguish ownership, reentrancy protection and synchronization.
  Document reentrancy and thread safety separately. Define ownership and
  access between calls. Release resources and exclusive access promptly.

## Implementation and Portability

- Follow [project formatting](doc/Development.md#formatting). Prefer standard
  C++ and minimal dependencies.
- Use clear `snake_case` names for project-defined identifiers, including
  types and concepts. Single-word template parameters may start with a
  capital letter, as in `Max` or `Row`. Short names such as `T`, `Ts` and
  `I` are fine. Never use camelCase or PascalCase for multiword names.
  Use `UPPER_SNAKE_CASE` for macros. Preserve externally defined names.
  Apply these rules to tests, examples and documentation snippets too.
- Use brief comments to explain non-obvious constraints and invariants.
  If correct code looks like a mistake, explain what the apparent fix
  would break. Explain current behavior and rationale without narrating
  implementation history. Correct or remove stale comments. Omit obvious
  restatements.
- Prefer ordinary functions and concrete types when equally expressive.
  Keep type-independent logic outside templates where practical. Consider
  readability, diagnostics, debugging, compile times and code size.
- Keep public headers self-contained and include dependencies directly.
- Check that forwarding preserves the intended constness, value category
  and exception specification on each path, including fallbacks.
- Follow [doc/Requirements.md](doc/Requirements.md). Distinguish language
  and standard library support, build-time and runtime libpq versions and
  server capabilities. Avoid assumptions about representation or locale.
- Prefer feature-test macros or checks for the exact capability used.
  Isolate workarounds. Add a brief comment at the workaround explaining
  which toolchains are affected, what fails with the natural implementation
  and when the workaround can be removed, if known. Include a diagnostic
  identifier or upstream issue reference when useful. Apply this to tests
  and build scripts too. Remove obsolete workarounds.

## Performance

- Eliminate unnecessary work first. For representative workloads, identify
  who pays, how often and how costs scale in typical and worst cases.
  Minimize costs to callers who never use the feature.
- Return same-type prvalues directly to preserve guaranteed copy elision.
  Return named locals without `std::move` to allow named return value
  optimization (NRVO) and implicit moves. Keep code correct without NRVO.
  Use explicit moves when transferring from members or other expressions
  that do not move implicitly.
- Assess compile time, runtime, peak and retained memory, and binary size
  separately. Compare algorithms and data structures by scans, allocations,
  copies and synchronization. Assess absolute costs and their share of
  both taoPQ's work and the complete operation.
- Separate client work, communication and PostgreSQL work. Scrutinize extra
  commands and round trips independently. Account for contention and how
  long callers hold connections, transactions, locks and snapshots.
- Track time to submission, first useful result and completion alongside
  throughput. Consider when buffered requests can reach the server. Overlap
  independent work where practical without weakening failure guarantees.
- Distinguish measurements, derived costs, estimates and unknowns. Measure
  before adding complexity for performance. Keep evidence to reassess
  non-obvious optimizations.
- Document complexity and resource guarantees callers can rely on. Specify
  what counts toward each bound and when it applies. Treat these guarantees
  as correctness requirements.

## Testing

- Test new behavior, both sides of changed boundaries and failure paths.
  Add regression tests for fixes. Where practical, verify that each fails
  for the expected reason on the original code.
- Check state, resource release, recovery and reuse after failure. Inject
  failures to reach otherwise hard-to-test paths. Keep checks active in
  release builds.
- Test static guarantees at compile time. Pair rejected inputs with nearby
  valid cases. Instantiate function bodies with types that exercise the
  affected overloads, customizations and fallbacks.
- Use PostgreSQL integration tests for database behavior.
- Prefer deterministic synchronization over sleeps and deterministic tests
  for allocation and round-trip guarantees. Keep timing benchmarks separate.

## Documentation

- Check documentation with every change, including refactoring and changes
  to requirements, tests or tooling. Update all affected documentation,
  examples and comments in the same change, even when the API is unchanged.
- Read and follow the [documentation and example guidelines](doc/Documentation-Guidelines.md)
  when writing or reviewing documentation or examples.

## Compatibility

- Follow the [compatibility](doc/Development.md#compatibility) and
  [versioning](doc/Development.md#versioning) policies. Check for changes
  to public contracts even in fixes and documentation-only changes.

## Verification

- Review the final diff against the starting state and the request. Account
  for pre-existing edits. Check for omissions and unintended changes to
  accepted and rejected inputs, results, side effects and guarantees.
- Follow [doc/Development.md](doc/Development.md). Choose checks that would
  expose the failure modes of the change. Where practical, run affected
  tests locally and the full suite for shared or wide-ranging changes.
- Check formatting and warnings. Test changed public headers independently.
  Use relevant sanitizers for lifetime, memory or concurrency changes.
- For each change in the final diff, search beyond the edited files for
  affected names, the previous behavior and the reasons behind existing
  advice. Check the README, user and contributor guides, reference pages,
  examples and comments. Correct stale claims about costs, guarantees and
  test coverage, including explanations of why an example uses an API.
- Before finishing, compare the affected guidance with the previous
  contract and related pages. Verify signatures, defaults and behavior
  against requirements, headers, implementation and tests. Include
  passages left unchanged. Link and snippet checks cannot verify prose.
- Run the [documentation checks](doc/Development.md#checking-documentation)
  for every change. Verify affected navigation and snippets in context.
  Where practical, test commands and compile and run complete
  examples under the stated prerequisites.
- When assessing compatibility, build and run representative unchanged
  clients from a prior release, including generic code and customizations.
- Show work avoided through analysis or instrumentation. Verify speedups
  against equivalent baselines on representative workloads. Repeat runs in
  optimized builds. Report environment, absolute and relative results,
  variability and regressions.
- Report checks, results, assumptions and limitations. For material gaps,
  explain what prevented verification and what remains uncertain. Distinguish
  new failures and static analysis findings from the baseline.

## Reviews

- Use the [review roadmap](doc/Development.md#release-review-roadmap) to
  plan focused reviews. Report revision, scope, assumptions, decisions
  and deferred work separately for significant reviews.
- Check contracts against call sites, implementation and tests. Look for
  counterexamples under documented usage. Compare related paths to find
  shared defects and distinguish intentional differences.
- For each safeguard, ask what would break without it. Distinguish failures
  under supported usage from caller violations. Count the complexity and
  cost to correct callers even when the protected case never occurs.
- Report unnecessary safeguards as diligently as missing ones. Consider
  whether a simpler contract would remove the need for them. Identify the
  uses and guarantees affected and discuss contract changes with the
  maintainer before implementation.
- Distinguish confirmed defects from ambiguities, documented limitations,
  optional improvements, preferences and unverified concerns.
- For substantive findings, give the location, requirement, evidence,
  impact, uncertainty and recommended remedy with trade-offs. For defects,
  show the triggering sequence, resulting state and violated guarantee.

## Release Readiness

- Follow the [release checklist](doc/Development.md#release-checklist).
  Resolve blockers before release and record the release decision.
