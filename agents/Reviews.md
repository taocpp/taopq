# Reviews

[Agent instructions](../AGENTS.md)

Follow the requested scope. Use the [review roadmap](../maintenance/Release.md#release-review-roadmap)
for comprehensive reviews and release assessments.
In comprehensive design reviews, ask “What would we build today?” Identify
assumptions we can now drop and requirements a simpler design must meet.

## What to examine

- Assess whether proposed behavior solves the motivating problem before
  checking its implementation. Consider a narrower change or no change.
  In focused implementation reviews, respect
  [settled decisions](Development.md#design-and-decision-making).
- Derive expected behavior from the contracts before checking call sites,
  implementation and tests. Look for counterexamples under documented
  usage, especially where tests share assumptions with the implementation.
  Compare related paths to distinguish shared defects from intentional
  differences.
- Check whether [diagnostics](Development.md#diagnostics) help callers
  locate the cause and correct or recover from it. Flag misleading or
  lost context.
- Weigh unnecessary safeguards as carefully as missing ones. Ask what
  would break without each check, which valid uses it excludes and what
  correct callers pay. Consider whether a simpler contract would suffice.
- Distinguish existing defects from problems a change introduces or worsens.
  When attribution is uncertain, compare with the baseline under equivalent
  conditions.

## What to report

- Report material findings in order of importance. Group related findings
  by underlying cause. Omit minor preferences unless their cumulative
  effect matters.
- Distinguish confirmed defects from
  ambiguities, documented limitations, optional improvements and unverified
  concerns. Give the location, evidence, impact on callers or maintainers
  and recommended remedy, including uncertainty and trade-offs.
- For defects, prefer a minimal reproduction through the public API.
  Show the triggering sequence, resulting state and violated guarantee.
  Distinguish caller violations from failures under supported use.
- For coverage gaps, describe a plausible regression the tests would miss
  and how to expose it.
- For significant reviews, identify the revision, scope, assumptions,
  decisions and deferred work.

If the current approach is sound, say so. Do not invent findings or
recommendations to demonstrate thoroughness.
