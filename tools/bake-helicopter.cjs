const fs = require('node:fs');
const path = require('node:path');
const {bres} = require('./bdae-source.cjs');
const {readMip, colors555} = require('./city-textures.cjs');

const [assets, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-helicopter.cjs <original asset directory> <output.bin>');
const b = bres(fs.readFileSync(path.join(assets, 'heli_news.bdae')));
const u = at => b.readUInt32LE(at), f = at => b.readFloatLE(at);
const str = at => b.toString('utf8', at, b.indexOf(0, at));
const library = u(0x20), raw = u(0x28), geometry = u(library + 104), scene = u(library + 144);
const findNode = (count, start, name, translation = [0, 0, 0]) => {
  for (let i = 0; i < count; ++i) {
    const at = start + i * 80;
    const world = translation.map((n, axis) => n + f(at + 12 + 4 * axis));
    if (str(u(at)) === name) return world;
    const child = findNode(u(at + 56), u(at + 60), name, world);
    if (child) return child;
  }
};
const node = name => {
  const found = findNode(u(scene + 8), u(scene + 12), name);
  if (!found) throw new Error('Missing helicopter node ' + name);
  return found;
};
const mast = node('Helis_00-node');
const tail = node('Helis_01-node');
const seat = node('player_sitting_position_00-node');
const origin = [mast[0], mast[1], 1.92];

const surfaces = new Map();
for (let i = 0; i < u(library + 92); ++i) {
  const at = u(library + 96) + i * 36;
  for (let j = 0; j < u(at + 16); ++j) {
    const parameter = u(at + 20) + j * 24;
    if (str(u(parameter)) !== 'diffuse-sampler') continue;
    const id = u(u(u(parameter + 20)));
    if (id >= u(library + 76)) throw new Error('Invalid helicopter material');
    surfaces.set(str(u(at)), str(u(u(library + 80) + id * 20 + 8)));
  }
}
const diffuse = surfaces.get('car_texture');
if (!diffuse) throw new Error('Missing original helicopter diffuse atlas');
const atlas = readMip(path.join(assets, diffuse), 256, 256);
const crop = new Int32Array(64 * 128);
const u0 = 192, v0 = 16, sourceHeight = 136;
for (let i = 0; i < 128; ++i) {
  const offset = (v0 + Math.floor((i + .5) * sourceHeight / 128)) * 256 + u0;
  crop.set(atlas.subarray(offset, offset + 64), i * 64);
}
const {palette, indices: pixels, hasAlpha} = colors555(crop);
const header = Buffer.alloc(22);
const fixed = n => Math.round(n * 4096 / 3200);
header.write('MHL1');
// The origination points are relative to the rotor mast and the skid plane.
[...([0, 2, 1].map(i => mast[i] - origin[i])), ...([0, 2, 1].map(i => tail[i] - origin[i]))]
  .map(fixed).forEach((n, i) => header.writeInt16LE(n, 4 + 2 * i));
// Seat is stored in centimeters as lateral, forward and vertical offsets.
[seat[0] - origin[0], origin[1] - seat[1], seat[2] - origin[2]]
  .forEach((n, i) => header.writeInt16LE(Math.round(n), 16 + 2 * i));

const flags = Buffer.alloc(2);
flags.writeUInt16LE(Number(hasAlpha));
function geometryData(name, stride, offset, material) {
  let index = 0;
  while (index < u(library + 100) && str(u(geometry + 16 * index + 4)) !== name) ++index;
  if (index === u(library + 100)) throw new Error('Missing helicopter geometry ' + name);
  const mesh = u(geometry + 16 * index + 12), group = u(mesh + 16), blob = raw + 16 * index;
  const vertices = u(blob + 4), indices = u(blob + 12), count = u(group + 32);
  if (u(u(mesh + 8)) !== stride || u(mesh + 12) !== 1 || !count || count % 3 ||
      u(blob) !== u(mesh + 4) * stride || count * 2 > u(blob + 8) ||
      surfaces.get(str(u(group + 4))) !== material) throw new Error('Unexpected helicopter layout for ' + name);
  const out = Buffer.alloc(2 + count * 10);
  out.writeUInt16LE(count / 3);
  for (let i = 0; i < count; ++i) {
    const v = b.readUInt16LE(indices + i * 2);
    if (v >= u(mesh + 4)) throw new Error('Invalid helicopter triangle index');
    const at = vertices + stride * v;
    const uv = [f(at + 24) * 256 - u0, (f(at + 28) * 256 - v0) * 128 / sourceHeight];
    if (uv[0] < 0 || uv[0] >= 64 || uv[1] < 0 || uv[1] >= 128) throw new Error('Helicopter UV outside crop');
    const point = [0, 2, 1].map(axis => fixed(f(at + axis * 4) + offset[axis]));
    [...uv.map(n => Math.round(n * 16)), ...point].forEach((n, j) => out.writeInt16LE(n, 2 + 10 * i + 2 * j));
  }
  console.log(`${name}: ${count / 3} original triangles`);
  return out;
}
const rotorPivot = node('Helis_00-node_PIVOT').map((n, i) => n - mast[i]);
fs.writeFileSync(output, Buffer.concat([
  header, flags, palette, pixels,
  geometryData('car_body', 48, origin.map(n => -n), diffuse),
  geometryData('Helis_00', 32, rotorPivot, diffuse),
  geometryData('Helis_01', 32, [0, 0, 0], diffuse),
]));
