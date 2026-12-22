import { handOverOldFiles, hasFileStorage } from "./PersistentFiles";

function setWorker(answer: (worker: any) => void) {
    (globalThis as any).Worker = class {
        terminate = jest.fn();
        constructor() {
            setTimeout(() => answer(this), 0);
        }
    };
    URL.createObjectURL = jest.fn(() => "blob:probe");
    URL.revokeObjectURL = jest.fn();
}

test("asks a worker whether files can be stored", async () => {
    setWorker((worker) => worker.onmessage({ data: true }));
    expect(await hasFileStorage()).toBe(true);
    setWorker((worker) => worker.onmessage({ data: false }));
    expect(await hasFileStorage()).toBe(false);
    setWorker((worker) => worker.onerror());
    expect(await hasFileStorage()).toBe(false);
    delete (globalThis as any).Worker;
    expect(await hasFileStorage()).toBe(false);
});

test("hands the older files over with their directories", () => {
    const calls: string[] = [];
    const module = {
        FS: {
            mkdir: (path: string) => calls.push(`mkdir ${path}`),
            writeFile: (path: string, contents: Uint8Array) => calls.push(`write ${path} ${contents.length}`),
        },
    };
    handOverOldFiles(module, [
        { path: "states/a.zip", contents: new Uint8Array(2) },
        { path: "vfs/mc0/SAVE/b", contents: new Uint8Array(3) },
        { path: "vfs/mc0/SAVE/c", contents: new Uint8Array(0) },
        { path: "config.xml", contents: new Uint8Array(1) },
    ]);
    expect(calls).toEqual([
        "mkdir /work/old",
        "mkdir /work/old/states",
        "write /work/old/states/a.zip 2",
        "mkdir /work/old/vfs",
        "mkdir /work/old/vfs/mc0",
        "mkdir /work/old/vfs/mc0/SAVE",
        "write /work/old/vfs/mc0/SAVE/b 3",
        "write /work/old/vfs/mc0/SAVE/c 0",
        "write /work/old/config.xml 1",
    ]);
});

test("a new user has nothing to hand over", () => {
    const module = { FS: { mkdir: jest.fn(), writeFile: jest.fn() } };
    handOverOldFiles(module, []);
    expect(module.FS.mkdir).not.toHaveBeenCalled();
});
