// Makes the disc images the test opens: an ISO 9660 file system with a program and
// the SYSTEM.CNF that starts it.

const zlib = require("zlib");

const SECTOR_SIZE = 2048;
const PATH_TABLE_SECTOR = 18;
const ROOT_SECTOR = 19;
const FIRST_FILE_SECTOR = 20;

// Numbers are there twice, in both byte orders.
function writeBoth32(buffer, value, offset) {
    buffer.writeUInt32LE(value, offset);
    buffer.writeUInt32BE(value, offset + 4);
}

function writeBoth16(buffer, value, offset) {
    buffer.writeUInt16LE(value, offset);
    buffer.writeUInt16BE(value, offset + 2);
}

function makeDirectoryRecord(name, sector, size, isDirectory) {
    const record = Buffer.alloc((33 + name.length + 1) & ~1);
    record[0] = record.length;
    writeBoth32(record, sector, 2);
    writeBoth32(record, size, 10);
    record.set([100, 1, 1, 0, 0, 0, 0], 18);
    record[25] = isDirectory ? 2 : 0;
    writeBoth16(record, 1, 28);
    record[32] = name.length;
    record.write(name, 33, "latin1");
    return record;
}

function makeDiscImage(executableName, executable) {
    const files = [
        [executableName, executable],
        ["SYSTEM.CNF", Buffer.from(`BOOT2 = cdrom0:\\${executableName};1\r\nVER = 1.00\r\nVMODE = NTSC\r\n`)],
    ];
    let sector = FIRST_FILE_SECTOR;
    const records = [
        makeDirectoryRecord("\0", ROOT_SECTOR, SECTOR_SIZE, true),
        makeDirectoryRecord("\x01", ROOT_SECTOR, SECTOR_SIZE, true),
    ];
    const contents = [];
    for(const [name, data] of files) {
        records.push(makeDirectoryRecord(`${name};1`, sector, data.length, false));
        contents.push([sector, data]);
        sector += Math.ceil(data.length / SECTOR_SIZE);
    }

    const image = Buffer.alloc(sector * SECTOR_SIZE);
    const volume = image.subarray(16 * SECTOR_SIZE, 17 * SECTOR_SIZE);
    volume.write("\x01CD001\x01", 0, "latin1");
    volume.write("PLAYSTATION".padEnd(32), 8, "latin1");
    volume.write("TEST".padEnd(32), 40, "latin1");
    writeBoth32(volume, sector, 80);
    writeBoth16(volume, 1, 120);
    writeBoth16(volume, 1, 124);
    writeBoth16(volume, SECTOR_SIZE, 128);
    writeBoth32(volume, 10, 132);
    volume.writeUInt32LE(PATH_TABLE_SECTOR, 140);
    records[0].copy(volume, 156);
    volume[881] = 1;

    image.write("\xFFCD001\x01", 17 * SECTOR_SIZE, "latin1");

    // One directory: the root
    const pathTable = image.subarray(PATH_TABLE_SECTOR * SECTOR_SIZE);
    pathTable[0] = 1;
    pathTable.writeUInt32LE(ROOT_SECTOR, 2);
    pathTable.writeUInt16LE(1, 6);

    Buffer.concat(records).copy(image, ROOT_SECTOR * SECTOR_SIZE);
    for(const [start, data] of contents) {
        data.copy(image, start * SECTOR_SIZE);
    }
    return image;
}

// To the CSO format: sectors compressed on their own, after a table of their places.
function compressDiscImage(image) {
    const count = image.length / SECTOR_SIZE;
    const header = Buffer.alloc(24);
    header.write("CISO", 0, "latin1");
    header.writeUInt32LE(header.length, 4);
    header.writeBigUInt64LE(BigInt(image.length), 8);
    header.writeUInt32LE(SECTOR_SIZE, 16);
    header[20] = 1;
    const table = Buffer.alloc((count + 1) * 4);
    let position = header.length + table.length;
    const sectors = [];
    for(let i = 0; i < count; i++) {
        const sector = image.subarray(i * SECTOR_SIZE, (i + 1) * SECTOR_SIZE);
        const compressed = zlib.deflateRawSync(sector);
        const isCompressed = compressed.length < SECTOR_SIZE;
        table.writeUInt32LE((position | (isCompressed ? 0 : 0x80000000)) >>> 0, i * 4);
        sectors.push(isCompressed ? compressed : sector);
        position += sectors[i].length;
    }
    table.writeUInt32LE(position, count * 4);
    return Buffer.concat([header, table, ...sectors]);
}

module.exports = { compressDiscImage, makeDiscImage };
