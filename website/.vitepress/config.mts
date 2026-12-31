import { defineConfig } from 'vitepress'
import { prepare, watchSources } from '../prepare.mjs'
import { sections } from '../navigation.mjs'

prepare()

const repo = 'https://github.com/taocpp/taopq'
const base = '/taopq/'
const hostname = 'https://taocpp.github.io' + base
const manual = { text: 'Manual', link: '/dev/TOC' }
const api = { text: 'API reference', link: '/dev/API' }

export default defineConfig({
  title: 'taoPQ',
  description: 'PostgreSQL for modern C++',
  base,
  srcDir: 'content',
  vite: {
    plugins: [{ name: 'manual-sources', configureServer: watchSources }]
  },
  head: [['link', { rel: 'icon', href: base + 'favicon.svg', type: 'image/svg+xml' }]],
  sitemap: { hostname },
  transformHead({ page }) {
    if (page === '404.md') return [['meta', { name: 'robots', content: 'noindex' }]]
    const path = page === 'index.md' ? '' : page.replace(/\.md$/, '.html')
    return [['link', { rel: 'canonical', href: hostname + path }]]
  },
  markdown: {
    config(md) {
      // Rewrite repository links without changing Markdown inside code samples.
      const normalize = md.normalizeLink
      md.normalizeLink = url => normalize(url.replace(/^\.\.\//, repo + '/blob/main/'))

      // Keep PostgreSQL array literals such as {{a,b},{c,d}} out of Vue interpolation.
      const inline = md.renderer.rules.code_inline!
      md.renderer.rules.code_inline = (tokens, index, ...args) => {
        tokens[index].attrSet('v-pre', '')
        return inline(tokens, index, ...args)
      }
    },
    // Match the GitHub heading links checked by test/check_docs.py.
    anchor: {
      slugify: text => text.toLowerCase().replace(/[^a-z0-9_ -]/g, '').replaceAll(' ', '-')
    }
  },
  themeConfig: {
    logo: { src: '/logo.svg', alt: 'taoPQ' },
    siteTitle: false,
    nav: [
      manual,
      { text: 'How-to guides', link: '/dev/How-To' },
      api,
      { text: 'Development', items: [
        { text: 'Contributing', link: '/dev/CONTRIBUTING' },
        { text: 'Building and testing', link: '/dev/Development#build-and-test' },
        { text: 'Migration guide', link: '/dev/Migration' },
        { text: 'Releases', link: repo + '/releases' }
      ] }
    ],
    sidebar: {
      '/dev/': Object.entries(sections).map(([text, pages]) => ({
        text,
        collapsed: false,
        items: Object.entries(pages).map(([page, label]) => ({
          text: label,
          link: '/dev/' + page
        }))
      }))
    },
    outline: [2, 3],
    search: {
      provider: 'local',
      options: {
        miniSearch: {
          searchOptions: {
            // Prefer a chapter introduction over passing mentions in other sections.
            boostDocument: (_id, _term, page) => page.titles.length === 0 ? 4 : 1
          }
        }
      }
    },
    socialLinks: [{ icon: 'github', link: repo }],
    editLink: {
      pattern: ({ filePath }) => 'https://github.com/taocpp/taopq/blob/main/' +
        (filePath === 'dev/CONTRIBUTING.md' ? 'CONTRIBUTING.md' :
          filePath === 'dev/Examples.md' ? 'example/README.md' : filePath.replace(/^dev\//, 'doc/')),
      text: 'View source on GitHub'
    },
    footer: {
      message: 'Distributed under the <a href="' + repo + '/blob/main/LICENSE_1_0.txt">Boost Software License 1.0</a>',
      copyright: 'Copyright © 2016–2027 Daniel Frey and Dr. Colin Hirsch'
    }
  }
})
