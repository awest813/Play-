// Keeps a copy of the page on the device, so that it opens without a connection
// and without its server, and can be installed as an app.
//
// All of its files are from the same build. A newer one is downloaded next to
// it, and only takes its place when no page uses the older one any more: the
// emulator's threads load Play.js again while it runs.

// "npm run build" fills these in (ListFiles.js): each file's SHA-256, and one of
// the whole list.
const FILES = {};
const VERSION = "";

const SCOPE = self.registration.scope;
// Other pages of the same site can have caches too.
const CACHE_PREFIX = `Play ${SCOPE} `;
const CACHE = CACHE_PREFIX + VERSION;

// Tells the page from another one that a server on this computer has
const MARK = '<meta name="application-name" content="Play"';
const IS_LOCAL = ["localhost", "127.0.0.1", "[::1]"].includes(self.location.hostname);

// Some servers send "index.html" elsewhere.
const fileUrl = (name) => new URL(name === "index.html" ? "./" : name, SCOPE).href;

async function download() {
    const cache = await caches.open(CACHE);
    try {
        await Promise.all(Object.entries(FILES).map(async ([name, hash]) => {
            // While a new version is put on a server, both are there for a while.
            const response = await fetch(fileUrl(name), { cache: "no-cache", integrity: `sha256-${hash}` });
            if(!response.ok) {
                throw new Error(`${name}: ${response.status}`);
            }
            await cache.put(fileUrl(name), response);
        }));
    } catch(error) {
        await caches.delete(CACHE);
        throw error;
    }
}

async function removeCaches(isUnused) {
    const names = await caches.keys();
    await Promise.all(names.filter((name) => name.startsWith(CACHE_PREFIX) && isUnused(name)).map((name) => caches.delete(name)));
}

// Browsers only give threads to a page that comes with these headers. Not every
// server can send them.
function withHeaders(response) {
    if(response.status === 0) {
        return response; // A redirection, for the browser to follow
    }
    const headers = new Headers(response.headers);
    headers.set("Cross-Origin-Opener-Policy", "same-origin");
    headers.set("Cross-Origin-Embedder-Policy", "require-corp");
    return new Response(response.body, { status: response.status, statusText: response.statusText, headers });
}

// Addresses like localhost:8000 are used by one program today and by another
// tomorrow. The page must not stay in that one's way.
async function findOtherPage(request) {
    let response;
    try {
        response = await fetch(request);
    } catch {
        return null; // Nothing runs there.
    }
    if(response.status !== 0 && (await response.clone().text()).includes(MARK)) {
        return null;
    }
    await self.registration.unregister();
    await removeCaches(() => true);
    return response;
}

async function answer(request, name) {
    if(Object.prototype.hasOwnProperty.call(FILES, name)) {
        if(request.mode === "navigate" && IS_LOCAL) {
            const other = await findOtherPage(request);
            if(other) {
                return other;
            }
        }
        const stored = await caches.match(fileUrl(name), { cacheName: CACHE });
        if(stored) {
            return withHeaders(stored);
        }
    }
    return withHeaders(await fetch(request));
}

self.addEventListener("install", (event) => event.waitUntil(download()));

self.addEventListener("activate", (event) => event.waitUntil(removeCaches((name) => name !== CACHE)));

self.addEventListener("fetch", (event) => {
    const { request } = event;
    const address = request.url.replace(/[?#].*$/, "");
    if(request.method === "GET" && address.startsWith(SCOPE)) {
        event.respondWith(answer(request, address.substring(SCOPE.length) || "index.html"));
    }
});

// The page asks to use this newer version now. The answer is whether it will.
self.addEventListener("message", (event) => event.waitUntil((async () => {
    const pages = (await self.clients.matchAll({ type: "window", includeUncontrolled: true }))
        .filter((page) => page.url.startsWith(SCOPE));
    const isAlone = pages.length <= 1;
    event.ports[0].postMessage(isAlone);
    if(isAlone) {
        await self.skipWaiting();
    }
})()));
