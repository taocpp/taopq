# Development

[Agent instructions](../AGENTS.md)

## Design and Decision-Making

- During design, ask whether the problem belongs in taoPQ and which
  requirements are necessary. Avoid speculative features and promises
  about incidental behavior.
- When writing or reviewing an implementation, follow settled decisions.
  Revisit only those affected by new evidence, changed requirements or
  conflicts between the contract, documentation, tests and implementation.
- Compare alternatives on the same concrete use cases. Choose the simplest
  solution that meets the requirements. Before adding a feature or safeguard,
  consider removing a restriction, composing existing facilities or relying
  on a documented precondition.
- Show evidence that the benefits justify the costs and risks to callers
  and maintainers.
  Account for work, state and failure paths removed or shifted to callers.
  Consider the impact on the API, tests, documentation and maintenance.
  Count how many otherwise independent components must know about the change.
- Prefer APIs and implementations that make intent clear through names,
  types and structure.
- Make correctness easy to verify. Keep related logic, state and invariants
  together. Make control flow, dependencies, ordering and side effects clear.
- Prefer direct code. Use abstractions to improve usability, isolate
  complexity, enforce invariants or share rules. Allow repetition when
  sharing would obscure differences or couple independent changes.
- Record the reasons for significant decisions. Review and verify
  refactoring separately from fixes and behavior changes.

## Public API Design

- Make correct use natural and discoverable. Follow applicable C++ and
  PostgreSQL conventions. Count preconditions, special cases and implicit
  dependencies as API complexity.
- Make APIs complete for their intended use. Consider the full lifecycle,
  including inspection, modification, completion and recovery. Look for
  missing operations that force callers to duplicate state, rely on
  implementation details or use unsafe workarounds.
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
- Constrain templates for taoPQ's requirements and the operations they
  invoke. Leave callers responsible for satisfying the requirements of
  their own types and external libraries. Avoid reproducing those
  requirements in taoPQ unless doing so prevents a significant,
  demonstrated problem.
- Check which overloads remain viable when a constraint fails. Define
  customization precedence. Keep implementation details private.

### Diagnostics

- Treat diagnostics as part of public API design. Identify the failed
  operation, offending input or declaration and unmet requirement in terms
  callers understand without knowing taoPQ internals. Suggest a correction
  when the cause is clear.
- Weigh the time callers repeatedly spend diagnosing a problem against
  implementation complexity, maintenance and build or runtime costs.
  A common, obscure failure can justify extra work to explain it. Justify
  [enforcing a precondition](#defensive-programming) separately.

**Compile time**

- Name concepts after the requirements callers must meet. Keep the cause
  visible through overload resolution and template substitution. For
  example, an invalid ownership declaration should lead callers to that
  member instead of suggesting a missing conversion function.
- Preserve the ability to probe taoPQ's supported operations in generic
  code. Avoid hard errors from `static_assert` where a constraint must
  evaluate to `false`. Accept the usual limitations of C++ constraints,
  including requirements enforced only inside function bodies.
- Compare actual compiler output for representative public calls, including
  calls through wrappers. Check whether the relevant cause is visible
  with default diagnostic settings.

**Runtime**

- Include useful context such as a column index, parameter position or
  expected and actual sizes. Avoid unnecessary disclosure of input data.
  Do not guess at causes.
- Preserve the original failure when translating errors. Capture context
  before it is lost and avoid repeating the same message at each layer.
  Distinguish failures that require different recovery actions.

## Ownership and Lifetime

- Distinguish object lifetime, storage validity, resource usability and
  permission to act.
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
- For closed enums, prefer exhaustive switches so compilers can flag
  missing cases when values are added. Handle unknown values from
  external interfaces.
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
- Avoid silently substituting a default value or a different operation
  after failure. Fallbacks must preserve the contract, including observable
  effects and failure guarantees.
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

- Follow [project formatting](../doc/Development.md#formatting). Prefer standard
  C++ and minimal dependencies.
- Use brief comments to explain non-obvious constraints and invariants
  where they are enforced. Explain caller-specific reasons at the call site.
  If correct code looks like a mistake, explain what the apparent fix would
  break. Omit obvious restatements and implementation history. Correct or
  remove stale comments.
- Prefer ordinary functions and concrete types when equally expressive.
  Keep type-independent logic outside templates where practical. Consider
  readability, diagnostics, debugging, compile times and code size.
- Keep public headers self-contained and include dependencies directly.
- Check that forwarding preserves the intended constness, value category
  and exception specification on each path, including fallbacks.
- Follow [doc/Requirements.md](../doc/Requirements.md). Distinguish language
  and standard library support, build-time and runtime libpq versions and
  server capabilities. Avoid assumptions about representation or locale.
- Prefer feature-test macros or checks for the exact capability used.
  Isolate workarounds. Add a brief comment at the workaround explaining
  which toolchains are affected, what fails with the natural implementation
  and when the workaround can be removed, if known. Include a diagnostic
  identifier or upstream issue reference when useful. Apply this to tests
  and build scripts too. Remove obsolete workarounds.

### Parentheses

In C++ code, including tests, examples and documentation, use parentheses
to show how conditions are grouped.

- Parenthesize comparisons used as operands of `&&` or `||`.
- Parenthesize any operand of `?:` whose outermost operator is a
  comparison, `&&` or `||`.
- Parenthesize a comparison when it is the entire right-hand side of
  `=` in an assignment or variable initialization. Leave direct and list
  initialization alone.
- Parenthesize binary arithmetic, shift and bitwise expressions used as
  operands of comparisons. Keep ordinary precedence within the calculation.
- Parenthesize groups joined by `&&` when they are operands of `||`.
- Leave simple Boolean operands, calls and unary negations unwrapped.
  Avoid redundant parentheses around a whole condition or within a chain
  of the same logical operator.
- Apply the same rules to template constraints. Treat concept checks,
  Boolean type traits, requires-expressions and fold expressions as
  individual Boolean operands. Preserve parentheses required by C++ syntax.
- If grouping still leaves a condition hard to read, name its parts.

```cpp
const bool timeout = ( test == scenario::timeout );
ready = ( status != pending );
const auto label = ( count == 1 ) ? "row" : "rows";
const auto result = ( ready && ( count > 0 ) ) ? first : fallback;
const bool valid = strict ? ( count == limit ) : ( count <= limit );

if( ( ( a + b ) < limit ) && ready ) {
   // ...
}
if( ( valid && !empty() ) || ( ( flags & mask ) != 0 ) ) {
   // ...
}
```

### Naming

- Choose names that are unambiguous in their enclosing scope. Consider
  how they read at call sites and alongside related declarations.
- Use clear `snake_case` names for project-defined identifiers, including
  types and concepts. Single-word template parameters may start with a
  capital letter, as in `Max` or `Row`. Short names such as `T`, `Ts` and
  `I` are fine. Do not use camelCase or PascalCase for multiword names
  outside the Qt exception below.
  Use `UPPER_SNAKE_CASE` for macros. Preserve externally defined names.
  Apply these rules to tests, examples and documentation snippets too.
- Use the `co_` prefix for public methods that create operations exclusively
  for `co_await`, as in `stream.co_next()` and `writer.co_finish()`.
  A synchronous call such as `writer.finish()` should fail to compile on
  a nonblocking writer. Keep `*_start()` for attempts callers can also poll.
- For Qt-specific code in `integration/qt/` and `integration/qt_task/`,
  follow Qt conventions for classes (PascalCase) and functions, signals
  and variables (camelCase). Keep framework-independent code such as
  `query()`, `clock_type` and `check_deadline()` consistent across examples.
  Preserve those names in documentation excerpts.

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
