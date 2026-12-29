# Testing and verification

[Agent instructions](../AGENTS.md)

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

## Verification

- Review the final diff against the starting state and the request. Account
  for pre-existing edits. Check for omissions and unintended changes to
  accepted and rejected inputs, results, side effects and guarantees.
- Follow [doc/Development.md](../doc/Development.md). Choose checks that would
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
- Run the [documentation checks](../doc/Development.md#checking-documentation)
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
