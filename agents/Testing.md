# Testing and verification

[Agent instructions](../AGENTS.md)

## Every change

- Review the full diff against the request, starting state and applicable
  guidelines. Look for defects, unnecessary complexity and missing coverage.
  Account for pre-existing edits, omissions and unintended changes.
- Update affected documentation, examples and comments in the same change.
  Change only what helps readers understand or do something differently.
  Run the [documentation checks](../doc/Development.md#checking-documentation).
- Verify that checks exercised the intended behavior and configuration.
  Report checks and results. Explain material gaps, including skipped cases.
  Check whether failures and warnings predate the change and flag uncertainty.

## What to test

- Exercise the behavior directly. Ask what change to the library or
  runnable example would make the test fail.
- Distinguish public guarantees from intentional implementation regression
  coverage. Test implementation details only when they protect a specific
  property worth preserving. Avoid incidental restrictions on compatible
  API evolution.
- Keep key inputs, setup and assertions together. Share routine setup
  unless it obscures the scenario. Never let a helper supply the behavior
  under test.
- Test shared behavior where it is implemented. At other layers, focus
  on integration and what can fail independently.
- If an example could hide an unnecessary restriction, test a second
  valid case that changes one assumption.
- Remove tests that cover only deleted behavior. Preserve independent
  coverage of behavior that remains.
- Test infrastructure safeguards directly when their failure has real
  consequences. For example, verify that a missing or blank test connection
  string cannot cause tests to use an application database.

## Checks by risk

Use the [coverage map](../maintenance/Test-Coverage.md) to find tests
that could expose the failure modes of the change. See
[Build and test](../doc/Development.md#build-and-test) for local setup and
[specialized testing](../maintenance/Testing.md) for targeted checks.
Where practical, run affected tests locally and the full suite for shared
or wide-ranging changes. Reuse results that still cover the final change
and configuration. Rerun checks invalidated by later edits or new evidence.

- **Code** — Check formatting and warnings. Test new behavior, both sides
  of changed boundaries and failure paths. Add regression tests for fixes
  and, where practical, verify they fail for the expected reason before
  the fix. Keep checks active in release builds.
- **Failure and recovery** — If an unrelated failure could pass the test,
  check the exception type, error code or relevant diagnostics. Check state,
  resource release and reuse. Inject failures to reach hard-to-test paths.
- **Exception specifications** — Check guaranteed `noexcept` and test
  exception propagation directly. Cover both cases of conditional
  `noexcept`. Assert its absence only when this catches a specific failure
  other tests would miss.
- **[Diagnostics](Development.md#diagnostics)** — For common mistakes and
  significant failures, inspect what callers see. When changing constraints
  or error handling, compare diagnostics before and after the change.
  Test essential information where practical. Where disclosure is a risk,
  verify that diagnostics omit values meant to stay private. Avoid assertions
  tied to exact compiler wording.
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
- **Compatibility assessments** — Follow the
  [compatibility policy](../doc/Development.md#compatibility).
  Build and run representative unchanged
  clients from a prior release, including generic code and customizations.
  Check supported calls, documented behavior and guaranteed return types.
  For unspecified types, test their documented properties, operations and
  relationships with other types. Require exact function types, addressability
  or selection of a particular overload only where explicitly guaranteed.
- **Performance** — Use deterministic tests for allocation and round-trip
  guarantees. Show work avoided through analysis or instrumentation.
  Verify speedups separately with repeated optimized runs against equivalent
  baselines on representative workloads. Report environment, absolute and
  relative results, variability and regressions. Justify any conclusions
  about workloads beyond those measured.
