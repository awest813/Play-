// Runs the built page (npm run build) in Chrome: opens tests/psf/tone.zip and
// listens to what it plays.
//
// Usage: node e2e/run.js
//
// Needs playwright, or playwright-core and an installed Chrome:
//   npm install --no-save playwright-core

const fs = require("fs");
const http = require("http");
const path = require("path");

const launchOptions = { args: ["--autoplay-policy=no-user-gesture-required"] };
let playwright;
try {
    playwright = require("playwright");
} catch {
    playwright = require("playwright-core");
    launchOptions.channel = "chrome";
}

const BUILD_PATH = path.join(__dirname, "..", "build");
const ARCHIVE_PATH = path.join(__dirname, "..", "..", "..", "tests", "psf", "tone.zip");
const TONE_FREQUENCY = 1575;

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

// Keeps a note of every piece of sound that the page plays
function listen() {
    window.played = [];
    const start = AudioBufferSourceNode.prototype.start;
    AudioBufferSourceNode.prototype.start = function(...args) {
        if(this.buffer) {
            const samples = this.buffer.getChannelData(0);
            let peak = 0;
            let rises = 0;
            for(let i = 0; i < samples.length; i++) {
                peak = Math.max(peak, Math.abs(samples[i]));
                if(i > 0 && samples[i - 1] <= 0 && samples[i] > 0) rises++;
            }
            window.played.push({ peak, frequency: rises / this.buffer.duration });
        }
        return start.apply(this, args);
    };
}

async function waitFor(page, what, condition, argument) {
    try {
        await page.waitForFunction(condition, argument, { timeout: 30000 });
    } catch(error) {
        const played = await page.evaluate(() => window.played.slice(-5));
        throw new Error(`${what}: ${JSON.stringify(played)}\n${error}`);
    }
}

const hearsTone = (frequency) => {
    const last = window.played.slice(-10);
    return last.length === 10 && last.every((sound) => sound.peak > 0.05 && Math.abs(sound.frequency - frequency) < frequency * 0.1);
};

async function main() {
    const server = await serve();
    const browser = await playwright.chromium.launch(launchOptions);
    const errors = [];
    try {
        const page = await browser.newPage();
        page.on("pageerror", (error) => errors.push(`page error: ${error}`));
        page.on("console", (message) => {
            if(message.type() === "error" || message.text().startsWith("Exception")) errors.push(`console: ${message.text()}`);
        });
        await page.addInitScript(listen);
        await page.goto(`http://127.0.0.1:${server.address().port}/`);

        await page.locator("input[type=file]").setInputFiles(ARCHIVE_PATH, { timeout: 30000 });
        await page.locator(".playlist").getByText("Tone").click();
        await page.getByText("Tests - Tone").waitFor();
        await waitFor(page, "no tone", hearsTone, TONE_FREQUENCY);
        console.log(`  plays: ${JSON.stringify(await page.evaluate(() => window.played.at(-1)))}`);

        await page.getByRole("button", { name: "\u23F8" }).click();
        await page.waitForTimeout(500);
        const paused = await page.evaluate(() => window.played.length);
        await page.waitForTimeout(500);
        if(await page.evaluate(() => window.played.length) !== paused) {
            throw new Error("it plays while paused");
        }

        await page.evaluate(() => { window.played = []; });
        await page.getByRole("button", { name: "\u25B6" }).click();
        await waitFor(page, "no tone after pausing", hearsTone, TONE_FREQUENCY);
        if(errors.length !== 0) throw new Error(errors.join("\n"));
    } catch(error) {
        errors.forEach((message) => console.log(message));
        throw error;
    } finally {
        await browser.close();
        server.close();
    }
    console.log("The player works.");
}

main().catch((error) => {
    console.error(error);
    process.exit(1);
});
