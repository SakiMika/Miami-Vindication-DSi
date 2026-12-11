const fs = require('node:fs');
const path = require('node:path');
const {bres} = require('./bdae-source.cjs');
const {colors555, readMip} = require('./city-textures.cjs');

const [assets, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-sidearm.cjs <original asset directory> <output.bin>');
const b = bres(fs.readFileSync(path.join(assets, 'gun_beretta.bdae')));
const u = at => b.readUInt32LE(at), f = at => b.readFloatLE(at);
const header = u(0x20), raw = u(0x28), mesh = u(u(header + 104) + 12);
const vertices = u(raw + 4), indices = u(raw + 12), quant = u(mesh + 132);
const count = u(u(mesh + 16) + 32);
if (u(header + 100) !== 1 || u(u(mesh + 8)) !== 20 || u(mesh + 12) !== 1 ||
    count !== 111 || u(raw + 8) < count * 2) throw new Error('Unexpected source sidearm mesh');

const atlas = readMip(path.join(assets, 'prop_gun_col.tga'), 512, 512);
const crop = new Int32Array(32 * 32);
for (let y = 0; y < 32; ++y) {
  const start = (480 + y) * 512 + 224;
  crop.set(atlas.subarray(start, start + 32), y * 32);
}
const {palette, indices: pixels, hasAlpha} = colors555(crop, 16);
const packed = Buffer.alloc(512);
for (let j = 0; j < packed.length; ++j) packed[j] = pixels[j * 2] | pixels[j * 2 + 1] << 4;
const data = Buffer.alloc(count * 10);
for (let j = 0; j < count; ++j) {
  const i = b.readUInt16LE(indices + j * 2), v = vertices + 20 * i;
  if (i >= u(mesh + 4)) throw new Error('Invalid sidearm index');
  const point = [f(v + 8) + 1.65, f(v + 4) + 4, -f(v)].map(n => Math.round(n * 4096 / 3200));
  const uv = [224, 480].map((origin, axis) => {
    const value = 512 * (b.readInt16LE(v + 12 + 2 * axis) * f(quant + 4 * axis) +
                         f(quant + 12 + 4 * axis)) - origin;
    if (value < 0 || value >= 32) throw new Error('Sidearm UV outside the texture crop');
    return Math.round(value * 16);
  });
  [...point, ...uv].forEach((n, axis) => data.writeInt16LE(n, 10 * j + 2 * axis));
}
const meta = Buffer.alloc(4);
meta.writeUInt16LE(count / 3);
meta.writeUInt16LE(Number(hasAlpha), 2);
fs.writeFileSync(output, Buffer.concat([Buffer.from('MSA1'), meta, palette, packed, data]));
console.log(`Original sidearm: ${count / 3} triangles, 32×32 palette texture`);
