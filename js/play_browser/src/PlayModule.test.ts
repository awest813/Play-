import Play from "./Play";
import { browserProblem } from "./BrowserSupport";
import { handOverOldFiles, hasFileStorage, readOldFiles, removeOldFiles } from "./PersistentFiles";
import { LOAD_PROBLEM, initPlayModule, watchForCrashes } from "./PlayModule";

jest.mock("./Play", () => ({
    __esModule: true,
    default: jest.fn(),
}), { virtual: true });

jest.mock("./BrowserSupport", () => ({
    browserProblem: jest.fn(),
}));

jest.mock("./PersistentFiles", () => ({
    handOverOldFiles: jest.fn(),
    hasFileStorage: jest.fn(),
    readOldFiles: jest.fn(),
    removeOldFiles: jest.fn(),
}));

beforeEach(() => {
    jest.clearAllMocks();
});

const DATA_PATH = "/home/web_user/.local/share/Play Data Files";
const OLD_FILES = [{ path: "config.xml", contents: new Uint8Array(1) }];

// result: what initVm reports, whether files are kept and the old ones stored
function setUpModule(order: string[], result: [number, number]) {
    (browserProblem as jest.Mock).mockResolvedValue(null);
    (Play as unknown as jest.Mock).mockImplementation(async () => ({
        FS: { mkdir: () => order.push("mkdir") },
        persistentDataPath: () => DATA_PATH,
        ccall(name: string, _type: string, _types: string[], args: number[]) {
            order.push(`${name} ${args[0]}`);
            (this as any).onVmReady(...result);
        },
    }));
    (hasFileStorage as jest.Mock).mockResolvedValue(true);
    (readOldFiles as jest.Mock).mockResolvedValue([]);
    (handOverOldFiles as jest.Mock).mockImplementation((_module, files) => order.push(`old ${files.length}`));
}

test("moves older files over before the virtual machine starts", async () => {
    const order: string[] = [];
    setUpModule(order, [1, 1]);
    (readOldFiles as jest.Mock).mockResolvedValue(OLD_FILES);
    expect(await initPlayModule()).toBe(true);
    expect(order).toEqual(["mkdir", "old 1", "initVm 1"]);
    expect(readOldFiles).toHaveBeenCalledWith(DATA_PATH);
    expect(removeOldFiles).toHaveBeenCalledWith(DATA_PATH);
});

test("keeps the older files while they are not stored elsewhere", async () => {
    const order: string[] = [];
    setUpModule(order, [0, 0]);
    (hasFileStorage as jest.Mock).mockResolvedValue(false);
    (readOldFiles as jest.Mock).mockResolvedValue(OLD_FILES);
    expect(await initPlayModule()).toBe(false);
    expect(order).toEqual(["mkdir", "old 1", "initVm 0"]);
    expect(removeOldFiles).not.toHaveBeenCalled();
});

test("starts without the older files if they cannot be read", async () => {
    const order: string[] = [];
    const warn = jest.spyOn(console, "warn").mockImplementation(() => {});
    setUpModule(order, [1, 1]);
    (readOldFiles as jest.Mock).mockRejectedValue(new Error("damaged"));
    expect(await initPlayModule()).toBe(true);
    expect(order).toEqual(["mkdir", "initVm 1"]);
    expect(removeOldFiles).not.toHaveBeenCalled();
    warn.mockRestore();
});

test("does not instantiate the module when the browser cannot run it", async () => {
    (browserProblem as jest.Mock).mockResolvedValue("This browser has no WebGL2. Chrome or Firefox can run Play.");
    await expect(initPlayModule()).rejects.toThrow(/WebGL2/);
    expect(Play).not.toHaveBeenCalled();
});

test("says so when the emulator doesn't load", async () => {
    (browserProblem as jest.Mock).mockResolvedValue(null);
    (Play as unknown as jest.Mock).mockRejectedValue(new Error("Aborted(fetching of the wasm failed)"));
    const log = jest.spyOn(console, "error").mockImplementation(() => {});
    await expect(initPlayModule()).rejects.toThrow(LOAD_PROBLEM);
    log.mockRestore();
});

test("notices once that a thread stopped, but not the page's own errors", () => {
    const onCrash = jest.fn();
    watchForCrashes(onCrash);
    window.dispatchEvent(new ErrorEvent("error", { error: new Error("of the page") }));
    expect(onCrash).not.toHaveBeenCalled();
    const fromWorker = new ErrorEvent("error", { message: "unreachable" });
    window.dispatchEvent(new ErrorEvent("error", { error: fromWorker }));
    window.dispatchEvent(new ErrorEvent("error", { error: fromWorker }));
    expect(onCrash).toHaveBeenCalledTimes(1);
});
