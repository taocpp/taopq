# Reviews

[Agent instructions](../AGENTS.md)

Follow the requested scope. Use the [review roadmap](../maintenance/Release.md#release-review-roadmap)
for comprehensive reviews and release assessments. For significant reviews,
identify the revision, scope, assumptions, decisions and deferred work.

- Check relevant contracts against call sites, implementation and tests.
  Look for counterexamples under documented usage. Compare related paths
  to distinguish shared defects from intentional differences.
- Weigh unnecessary safeguards as carefully as missing ones. Ask what
  would break without each check, which valid uses it excludes and what
  correct callers pay. Consider whether a simpler contract would suffice.
- Lead with material findings. Distinguish confirmed defects from
  ambiguities, documented limitations, optional improvements and unverified
  concerns. Give the location, evidence, impact and recommended remedy,
  including uncertainty and trade-offs.
- For defects, show the triggering sequence, resulting state and violated
  guarantee. Distinguish caller violations from failures under supported use.

If the current approach is sound, say so. Do not invent findings or
recommendations to demonstrate thoroughness.
