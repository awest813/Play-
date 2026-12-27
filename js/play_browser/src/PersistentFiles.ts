// The emulator keeps its files in the origin private file system (OPFS) and
// reads and writes them there itself. Before, they were in memory, mirrored to
// IndexedDB by Emscripten's IDBFS. This moves those over.

export type OldFile = {
    // Relative to the data directory
    path: string,
    contents: Uint8Array,
};

const IDBFS_STORE = "FILE_DATA";
// initVm takes the files from here (OLD_FILES_PATH in ui_js/Main.cpp).
const OLD_FILES_PATH = "/work/old";

const PROBE_MS = 2000;

// Files can only be written in place from a worker, and only a worker can see
// whether the browser has that. Some browsers refuse in private windows.
const STORAGE_PROBE = `
(async function() {
    var ok = false;
    try {
        await navigator.storage.getDirectory();
        ok = "createSyncAccessHandle" in FileSystemFileHandle.prototype;
    } catch (error) {
        ok = false;
    }
    self.postMessage(ok);
})();
`;

export function hasFileStorage(): Promise<boolean> {
    return new Promise((resolve) => {
        let worker: Worker | null = null;
        let url: string | null = null;
        const finish = (ok: boolean) => {
            window.clearTimeout(timer);
            worker?.terminate();
            if(url) {
                URL.revokeObjectURL(url);
            }
            resolve(ok);
        };
        const timer = window.setTimeout(() => finish(false), PROBE_MS);
        try {
            url = URL.createObjectURL(new Blob([STORAGE_PROBE], { type: "text/javascript" }));
            worker = new Worker(url);
            worker.onmessage = (event) => finish(event.data === true);
            worker.onerror = () => finish(false);
        } catch {
            finish(false);
        }
    });
}

// Resolves to null if there is no database. Opening one must not create it.
function openDatabase(name: string): Promise<IDBDatabase | null> {
    return new Promise((resolve, reject) => {
        let isNew = false;
        const request = indexedDB.open(name);
        request.onupgradeneeded = () => {
            isNew = true;
            request.transaction?.abort();
        };
        request.onsuccess = () => resolve(request.result);
        request.onerror = () => isNew ? resolve(null) : reject(request.error);
    });
}

// IDBFS named its database after the directory it mirrored.
export async function readOldFiles(dataPath: string): Promise<OldFile[]> {
    if(typeof indexedDB === "undefined") {
        return [];
    }
    const database = await openDatabase(dataPath);
    if(!database) {
        return [];
    }
    try {
        if(!database.objectStoreNames.contains(IDBFS_STORE)) {
            return [];
        }
        return await new Promise((resolve, reject) => {
            const files: OldFile[] = [];
            const request = database.transaction(IDBFS_STORE, "readonly").objectStore(IDBFS_STORE).openCursor();
            request.onerror = () => reject(request.error);
            request.onsuccess = () => {
                const cursor = request.result;
                if(!cursor) {
                    resolve(files);
                    return;
                }
                const path = String(cursor.key);
                // Directories have no contents.
                const contents = cursor.value.contents;
                if(contents && path.startsWith(dataPath + "/")) {
                    files.push({ path: path.substring(dataPath.length + 1), contents: new Uint8Array(contents) });
                }
                cursor.continue();
            };
        });
    } finally {
        database.close();
    }
}

export function handOverOldFiles(module: any, files: OldFile[]) {
    const created = new Set<string>();
    const createDirectory = (path: string) => {
        if(!created.has(path)) {
            module.FS.mkdir(path);
            created.add(path);
        }
    };
    files.forEach((file) => {
        createDirectory(OLD_FILES_PATH);
        const parts = file.path.split("/");
        for(let i = 1; i < parts.length; i++) {
            createDirectory(`${OLD_FILES_PATH}/${parts.slice(0, i).join("/")}`);
        }
        module.FS.writeFile(`${OLD_FILES_PATH}/${file.path}`, file.contents);
    });
}

export function removeOldFiles(dataPath: string) {
    if(typeof indexedDB !== "undefined") {
        indexedDB.deleteDatabase(dataPath);
    }
}

let askedToKeep = false;

// Without this, a browser that's short of space can remove the saves by itself.
// Firefox asks the player, so it waits until there's something to keep.
export async function keepStorage() {
    const storage = navigator.storage;
    if(askedToKeep || !storage || typeof storage.persist !== "function") {
        return;
    }
    askedToKeep = true;
    try {
        if(!await storage.persisted()) {
            await storage.persist();
        }
    } catch {
        // They stay as long as the browser likes.
    }
}
