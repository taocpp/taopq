# Documentation and example guidelines

[Agent instructions](../AGENTS.md)

## Writing for the reader

- Give the shortest complete answer. Preserve distinctions that affect
  correct use, safety and recovery. Keep related information together.
- Document failure conditions, consequences and recovery. Omit diagnostic
  wording and incidental implementation details unless callers need them
  to use the API correctly.
- Give each guarantee one authoritative location. Keep summaries easy to
  check against it. Repeat essential advice where it prevents mistakes
  or saves a trip to another section.
- State general prerequisites in the requirements section. Assume readers
  meet them. Repeat a prerequisite only when it affects a decision,
  explains a failure or prevents a likely mistake.
- Weigh the cost of maintaining a passage against the time it saves readers
  and how often they need it.

## Audience and organization

- Keep what helps the intended audience make decisions, perform tasks or
  diagnose problems. For a broad review, check structure and coverage
  before individual pages. Support lookup by task and API name.
- Keep [CONTRIBUTING.md](../CONTRIBUTING.md) a brief invitation to share
  work at any stage. Leave conventions, testing and documentation follow-up
  to maintainers. Keep build instructions in the manual, specialized checks
  and rationale in the [maintenance notes](../maintenance/README.md) and
  agent instructions in this directory.
- Before removing or merging instructions, check that the remaining guidance
  covers the same tasks, supported setups and failure cases. Keep distinct
  prerequisites, alternatives and recovery steps.
- Describe current behavior and its rationale in documentation and code
  comments. Avoid narrating implementation history. Keep comparisons with
  earlier taoPQ versions in the [migration guide](../doc/Migration.md).
- Document the conclusions of experiments where they affect usage or
  maintenance. Leave discarded designs and one-off measurements in Git
  history or review reports.

### Choosing the page structure

- **Guides** lead with the task and a short working example where practical.
- **Reference pages** lead with the purpose of the API. On longer pages,
  follow it with a compact, linked overview of operations. Apply the
  [API reference guidelines](API-Reference.md) to indexes and entries,
  including those in mixed chapters.
- **Mixed chapters** can explain a concept, show a procedure and document
  an API. Link to each part near the top and make it usable on its own.

### Concepts

- Start with the rule that helps readers predict behavior. Explain the
  ordinary case before exceptions and distinguish ideas that are easy
  to confuse, such as ownership and permission to issue commands.
- Use a short example, comparison or diagram when it clarifies a
  relationship or state change. Explain the consequences for callers
  and link to procedures and detailed contracts.
- Check a combination of operations. Can readers tell what stays alive
  and valid, who can act next, what has completed and how to recover?

### Onboarding

- Give readers separate starting points for trying an example from a
  checkout and for using the library in their own application. Put prerequisites
  before the commands and expected output immediately after them. Explain
  intentional errors and how to recognize success.
- Open with a short, complete program that readers can copy into `main.cpp`.
  Include the headers, a concrete connection string without credentials,
  a bound value and the expected output. Explain what to change locally.
  If the program leaves exceptions uncaught, say so and link to error handling.
- Build the tutorial around one example. Keep code close to its explanation
  and introduce example-specific helpers before using them. Move optional
  variations after the main walkthrough when they interrupt the sequence.
- Make the minimum supported setup easy to identify. Separate mandatory
  prerequisites, feature-specific requirements and optional settings.
- Organize installation by starting point and goal. Keep the recommended
  path to a working application together. Link to any setup exceptions
  before the commands they affect and leave optional tuning for later.
- Identify the working directory and shell where they matter. Show
  alternatives when commands, environment variables or output paths
  differ materially across supported platforms.

### How-to guides

- Organize tasks around problems readers recognize before they know which
  API to use. Explain alternatives through the choices readers need to make.
- Give a usable answer or link directly to the procedure. Keep prerequisites,
  completion conditions and essential recovery steps close to the action.
  Leave detailed contracts and implementation costs available separately.
- Follow representative tasks from the manual and task index. Check where
  each link lands and what readers must search for or infer before acting
  safely.

### Migration

- Identify the source and target versions. Separate changes since the
  previous release from changes between development revisions.
- Lead with required build steps and a short checklist of changes that
  can affect data, ownership, diagnostics or recovery even when code
  still compiles. Link each check to its migration instructions.
- Use names and call patterns readers know from the old version. Explain
  what changed, why it matters and what to do. Use replacement tables for
  mechanical edits and short before-and-after examples for changed behavior.
- Verify advice against both versions. Where practical, compile and run
  the same client against both, then check the recommended replacement.

### Maintenance notes

- Preserve knowledge that would be expensive to reconstruct. Explain
  non-obvious constraints, invariants, trade-offs and failure modes.
- Organize implementation notes by subsystem, test coverage by behavior
  and procedures by task. Link to sources, tests and authoritative contracts.
- Lead procedures with prerequisites, commands and expected outcomes.
  Keep specialized investigations separately accessible.
- Explain what a test protects and why. Include implementation details
  only when they help reproduce, understand or diagnose a failure.
  Avoid duplicating details likely to change without affecting the guarantee.

### Reading on screen

- Design for developers on desktops and laptops. Review the rendered page
  on a typical 14-inch laptop, both full screen and beside an editor.
  Check that readers can find an operation, compare table entries and
  read examples and expanded declarations in both layouts. Check that the
  page outline and section links work with the sidebar open and closed.
- Keep identifiers intact in tables. Try shorter cells, fewer columns or
  separate tables before relying on horizontal scrolling. Check long names
  in both laptop layouts.
- Keep reference lookup practical on tablets. Support phones where practical
  without compromising laptop or desktop readability. On narrow screens,
  let wide tables and code blocks scroll horizontally when wrapping would
  obscure their structure. Keep prose within the window.

## Information hierarchy

- Lead task-oriented sections with the simplest safe solution. State essential
  prerequisites, then show a short working example where practical. Aim for
  5–10 lines when that leaves room for required setup and cleanup.
- Show recommended usage and common operations first. In guides, link to
  the full contract for overloads and advanced options. Keep essential
  safety advice and serious failure modes beside the affected operations,
  even when failures are rare.
- Keep paragraphs and lists short and focused. Group items by what readers
  want to accomplish. Use descriptive headings to break up long lists,
  synopses, tables and navigation menus. Keep closely related items together.
- Use GitHub-style alerts sparingly. Place `> [!WARNING]` immediately before
  an action where a mistake could have serious consequences. Explain what
  can go wrong and how to avoid it, especially for borrowed data, concurrent
  access and PostgreSQL transaction state. Reserve `> [!TIP]` for useful,
  optional advice. Keep routine instructions in prose.

When reviewing a page, check whether readers can find the recommended
solution, identify its requirements and discover alternatives without
reading the whole page.

## Language and instructions

- Prefer short, active sentences with explicit subjects and consistent
  technical terms. Avoid idioms and ambiguous references.
- Use `must` and `must not` for obligations and prohibitions, `should` for
  advice, `may` for permission, `can` for capability and `might` for
  possibility. State guarantees in the present tense. Distinguish a
  requirement from a recommended way to meet it.
- Put conditions and warnings before actions. Explain restrictions and
  consequences. Prefer one instruction per step.

## Examples

- Make runnable examples self-contained. Use public APIs and keep test
  infrastructure out of the source. Keep introductory programs in one file.
  Identify any additional files needed for more complex examples.
  Enforce the dedicated test database in the test launcher.
- Use ordinary `try` and `catch` blocks inside example functions. Avoid
  function-try-blocks, including on `main()`.
- Give each program a clear learning objective. Keep the relevant taoPQ
  operations easy to find. Move supporting code and test-specific checks
  out of the main flow where practical.
- Assume readers know C++ and are new to taoPQ. Use short comments to
  explain why ordering, ownership or error recovery matters, especially
  where changing a step could break the example. Skip comments that repeat
  the code. Keep detailed explanations and alternatives in the manual.
- List complete programs in the [examples index](../example/README.md)
  by task. Share build and run instructions and show how to recognize success.
- Explain non-obvious scenarios and distinguish example helpers and application
  policy from library functionality. Preserve the error handling and lifetime
  management readers need when adapting the code.

Show realistic tasks using the recommended APIs safely. State prerequisites
and expected results. Explain omitted steps and identify intentional misuse.
Link to tested examples for complex workflows and recovery. Follow
[Examples and excerpts](../maintenance/Testing.md#examples-and-excerpts)
to register programs and link excerpts to source files.

### Formatting code examples

- Follow the [naming conventions](Development.md#naming) and the
  [project style](../doc/Development.md#formatting) for C++ spacing,
  braces and indentation. Indent each level by three spaces and align
  continuation lines consistently.
- Prefer a few extra lines when they make the sequence easier to follow.
  Separate setup, execution and result handling with blank lines. Keep
  closely related operations together, such as a deadline check and the
  call it guards. Use a block with braces on their own lines when it helps
  readers see where a resource's lifetime ends.
- Aim for about 60 columns so examples fit beside the manual's sidebar.
  Break long calls between arguments, SQL between clauses and method
  chains before the next call. Move long comments above the code.
  Keep shell commands copyable.
- Limit lines to 80 columns including indentation. The checker expands
  tabs to eight-column stops. Label pseudocode blocks `pseudocode`.
  Reserve `text` for literal output, which is exempt from the limit.
- Check [both laptop layouts](#reading-on-screen). Choose line breaks
  that keep related expressions together. Keep linked excerpts in sync
  with their source files.

### SQL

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

### Deadlines and error handling

- Where practical, finish protocol work before unrelated conversions or
  callbacks can throw. Show how to recover or release the connection.
- Distinguish socket waits from deadlines for the entire operation. Check
  deadlines before submitting work and while processing buffered data.
- When reporting an exception, normally print `e.what()` so readers can
  diagnose failures. Avoid reporting the same error at every layer.
  Warn readers before sharing diagnostics or logging them in production.
  If a message is likely to expose sensitive data, omit it and explain
  why in a code comment.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
