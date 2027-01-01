# taoPQ agent instructions

taoPQ is a lightweight, modern C++ client library for PostgreSQL.
Preserve direct access to SQL and native PostgreSQL functionality.
Leave application policy and architecture to callers.

## Working with the maintainer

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
2. Simple, safe, expressive, consistent and predictable APIs with clear,
   actionable [diagnostics](agents/Development.md#diagnostics)
3. Simple, expressive, readable and maintainable implementation
4. Efficiency
5. Additional functionality and convenience

Correctness is mandatory. Honor public contracts and explicit maintainer
decisions. Weigh preferences in priority order. Justify exceptions to that
order with evidence of the costs and benefits.

## Respect users’ and maintainers’ time

Match investigation, implementation, verification and reporting to the scope
and risk of the task. Avoid unnecessary work, ceremony and repetition.

In design and reviews, judge significance by impact, frequency, extensibility
and reversibility. Look for small details with lasting or cumulative effects
on users. Consider whether the API can grow while preserving reasonable
existing uses. Avoid speculative features.

Consider who pays for a decision and how often, including time spent learning,
diagnosing, building and testing. Spend time once to save recurring effort
when the benefit justifies the maintenance cost.

Explore alternatives independently. Resolve routine details using judgment
and established conventions. Focus discussion on trade-offs, uncertainties
and opportunities for improvement that warrant the maintainer’s attention.
Stop when further investigation or refinement is unlikely to change the
decision or meaningfully improve the outcome.

## Task instructions

Read and follow the relevant sections for the task. Combine them as needed.

- **Every change** — Follow [verification](agents/Testing.md#every-change).
  Check for effects on documentation and public contracts, even in fixes,
  refactoring or documentation-only changes. Apply the
  [compatibility](doc/Development.md#compatibility) and
  [versioning](doc/Development.md#versioning) policies to contract changes.
- **Design, implementation and code review** — Use the
  [development guidelines](agents/Development.md).
- **Tests and coverage** — Select [checks by risk](agents/Testing.md#checks-by-risk)
  for the behavior affected by the change.
- **Writing or reviewing documentation and examples** — Use the
  [documentation guidelines](agents/Documentation.md). For API indexes and
  detailed entries, including those in mixed chapters, also use the
  [API reference guidelines](agents/API-Reference.md).
- **Reviews** — Follow the [review guidelines](agents/Reviews.md).
- **Releases** — Follow the [release checklist](maintenance/Release.md#release-checklist).
  Resolve blockers before release and record the release decision.

Consult the [maintenance notes](maintenance/README.md) for subsystem
rationale, specialized checks and release procedures.
