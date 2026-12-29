# Documentation and example guidelines

[Agent instructions](../AGENTS.md)

Use these guidelines when writing or reviewing taoPQ documentation and examples.
Follow [Examples and excerpts](../maintenance/Testing.md#examples-and-excerpts)
to register examples and link excerpts to source files. Verify changes with
the [documentation checks](../doc/Development.md#checking-documentation).

## Respect readers’ and maintainers’ time

- Minimize the effort needed to find, understand and apply a complete
  answer. Consider what readers must read, follow, remember or infer.
- Prefer the shortest complete explanation. Preserve distinctions that
  affect correct use, safety and recovery.
- Keep related information together. Repeat essential advice where it
  prevents mistakes or saves a trip to another section.
- Give each guarantee one authoritative location. Keep summaries easy to
  check against it when the contract changes.
- Weigh the time spent writing and maintaining a passage against the
  time it saves each reader and how often readers need it.

## Audience and organization

- Review structure and coverage before individual pages. Support lookup by
  task and API name. Reconsider APIs that make simple tasks hard to explain.
- Orient readers, teach through tutorials, solve tasks in how-to guides and
  explain design choices. Separate migration and contributor guidance from
  current usage.
- Write each section for its intended audience. Keep information that helps
  readers make decisions, perform tasks or diagnose problems. Keep [CONTRIBUTING.md](../CONTRIBUTING.md)
  a brief invitation to share work at any stage. Leave conventions, testing
  and documentation follow-up to maintainers. Keep build instructions in
  the manual, specialized checks and rationale in the [maintenance notes](../maintenance/README.md)
  and agent instructions in this directory.
  Omit details that serve neither audience.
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
  follow it with a compact, linked [overview of operations](#reference-layout).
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
- Build the tutorial around one example. Keep code close to its explanation
  and introduce example-specific helpers before using them. Move optional
  variations after the main walkthrough when they interrupt the sequence.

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

Keep the API reference authoritative and complete for human readers and
AI assistants. Apply these requirements to detailed entries, including
those in mixed chapters. Tutorials, guides, explanations and overviews should
link to the full contract and keep the safety advice needed for the task
beside the example or instruction.

### Reference layout

- Group operations by purpose. Present common operations first. Separate
  advanced and low-level facilities where this improves navigation.
- Organize the API index by what readers want to accomplish. Make purpose
  labels understandable before readers know the API names or which object
  provides an operation. Link to the same entry from each place readers
  are likely to look for it.
- Choose the simplest useful overview. Use a summary table when readers
  benefit from comparing operations, their purpose and important differences.
  A linked list or synopsis may suffice. Keep detailed contracts in the
  corresponding entries.
- Link named operations and types directly to their authoritative entries,
  including from indexes, tables and related chapters. Use broader links
  for readers exploring a topic.
- When a synopsis, call summary, table and prose overlap, keep each only
  if it answers a distinct question or makes lookup easier.
- Give each logical operation a descriptive heading and a stable link target.
  Document overloads together. Explain shared behavior once and identify
  differences explicitly. Group closely related operations under one heading
  when separate entries would repeat the same information.

### Detailed reference entries

Use this checklist to decide what to cover. Choose the order and format
that make the contract easiest to look up. Omit inapplicable items.
Use compact prose or inline labels for [row access](../doc/Result.md#row-access),
a table to compare [result conversions](../doc/Result.md#expected-rows-and-columns)
or subsections for [transaction outcomes](../doc/Transaction.md#committing-a-transaction).

- **Purpose and declarations** — Name the operation, say what it does and
  show its [public declarations](#signatures-and-constraints).
- **Requirements** — Specify availability, constraints, accepted inputs and
  limitations. Distinguish caller preconditions from conditions taoPQ checks.
- **Effects** — Describe state changes, database interaction and blocking.
  Explain pending work, completion, cancellation and abandonment.
- **Return value** — Cover special cases. State what the operation and its
  result borrow, copy, retain or consume. Define lifetimes and invalidation.
- **Exceptions** — Name operation-specific exceptions and their triggers.
  Use exception families and shared rules where they precisely describe
  what can reach the caller. Identify sources of propagated exceptions,
  including user code. Explain translation, nesting, suppression and separate
  reporting. A simple `noexcept` declaration can speak for itself.
- **Exception safety** — Say what stays unchanged, what can change, what
  remains usable and how to recover. Identify the objects and arguments
  covered by each guarantee. For database operations, distinguish local
  state, protocol and transaction state, and external effects. Separate
  failures before submission, uncertain outcomes and cleanup after confirmation.
- **Complexity** — State guaranteed time and resource bounds and when they apply.
- **Notes and examples** — Explain non-obvious consequences or illustrate use
  when this helps the reader.

Group failures by outcome when readers need to know what they can do
next. Keep each trigger, exception and resulting state together. Consider
overlapping failures and specify precedence where callers can rely on it.

Define the scope of shared rules such as
[allocation failures](../doc/Error-Handling.md#standard-exceptions)
once. Entries within that scope can rely on the rule without repeating or
linking it each time. Link directly to rules needed to interpret a call,
such as [SQL exception mapping](../doc/Error-Handling.md#sql-errors). State local
exceptions explicitly. Preserve scope in summaries and examples.

### Signatures and constraints

- Show the exact public declarations of all overloads, including deleted
  overloads. Preserve attributes, template parameters, constraints, defaults,
  `explicit`, `constexpr`, cv- and ref-qualifiers and exception specifications.
  Explain deduced return types and conditional `noexcept`.
- For long or repetitive overload sets, summarize the common case first.
  Explain meaningful differences directly so readers can choose a call
  without comparing declarations.
- Keep short, straightforward declarations visible. Use an expandable block
  when a simplified call is clearer or when overloads and constraints
  interrupt the explanation. Keep requirements, ownership, lifetimes and
  consequential failures visible when the block is closed. Link to a
  visible heading.
- Present closely related operations consistently, even when their overload
  sets differ in complexity. For example, use the same format for
  [selecting a row](../doc/Result.md#row-access) and
  [selecting a field](../doc/Result.md#selecting-a-field). Put call summaries
  near the start of each entry so readers can compare them quickly.
- For expandable declarations, show the common call and its result in the
  summary, as in `result.vector<T>() → std::vector<T>`. Include the receiver
  and arguments for member calls. Name the operations so readers can find
  them by searching. Group calls only when the same result applies. Explain
  this shorthand once per page and keep exact declarations inside the block.
- Use a descriptive summary when naming the operation or guarantee tells
  readers more than a sample call. For example, group copy, move and
  destruction declarations under one label. Keep the ownership rules visible.
- Where a declaration exposes internal machinery, identify and define any
  exposition-only notation used in its place. Explain precise constraints
  and overload selection in plain language. Link to public concepts and
  customization requirements.
- In overviews and guides, label simplified signatures and explain the
  notation. Preserve distinctions that affect valid calls, overload selection,
  defaults, ownership, lifetime, return types and exception guarantees.
  Link combined overloads to the entry that explains their differences.

### Reviewing a reference entry

Check the entry against the headers, implementation, tests and existing
contract. Distinguish taoPQ guarantees from implementation details and
PostgreSQL or libpq behavior. Resolve new commitments before publishing them.
Can a reader answer these questions without reading the implementation?

- Which calls compile, which overload is selected and what must the caller ensure?
- What does taoPQ check, do, return, retain or invalidate?
- Can the call block or communicate with PostgreSQL?
- Which exceptions can reach the caller, and under what conditions?
- If several conditions apply, which outcome, if any, is guaranteed?
- What can the caller rely on after success and after each failure?
- Which shared rules apply, and where does the operation differ?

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

- Follow the [project style](../doc/Development.md#formatting) for C++ spacing,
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
