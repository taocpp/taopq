# API reference

[Agent instructions](../AGENTS.md) · [Documentation](Documentation.md)

Apply these guidelines to the API index and reference entries, including
those in mixed chapters. Check each contract against the public headers,
implementation and tests. Distinguish taoPQ guarantees from implementation
details and PostgreSQL or libpq behavior. Resolve new commitments with the
maintainer before publishing them.

## Reference layout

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

## Detailed reference entries

Use these points for writing and review. Can readers determine the applicable
overload and its contract without reading the implementation? Omit inapplicable
items and choose the order and format that make the answer easiest to find.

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

## Signatures and constraints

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
  the shorthand in the [API index](../doc/API.md#reading-the-reference).
  Define local names where needed and keep exact declarations inside the block.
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

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
