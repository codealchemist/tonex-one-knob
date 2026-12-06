// Service worker of the hosted app (Netlify build only, never on the knob).
// Keeps the app on the phone so it opens without internet, e.g. on stage.
// vite.config.ts fills in VERSION (a hash of the build) and FILES; each
// deploy is a new version that replaces the cached copy.
/* eslint-env serviceworker */
const VERSION = "__VERSION__";
const FILES = __FILES__;
const PREFIX = "tonex-knob-";
const CACHE = PREFIX + VERSION;
const PAGE = "./";
const NETWORK_WAIT_MS = 3000;

self.addEventListener("install", (event) => {
  event.waitUntil(
    caches
      .open(CACHE)
      .then((cache) => cache.addAll(FILES))
      .then(() => self.skipWaiting()),
  );
});

self.addEventListener("activate", (event) => {
  event.waitUntil(
    caches
      .keys()
      .then((keys) => Promise.all(keys.filter((k) => k.startsWith(PREFIX) && k !== CACHE).map((k) => caches.delete(k))))
      .then(() => self.clients.claim()),
  );
});

// The page: the network copy when it answers in time (so a new deploy
// shows at once), else the cached one. Icons and manifest: cache first.
async function page(request) {
  const cached = await caches.match(PAGE, { cacheName: CACHE });
  const network = fetch(request);
  if (!cached) return network;
  try {
    const timeout = new Promise((_, reject) => setTimeout(() => reject(new Error("slow")), NETWORK_WAIT_MS));
    const response = await Promise.race([network, timeout]);
    return response.ok ? response : cached;
  } catch {
    return cached;
  }
}

async function asset(request) {
  return (await caches.match(request, { cacheName: CACHE })) || fetch(request);
}

self.addEventListener("fetch", (event) => {
  const request = event.request;
  if (request.method !== "GET" || new URL(request.url).origin !== self.location.origin) return;
  event.respondWith(request.mode === "navigate" ? page(request) : asset(request));
});
