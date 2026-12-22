// Runs the built page (npm run build) in Chrome: opens programs, looks at the
// picture, saves, loads and starts over, as a player would.
//
// Usage: node e2e/run.js [screenshot.png] [rounds]
//
// Needs playwright, or playwright-core and an installed Chrome:
//   npm install --no-save playwright-core

const fs = require("fs");
const http = require("http");
const path = require("path");

let playwright;
let launchOptions = {};
try {
    playwright = require("playwright");
} catch {
    playwright = require("playwright-core");
    launchOptions = { channel: "chrome" };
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

async function waitForButton(page, name) {
    await page.getByRole("button", { name, exact: true }).and(page.locator(":enabled")).waitFor({ timeout: 60000 });
}

async function open(page, program) {
    await page.locator(".button-primary input:enabled").waitFor({ state: "attached", timeout: 60000 });
    await page.locator(".button-primary input").setInputFiles(path.join(PROGRAMS_PATH, program));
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

async function play(page) {
    await open(page, "gs_scenes.elf");
    await checkPicture(page, "after starting");
    await checkRuns(page, "after starting");

    await page.getByRole("button", { name: "Save", exact: true }).click();
    await waitForButton(page, "Load");
    console.log(`  save: ${await status(page)}`);
    await page.getByRole("button", { name: "Load", exact: true }).click();
    await waitForButton(page, "Load");
    console.log(`  load: ${await status(page)}`);
    await checkPicture(page, "after loading");
    await checkRuns(page, "after loading");

    const [download] = await Promise.all([
        page.waitForEvent("download", { timeout: 30000 }),
        page.getByRole("button", { name: "Download", exact: true }).click(),
    ]);
    const data = fs.readFileSync(await download.path());
    check(data.length > 1000 && data.subarray(0, 2).toString() === "PK", "the downloaded save is damaged");
    await waitForButton(page, "Load");

    // Others, one after the other, in the same machine
    for(const program of ["vu1_xform.elf", "ee_int.elf"]) {
        await open(page, program);
        await checkRuns(page, `in ${program}`);
    }
    await open(page, "gs_scenes.elf");
    await checkPicture(page, "after coming back");
    console.log(`  ${await checkRuns(page, "after coming back")}`);
}

async function main() {
    const screenshotPath = process.argv[2];
    const rounds = parseInt(process.argv[3] || "2");
    const server = await serve();
    const browser = await playwright.chromium.launch({
        ...launchOptions,
        args: ["--use-angle=swiftshader", "--enable-unsafe-swiftshader", "--ignore-gpu-blocklist", "--autoplay-policy=no-user-gesture-required"],
    });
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
            await play(page);
            if(round === 0 && screenshotPath) {
                await page.screenshot({ path: screenshotPath });
            }
            check(errors.length === 0, errors.join("\n"));
            await page.close();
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
