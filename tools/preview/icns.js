// Assembles square PNGs into a macOS .icns icon
const fs = require('node:fs');
const [, , dir, out] = process.argv;
const types = { icp4: 16, icp5: 32, ic11: 32, ic12: 64, ic07: 128, ic13: 256, ic08: 256, ic14: 512, ic09: 512, ic10: 1024 };
const chunk = (name, data) => {
  const head = Buffer.alloc(8);
  head.write(name, 'ascii');
  head.writeUInt32BE(data.length + 8, 4);
  return Buffer.concat([head, data]);
};
const body = Object.entries(types).map(([type, size]) => chunk(type, fs.readFileSync(`${dir}/${size}.png`)));
fs.writeFileSync(out, chunk('icns', Buffer.concat(body)));
