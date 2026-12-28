import { configureStore, createAction, createAsyncThunk, createReducer } from "@reduxjs/toolkit";
import { TypedUseSelectorHook, useDispatch, useSelector } from "react-redux";
import { LOAD_PROBLEM, PlayModule, initPlayModule, watchForCrashes } from './PlayModule';
import { keepStorage } from './PersistentFiles';
import { readArrayBuffer } from './DiscImageDevice';
import { CardSave, CoreCardSave, describeSaves, readCardSave } from './MemoryCards';

export type PlayStatus = "loading" | "ready" | "booting" | "running" | "error";

export const SLOT_COUNT = 10;

export type StateSlot = {
    slot: number,
    // The save's file name
    name: string,
    exists: boolean,
    // Why this version can't load it, or ""
    problem: string,
    // An address for an image, or ""
    picture: string,
    // When this browser saved it, or 0 if it doesn't know
    savedAt: number,
};

export type PlayState = {
    status: PlayStatus,
    message: string,
    warning: boolean,
    // Changes with each message, even if it says the same
    messageId: number,
    moduleReady: boolean,
    // The emulator stopped for good, or didn't load: a new page may work.
    canReload: boolean,
    // A running game that's paused
    paused: boolean,
    // Goes up with each boot
    bootId: number,
    slots: StateSlot[],
    // The one that saving and loading use
    currentSlot: number,
    stateBusy: boolean,
    // What's on the memory cards, when it was last looked at
    cardSaves: CardSave[],
    cardBusy: boolean,
    // Whether saves are kept when the page closes
    statePersistent: boolean,
    // A newer version of the page is on the device
    hasNewVersion: boolean,
    canInstall: boolean,
    fileName: string,
    // Where a boot attempt started from. A failure before the VM resets puts
    // the page back there, including a game that is still running.
    previousStatus: PlayStatus,
    previousFileName: string,
};

let initialState : PlayState = {
    status: "loading",
    message: "Loading emulator...",
    warning: false,
    messageId: 0,
    moduleReady: false,
    canReload: false,
    paused: false,
    bootId: 0,
    slots: [],
    currentSlot: 0,
    stateBusy: false,
    cardSaves: [],
    cardBusy: false,
    statePersistent: true,
    hasNewVersion: false,
    canInstall: false,
    fileName: "",
    previousStatus: "loading",
    previousFileName: "",
};

type ThunkConfig = { state: { play: PlayState }, rejectValue: string };

// The core has the same numbers.
const STATE_QUERY = 0;
const STATE_SAVE = 1;
const STATE_LOAD = 2;
const STATE_EXPORT = 3;
const STATE_IMPORT = 4;
const STATE_DELETE = 5;
const CARD_QUERY = 6;
const CARD_EXPORT = 7;
const CARD_IMPORT = 8;
const CARD_DELETE = 9;

// The core takes a save to open from here.
const IMPORT_PATH = "/work/import.zip";
const CARD_IMPORT_PATH = "/work/import.card";

// One at a time: the core answers in the order it was asked.
let lastStateCommand: Promise<unknown> = Promise.resolve();

// Resolves to what the core says about it.
function stateCommand(action: number, start: () => void): Promise<string> {
    const run = () => new Promise<string>((resolve, reject) => {
        const finish = (settle: () => void) => {
            PlayModule.onStateResult = null;
            settle();
        };
        PlayModule.onStateResult = (kind: number, success: number, message: string) => {
            if(kind === action) {
                finish(() => success ? resolve(message) : reject(new Error(message)));
            }
        };
        try {
            start();
        } catch(error) {
            finish(() => reject(error));
        }
    });
    const result = lastStateCommand.then(run, run);
    lastStateCommand = result;
    return result;
}

function errorMessage(error: unknown, otherwise: string) {
    return (error instanceof Error && error.message) || otherwise;
}

// The core knows a game by its program's name (SLUS_203.12), and names its
// saves after it.
export function gameId(state: PlayState) {
    return state.slots.length !== 0 ? state.slots[0].name.replace(/\.st\d+\.zip$/, "") : "";
}

const SAVE_TIMES_KEY = "play.saveTimes";

function readSaveTimes(): Record<string, number> {
    try {
        return JSON.parse(window.localStorage.getItem(SAVE_TIMES_KEY) || "{}") || {};
    } catch {
        return {};
    }
}

function setSaveTime(name: string, time: number) {
    const times = readSaveTimes();
    if(time) {
        times[name] = time;
    } else {
        delete times[name];
    }
    try {
        window.localStorage.setItem(SAVE_TIMES_KEY, JSON.stringify(times));
    } catch {
        // The time is only shown.
    }
}

export const runningStateChanged = createAction<boolean>('runningStateChanged');
export const selectSlot = createAction<number>('selectSlot');
export const showMessage = createAction<string>('showMessage');
export const showWarning = createAction<string>('showWarning');
export const crashed = createAction('crashed');
export const newVersionFound = createAction('newVersionFound');
export const installPossible = createAction<boolean>('installPossible');

export const init = createAsyncThunk<boolean>('init',
    async (_, thunkAPI) => {
        watchForCrashes(() => thunkAPI.dispatch(crashed()));
        const persistent = await initPlayModule();
        PlayModule.onRunningStateChange = (running: number) => {
            thunkAPI.dispatch(runningStateChanged(running !== 0));
        };
        return persistent;
    }
);

function baseName(fileName: string) {
    const parts = fileName.split(/[/\\]/);
    return parts[parts.length - 1] || "game.elf";
}

const DISC_EXTENSIONS = [".iso", ".cso", ".chd", ".isz", ".bin"];

type BootKind = "elf" | "disc" | "reject";

type BootFailure = {
    message: string,
    // True once bootElf or bootDiscImage has been called. The VM resets
    // inside that call, so the picture cannot go back to the previous game.
    started: boolean,
};

// Lower case with the dot, or "" when the name has none.
export function fileExtension(fileName: string) {
    const base = baseName(fileName);
    const dot = base.lastIndexOf(".");
    return dot === -1 ? "" : base.substring(dot).toLowerCase();
}

function bootKind(fileName: string): BootKind {
    const extension = fileExtension(fileName);
    if(extension === ".elf") {
        return "elf";
    }
    if(DISC_EXTENSIONS.indexOf(extension) !== -1) {
        return "disc";
    }
    return "reject";
}

function bootFailure(message: string, started: boolean): BootFailure {
    return { message, started };
}

// Resolves once the core has started the program.
function bootAndWait(start: () => void): Promise<void> {
    return new Promise((resolve, reject) => {
        PlayModule.onBootResult = (success: number, message: string) => {
            PlayModule.onBootResult = null;
            if(success) {
                resolve();
            } else {
                reject(new Error(message || "Failed to start."));
            }
        };
        try {
            start();
        } catch(error) {
            PlayModule.onBootResult = null;
            reject(error instanceof Error ? error : new Error("Failed to start."));
        }
    });
}

// To start over
let currentFile: File | null = null;

export const bootFile = createAsyncThunk<void, File, { state: { play: PlayState }, rejectValue: BootFailure }>('bootFile',
    async (file : File, thunkAPI) => {
        const fileName = baseName(file.name);
        const kind = bootKind(file.name);
        if(kind === "reject") {
            const extension = fileExtension(fileName);
            if(extension === "") {
                return thunkAPI.rejectWithValue(bootFailure("File name must have an extension.", false));
            }
            if(extension === ".zip") {
                return thunkAPI.rejectWithValue(bootFailure("Start a game before opening a save.", false));
            }
            return thunkAPI.rejectWithValue(bootFailure("Supported files are ISO, CSO, CHD, ISZ, BIN, and ELF.", false));
        }
        if(kind === "elf") {
            let stream : number | null = null;
            let started = false;
            try {
                const data = new Uint8Array(await readArrayBuffer(file));
                const storageName = `/work/${fileName}`;
                stream = PlayModule.FS.open(storageName, "w+");
                PlayModule.FS.write(stream, data, 0, data.length, 0);
                PlayModule.FS.close(stream);
                stream = null;
                await bootAndWait(() => {
                    started = true;
                    PlayModule.bootElf(storageName);
                });
            } catch(error) {
                if(stream !== null) {
                    try {
                        PlayModule.FS.close(stream);
                    } catch {
                        // The original read or write error is the one to report.
                    }
                }
                const message = error instanceof Error ? error.message : "Failed to read ELF.";
                return thunkAPI.rejectWithValue(bootFailure(message, started));
            }
        } else {
            let started = false;
            PlayModule.discImageDevice.setFile(file);
            try {
                await bootAndWait(() => {
                    started = true;
                    PlayModule.bootDiscImage(fileName);
                });
            } catch(error) {
                const message = error instanceof Error ? error.message : "Failed to start.";
                return thunkAPI.rejectWithValue(bootFailure(message, started));
            }
        }
        currentFile = file;
    }
);

export const restartGame = createAsyncThunk<void, void, ThunkConfig>('restartGame',
    async (_, thunkAPI) => {
        if(currentFile) {
            await thunkAPI.dispatch(bootFile(currentFile));
        }
    }
);

type CoreSlot = {
    slot: number,
    name: string,
    exists: boolean,
    problem: string,
    // A file
    thumbnail: string,
};

function readThumbnail(path: string): Blob | null {
    try {
        return new Blob([copyBytes(PlayModule.FS.readFile(path))], { type: "image/bmp" });
    } catch {
        return null;
    }
}

let pictureUrls: string[] = [];
// The running game's last save's picture
export let lastSavePicture: Blob | null = null;

export const queryStates = createAsyncThunk<{ bootId: number, slots: StateSlot[] }, void, ThunkConfig>('queryStates',
    async (_, thunkAPI) => {
        const { bootId } = thunkAPI.getState().play;
        const slots: CoreSlot[] = JSON.parse(await stateCommand(STATE_QUERY, () => PlayModule.queryStateSlots()));
        const times = readSaveTimes();
        const urls: string[] = [];
        let lastTime = -1;
        lastSavePicture = null;
        const result = slots.map(({ slot, name, exists, problem, thumbnail }) => {
            const picture = thumbnail ? readThumbnail(thumbnail) : null;
            const savedAt = (exists && times[name]) || 0;
            let url = "";
            if(picture) {
                url = URL.createObjectURL(picture);
                urls.push(url);
                if(savedAt > lastTime) {
                    lastTime = savedAt;
                    lastSavePicture = picture;
                }
            }
            return { slot, name, exists, problem, picture: url, savedAt };
        });
        // The old ones are on the page until this result is.
        const oldUrls = pictureUrls;
        pictureUrls = urls;
        window.setTimeout(() => oldUrls.forEach((url) => URL.revokeObjectURL(url)), 1000);
        return { bootId, slots: result };
    }
);

function slotName(state: PlayState, slot: number) {
    return state.slots[slot] ? state.slots[slot].name : "";
}

export const saveState = createAsyncThunk<void, number, ThunkConfig>('saveState',
    async (slot, thunkAPI) => {
        try {
            await stateCommand(STATE_SAVE, () => PlayModule.saveStateSlot(slot));
        } catch(error) {
            return thunkAPI.rejectWithValue(errorMessage(error, "Could not save."));
        }
        setSaveTime(slotName(thunkAPI.getState().play, slot), Date.now());
        keepStorage();
        await thunkAPI.dispatch(queryStates());
    }
);

export const deleteState = createAsyncThunk<void, number, ThunkConfig>('deleteState',
    async (slot, thunkAPI) => {
        try {
            await stateCommand(STATE_DELETE, () => PlayModule.deleteStateSlot(slot));
        } catch(error) {
            return thunkAPI.rejectWithValue(errorMessage(error, "Could not delete the save."));
        }
        setSaveTime(slotName(thunkAPI.getState().play, slot), 0);
        await thunkAPI.dispatch(queryStates());
    }
);

// Also enough for the largest memory cards
const MAX_STATE_BYTES = 256 * 1024 * 1024;

// Firefox drops the download if the blob URL is revoked in the click turn.
// Keep the latest one until the next download or the page goes away.
let downloadUrl: string | null = null;
let downloadUrlListener = false;

function revokeDownloadUrl() {
    if(!downloadUrl) {
        return;
    }
    const url = downloadUrl;
    downloadUrl = null;
    URL.revokeObjectURL(url);
}

function retainDownloadUrl(url: string) {
    revokeDownloadUrl();
    downloadUrl = url;
    if(!downloadUrlListener && typeof window !== "undefined") {
        downloadUrlListener = true;
        window.addEventListener("pagehide", revokeDownloadUrl);
    }
}

function offerDownload(data: Uint8Array, name: string, type: string) {
    const url = URL.createObjectURL(new Blob([data], { type }));
    const link = document.createElement("a");
    link.href = url;
    link.download = name;
    document.body.appendChild(link);
    link.click();
    link.remove();
    retainDownloadUrl(url);
}

function writeFile(path: string, data: Uint8Array) {
    const stream = PlayModule.FS.open(path, "w+");
    try {
        PlayModule.FS.write(stream, data, 0, data.length, 0);
    } finally {
        PlayModule.FS.close(stream);
    }
}

function copyBytes(data: Uint8Array) {
    return new Uint8Array(data);
}

function removeFile(path: string) {
    try {
        PlayModule.FS.unlink(path);
    } catch {
        // It is only a copy.
    }
}

function isZip(data: Uint8Array) {
    return data.length >= 4
        && data[0] === 0x50
        && data[1] === 0x4b
        && data[2] === 0x03
        && data[3] === 0x04;
}

export const downloadState = createAsyncThunk<void, number, ThunkConfig>('downloadState',
    async (slot, thunkAPI) => {
        const name = slotName(thunkAPI.getState().play, slot);
        let data: Uint8Array;
        try {
            const path = await stateCommand(STATE_EXPORT, () => PlayModule.exportStateSlot(slot));
            data = copyBytes(PlayModule.FS.readFile(path));
            removeFile(path);
        } catch(error) {
            return thunkAPI.rejectWithValue(errorMessage(error, "There is no save to download."));
        }
        if(typeof URL.createObjectURL !== "function") {
            return thunkAPI.rejectWithValue("This browser cannot download a file.");
        }
        offerDownload(data, name || "save.zip", "application/zip");
    }
);

export const importStateFile = createAsyncThunk<void, { file: File, slot: number }, ThunkConfig>('importStateFile',
    async ({ file, slot }, thunkAPI) => {
        if(file.size > MAX_STATE_BYTES) {
            return thunkAPI.rejectWithValue("That save is too large.");
        }
        let data: Uint8Array;
        try {
            data = new Uint8Array(await readArrayBuffer(file));
        } catch {
            return thunkAPI.rejectWithValue("Could not read that save.");
        }
        if(!isZip(data)) {
            return thunkAPI.rejectWithValue("That file is not a Play save.");
        }
        try {
            writeFile(IMPORT_PATH, data);
            await stateCommand(STATE_IMPORT, () => PlayModule.importState(IMPORT_PATH, slot));
            PlayModule.resumeGame();
        } catch(error) {
            return thunkAPI.rejectWithValue(errorMessage(error, "Could not open that save."));
        } finally {
            removeFile(IMPORT_PATH);
        }
        setSaveTime(slotName(thunkAPI.getState().play, slot), Date.now());
        await thunkAPI.dispatch(queryStates());
    }
);

export const loadState = createAsyncThunk<void, number, ThunkConfig>('loadState',
    async (slot, thunkAPI) => {
        try {
            await stateCommand(STATE_LOAD, () => PlayModule.loadStateSlot(slot));
        } catch(error) {
            return thunkAPI.rejectWithValue(errorMessage(error, "Could not load."));
        }
        // To see what was loaded
        PlayModule.resumeGame();
    }
);

export const queryCardSaves = createAsyncThunk<CardSave[]>('queryCardSaves',
    async () => {
        const saves: CoreCardSave[] = JSON.parse(await stateCommand(CARD_QUERY, () => PlayModule.queryCardSaves()));
        if(saves.length !== 0) {
            // Games save there without the page knowing.
            keepStorage();
        }
        return saves.map(readCardSave);
    }
);

export const downloadCardSave = createAsyncThunk<void, CardSave, ThunkConfig>('downloadCardSave',
    async ({ card, id, name }, thunkAPI) => {
        try {
            const path = await stateCommand(CARD_EXPORT, () => PlayModule.exportCardSave(card, id));
            const data = copyBytes(PlayModule.FS.readFile(path));
            removeFile(path);
            offerDownload(data, `${name}.psu`, "application/octet-stream");
        } catch(error) {
            return thunkAPI.rejectWithValue(errorMessage(error, "Could not download the save."));
        }
    }
);

export const deleteCardSave = createAsyncThunk<void, CardSave, ThunkConfig>('deleteCardSave',
    async ({ card, id }, thunkAPI) => {
        try {
            await stateCommand(CARD_DELETE, () => PlayModule.deleteCardSave(card, id));
        } catch(error) {
            return thunkAPI.rejectWithValue(errorMessage(error, "Could not delete the save."));
        } finally {
            await thunkAPI.dispatch(queryCardSaves());
        }
    }
);

type CardFile = { file: File, card: number, replace: boolean };
// 'saves' says what was added or, if nothing was, what would be replaced.
type CardImport = { imported: boolean, saves: string };

export const importCardFile = createAsyncThunk<CardImport, CardFile, ThunkConfig>('importCardFile',
    async ({ file, card, replace }, thunkAPI) => {
        if(file.size > MAX_STATE_BYTES) {
            return thunkAPI.rejectWithValue("That file is too large to be a save.");
        }
        let answer: { imported: boolean, ids: string[], existing: string[] };
        try {
            writeFile(CARD_IMPORT_PATH, new Uint8Array(await readArrayBuffer(file)));
            answer = JSON.parse(await stateCommand(CARD_IMPORT, () => PlayModule.importCardSaves(CARD_IMPORT_PATH, card, replace ? 1 : 0)));
        } catch(error) {
            return thunkAPI.rejectWithValue(`Could not add ${file.name}. ${errorMessage(error, "")}`.trim());
        } finally {
            removeFile(CARD_IMPORT_PATH);
        }
        const saves = await thunkAPI.dispatch(queryCardSaves()).unwrap().catch(() => []);
        const titles = (answer.imported ? answer.ids : answer.existing).map((id) => {
            const save = saves.filter((other) => other.card === card && other.id === id)[0];
            return save ? save.title : file.name;
        });
        return { imported: answer.imported, saves: describeSaves(titles) };
    }
);

export function setPaused(paused: boolean) {
    if(!PlayModule) {
        return;
    }
    if(paused) {
        PlayModule.pauseGame();
    } else {
        PlayModule.resumeGame();
    }
}

function say(state: PlayState, message: string, warning = false) {
    state.message = message;
    state.warning = warning;
    state.messageId++;
}

function slotLabel(slot: number) {
    return `slot ${slot + 1}`;
}

const reducer = createReducer(initialState, (builder) => (
    builder
        .addCase(newVersionFound, (state) => {
            state.hasNewVersion = true;
        })
        .addCase(installPossible, (state, action) => {
            state.canInstall = action.payload;
        })
        .addCase(init.fulfilled, (state, action) => {
            state.statePersistent = action.payload;
            state.status = "ready";
            state.moduleReady = true;
            say(state, "Ready.");
        })
        .addCase(init.rejected, (state, action) => {
            // Loading can end in a crash too, and this says more.
            state.canReload = state.canReload || action.error.message === LOAD_PROBLEM;
            state.status = "error";
            state.moduleReady = false;
            say(state, action.error.message ?? "Failed to load emulator.", true);
        })
        .addCase(crashed, (state) => {
            state.status = "error";
            state.moduleReady = false;
            state.canReload = true;
            state.paused = false;
            state.stateBusy = false;
            state.cardBusy = false;
            state.slots = [];
            say(state, state.statePersistent
                ? "It stopped because of an error. Your saves are still there after reloading the page."
                : "It stopped because of an error. Reload the page to start again.", true);
        })
        .addCase(runningStateChanged, (state, action) => {
            state.paused = !action.payload && state.status === "running";
        })
        .addCase(selectSlot, (state, action) => {
            state.currentSlot = action.payload;
        })
        .addCase(showMessage, (state, action) => {
            // The start page has no place for it, and may be saying what went
            // wrong.
            if(state.status === "running") {
                say(state, action.payload);
            }
        })
        .addCase(showWarning, (state, action) => {
            if(state.moduleReady) {
                say(state, action.payload, true);
            }
        })
        .addCase(bootFile.pending, (state, action) => {
            // A notes.txt never reaches the VM. Leave the picture, the file
            // name, and the saves alone.
            if(bootKind(action.meta.arg.name) === "reject") {
                return;
            }
            state.previousStatus = state.status;
            state.previousFileName = state.fileName;
            state.fileName = baseName(action.meta.arg.name);
            state.status = "booting";
            say(state, `Starting ${state.fileName}...`);
        })
        .addCase(bootFile.fulfilled, (state) => {
            state.status = "running";
            state.paused = false;
            state.bootId++;
            state.slots = [];
            state.currentSlot = 0;
            say(state, "Running.");
        })
        .addCase(bootFile.rejected, (state, action) => {
            if(!state.moduleReady) {
                return;
            }
            const failure = action.payload;
            const message = failure?.message ?? action.error.message ?? "Failed to load file.";
            if(failure?.started !== true) {
                // Rejected before pending changed anything, or the file could
                // not be read before the VM reset. Either way nothing changed.
                if(state.status === "booting") {
                    state.status = state.previousStatus;
                    state.fileName = state.previousFileName;
                }
            } else {
                state.status = "error";
                state.bootId++;
                state.slots = [];
            }
            say(state, message, true);
        })
        .addCase(queryStates.fulfilled, (state, action) => {
            // Another game may have started since.
            if(action.payload.bootId === state.bootId) {
                state.slots = action.payload.slots;
            }
        })
        .addCase(saveState.pending, (state) => {
            state.stateBusy = true;
        })
        .addCase(saveState.fulfilled, (state, action) => {
            state.stateBusy = false;
            state.currentSlot = action.meta.arg;
            say(state, state.statePersistent
                ? `Saved in ${slotLabel(action.meta.arg)}.`
                : "Saved until this page closes. Download the save to keep it.");
        })
        .addCase(saveState.rejected, (state, action) => {
            state.stateBusy = false;
            say(state, action.payload ?? "Could not save.", true);
        })
        .addCase(loadState.pending, (state) => {
            state.stateBusy = true;
        })
        .addCase(loadState.fulfilled, (state, action) => {
            state.stateBusy = false;
            state.currentSlot = action.meta.arg;
            say(state, `Loaded ${slotLabel(action.meta.arg)}.`);
        })
        .addCase(loadState.rejected, (state, action) => {
            state.stateBusy = false;
            say(state, action.payload ?? "Could not load.", true);
        })
        .addCase(deleteState.fulfilled, (state, action) => {
            say(state, `Deleted the save in ${slotLabel(action.meta.arg)}.`);
        })
        .addCase(deleteState.rejected, (state, action) => {
            say(state, action.payload ?? "Could not delete the save.", true);
        })
        .addCase(downloadState.fulfilled, (state) => {
            say(state, "Downloaded the save.");
        })
        .addCase(downloadState.rejected, (state, action) => {
            say(state, action.payload ?? "Could not download the save.", true);
        })
        .addCase(importStateFile.pending, (state) => {
            state.stateBusy = true;
        })
        .addCase(importStateFile.fulfilled, (state, action) => {
            state.stateBusy = false;
            state.currentSlot = action.meta.arg.slot;
            say(state, `Loaded the save, and kept it in ${slotLabel(action.meta.arg.slot)}.`);
        })
        .addCase(importStateFile.rejected, (state, action) => {
            state.stateBusy = false;
            say(state, action.payload ?? "Could not open that save.", true);
        })
        .addCase(queryCardSaves.fulfilled, (state, action) => {
            state.cardSaves = action.payload;
        })
        .addCase(downloadCardSave.fulfilled, (state, action) => {
            say(state, `Downloaded ${action.meta.arg.title}.`);
        })
        .addCase(downloadCardSave.rejected, (state, action) => {
            say(state, action.payload ?? "Could not download the save.", true);
        })
        .addCase(deleteCardSave.pending, (state) => {
            state.cardBusy = true;
        })
        .addCase(deleteCardSave.fulfilled, (state, action) => {
            state.cardBusy = false;
            say(state, `Deleted ${action.meta.arg.title} from memory card ${action.meta.arg.card + 1}.`);
        })
        .addCase(deleteCardSave.rejected, (state, action) => {
            state.cardBusy = false;
            say(state, action.payload ?? "Could not delete the save.", true);
        })
        .addCase(importCardFile.pending, (state) => {
            state.cardBusy = true;
        })
        .addCase(importCardFile.fulfilled, (state, action) => {
            state.cardBusy = false;
            if(action.payload.imported) {
                say(state, `Added ${action.payload.saves} to memory card ${action.meta.arg.card + 1}.`);
            }
        })
        .addCase(importCardFile.rejected, (state, action) => {
            state.cardBusy = false;
            say(state, action.payload ?? "Could not add that save.", true);
        })
));

export function createPlayStore() {
    return configureStore({
        reducer: { play: reducer }
    });
}

export const store = createPlayStore();

export type RootState = ReturnType<typeof store.getState>;
export type AppDispatch = typeof store.dispatch;

export const useAppDispatch = () => useDispatch<AppDispatch>();
export const useAppSelector: TypedUseSelectorHook<RootState> = useSelector;
