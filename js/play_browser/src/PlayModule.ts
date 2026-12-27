import Play from "./Play";
import DiscImageDevice from "./DiscImageDevice";
import { browserProblem } from "./BrowserSupport";
import { handOverOldFiles, hasFileStorage, readOldFiles, removeOldFiles } from "./PersistentFiles";

export let PlayModule : any = null;

let module_overrides = {
    locateFile: function(path : string) {
        const baseURL = window.location.origin + window.location.pathname.substring(0, window.location.pathname.lastIndexOf( "/" ));
        return baseURL + '/' + path;
    },
    mainScriptUrlOrBlob: "",
};

export const LOAD_PROBLEM = "The emulator didn't load. The connection may have dropped, or this device may be short of memory.";

// Calls back once, if the emulator stops for good. Its threads can't be started
// again: only a new page can.
export function watchForCrashes(onCrash: () => void) {
    let crashed = false;
    const crash = () => {
        if(!crashed) {
            crashed = true;
            onCrash();
        }
    };
    // Threads that abort call this on the page's thread.
    (module_overrides as any).onAbort = crash;
    // Emscripten throws again what a thread's worker reports, and that is an
    // event, unlike the page's own errors.
    window.addEventListener("error", ({ error }) => {
        if(error instanceof ErrorEvent
            || (typeof WebAssembly !== "undefined" && error instanceof WebAssembly.RuntimeError)) {
            crash();
        }
    });
}

function audioContext(): AudioContext | undefined {
    return PlayModule?.AL?.currentCtx?.audioCtx;
}

// Browsers keep a page silent until it's clicked, and phones also stop its
// sound for a call. Has to be called from a click or a key.
export function resumeSound() {
    const context = audioContext();
    if(context && context.state !== "running" && context.state !== "closed") {
        context.resume().catch(() => {});
    }
}

export function isSoundBlocked() {
    return audioContext()?.state === "suspended";
}

// Resolves to whether saves are kept when the page closes.
export let initPlayModule = async function(): Promise<boolean> {
    const problem = await browserProblem();
    if(problem) {
        throw new Error(problem);
    }
    module_overrides.mainScriptUrlOrBlob = module_overrides.locateFile('Play.js');
    try {
        PlayModule = await Play(module_overrides);
    } catch(error) {
        console.error(error);
        throw new Error(LOAD_PROBLEM);
    }
    PlayModule.FS.mkdir("/work");
    PlayModule.discImageDevice = new DiscImageDevice(PlayModule);
    const dataPath = PlayModule.persistentDataPath();
    const hasStorage = await hasFileStorage();
    let hasOldFiles = false;
    try {
        const oldFiles = await readOldFiles(dataPath);
        handOverOldFiles(PlayModule, oldFiles);
        hasOldFiles = oldFiles.length !== 0;
    } catch(error) {
        // They stay in IndexedDB for the next time.
        console.warn("Could not read the older saves.", error);
    }
    // initVm returns before the machine exists. onVmReady fires once the
    // files, the GS context, the pad and the sound handler are up.
    const [persistent, oldFilesStored] = await new Promise<[boolean, boolean]>((resolve) => {
        PlayModule.onVmReady = (isPersistent: number, areOldFilesStored: number) => {
            PlayModule.onVmReady = null;
            resolve([isPersistent !== 0, areOldFilesStored !== 0]);
        };
        PlayModule.ccall("initVm", "", ["number"], [hasStorage ? 1 : 0]);
    });
    if(hasOldFiles && oldFilesStored) {
        removeOldFiles(dataPath);
    }
    return persistent;
};
