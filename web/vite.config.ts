// Two builds of the phone app, both one self-contained index.html (script
// and styles inlined):
//
//   vite build              -> dist/  for the knob (tools/embed_web.py)
//   vite build --mode site  -> ../site/ for Netlify: plus manifest, icons,
//                              a service worker (installs as an app, opens
//                              offline) and _headers (security headers)
import { readFileSync } from "node:fs";
import { createHash } from "node:crypto";
import { defineConfig, type Plugin } from "vite";

const escapeRe = (s: string) => s.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");

/** Inlines the entry script and the stylesheet into index.html. */
function inlineIntoHtml(): Plugin {
  return {
    name: "inline-into-html",
    apply: "build",
    enforce: "post",
    generateBundle(_options, bundle) {
      const html = Object.values(bundle).find((a) => a.type === "asset" && a.fileName.endsWith(".html"));
      if (!html || html.type !== "asset") return;
      let page = String(html.source);
      for (const [file, out] of Object.entries(bundle)) {
        const ref = escapeRe(file);
        if (out.type === "chunk") {
          const tag = new RegExp(`<script[^>]*src="[^"]*${ref}"[^>]*></script>`);
          if (!tag.test(page)) this.error(`no <script> tag for ${file}`);
          const code = out.code.replace(/<\/script/gi, "<\\/script");
          page = page.replace(tag, () => `<script type="module">${code}</script>`);
          delete bundle[file];
        } else if (file.endsWith(".css")) {
          const tag = new RegExp(`<link[^>]*href="[^"]*${ref}"[^>]*>`);
          if (!tag.test(page)) this.error(`no <link> tag for ${file}`);
          page = page.replace(tag, () => `<style>${String(out.source)}</style>`);
          delete bundle[file];
        }
      }
      html.source = page;
    },
  };
}

// Files of public/ the service worker keeps, besides the page itself.
const PUBLIC_FILES = [
  "manifest.webmanifest",
  "icons/icon-192.png",
  "icons/icon-512.png",
  "icons/maskable-512.png",
  "icons/apple-touch-icon.png",
  "icons/icon.svg",
];

/**
 * Netlify's _headers for the hosted build. A strict Content-Security-Policy:
 * no third-party content; the page's inline script allowed by its SHA-256
 * hash, so the policy follows every build; network access only to this
 * site (the service worker caching the app). The knob is reached over
 * Bluetooth, which CSP doesn't govern.
 */
function securityHeaders(this: { error(msg: string): never }, page: string): string {
  const scripts = [...page.matchAll(/<script(?: type="module")?>([\s\S]*?)<\/script>/g)].map((m) => m[1]);
  if (!scripts.length || scripts.length !== page.split("<script").length - 1) this.error("expected inline scripts only");
  const hashes = scripts.map((s) => `'sha256-${createHash("sha256").update(s).digest("base64")}'`).join(" ");
  const csp = [
    "default-src 'none'",
    `script-src ${hashes}`,
    "worker-src 'self'", // sw.js
    "manifest-src 'self'",
    "style-src 'unsafe-inline'", // the <style> block and style attributes
    "img-src 'self' data:",
    "connect-src 'self'", // the service worker fetching this site's files
    "base-uri 'none'",
    "form-action 'none'",
    "frame-ancestors 'none'",
  ].join("; ");
  return [
    "/*",
    `  Content-Security-Policy: ${csp}`,
    "  Permissions-Policy: bluetooth=(self), camera=(), microphone=(), geolocation=(), usb=(), serial=()",
    "  Referrer-Policy: no-referrer",
    "  X-Content-Type-Options: nosniff",
    "  Cross-Origin-Opener-Policy: same-origin",
    "  Cache-Control: no-cache",
    "",
  ].join("\n");
}

/** Hosted build: manifest and icon links, service worker, security headers. */
function installable(): Plugin {
  return {
    name: "installable",
    apply: "build",
    enforce: "post", // after inline-into-html: the version hashes the final page
    transformIndexHtml(html) {
      return html.replace(
        "</head>",
        '<link rel="manifest" href="./manifest.webmanifest">\n' +
          '<link rel="icon" href="./icons/icon.svg" type="image/svg+xml">\n' +
          '<link rel="apple-touch-icon" href="./icons/apple-touch-icon.png">\n</head>',
      );
    },
    generateBundle(_options, bundle) {
      const html = bundle["index.html"];
      if (!html || html.type !== "asset") this.error("index.html missing");
      const hash = createHash("sha256").update(String(html.source));
      for (const f of PUBLIC_FILES) hash.update(readFileSync(new URL(`public/${f}`, import.meta.url)));
      const source = readFileSync(new URL("sw.js", import.meta.url), "utf8")
        .replace("__VERSION__", hash.digest("hex").slice(0, 16))
        .replace("__FILES__", JSON.stringify(["./", ...PUBLIC_FILES.map((f) => `./${f}`)]));
      this.emitFile({ type: "asset", fileName: "sw.js", source });
      this.emitFile({ type: "asset", fileName: "_headers", source: securityHeaders.call(this, String(html.source)) });
    },
  };
}

export default defineConfig(({ mode }) => {
  const site = mode === "site";
  return {
    base: "./",
    publicDir: site ? "public" : false,
    oxc: { jsx: { runtime: "automatic", importSource: "preact" } },
    plugins: site ? [inlineIntoHtml(), installable()] : [inlineIntoHtml()],
    build: {
      outDir: site ? "../site" : "dist",
      emptyOutDir: true,
      modulePreload: false,
      cssCodeSplit: false,
      assetsInlineLimit: Number.MAX_SAFE_INTEGER,
    },
    server: {
      host: "127.0.0.1",
      port: 5174,
      strictPort: true,
      // The knob's WebSocket, through tools/web_bridge.py and the USB cable.
      proxy: { "/ws": { target: "ws://127.0.0.1:8780", ws: true } },
    },
  };
});
