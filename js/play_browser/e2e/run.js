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

let playwright;
const LAUNCH_OPTIONS = {
    chromium: {
        args: ["--use-angle=swiftshader", "--enable-unsafe-swiftshader", "--ignore-gpu-blocklist", "--autoplay-policy=no-user-gesture-required"],
    },
    firefox: {
        firefoxUserPrefs: { "webgl.force-enabled": true, "media.autoplay.default": 0 },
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
const MIN_COLORS = 1000;

const CONTENT_TYPES = {
    ".html": "text/html",
    ".js": "text/javascript",
    ".css": "text/css",
    ".json": "application/json",
    ".wasm": "application/wasm",
};

function serve() {
    const server = http.createServer((request, response) => {
        const name = decodeURIComponent(new URL(request.url, "http://localhost").pathname);
        const file = path.join(BUILD_PATH, name === "/" ? "index.html" : path.normalize(name));
        // Threads need these
        response.setHeader("Cross-Origin-Opener-Policy", "same-origin");
        response.setHeader("Cross-Origin-Embedder-Policy", "require-corp");
        if(!file.startsWith(BUILD_PATH) || !fs.existsSync(file)) {
            response.writeHead(404);
            response.end();
            return;
        }
        response.setHeader("Content-Type", CONTENT_TYPES[path.extname(file)] || "application/octet-stream");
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

async function open(page, program) {
    const input = page.getByLabel("Open a game", { exact: true }).and(page.locator("input:enabled"));
    await input.waitFor({ state: "attached", timeout: 60000 });
    await input.setInputFiles(path.join(PROGRAMS_PATH, program));
    await waitForGame(page, program);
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

// The rate the page shows, updated every second, must not be zero
async function checkRuns(page, when) {
    await page.waitForTimeout(2500);
    const stats = await page.locator(".stats").innerText();
    check(parseInt(stats) > 0, `stopped ${when}: ${stats}`);
    return stats;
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
    check(await slots.nth(0).locator("img").evaluate((image) => image.naturalWidth) > 0, "a save has no picture");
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
    if(screenshotPath) {
        await page.screenshot({ path: screenshotPath });
    }

    await checkSizes(page);
    await checkPause(page);
    await checkSaves(page);
    await checkSettings(page);
    await checkKeys(page);

    page.once("dialog", (dialog) => dialog.accept());
    await button(page, "Restart").click();
    await waitForGame(page, "gs_scenes.elf");
    await checkPicture(page, "after a restart");

    // Others, one after the other, in the same machine
    for(const program of ["vu1_xform.elf", "ee_int.elf"]) {
        await open(page, program);
        await checkRuns(page, `in ${program}`);
    }
    await open(page, "gs_scenes.elf");
    await checkPicture(page, "after coming back");
    console.log(`  ${await checkRuns(page, "after coming back")}`);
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
        }
    } catch(error) {
        if(page && !page.isClosed()) {
            console.log(`Status: ${await status(page).catch(() => "none")}`);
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
