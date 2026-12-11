const fs = require('node:fs');
const path = require('node:path');
const {bres} = require('./bdae-source.cjs');
const {readMip, colors555} = require('./city-textures.cjs');

const [assets, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-boat.cjs <original asset directory> <output.bin>');
const b = bres(fs.readFileSync(path.join(assets, 'boat_speedboat_cigar_lo.bdae')));
const u = at => b.readUInt32LE(at);
const f = at => b.readFloatLE(at);
const str = at => b.toString('utf8', at, b.indexOf(0, at));
const library = u(0x20), raw = u(0x28), geometry = u(library + 104);
const mesh = u(geometry + 12), group = u(mesh + 16), count = u(group + 32);
const vertexCount = u(mesh + 4), vertices = u(raw + 4), indices = u(raw + 12);
if (str(u(geometry + 4)) !== 'car_body' || u(mesh + 12) !== 1 || u(u(mesh + 8)) !== 32 ||
    !count || count % 3 || count / 3 > 180 || u(raw) !== vertexCount * 32 ||
    u(raw + 8) < count * 2) throw new Error('Unexpected speedboat geometry');

const scene = u(library + 144), nodes = new Map();
function readNodes(count, offset) {
  for (let i = 0; i < count; ++i) {
    const at = offset + i * 80;
    nodes.set(str(u(at)), at);
    readNodes(u(at + 56), u(at + 60));
  }
}
readNodes(u(scene + 8), u(scene + 12));
const seat = nodes.get('player_sitting_position_00-node');
const pivot = nodes.get('car_body-node_PIVOT');
const wake = nodes.get('dummy_p_water_boat_00-node');
if (!seat || !pivot || !wake ||
    [0, 0, 0, 1, 1, 1, 1].some((n, i) => Math.abs(n - f(pivot + 24 + 4 * i)) > 0.0001)) {
  throw new Error('Invalid speedboat seat or hull transform');
}
const centerY = (f(mesh + 24) + f(mesh + 36)) / 2 + f(pivot + 16);
const waterline = f(wake + 20);

const materials = u(library + 96), symbol = str(u(group + 4));
let texture;
for (let i = 0; i < u(library + 92); ++i) {
  const at = materials + i * 36;
  if (str(u(at)) !== symbol) continue;
  for (let j = 0; j < u(at + 16); ++j) {
    const param = u(at + 20) + j * 24;
    if (str(u(param)) !== 'diffuse-sampler') continue;
    const image = u(u(u(param + 20)));
    if (image < u(library + 76)) texture = str(u(u(library + 80) + image * 20 + 8));
  }
}
if (!texture) throw new Error('Original speedboat diffuse map is missing');
const atlas = readMip(path.join(assets, texture), 128, 128);
const crop = new Int32Array(64 * 128);
for (let y = 0; y < 128; ++y) {
  crop.set(atlas.subarray(y * 128 + 64, (y + 1) * 128), y * 64);
}
const {palette, indices: pixels, hasAlpha} = colors555(crop);
const meta = Buffer.alloc(8);
[f(seat + 12), centerY - f(seat + 16), f(seat + 20) - waterline]
  .forEach((n, i) => meta.writeInt16LE(Math.round(n), i * 2));
meta.writeUInt16LE(Number(hasAlpha), 6);

const data = Buffer.alloc(2 + count * 10);
data.writeUInt16LE(count / 3);
for (let i = 0; i < count; ++i) {
  const index = b.readUInt16LE(indices + i * 2);
  if (index >= vertexCount) throw new Error('Invalid speedboat triangle index');
  const at = vertices + index * 32;
  const uv = [f(at + 24) * 128 - 64, f(at + 28) * 128];
  if (uv[0] < 0 || uv[0] > 64 || uv[1] < 0 || uv[1] > 128) throw new Error('UV outside speedboat crop');
  const point = [f(at) + f(pivot + 12), f(at + 8) + f(pivot + 20) - waterline,
                 f(at + 4) + f(pivot + 16) - centerY].map(n => Math.round(n * 4096 / 3200));
  [...uv.map((n, j) => Math.min([1023, 2047][j], Math.round(n * 16))), ...point]
    .forEach((n, j) => data.writeInt16LE(n, 2 + i * 10 + j * 2));
}
fs.writeFileSync(output, Buffer.concat([Buffer.from('MBO1'), meta, palette, pixels, data]));
console.log(`Speedboat: ${count / 3} original triangles, ${texture} → 64×128`);
