---
layout: page
title: PostgreSQL for modern C++
---

<div class="landing">
<div class="vp-doc">

::: warning Development in progress
We are currently refactoring substantial parts of taoPQ, including the public API.
Expect frequent breaking changes on `main`.
If you depend on taoPQ, we recommend pinning a release or a known-good commit.
:::

</div>
<section class="hero">
<div class="intro">
<p class="eyebrow">taoPQ &nbsp; / &nbsp; Development</p>
<h1>PostgreSQL for<br><span>modern C++</span></h1>
<p>Write SQL directly. Bind C++ values as parameters and read query results into your own types. Use <a href="./dev/Coroutines.html">coroutines</a> to run queries asynchronously on your event loop.</p>
<div class="actions">
<a href="./dev/Getting-Started.html">Get started <span aria-hidden="true">→</span></a>
<a href="./dev/API.html">API reference</a>
</div>
</div>
<div class="editor vp-doc">
<div class="file"><b aria-hidden="true">C++</b> main.cpp</div>

```cpp
<!-- first query -->
```

<div class="output"><span>Output</span><samp>Hello, Ada</samp></div>
</div>
</section>
<section class="explore">
<h2>Explore the manual</h2>
<div class="tiles">
<a href="./dev/Parameter-Type-Conversion.html">
<svg viewBox="0 0 24 24"><path d="M8 5 1 12l7 7M16 5l7 7-7 7M14 3l-4 18"/></svg>
<h3>Parameter types</h3>
<p>Bind strings, arrays and optional values, or define conversions for your own types.</p>
</a>
<a href="./dev/Connection-Pool.html">
<svg viewBox="0 0 24 24"><ellipse cx="12" cy="5" rx="9" ry="3"/><path d="M3 5v14a9 3 0 0 0 18 0V5M3 12a9 3 0 0 0 18 0"/></svg>
<h3>Connection pool</h3>
<p>Reuse database sessions, limit concurrent connections and control session resets.</p>
</a>
<a href="./dev/SQLSTATE.html">
<svg viewBox="0 0 24 24"><path d="M4 3h16v18H4zM8 8h8M8 12h8M8 16h4"/></svg>
<h3>SQLSTATE index</h3>
<p>Look up a PostgreSQL error code and find the C++ exception to catch.</p>
</a>
</div>
</section>
</div>
