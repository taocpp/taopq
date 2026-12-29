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

- `npm run dev` watches existing chapters, the contribution guide, the homepage and the README query.
- `npm run preview` serves the last successful build. Run `npm run build` to
  rebuild without running the checks.

Both servers use the loopback interface and the `/taopq/` base path.

The button to the left of the taoPQ logo toggles the chapter sidebar. It starts open at
1280 CSS pixels and above and closed in narrower windows. The site remembers
each layout's setting as you navigate between chapters. Below 960 pixels,
use Menu to open the sidebar over the page. The page outline stays available
independently.

## Editing

Edit the manual in [doc/](../doc/), the [examples index](../example/README.md) and the contribution guide in [CONTRIBUTING.md](../CONTRIBUTING.md). The [homepage](index.md) includes the
first-query excerpt from the [project README](../README.md).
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

Every push or manual run on `main` in `taocpp/taopq` deploys the
site after the checks pass. Pull requests, forks and local commands never deploy.

1. Under **Settings → Pages → Build and deployment**, select **GitHub Actions**
   as the source.
2. Push to `main` or run the workflow on `main` under **Actions → Documentation**.
3. Confirm that the deployment URL opens the homepage, a chapter loads
   directly and search finds `connection_pool`.

GitHub creates the `github-pages` environment automatically. You can optionally
restrict it to `main` under **Settings → Environments → github-pages**.
