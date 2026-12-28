// Runs the built page (npm run build) in a browser: opens programs, looks at the
// picture, pauses, saves, loads, changes settings and starts over, as a player
// would.
//
// Usage: node e2e/run.js [screenshot.png] [rounds] [chromium|firefox]
//
// Needs playwright, or playwright-core and an installed Chrome:
//   npm install --no-save playwright-core
// and for Firefox, Playwright's own:
//   npx playwright-core install --with-deps firefox

const fs = require("fs");
const http = require("http");
const path = require("path");
const { compressDiscImage, makeDiscImage } = require("./disc");

let playwright;
const LAUNCH_OPTIONS = {
    chromium: {
        args: ["--use-angle=swiftshader", "--enable-unsafe-swiftshader", "--ignore-gpu-blocklist", "--autoplay-policy=no-user-gesture-required"],
    },
    // Without a screen it has no WebGL2 on a computer without a GPU, so it needs
    // one there: xvfb-run -a node e2e/run.js shot.png 2 firefox
    // Without a sound device it doesn't start the sound: PulseAudio's null sink
    // is enough of one.
    firefox: {
        headless: false,
        firefoxUserPrefs: {
            "webgl.disabled": false,
            "webgl.force-enabled": true,
            "media.autoplay.default": 0,
            // Full screen inside the window: xvfb has no window manager to
            // make the window itself bigger
            "full-screen-api.ignore-widgets": true,
        },
    },
};
try {
    playwright = require("playwright");
} catch {
    playwright = require("playwright-core");
    LAUNCH_OPTIONS.chromium.channel = "chrome";
}

const BUILD_PATH = path.join(__dirname, "..", "build");
const PROGRAMS_PATH = path.join(__dirname, "..", "..", "..", "tests", "bench");
const SAVES_PATH = path.join(__dirname, "..", "..", "..", "tests", "fuzz", "save");
const MIN_COLORS = 1000;

const CONTENT_TYPES = {
    ".html": "text/html",
    ".js": "text/javascript",
    ".css": "text/css",
    ".json": "application/json",
    ".wasm": "application/wasm",
};

// The options can be changed while it runs:
//   directory: where the page is, "/" or "/name/"
//   hasHeaders: whether it sends what threads need
//   replace: called with a file's name and what's in it, returns what to send
//   isDown: it breaks every connection
function serve(options = {}) {
    options = Object.assign(options, { directory: "/", hasHeaders: true, replace: null, isDown: false, ...options });
    const server = http.createServer((request, response) => {
        if(options.isDown) {
            request.socket.destroy();
            return;
        }
        const address = decodeURIComponent(new URL(request.url, "http://localhost").pathname);
        const name = address.startsWith(options.directory) ? address.substring(options.directory.length) : "missing";
        const file = path.join(BUILD_PATH, name === "" ? "index.html" : path.normalize(name));
        if(options.hasHeaders) {
            response.setHeader("Cross-Origin-Opener-Policy", "same-origin");
            response.setHeader("Cross-Origin-Embedder-Policy", "require-corp");
        }
        if(!file.startsWith(BUILD_PATH) || !fs.existsSync(file)) {
            response.writeHead(404);
            response.end();
            return;
        }
        response.setHeader("Content-Type", CONTENT_TYPES[path.extname(file)] || "application/octet-stream");
        if(options.replace) {
            response.end(options.replace(path.basename(file), fs.readFileSync(file)));
            return;
        }
        fs.createReadStream(file).pipe(response);
    });
    return new Promise((resolve) => server.listen(0, "127.0.0.1", () => resolve(server)));
}

function check(condition, message) {
    if(!condition) {
        throw new Error(message);
    }
}

const status = (page) => page.getByRole("status").innerText();
const button = (page, name) => page.getByRole("button", { name, exact: true }).and(page.locator("button"));

async function waitForButton(page, name) {
    await button(page, name).and(page.locator(":enabled")).waitFor({ timeout: 60000 });
}

async function waitForStatus(page, text) {
    await page.getByRole("status").filter({ hasText: text }).waitFor({ timeout: 60000 });
    console.log(`  ${await status(page)}`);
}

// 'file' is a program's name, or a file in memory: { name, mimeType, buffer }
async function chooseFile(page, file) {
    const input = page.getByLabel("Open a game", { exact: true }).and(page.locator("input:enabled"));
    await input.waitFor({ state: "attached", timeout: 60000 });
    // Opening another game ends the one that runs: the page asks first.
    const isRunning = await button(page, "Save").isVisible();
    await input.setInputFiles(typeof file === "string" ? path.join(PROGRAMS_PATH, file) : file);
    if(isRunning) {
        await button(page, "Open it").click();
    }
}

async function open(page, file) {
    await chooseFile(page, file);
    await waitForGame(page, typeof file === "string" ? file : file.name);
}

async function waitForGame(page, program) {
    await page.locator(".now-playing", { hasText: program }).waitFor({ timeout: 60000 });
    await waitForButton(page, "Save");
}

async function countColors(page) {
    const picture = await page.locator("#outputCanvas").screenshot();
    return page.evaluate(async (data) => {
        const bitmap = await createImageBitmap(await (await fetch("data:image/png;base64," + data)).blob());
        const canvas = new OffscreenCanvas(bitmap.width, bitmap.height);
        const context = canvas.getContext("2d");
        context.drawImage(bitmap, 0, 0);
        const pixels = new Uint32Array(context.getImageData(0, 0, bitmap.width, bitmap.height).data.buffer);
        return new Set(pixels).size;
    }, picture.toString("base64"));
}

async function checkPicture(page, when) {
    let colors = 0;
    for(let i = 0; i < 40 && colors < MIN_COLORS; i++) {
        await page.waitForTimeout(250);
        colors = await countColors(page);
    }
    check(colors >= MIN_COLORS, `no picture ${when}: ${colors} colors`);
}

// Parts of gs_scenes that the GS copies within its own frame buffer, which
// WebGL can't do directly: [where from, where to], out of 640x448
const COPIES = [
    // Local copy: the first triangle
    [[60, 40], [540, 380]],
    [[50, 70], [530, 410]],
    [[110, 32], [590, 372]],
    // A sprite textured from the frame buffer: the blue triangle
    [[236, 50], [610, 290]],
];

async function checkCopies(page) {
    const image = (await page.locator("#outputCanvas").screenshot()).toString("base64");
    const colors = await page.evaluate(async ({ image, copies }) => {
        const bitmap = await createImageBitmap(await (await fetch("data:image/png;base64," + image)).blob());
        const context = new OffscreenCanvas(bitmap.width, bitmap.height).getContext("2d");
        context.drawImage(bitmap, 0, 0);
        // The picture is 4:3, in the middle
        const width = Math.min(bitmap.width, bitmap.height * 4 / 3);
        const height = width * 3 / 4;
        const color = ([x, y]) => [...context.getImageData(
            Math.floor((bitmap.width - width) / 2 + (x + 0.5) * width / 640),
            Math.floor((bitmap.height - height) / 2 + (y + 0.5) * height / 448), 1, 1).data].slice(0, 3);
        return copies.map((points) => points.map(color));
    }, { image, copies: COPIES });
    colors.forEach(([from, to], i) => {
        check(from.every((value, channel) => Math.abs(value - to[channel]) <= 16),
            `copy ${i} within the frame buffer isn't right: ${from} became ${to}`);
    });
}

// The rate the page shows, updated every second, must not be zero
async function checkRuns(page, when) {
    await page.waitForTimeout(2500);
    const stats = await page.locator(".stats").innerText();
    check(parseInt(stats) > 0, `stopped ${when}: ${stats}`);
    return stats;
}

// The emulator keeps enough sound ready for the browser: the page's sound goes
// on without gaps, even when its thread is busy.
async function checkSound(page) {
    const readSound = () => page.evaluate(() => {
        const { context, options } = window.sound;
        const [writePosition, readPosition, underruns] = new Int32Array(options.memory, options.ringAddress, 3);
        return { state: context.state, writePosition, readPosition, underruns, time: context.currentTime };
    });
    // Browsers can wait for a click, as the page then says
    if((await readSound()).state === "suspended") {
        await page.locator("canvas").click();
        await page.waitForFunction(() => window.sound.context.state === "running", null, { timeout: 10000 }).catch(() => {});
    }
    const before = await readSound();
    check(before.state === "running", `the sound is ${before.state}`);
    await page.evaluate(() => {
        for(const start = performance.now(); performance.now() - start < 500;);
    });
    await page.waitForTimeout(1500);
    const after = await readSound();
    const frames = after.readPosition - before.readPosition;
    const gaps = after.underruns - before.underruns;
    console.log(`  sound: ${frames} samples in ${(after.time - before.time).toFixed(2)} s, ${after.writePosition - after.readPosition} ready, ${gaps} gaps`);
    check(frames > 44100, "the sound doesn't play");
    // A busy computer can cause a few
    check(gaps < 10, "the sound has gaps");
}

// The canvas has as many pixels as the screen shows it with.
async function checkSize(page, when) {
    let sizes;
    for(let i = 0; i < 40; i++) {
        sizes = await page.evaluate(() => {
            const canvas = document.getElementById("outputCanvas");
            const box = canvas.getBoundingClientRect();
            return { canvas: [canvas.width, canvas.height], shown: [box.width, box.height].map((size) => Math.round(size * devicePixelRatio)) };
        });
        if(sizes.canvas.every((size, i) => Math.abs(size - sizes.shown[i]) <= 1)) {
            return sizes.canvas.join("x");
        }
        await page.waitForTimeout(250);
    }
    throw new Error(`wrong picture size ${when}: ${JSON.stringify(sizes)}`);
}

async function checkPause(page) {
    await button(page, "Pause").click();
    await waitForButton(page, "Resume");
    const pictures = [];
    for(let i = 0; i < 2; i++) {
        await page.waitForTimeout(500);
        pictures.push(await page.locator("#outputCanvas").screenshot());
    }
    check(pictures[0].equals(pictures[1]), "the picture moves while paused");
    await page.keyboard.press("p");
    await waitForButton(page, "Pause");
    await checkRuns(page, "after pausing");
}

async function checkSaves(page) {
    await button(page, "Save").click();
    await waitForStatus(page, "Saved in slot 1.");
    await button(page, "Load").click();
    await waitForStatus(page, "Loaded slot 1.");
    await checkPicture(page, "after loading");
    await checkRuns(page, "after loading");

    await button(page, "Saves").click();
    const slots = page.getByRole("radio");
    check(await slots.count() === 10, "there should be ten slots");
    await slots.nth(0).locator("img").waitFor({ timeout: 10000 });
    // It may still be loading when it appears. This fails if it can't be
    await slots.nth(0).locator("img").evaluate((image) => image.decode());
    const [download] = await Promise.all([
        page.waitForEvent("download", { timeout: 30000 }),
        button(page, "Download").click(),
    ]);
    const data = fs.readFileSync(await download.path());
    check(data.length > 1000 && data.subarray(0, 2).toString() === "PK", "the downloaded save is damaged");
    check(download.suggestedFilename().endsWith(".zip"), `the download is called ${download.suggestedFilename()}`);

    // Into another slot, which then goes away
    await slots.nth(2).click();
    await page.getByLabel("Open a save", { exact: true }).setInputFiles({ name: "save.zip", mimeType: "application/zip", buffer: data });
    await waitForStatus(page, "kept it in slot 3.");
    await slots.nth(2).locator("img").waitFor({ timeout: 10000 });
    await button(page, "Delete").click();
    await button(page, "Delete for good?").click();
    await waitForStatus(page, "Deleted the save in slot 3.");
    await slots.nth(2).filter({ hasText: "Empty" }).waitFor({ timeout: 10000 });
    await slots.nth(0).click();
}

const SAVE_NAME = "シード セーブ";

// The same save as another program's file, which Play turns into its own
async function checkMemoryCard(page) {
    const add = page.getByLabel("Add a save to memory card 1", { exact: true });
    const save = page.getByRole("region", { name: "Memory card 1" }).getByText(SAVE_NAME);
    // The panel is open.
    await page.getByRole("tab", { name: "Memory cards" }).click();
    await add.setInputFiles(path.join(SAVES_PATH, "seed.max"));
    await waitForStatus(page, `Added ${SAVE_NAME} to memory card 1.`);
    await save.waitFor({ timeout: 10000 });
    const [download] = await Promise.all([
        page.waitForEvent("download", { timeout: 30000 }),
        button(page, `Download ${SAVE_NAME}`).click(),
    ]);
    check(download.suggestedFilename() === "BASEED-00001SAVE.psu", `the save is called ${download.suggestedFilename()}`);
    const data = fs.readFileSync(await download.path());
    // The same but for the dates, which are when they were added.
    const expected = fs.readFileSync(path.join(SAVES_PATH, "seed.psu"));
    check(data.length === expected.length, `the downloaded save has ${data.length} bytes`);

    const remove = async () => {
        await button(page, `Delete ${SAVE_NAME}`).click();
        await button(page, `Delete ${SAVE_NAME} for good?`).click();
        await waitForStatus(page, `Deleted ${SAVE_NAME} from memory card 1.`);
        await save.waitFor({ state: "detached", timeout: 10000 });
    };
    await remove();

    const file = { name: "save.psu", mimeType: "application/octet-stream", buffer: data };
    await add.setInputFiles({ ...file, buffer: data.subarray(0, 3000) });
    await waitForStatus(page, "Could not add save.psu.");
    await add.setInputFiles(file);
    await waitForStatus(page, `Added ${SAVE_NAME} to memory card 1.`);
    await add.setInputFiles(file);
    await button(page, "Replace it").click();
    await waitForStatus(page, `Added ${SAVE_NAME} to memory card 1.`);
    await checkRuns(page, "after replacing a save");
    // The next round finds the card as this one did.
    await remove();
    await button(page, "Close").click();
}

async function checkSettings(page) {
    await button(page, "Settings").click();
    const resolution = page.getByLabel("Resolution", { exact: true });
    const before = await resolution.inputValue();
    const values = await resolution.locator("option").evaluateAll((options) => options.map((option) => option.value));
    await resolution.selectOption(values.find((value) => value !== before));
    await checkPicture(page, "at another resolution");
    await checkRuns(page, "at another resolution");

    // The core keeps it
    await button(page, "Settings").click();
    await button(page, "Settings").click();
    check(await resolution.inputValue() !== before, "the resolution wasn't kept");
    await button(page, "Back to the defaults").click();
    await checkPicture(page, "at the first resolution");
}

async function checkKeys(page) {
    await button(page, "Controls").click();
    await button(page, "Cross: Z").click();
    await page.keyboard.press("q");
    await button(page, "Cross: Q").waitFor();
    await button(page, "Back to the default keys").click();
    await button(page, "Cross: Z").waitFor();
    await button(page, "Close").click();
    for(const key of ["z", "ArrowUp", "t", "Enter"]) {
        await page.keyboard.press(key, { delay: 50 });
    }
    await checkRuns(page, "after pressing keys");
}

async function checkSizes(page) {
    const size = page.viewportSize();
    console.log(`  picture: ${await checkSize(page, "at first")}`);
    await page.setViewportSize({ width: 390, height: 780 });
    console.log(`  as on a phone: ${await checkSize(page, "as on a phone")}`);
    const overflows = await page.evaluate(() => document.documentElement.scrollWidth > window.innerWidth);
    check(!overflows, "the page is wider than a phone");
    await checkPicture(page, "as on a phone");
    await page.setViewportSize(size);
    await checkSize(page, "at the first size");
    await button(page, "Full screen").click();
    await button(page, "Leave full screen").waitFor();
    console.log(`  full screen: ${await checkSize(page, "in full screen")}`);
    await button(page, "Leave full screen").click();
    await button(page, "Full screen").waitFor();
    await checkSize(page, "after full screen");
    await checkPicture(page, "at the first size");
}

async function play(page, screenshotPath) {
    await open(page, "gs_scenes.elf");
    await checkPicture(page, "after starting");
    await checkRuns(page, "after starting");
    await checkCopies(page);
    if(screenshotPath) {
        await page.screenshot({ path: screenshotPath });
    }

    await checkSound(page);
    await checkSizes(page);
    await checkPause(page);
    await checkSaves(page);
    await checkMemoryCard(page);
    await checkSettings(page);
    await checkKeys(page);

    await button(page, "Restart").click();
    await button(page, "Keep playing").click();
    await checkRuns(page, "after not starting over");
    await button(page, "Restart").click();
    await button(page, "Start over").click();
    await waitForGame(page, "gs_scenes.elf");
    await checkPicture(page, "after a restart");

    await checkStartPage(page);

    // Others, one after the other, in the same machine
    for(const program of ["vu1_xform.elf", "ee_int.elf"]) {
        await open(page, program);
        await checkRuns(page, `in ${program}`);
    }
    await checkPixels(page);
    await checkPad(page);
    await checkDiscs(page);
    await open(page, "gs_scenes.elf");
    await checkPicture(page, "after coming back");
    console.log(`  ${await checkRuns(page, "after coming back")}`);
}

const makeFile = (name, buffer) => ({ name, mimeType: "application/octet-stream", buffer });

// The game waits behind the start page, and goes on where it was.
async function checkStartPage(page) {
    await button(page, "Start page").click();
    await page.getByText("Paused", { exact: true }).waitFor({ timeout: 10000 });
    await button(page, "Continue").click();
    await waitForButton(page, "Pause");
    await checkPicture(page, "after the start page");
    await checkRuns(page, "after the start page");
}

// Unlike programs, which are copied, a disc is read while the game runs.
async function checkDiscs(page) {
    const iso = makeDiscImage("SLUS_999.99", fs.readFileSync(path.join(PROGRAMS_PATH, "gs_scenes.elf")));
    await open(page, makeFile("disc.iso", iso));
    await checkPicture(page, "from a disc");
    await button(page, "Save").click();
    await waitForStatus(page, "Saved in slot 1.");

    await open(page, makeFile("disc.cso", compressDiscImage(iso)));
    await checkPicture(page, "from a compressed disc");
    await button(page, "Load").click();
    await waitForStatus(page, "Loaded slot 1.");
    await checkRuns(page, "after loading a disc's save");

    // Files that can't start say why, and don't stop others from starting
    for(const [name, data] of [["damaged.iso", Buffer.alloc(100000)], ["short.elf", fs.readFileSync(path.join(PROGRAMS_PATH, "gs_scenes.elf")).subarray(0, 60)]]) {
        await chooseFile(page, makeFile(name, data));
        await page.getByRole("alert").waitFor({ timeout: 30000 });
        console.log(`  ${name}: ${await page.getByRole("alert").first().innerText()}`);
    }
    await open(page, makeFile("disc.iso", iso));
    await checkPicture(page, "from a disc again");
    console.log(`  disc: ${await checkRuns(page, "from a disc again")}`);
}

// gs_edges.elf compares what it drew, pixel by pixel, with what the console
// draws. The screen is green if all's right, and red if not.
async function checkPixels(page) {
    await open(page, "gs_edges.elf");
    for(let i = 0; i < 80; i++) {
        const [r, g] = await readCenter(page);
        check(r < 100, "gs_edges.elf found a wrong pixel");
        if(g > 100) {
            console.log("  every pixel of gs_edges.elf is right");
            return;
        }
        await page.waitForTimeout(250);
    }
    throw new Error("gs_edges.elf doesn't finish");
}

async function readCenter(page) {
    const picture = await page.locator("#outputCanvas").screenshot();
    return page.evaluate(async (data) => {
        const bitmap = await createImageBitmap(await (await fetch("data:image/png;base64," + data)).blob());
        const canvas = new OffscreenCanvas(1, 1);
        const context = canvas.getContext("2d");
        context.drawImage(bitmap, -bitmap.width / 2, -bitmap.height / 2);
        return Array.from(context.getImageData(0, 0, 1, 1).data);
    }, picture.toString("base64"));
}

// What pad_view.elf shows of the controller: the bits of the pressed buttons,
// and where the sticks' dots are, from 0 to 1.
async function readPadView(page) {
    const picture = await page.locator("#outputCanvas").screenshot();
    return page.evaluate(async (data) => {
        const bitmap = await createImageBitmap(await (await fetch("data:image/png;base64," + data)).blob());
        const canvas = new OffscreenCanvas(bitmap.width, bitmap.height);
        const context = canvas.getContext("2d");
        context.drawImage(bitmap, 0, 0);
        const { width, height, data: pixels } = context.getImageData(0, 0, bitmap.width, bitmap.height);
        const counts = new Array(16).fill(0);
        const sticks = [0, 1].map(() => ({ x: 0, y: 0, count: 0 }));
        for(let i = 0; i < pixels.length; i += 4) {
            const [r, g, b] = pixels.subarray(i, i + 3);
            const x = (i / 4) % width;
            const y = Math.floor(i / 4 / width);
            if(r >= 253 && b <= 2) {
                const bit = Math.round(g / 16);
                if(Math.abs(g - bit * 16) <= 2 && bit < 16) counts[bit]++;
            } else if(r <= 2 && Math.abs(g - 224) <= 2 && b >= 253) {
                const stick = sticks[x < width / 2 ? 0 : 1];
                stick.x += x;
                stick.y += y;
                stick.count++;
            }
        }
        // Colors between two squares' are only on their edges
        const buttons = counts.flatMap((count, bit) => count > 100 ? [bit] : []);
        return {
            buttons,
            left: { x: sticks[0].x / sticks[0].count / width, y: sticks[0].y / sticks[0].count / height },
            right: { x: sticks[1].x / sticks[1].count / width, y: sticks[1].y / sticks[1].count / height },
        };
    }, picture.toString("base64"));
}

async function waitForPadView(page, what, condition) {
    let view;
    for(let i = 0; i < 40; i++) {
        view = await readPadView(page);
        if(condition(view)) return view;
        await page.waitForTimeout(100);
    }
    throw new Error(`the program doesn't see ${what}: ${JSON.stringify(view)}`);
}

// From the keyboard to a program that reads the controller as games do
async function checkPad(page) {
    await open(page, "pad_view.elf");
    const nothing = (view) => view.buttons.length === 0 && view.left.x > 0 && view.right.x > 0;
    const rest = await waitForPadView(page, "a controller", nothing);
    const BUTTONS = {
        "z": 6, "x": 5, "a": 7, "s": 4, "Enter": 11, "Backspace": 8,
        "ArrowUp": 12, "ArrowRight": 13, "ArrowDown": 14, "ArrowLeft": 15,
    };
    for(const [key, bit] of Object.entries(BUTTONS)) {
        await page.keyboard.down(key);
        await waitForPadView(page, key, (view) => view.buttons.length === 1 && view.buttons[0] === bit);
        await page.keyboard.up(key);
        await waitForPadView(page, `${key} go`, nothing);
    }
    const STICKS = {
        "f": (view) => view.left.x < rest.left.x - 0.05,
        "h": (view) => view.left.x > rest.left.x + 0.05,
        "t": (view) => view.left.y < rest.left.y - 0.05,
        "g": (view) => view.left.y > rest.left.y + 0.05,
        "j": (view) => view.right.x < rest.right.x - 0.05,
        "l": (view) => view.right.x > rest.right.x + 0.05,
        "i": (view) => view.right.y < rest.right.y - 0.05,
        "k": (view) => view.right.y > rest.right.y + 0.05,
    };
    for(const [key, condition] of Object.entries(STICKS)) {
        await page.keyboard.down(key);
        await waitForPadView(page, key, condition);
        await page.keyboard.up(key);
        await waitForPadView(page, `${key} go`, (view) => ["left", "right"].every((stick) => (
            Math.abs(view[stick].x - rest[stick].x) < 0.01 && Math.abs(view[stick].y - rest[stick].y) < 0.01)));
    }
    console.log("  the program sees every key");
}

// A real file picker can't be used here: this one gives a file of the page's
// own storage, whose handles are the same.
async function checkRecentGames(page) {
    const program = "gs_scenes.elf";
    const data = fs.readFileSync(path.join(PROGRAMS_PATH, program)).toString("base64");
    await page.evaluate(async ([name, contents]) => {
        const root = await navigator.storage.getDirectory();
        const handle = await root.getFileHandle(name, { create: true });
        const writable = await handle.createWritable();
        await writable.write(await (await fetch("data:application/octet-stream;base64," + contents)).blob());
        await writable.close();
        window.showOpenFilePicker = async () => [handle];
    }, [program, data]);
    await waitForButton(page, "Open a game");
    await button(page, "Open a game").click();
    await waitForGame(page, program);
    await checkPicture(page, "after using the file picker");
    await button(page, "Save").click();
    await waitForStatus(page, "Saved in slot 1.");
    await page.waitForTimeout(500);

    await page.reload();
    const game = page.getByRole("button", { name: /^gs_scenes/ }).and(page.locator(":enabled"));
    await game.waitFor({ timeout: 60000 });
    await game.locator("img").waitFor({ timeout: 10000 });
    await game.click();
    await waitForGame(page, program);
    await checkPicture(page, "after opening a recent game");
    console.log("  opened a recent game");
}

// What the page does when a thread of the emulator dies: its worker is told
// that one did.
async function checkCrash(page, url) {
    await page.addInitScript(() => {
        window.workers = [];
        window.Worker = class extends Worker {
            constructor(...options) {
                super(...options);
                window.workers.push(this);
            }
        };
    });
    await page.goto(url);
    await open(page, "gs_scenes.elf");
    await page.evaluate(() => window.workers[window.workers.length - 1].dispatchEvent(new ErrorEvent("error", { message: "unreachable" })));
    await page.getByRole("alert").filter({ hasText: "The emulator isn't running" }).waitFor({ timeout: 10000 });
    await button(page, "Reload the page").click();
    await open(page, "gs_scenes.elf");
    await checkPicture(page, "after reloading");
    console.log("  the page says so, and works again when it's reloaded");
}

const workerState = (page) => page.evaluate(async () => {
    const registration = await navigator.serviceWorker.getRegistration();
    return { active: !!registration?.active, waiting: !!registration?.waiting, caches: (await caches.keys()).length };
});

async function waitForWorker(page, isReady, what) {
    for(let i = 0; i < 100; i++) {
        const state = await workerState(page);
        if(isReady(state)) return;
        await page.waitForTimeout(100);
    }
    throw new Error(`${what}: ${JSON.stringify(await workerState(page))}`);
}

// The copy of the page that the browser keeps
async function checkOffline(context) {
    const options = {};
    const server = await serve(options);
    const url = `http://127.0.0.1:${server.address().port}/`;
    const page = await context.newPage();
    try {
        await page.goto(url);
        await waitForButton(page, "Open a game");
        await waitForWorker(page, (state) => state.active, "The page wasn't kept");
        options.isDown = true;
        await page.reload();
        await open(page, "gs_scenes.elf");
        await checkPicture(page, "without a server");
        console.log("  works without its server");

        // Two tabs, and a build with another list of files
        options.isDown = false;
        options.replace = (name, data) => (
            name === "service-worker.js" ? data.toString().replace(/const VERSION = "/, "$&newer") : data
        );
        const other = await context.newPage();
        await other.goto(url);
        const useNewVersion = button(other, "Use it now");
        await useNewVersion.click({ timeout: 30000 });
        await other.getByRole("alert").filter({ hasText: "Play is open in another tab or window." }).waitFor({ timeout: 10000 });
        await page.close({ runBeforeUnload: false });
        // The browser may take a moment to forget the other tab.
        await other.waitForTimeout(500);
        await Promise.all([other.waitForNavigation(), useNewVersion.click()]);
        await open(other, "gs_scenes.elf");
        await waitForWorker(other, (state) => state.active && !state.waiting && state.caches === 1, "The new version isn't used");
        console.log("  changes to a new version when it can");

        // Another program at the same address
        options.replace = () => "<title>Something else</title>";
        const third = await context.newPage();
        await third.goto(url);
        check(await third.title() === "Something else", "Play is in the way of another program");
        await waitForWorker(third, (state) => !state.active && state.caches === 0, "Play is still there");
        await third.close();
        await other.close({ runBeforeUnload: false });
        console.log("  makes way for another program at its address");
    } finally {
        server.close();
        server.closeAllConnections();
    }
}

// As on GitHub Pages, for example
async function checkPlainServer(context) {
    const server = await serve({ directory: "/play/", hasHeaders: false });
    try {
        const page = await context.newPage();
        await page.goto(`http://127.0.0.1:${server.address().port}/play/`);
        await open(page, "gs_scenes.elf");
        await checkPicture(page, "from a plain server");
        await page.close({ runBeforeUnload: false });
        console.log("  works in a folder, from a server that doesn't send its headers");
    } finally {
        server.close();
        server.closeAllConnections();
    }
}

async function main() {
    const screenshotPath = process.argv[2];
    const rounds = parseInt(process.argv[3] || "2");
    const browserName = process.argv[4] || "chromium";
    check(browserName in LAUNCH_OPTIONS, `unknown browser: ${browserName}`);
    const server = await serve();
    const browser = await playwright[browserName].launch(LAUNCH_OPTIONS[browserName]);
    console.log(`${browserName} ${browser.version()}`);
    const errors = [];
    let page = null;
    try {
        const context = await browser.newContext({ acceptDownloads: true });
        for(let round = 0; round < rounds; round++) {
            console.log(`Round ${round + 1}`);
            // The first round's saves are there in the next
            page = await context.newPage();
            page.on("pageerror", (error) => errors.push(`page error: ${error}`));
            page.on("crash", () => errors.push("the page crashed"));
            page.on("console", (message) => {
                if(message.type() === "error") errors.push(`console: ${message.text()}`);
            });
            await page.addInitScript(() => {
                const Node = window.AudioWorkletNode;
                window.AudioWorkletNode = class extends Node {
                    constructor(context, name, options) {
                        super(context, name, options);
                        window.sound = { context, options: options.processorOptions };
                    }
                };
            });
            await page.goto(`http://127.0.0.1:${server.address().port}/`);
            await play(page, round === 0 ? screenshotPath : "");
            check(errors.length === 0, errors.join("\n"));
            await page.close();
        }
        // Only Chrome's family lets a page keep a file
        if(browserName === "chromium") {
            console.log("Recent games");
            page = await context.newPage();
            page.on("pageerror", (error) => errors.push(`page error: ${error}`));
            page.on("dialog", (dialog) => dialog.accept());
            await page.goto(`http://127.0.0.1:${server.address().port}/`);
            await checkRecentGames(page);
            check(errors.length === 0, errors.join("\n"));
            await page.close({ runBeforeUnload: false });
        }
        console.log("Without the server's help");
        // Has its own storage, as other addresses do
        await checkOffline(context);
        await checkPlainServer(context);
        console.log("A crash");
        page = await context.newPage();
        await checkCrash(page, `http://127.0.0.1:${server.address().port}/`);
    } catch(error) {
        if(page && !page.isClosed()) {
            console.log(`The page says: ${await page.locator("body").innerText().catch(() => "nothing")}`);
            if(screenshotPath) await page.screenshot({ path: screenshotPath }).catch(() => {});
        }
        errors.forEach((message) => console.log(message));
        throw error;
    } finally {
        await browser.close();
        server.close();
    }
    console.log("The page works.");
}

main().catch((error) => {
    console.error(error);
    process.exit(1);
});
