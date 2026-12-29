# Review instructions

[Agent instructions](../AGENTS.md)

## Reviews

- Use the [review roadmap](../maintenance/Release.md#release-review-roadmap) to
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
