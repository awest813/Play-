// The games opened before. Browsers with the File System Access API let the
// page keep a handle to a file, and open it again without asking for it. The
// others (Firefox, Safari) don't, so there is no list there.

export type RecentGame = {
    id: string,
    name: string,
    playedAt: number,
    handle: any,
    // From the last save
    picture: Blob | null,
};

const DATABASE = "play.library";
const STORE = "games";
const MAX_GAMES = 24;

export function canKeepGames() {
    return typeof indexedDB !== "undefined" && typeof (window as any).showOpenFilePicker === "function";
}

function openDatabase(): Promise<IDBDatabase> {
    return new Promise((resolve, reject) => {
        const request = indexedDB.open(DATABASE, 1);
        request.onupgradeneeded = () => request.result.createObjectStore(STORE, { keyPath: "id" });
        request.onsuccess = () => resolve(request.result);
        request.onerror = () => reject(request.error);
    });
}

async function withStore<T>(mode: IDBTransactionMode, use: (store: IDBObjectStore) => IDBRequest<T>): Promise<T> {
    const database = await openDatabase();
    try {
        return await new Promise<T>((resolve, reject) => {
            const transaction = database.transaction(STORE, mode);
            const request = use(transaction.objectStore(STORE));
            transaction.oncomplete = () => resolve(request.result);
            transaction.onerror = () => reject(transaction.error);
            transaction.onabort = () => reject(transaction.error);
        });
    } finally {
        database.close();
    }
}

// The last one played first
export async function recentGames(): Promise<RecentGame[]> {
    if(!canKeepGames()) {
        return [];
    }
    const games = await withStore<RecentGame[]>("readonly", (store) => store.getAll());
    return games.sort((a, b) => b.playedAt - a.playedAt);
}

// Returns the game's id.
export async function rememberGame(name: string, handle: any): Promise<string> {
    const games = await recentGames();
    let known: RecentGame | null = null;
    for(let i = 0; i < games.length && !known; i++) {
        if(games[i].name === name && await games[i].handle.isSameEntry(handle)) {
            known = games[i];
        }
    }
    const id = known ? known.id : `${Date.now()}-${name}`;
    await withStore("readwrite", (store) => store.put({ id, name, handle, playedAt: Date.now(), picture: known ? known.picture : null }));
    const others = games.filter((game) => game.id !== id);
    for(let i = MAX_GAMES - 1; i < others.length; i++) {
        await forgetGame(others[i].id);
    }
    return id;
}

export async function setGamePicture(id: string, picture: Blob) {
    const game = await withStore<RecentGame | undefined>("readonly", (store) => store.get(id));
    if(game) {
        await withStore("readwrite", (store) => store.put({ ...game, picture }));
    }
}

export async function forgetGame(id: string) {
    await withStore("readwrite", (store) => store.delete(id) as IDBRequest<any>);
}

// Browsers ask for the permission again in a new session. Has to be called from
// a click.
export async function openGame(game: RecentGame): Promise<File> {
    const { handle } = game;
    if(typeof handle.queryPermission === "function"
        && await handle.queryPermission({ mode: "read" }) !== "granted"
        && await handle.requestPermission({ mode: "read" }) !== "granted") {
        throw new Error(`The browser wasn't allowed to read ${game.name}.`);
    }
    try {
        return await handle.getFile();
    } catch {
        throw new Error(`${game.name} was moved or deleted.`);
    }
}
