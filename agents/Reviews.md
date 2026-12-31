# Reviews

[Agent instructions](../AGENTS.md)

Follow the requested scope. Use the [review roadmap](../maintenance/Release.md#release-review-roadmap)
for comprehensive reviews and release assessments. For significant reviews,
identify the revision, scope, assumptions, decisions and deferred work.
In comprehensive reviews, ask “What would we build today?” Identify
assumptions we can now drop and requirements a simpler design must meet.

- Derive expected behavior from the contracts before checking call sites,
  implementation and tests. Look for counterexamples under documented
  usage, especially where tests share assumptions with the implementation.
  Compare related paths to distinguish shared defects from intentional
  differences.
- Review [diagnostics](Development.md#diagnostics) for common mistakes and
  significant failures. Can callers locate the cause and decide how to
  correct or recover from it? Flag misleading or lost context even when
  the operation still fails as expected.
- Weigh unnecessary safeguards as carefully as missing ones. Ask what
  would break without each check, which valid uses it excludes and what
  correct callers pay. Consider whether a simpler contract would suffice.
- Lead with material findings. Distinguish confirmed defects from
  ambiguities, documented limitations, optional improvements and unverified
  concerns. Give the location, evidence, impact on callers or maintainers
  and recommended remedy, including uncertainty and trade-offs.
- For defects, prefer a minimal reproduction through the public API.
  Show the triggering sequence, resulting state and violated guarantee.
  Distinguish caller violations from failures under supported use.

If the current approach is sound, say so. Do not invent findings or
recommendations to demonstrate thoroughness.
