import { defineConfig } from 'vitepress';

const REPO_BASE = 'https://github.com/arcrek/VeriKey';

const INTERNALS_MAP: Record<string, string> = {
  './system-architecture.md': '/internals/system-architecture',
  './deployment-guide.md': '/internals/deployment-guide',
  './parts-list.md': '/internals/parts-list',
  './project-roadmap.md': '/internals/project-roadmap',
};

const DOCS_EXTERNAL_PREFIXES = [
  './design/',
  './code-standards.md',
  './codebase-summary.md',
  './project-overview-pdr.md',
  './design-guidelines.md',
  './README.md',
];

function rewriteRepoLink(href: string): string {
  if (!href || /^(https?:|mailto:|tel:|#)/.test(href)) {
    return href;
  }

  const hashIdx = href.indexOf('#');
  const rawPath = hashIdx >= 0 ? href.slice(0, hashIdx) : href;
  const suffix = hashIdx >= 0 ? href.slice(hashIdx) : '';

  if (rawPath in INTERNALS_MAP) {
    return `${INTERNALS_MAP[rawPath]}${suffix}`;
  }

  if (rawPath.startsWith('../')) {
    const repoPath = rawPath.slice(3);
    if (
      repoPath.startsWith('guide/') ||
      repoPath.startsWith('diy/') ||
      repoPath.startsWith('internals/')
    ) {
      return href;
    }
    const kind = repoPath.endsWith('/') ? 'tree' : 'blob';
    return `${REPO_BASE}/${kind}/main/${repoPath}${suffix}`;
  }

  if (
    DOCS_EXTERNAL_PREFIXES.some(
      (prefix) => rawPath === prefix || rawPath.startsWith(prefix),
    )
  ) {
    const docPath = rawPath.slice(2);
    const kind = docPath.endsWith('/') ? 'tree' : 'blob';
    return `${REPO_BASE}/${kind}/main/docs/${docPath}${suffix}`;
  }

  return href;
}

export default defineConfig({
  base: '/docs/',
  outDir: '../web/dist/docs',
  cleanUrls: true,
  title: 'VeriKey Docs',
  description:
    'End-user guides, DIY hardware assembly, and technical reference for VeriKey unified multi-MCU hardware security keys (STM32U585 TF-M & ESP32-S3).',
  head: [
    ['link', { rel: 'icon', type: 'image/svg+xml', href: '/docs/favicon.svg' }],
    ['meta', { name: 'theme-color', content: '#006874', media: '(prefers-color-scheme: light)' }],
    ['meta', { name: 'theme-color', content: '#0E1415', media: '(prefers-color-scheme: dark)' }],
  ],
  markdown: {
    config(md) {
      md.core.ruler.after('inline', 'verikey-rewrite-repo-links', (state) => {
        for (const blockToken of state.tokens) {
          if (blockToken.type !== 'inline' || !blockToken.children) {
            continue;
          }
          for (const token of blockToken.children) {
            if (token.type === 'link_open') {
              const href = token.attrGet('href');
              if (href) {
                const rewritten = rewriteRepoLink(href);
                if (rewritten !== href) {
                  token.attrSet('href', rewritten);
                }
              }
            }
          }
        }
      });
    },
  },
  themeConfig: {
    logo: { light: '/logo-light.svg', dark: '/logo-dark.svg', alt: 'VeriKey Keystone Monogram' },
    search: {
      provider: 'local',
    },
    nav: [
      { text: 'Getting Started', link: '/guide/getting-started' },
      { text: 'DIY Hardware', link: '/diy/bom-and-wiring' },
      { text: 'Internals', link: '/internals/system-architecture' },
      { text: 'Web Manager', link: 'https://verikey.datnd.io.vn/' },
    ],
    socialLinks: [
      { icon: 'github', link: 'https://github.com/arcrek/VeriKey' },
    ],
    sidebar: [
      {
        text: 'Getting Started',
        items: [
          { text: 'Quick Start & First Connection', link: '/guide/getting-started' },
        ],
      },
      {
        text: 'Using VeriKey',
        items: [
          { text: 'Passkeys, 2FA & PIN', link: '/guide/passkeys-oath-pin' },
          { text: 'Firmware & Recovery', link: '/guide/firmware-and-recovery' },
          { text: 'Troubleshooting', link: '/guide/troubleshooting' },
        ],
      },
      {
        text: 'DIY Hardware',
        items: [
          { text: 'BOM & Wiring', link: '/diy/bom-and-wiring' },
        ],
      },
      {
        text: 'Architecture & Internals',
        items: [
          { text: 'System Architecture', link: '/internals/system-architecture' },
          { text: 'Deployment Guide', link: '/internals/deployment-guide' },
          { text: 'Hardware Parts List', link: '/internals/parts-list' },
          { text: 'Project Roadmap', link: '/internals/project-roadmap' },
        ],
      },
    ],
    footer: {
      message: 'VeriKey Unified Multi-MCU Hardware Security Key Documentation (STM32U585 TF-M & ESP32-S3)',
      copyright: 'Open-source hardware & firmware — VeriKey Project',
    },
  },
});
