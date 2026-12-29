import { deepStrictEqual } from 'node:assert'
import { copyFileSync, mkdirSync, readdirSync, readFileSync, unlinkSync, watch, writeFileSync } from 'node:fs'
import { sections } from './navigation.mjs'

const read = path => readFileSync(path, 'utf8').replaceAll('\r\n', '\n')
const pages = Object.values(sections).flatMap(group => Object.keys(group))
const files = pages.map(page => page + '.md').sort()
const chapters = dir => readdirSync(dir).filter(file => file.endsWith('.md')).sort()

function homepage() {
  const match = read('../README.md').match(
    /<!-- source: doc\/Installation\.md -->\n```(?:c\+\+|cpp)\n([\s\S]*?)\n```/
  )
  if (!match) throw new Error('Missing first-query excerpt in README.md')
  writeFileSync('content/index.md', read('index.md').replace('<!-- first query -->', () => match[1]))
}

const extraPages = {
  'CONTRIBUTING.md': 'CONTRIBUTING.md',
  'Examples.md': 'example/README.md'
}

function chapter(file) {
  const text = read('../' + (extraPages[file] ?? 'doc/' + file))
    .replaceAll('](../CONTRIBUTING.md', '](CONTRIBUTING.md')
    .replaceAll('](../example/README.md', '](Examples.md')
    .replaceAll('](../doc/', '](')
    .replace(/^(# [^\n]+\n\n)\[Manual\]\(TOC\.md\).*\n\n/, '$1')
    .replace(/\n---\n\nThis document is part of \[taoPQ\][^\n]*\n\nCopyright [^\n]*\n.*\n.*\n?$/, '')
    .replace(/^```pseudocode$/gm, '```text')
  writeFileSync('content/dev/' + file, text)
}

export function prepare() {
  deepStrictEqual(files, [...chapters('../doc'), ...Object.keys(extraPages)].sort(),
    'Include each manual page exactly once in navigation.mjs')

  mkdirSync('content/dev', { recursive: true })
  mkdirSync('content/public', { recursive: true })
  copyFileSync('favicon.svg', 'content/public/favicon.svg')
  copyFileSync('logo.svg', 'content/public/logo.svg')
  for (const file of chapters('content/dev')) {
    if (!files.includes(file)) unlinkSync('content/dev/' + file)
  }
  homepage()
  files.forEach(chapter)
}

// Watch the sources separately so VitePress only indexes the generated pages.
export function watchSources(server) {
  const watchers = []
  function observe(dir, update) {
    watchers.push(watch(dir, (_, file) => {
      try {
        update(file)
      } catch (error) {
        server.config.logger.error(error.message)
      }
    }))
  }
  observe('../doc', file => {
    if (files.includes(file)) chapter(file)
  })
  observe('../example', file => {
    if (file === 'README.md') chapter('Examples.md')
  })
  observe('..', file => {
    if (file === 'README.md') homepage()
    if (file === 'CONTRIBUTING.md') chapter(file)
  })
  observe('.', file => {
    if (file === 'index.md') homepage()
  })
  server.httpServer.once('close', () => watchers.forEach(watcher => watcher.close()))
}
