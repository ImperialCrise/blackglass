// Packs PNG files into a Windows icon. Usage: node ico.js <folder with 16.png...> <icon.ico>
const fs = require('fs');
const [folder, output] = process.argv.slice(2);
const sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256];
const images = sizes.map(size => fs.readFileSync(`${folder}/${size}.png`));
const head = Buffer.alloc(6 + 16 * sizes.length);
head.writeUInt16LE(1, 2);
head.writeUInt16LE(sizes.length, 4);
let offset = head.length;
sizes.forEach((size, i) => {
    const at = 6 + 16 * i;
    head[at] = head[at + 1] = size % 256;
    head.writeUInt16LE(1, at + 4);
    head.writeUInt16LE(32, at + 6);
    head.writeUInt32LE(images[i].length, at + 8);
    head.writeUInt32LE(offset, at + 12);
    offset += images[i].length;
});
fs.writeFileSync(output, Buffer.concat([head, ...images]));
