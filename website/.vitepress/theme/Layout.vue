<script setup lang="ts">
import DefaultTheme, { useSidebar } from 'vitepress/theme'
import { computed, nextTick, onMounted, onUnmounted, ref } from 'vue'

const { hasSidebar } = useSidebar()
const wide = ref(true)
const preferences = ref({ wide: true, compact: false })
const layout = computed(() => wide.value ? 'wide' : 'compact')
const expanded = computed(() => preferences.value[layout.value])
const label = computed(() => expanded.value ? 'Hide sidebar' : 'Show sidebar')

async function toggleSidebar() {
  // Reflow above the viewport can move the current section by several screens.
  const blocks = document.querySelectorAll('.vp-doc > div > *')
  const anchor = Array.from(blocks).find(block => block.getBoundingClientRect().bottom > innerHeight / 4)
  const top = anchor?.getBoundingClientRect().top
  preferences.value[layout.value] = !expanded.value
  await nextTick()
  if (anchor && top !== undefined) {
    window.scrollBy(0, anchor.getBoundingClientRect().top - top)
  }
}

let query: MediaQueryList
function updateWidth() {
  wide.value = query.matches
}

onMounted(() => {
  query = window.matchMedia('(min-width: 1280px)')
  updateWidth()
  query.addEventListener('change', updateWidth)
})
onUnmounted(() => query.removeEventListener('change', updateWidth))
</script>

<template>
  <DefaultTheme.Layout :class="{ 'sidebar-hidden': hasSidebar && !expanded }">
    <template #layout-top>
      <button v-if="hasSidebar" class="sidebar-toggle" type="button"
              aria-controls="VPSidebarNav" :aria-expanded="expanded"
              :aria-label="label" :title="label"
              @click="toggleSidebar">
        <svg width="20" height="20" viewBox="0 0 24 24" fill="none"
             stroke="currentColor" stroke-width="1.7" aria-hidden="true">
          <rect x="3" y="4" width="18" height="16" rx="2" />
          <path d="M9 4v16" />
          <path :d="expanded ? 'M16 9l-3 3 3 3' : 'M13 9l3 3-3 3'" />
        </svg>
      </button>
    </template>
  </DefaultTheme.Layout>
</template>
