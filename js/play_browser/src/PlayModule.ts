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

// Resolves to whether saves are kept when the page closes.
export let initPlayModule = async function(): Promise<boolean> {
    const problem = await browserProblem();
    if(problem) {
        throw new Error(problem);
    }
    module_overrides.mainScriptUrlOrBlob = module_overrides.locateFile('Play.js');
    PlayModule = await Play(module_overrides);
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
