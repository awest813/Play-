// Part of "npm run build": tells the service worker which files the page has.

const crypto = require("crypto");
const fs = require("fs");
const path = require("path");

const BUILD_PATH = path.resolve(process.env.BUILD_PATH || path.join(__dirname, "build"));
const WORKER_PATH = path.join(BUILD_PATH, "service-worker.js");
// What the page itself doesn't use
const UNUSED = /(\.map|\.LICENSE\.txt|^asset-manifest\.json|^robots\.txt|^service-worker\.js)$/;

const hash = (data) => crypto.createHash("sha256").update(data).digest("base64");

function listFiles(directory) {
    return fs.readdirSync(path.join(BUILD_PATH, directory), { withFileTypes: true }).flatMap((entry) => {
        const name = path.posix.join(directory, entry.name);
        return entry.isDirectory() ? listFiles(name) : [name];
    });
}

function fillIn(text, line, value) {
    if(text.split(line).length !== 2) {
        throw new Error(`service-worker.js should have this once: ${line}`);
    }
    return text.replace(line, () => value);
}

const files = {};
for(const name of listFiles("").filter((file) => !UNUSED.test(file)).sort()) {
    files[name] = hash(fs.readFileSync(path.join(BUILD_PATH, name)));
}
for(const name of ["index.html", "Play.js", "Play.wasm", "SoundOutput.worklet.js"]) {
    if(!files[name]) {
        throw new Error(`The build has no ${name}.`);
    }
}
const list = JSON.stringify(files, null, 4);
let worker = fs.readFileSync(WORKER_PATH, "utf8");
const [, mark] = worker.match(/^const MARK = '(.+)';$/m);
if(!fs.readFileSync(path.join(BUILD_PATH, "index.html"), "utf8").includes(mark)) {
    throw new Error(`index.html should have this, or the service worker takes it for another page: ${mark}`);
}
worker = fillIn(worker, "const FILES = {};", `const FILES = ${list};`);
worker = fillIn(worker, 'const VERSION = "";', `const VERSION = "${hash(list)}";`);
fs.writeFileSync(WORKER_PATH, worker);
console.log(`The page can work offline: ${Object.keys(files).length} files.`);
