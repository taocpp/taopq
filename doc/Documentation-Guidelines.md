# Documentation and example guidelines

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Use these guidelines when writing or reviewing taoPQ documentation and examples.
See [Checking documentation](Development.md#checking-documentation) for registering examples, linking excerpts to source files and verifying changes.

## Audience and organization

- Review structure and coverage before individual pages. Support lookup by
  task and API name. Reconsider APIs that make simple tasks hard to explain.
- Orient readers, teach through tutorials, solve tasks in how-to guides and
  explain design choices. Separate migration and contributor guidance from
  current usage.
- Write each section for its intended audience. Keep information that helps
  readers make decisions, perform tasks or diagnose problems. Put maintenance
  rationale and verification procedures in contributor documentation.
  Omit details that serve neither audience.
- Before removing or merging instructions, check that the remaining guidance
  covers the same tasks, supported setups and failure cases. Keep distinct
  prerequisites, alternatives and recovery steps.
- Describe current behavior and its rationale in documentation and code
  comments. Avoid narrating implementation history. Keep comparisons with
  earlier taoPQ versions in the [migration guide](Migration.md).
- Document the conclusions of experiments where they affect usage or
  maintenance. Leave discarded designs and one-off measurements in Git
  history or review reports.

### Choosing the page structure

- **Guides** lead with the task and a short working example where practical.
- **Reference pages** lead with the purpose of the API. On longer pages,
  follow it with a compact, linked [overview of operations](#reference-layout).
- **Mixed chapters** serve both readers following a task and readers looking
  up an operation. Link to the common tasks and the reference near the top.
  Structure each part as you would a standalone guide or reference page.

## Information hierarchy

- Lead task-oriented sections with the simplest safe solution. State essential
  prerequisites, then show a short working example where practical. Aim for
  5–10 lines when that leaves room for required setup and cleanup.
- Show recommended usage and common operations first. In guides, link to
  the reference for less common overloads and advanced options. Explain
  serious failure modes alongside the operations they affect, even when
  those failures are rare.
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

## API reference

- Keep the API reference authoritative and complete. Humans and AI assistants
  should be able to determine whether a call is valid, what it does and what
  it guarantees afterward without reading the implementation.
- Specify accepted inputs, defaults, preconditions, results, effects,
  blocking, availability and limitations. State what APIs borrow, copy,
  retain or consume. Define lifetimes and invalidation.
- Explain pending work, completion, cancellation and abandonment. Describe
  exception guarantees, what remains usable and how to recover.
- State which operations, types and conditions each rule covers. Preserve
  that scope in tables, summaries and examples. Link to shared rules and
  state exceptions locally. Distinguish taoPQ guarantees from implementation
  details and PostgreSQL or libpq behavior.

### Reference layout

- Group operations by purpose. Present common operations first. Separate
  advanced and low-level facilities where this improves navigation.
- Choose the simplest useful overview. Use a summary table when readers
  benefit from comparing operations, their purpose and important differences.
  A linked list or synopsis may suffice. Keep detailed contracts in the
  corresponding entries.
- Give each logical operation a descriptive heading and a stable link target.
  Document overloads together. Explain shared behavior once and identify
  differences explicitly. Group closely related operations under one heading
  when separate entries would repeat the same information.
- Lead each entry with the operation's purpose and a readable signature or
  call form. Follow with applicable requirements, results, effects, failure
  guarantees, recovery and examples. Omit unnecessary boilerplate.

### Signatures and constraints

- Omit implementation machinery from primary signatures. Explain constraints
  in plain language and link to public concepts and customization requirements
  where useful.
- Identify simplified signatures and explain their notation. Preserve
  distinctions that affect valid calls, overload selection, defaults,
  ownership, lifetime, return types and exception guarantees.
- Give the complete overload set and precise constraints in the detailed
  reference. When an overview combines overloads, link directly to the
  entry that explains their differences.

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

- Show realistic tasks using the recommended APIs safely. State prerequisites
  and expected results. Simplify setup, explain omitted steps and identify
  intentional misuse. Link to tested examples for complex workflows and
  recovery.

### Formatting code examples

- Follow the [project style](Development.md#formatting) for C++ spacing,
  braces and indentation. Indent each level by three spaces and align
  continuation lines consistently.
- Use blank lines to separate logical steps such as setup, execution and
  result handling. Use a block with braces on their own lines when it
  helps readers see where a resource's lifetime ends.
- Aim for about 60 columns so examples fit beside the manual's sidebar.
  Break long calls between arguments, SQL between clauses and method
  chains before the next call. Move long comments above the code.
  Keep shell commands copyable.
- Limit lines to 80 columns including indentation. The checker expands
  tabs to eight-column stops. Label pseudocode blocks `pseudocode`.
  Reserve `text` for literal output, which is exempt from the limit.
- Check the rendered example on desktop and narrow screens. Choose line
  breaks that keep related expressions together even when the browser
  wraps long lines. Keep linked excerpts in sync with their source files.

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
