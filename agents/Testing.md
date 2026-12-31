# Testing and verification

[Agent instructions](../AGENTS.md)

## Every change

- Review the diff against the request and starting state. Account for
  pre-existing edits, omissions and unintended changes.
- For each documentation change, identify what readers need to know or
  do differently. Omit changes that offer no practical benefit. A
  documentation check can conclude that no edits are needed.
- Update affected documentation, examples and comments in the same change.
  Run the [documentation checks](../doc/Development.md#checking-documentation).
- Report relevant checks, results and limitations. Explain material gaps
  and distinguish new failures or findings from the baseline.

## What to test

- Identify the behavior under test and ask what change to the library or
  runnable example would make the test fail. Exercise that code directly.
  A test helper can set up conditions or observe results, but it should
  never supply the behavior the test claims to verify.
- If an example could hide an unnecessary restriction, test another
  valid case that changes one assumption.
- When removing code, remove tests that covered only that code. Keep
  independent coverage of behavior that remains. Avoid copying a deleted
  helper into the test suite just to keep its tests passing.
- Test infrastructure safeguards directly when their failure has real
  consequences. For example, verify that a missing or blank test connection
  string cannot cause tests to use an application database.

## Checks by risk

Choose checks that could expose the failure modes of the change. Use
[Build and test](../doc/Development.md#build-and-test) for local setup and
[specialized testing](../maintenance/Testing.md) for targeted checks.
Where practical, run affected tests locally and the full suite for shared
or wide-ranging changes.

- **Code** — Check formatting and warnings. Test new behavior, both sides
  of changed boundaries and failure paths. Add regression tests for fixes
  and, where practical, verify they fail for the expected reason before
  the fix. Keep checks active in release builds.
- **Failure and recovery** — Check state, resource release and reuse.
  Inject failures to reach otherwise hard-to-test paths.
- **[Diagnostics](Development.md#diagnostics)** — For common mistakes and
  significant failures, inspect what callers see. When changing constraints
  or error handling, compare diagnostics before and after the change.
  Test essential information where practical. Avoid assertions tied to
  exact compiler wording.
- **Database behavior** — Use PostgreSQL integration tests.
- **Headers and templates** — Compile changed public headers independently.
  Test static guarantees at compile time. Pair rejected inputs with nearby
  valid cases. Instantiate bodies that exercise affected overloads,
  customizations and fallbacks.
- **Lifetime and concurrency** — Use relevant sanitizers for lifetime,
  memory or concurrency changes. Prefer deterministic synchronization
  over sleeps.
- **Behavior, requirements or technical guidance** — Search beyond the diff
  for affected names, prior behavior and the reasons behind existing advice.
  Check related passages, including unchanged ones, against the previous
  contract, headers, implementation and tests. Verify signatures, defaults,
  costs, guarantees and coverage claims. Automated checks cannot verify prose.
- **Documentation and examples** — Check affected navigation and snippets
  in context. Where practical, test changed commands and compile and run
  affected complete examples under the stated prerequisites.
- **Compatibility assessments** — Build and run representative unchanged
  clients from a prior release, including generic code and customizations.
- **Performance** — Use deterministic tests for allocation and round-trip
  guarantees. Show work avoided through analysis or instrumentation.
  Verify speedups separately with repeated optimized runs against equivalent
  baselines on representative workloads. Report environment, absolute and
  relative results, variability and regressions.
