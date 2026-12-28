// The page's side of public/service-worker.js, and installing the page as an app

const RELOADED_KEY = "play.reloadedForThreads";

function hasServiceWorkers(): boolean {
    // Development builds change all the time.
    return process.env.NODE_ENV === "production" && window.isSecureContext && "serviceWorker" in navigator;
}

const register = () => navigator.serviceWorker.register("service-worker.js");

// Whether a version is ready to be used. It isn't if its download failed.
function installed(worker: ServiceWorker): Promise<boolean> {
    return new Promise((resolve) => {
        const check = () => {
            if(worker.state === "redundant") {
                resolve(false);
            } else if(worker.state !== "installing") {
                resolve(true);
            }
        };
        worker.addEventListener("statechange", check);
        check();
    });
}

// Where the server doesn't send the headers that threads need, the service
// worker adds them, but only to a page that's loaded after it was installed.
// Doesn't return if the page is about to be loaded again.
export async function makeThreadsPossible(): Promise<void> {
    if(!hasServiceWorkers()) {
        return;
    }
    try {
        if(window.crossOriginIsolated) {
            window.sessionStorage.removeItem(RELOADED_KEY);
            return;
        }
        if(window.sessionStorage.getItem(RELOADED_KEY)) {
            return; // It didn't help.
        }
        const registration = await register();
        const worker = registration.active || registration.waiting || registration.installing;
        if(!worker || !await installed(worker)) {
            return;
        }
        await navigator.serviceWorker.ready;
        window.sessionStorage.setItem(RELOADED_KEY, "1");
    } catch(error) {
        console.warn("Could not install the service worker.", error);
        return;
    }
    window.location.reload();
    await new Promise(() => {});
}

let newVersion: ServiceWorker | null = null;

// Keeps the page on the device. Calls back when there's a newer version, which
// is used after all of the page's tabs were closed, or after startNewVersion.
export async function keepOffline(onNewVersion: () => void): Promise<void> {
    if(!hasServiceWorkers()) {
        return;
    }
    const watch = async (worker: ServiceWorker | null) => {
        // The first one isn't newer than anything.
        if(worker && navigator.serviceWorker.controller && await installed(worker) && worker.state === "installed") {
            newVersion = worker;
            onNewVersion();
        }
    };
    try {
        const registration = await register();
        registration.addEventListener("updatefound", () => watch(registration.installing));
        watch(registration.installing || registration.waiting);
    } catch(error) {
        // It only needs its server then.
        console.warn("Could not install the service worker.", error);
    }
}

// Loads the page again with the newer version. Resolves to false if another of
// the page's tabs still needs this one.
export async function startNewVersion(): Promise<boolean> {
    if(!newVersion) {
        return false;
    }
    const worker = newVersion;
    navigator.serviceWorker.addEventListener("controllerchange", () => window.location.reload(), { once: true });
    return new Promise((resolve) => {
        const channel = new MessageChannel();
        channel.port1.onmessage = (event) => resolve(event.data === true);
        worker.postMessage("start", [channel.port2]);
    });
}

// Chrome and Edge offer this. Elsewhere, it's in the browser's own menu, if at all.
let installEvent: any = null;

export function watchInstall(onChange: (canInstall: boolean) => void) {
    window.addEventListener("beforeinstallprompt", (event) => {
        event.preventDefault();
        installEvent = event;
        onChange(true);
    });
    window.addEventListener("appinstalled", () => {
        installEvent = null;
        onChange(false);
    });
}

// The browser asks for confirmation. It can only be made to do so once.
export async function install(onChange: (canInstall: boolean) => void) {
    const event = installEvent;
    installEvent = null;
    onChange(false);
    await event?.prompt();
}
