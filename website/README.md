# Local taoPQ website

Use Node.js with npm and Python 3.8 or newer (`python3`).
From the repository root, install the locked dependencies and run the checks.

```sh
cd website
npm ci
npm run check
```

The check runs the [manual checks](../doc/Development.md#checking-documentation),
builds the site and verifies the rendered pages, local links, heading anchors,
linked assets and code blocks. It does not fetch external links.

## Preview

From `website/`, run one of these commands and open the local URL it prints.

- `npm run dev` watches existing chapters, the homepage and the README query.
- `npm run preview` serves the last successful build. Run `npm run build` to
  rebuild without running the checks.

Both servers use the loopback interface and the `/taopq/` base path.

## Editing

Edit the manual in [doc/](../doc/). The [homepage](index.md) includes the
tutorial excerpt from the [project README](../README.md).
The sidebar groups chapters by task. When adding, renaming or removing a
chapter, update [navigation.mjs](navigation.mjs) and the
[manual index](../doc/TOC.md), then restart the development server.
Every chapter must appear exactly once in the sidebar.

The build regenerates `content/` and `.vitepress/dist/`. Keep both directories
free of hand-written files. Repository links open GitHub's main branch,
so local changes to examples and headers only appear there after a push.

## GitHub Pages

The [Documentation workflow](../.github/workflows/documentation.yml) runs
`npm ci` and `npm run check` on pushes, pull requests and manual runs.
The rendered checks include canonical URLs, the sitemap and indexing directives.
The production build targets `https://taocpp.github.io/taopq/`. The homepage
and development manual are indexable. The 404 page is excluded.

**Publication is disabled by default.** Local commands never deploy.
To enable publication after the workflow is on the default branch of
`taocpp/taopq`:

1. Under **Settings → Pages → Build and deployment**, select **GitHub Actions**
   as the source.
2. Under **Settings → Environments**, restrict the `github-pages` environment
   to deployments from the `main` branch.
3. Under **Settings → Secrets and variables → Actions → Variables**, set the
   repository variable `TAOPQ_PUBLISH_PAGES` to `true`.
4. Under **Actions → Documentation**, run the workflow on `main` or wait for
   the next push to `main`. Confirm that the deployment URL opens the homepage,
   a chapter loads directly and search finds `connection_pool`.

Only successful checks on a push or manual run on `main` in the upstream
repository can upload the site. The deployment job publishes that exact
artifact. Pull requests never deploy. Remove the variable to stop future
uploads. This leaves the current site online.
