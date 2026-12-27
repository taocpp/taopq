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
  would break. Correct or remove stale comments. Omit obvious restatements.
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
  Isolate workarounds, name the affected configurations and state when
  the workaround can be removed. Remove obsolete workarounds.

## Performance

- Eliminate unnecessary work first. For representative workloads, identify
  who pays, how often and how costs scale in typical and worst cases.
  Minimize costs to callers who never use the feature.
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
- Review structure and coverage before individual pages. Support lookup by
  task and API name. Reconsider APIs that make simple tasks hard to explain.
- Orient readers, teach through tutorials, solve tasks in how-to guides and
  explain design choices. Separate migration and contributor guidance from
  current usage.
- Write each section for its intended audience. Keep information that helps
  readers make decisions, perform tasks or diagnose problems. Put maintenance
  rationale and verification procedures in contributor documentation.
  Omit details that serve neither audience.
- Before removing or merging instructions, check that the remaining guidance
  covers the same tasks, supported setups and failure cases. Keep distinct
  prerequisites, alternatives and recovery steps.
- Describe current behavior and its rationale in documentation and code
  comments. Avoid narrating implementation history. Keep comparisons with
  earlier taoPQ versions in the [migration guide](doc/Migration.md).
- Document the conclusions of experiments where they affect usage or
  maintenance. Leave discarded designs and one-off measurements in Git
  history or review reports.
- Keep the API reference authoritative and complete. Humans and AI assistants
  should be able to determine whether a call is valid, what it does and what
  it guarantees afterward without reading the implementation.
- Group related operations. Specify accepted inputs, defaults, preconditions,
  results, effects, blocking, availability and limitations. State what APIs
  borrow, copy, retain or consume. Define lifetimes and invalidation.
- Explain pending work, completion, cancellation and abandonment. Describe
  exception guarantees, what remains usable and how to recover.
- State which operations, types and conditions each rule covers. Preserve
  that scope in tables, summaries and examples. Link to shared rules and
  state exceptions locally. Distinguish taoPQ guarantees from implementation
  details and PostgreSQL or libpq behavior.
- Prefer short, active sentences with explicit subjects and consistent
  technical terms. Avoid idioms and ambiguous references.
- Use `must` and `must not` for obligations and prohibitions, `should` for
  advice, `may` for permission, `can` for capability and `might` for
  possibility. State guarantees in the present tense. Distinguish a
  requirement from a recommended way to meet it.
- Put conditions and warnings before actions. Explain restrictions and
  consequences. Prefer one instruction per step.

### Examples

- Show realistic tasks using the recommended APIs safely. State prerequisites
  and expected results. Simplify setup, explain omitted steps and identify
  intentional misuse. Link to tested examples for complex workflows and
  recovery.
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
  preconditions, weaker guarantees, higher minimum requirements and dropped
  support break compatibility, even through documentation alone.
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
  Resolve correctness defects under supported usage, contract violations
  and broken project packages before release.
- Settle API, ownership, compatibility and support decisions before 1.0.
- For remaining regressions, limitations and verification gaps, base the
  release decision on the affected users, severity, available workarounds
  and uncertainty. Optional improvements and third-party packaging can wait.
