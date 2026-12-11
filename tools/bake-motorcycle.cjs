const fs = require('node:fs');
const path = require('node:path');
const {bres} = require('./bdae-source.cjs');
const {readMip, colors555} = require('./city-textures.cjs');

const [assets, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-motorcycle.cjs <original asset directory> <output.bin>');
const b = bres(fs.readFileSync(path.join(assets, 'bike_dirt_lo.bdae')));
const u = at => b.readUInt32LE(at);
const f = at => b.readFloatLE(at);
const str = at => b.toString('utf8', at, b.indexOf(0, at));
const library = u(0x20), raw = u(0x28), table = u(library + 104), scene = u(library + 144);
const atlasName = 'car_poor_texture_d.tga';
const atlas = readMip(path.join(assets, atlasName), 256, 256);
const fixed = n => Math.round(n * 4096 / 3200);

function originalNode(name, count, first) {
  for (let i = 0; i < count; ++i) {
    const at = first + i * 80;
    if (str(u(at)) === name) return [12, 16, 20].map(k => f(at + k));
    const child = originalNode(name, u(at + 56), u(at + 60));
    if (child) return child;
  }
}
const readNode = name => {
  const found = originalNode(name, u(scene + 8), u(scene + 12));
  if (!found) throw new Error('Missing motorcycle node ' + name);
  return found;
};
const seat = readNode('player_sitting_position_00-node');
const wheels = ['wheel_front-node', 'wheel_back-node'].map(readNode);
const lift = 29.5631 - wheels[0][2];
const header = Buffer.alloc(22);
header.write('MBK1');
wheels.flatMap(([x, y, z]) => [x, z + lift, y]).map(fixed)
  .forEach((n, i) => header.writeInt16LE(n, 4 + 2 * i));
[seat[0], -seat[1], seat[2] + lift].map(Math.round)
  .forEach((n, i) => header.writeInt16LE(n, 16 + 2 * i));

function part(name, stride, x, y, width, height, colors, offset) {
  let entry = 0;
  while (entry < u(library + 100) && str(u(table + entry * 16 + 4)) !== name) ++entry;
  if (entry === u(library + 100)) throw new Error('Missing motorcycle mesh ' + name);
  const mesh = u(table + entry * 16 + 12), group = u(mesh + 16), blob = raw + entry * 16;
  const count = u(group + 32), vertices = u(blob + 4), indices = u(blob + 12);
  if (u(u(mesh + 8)) !== stride || u(mesh + 12) !== 1 || !count || count % 3 ||
      u(blob) !== u(mesh + 4) * stride || count * 2 > u(blob + 8)) {
    throw new Error('Unexpected motorcycle mesh ' + name);
  }
  const symbol = str(u(group + 4));
  let texture;
  for (let i = 0; i < u(library + 92); ++i) {
    const at = u(library + 96) + i * 36;
    if (str(u(at)) !== symbol) continue;
    for (let j = 0; j < u(at + 16); ++j) {
      const p = u(at + 20) + j * 24;
      if (str(u(p)) !== 'diffuse-sampler') continue;
      const id = u(u(u(p + 20)));
      if (id < u(library + 76)) texture = str(u(u(library + 80) + id * 20 + 8));
    }
  }
  if (texture !== atlasName) throw new Error('Unexpected motorcycle diffuse map');
  const crop = new Int32Array(width * height);
  for (let row = 0; row < height; ++row) {
    const start = (y + row) * 256 + x;
    crop.set(atlas.subarray(start, start + width), width * row);
  }
  const {palette, indices: bytes, hasAlpha} = colors555(crop, colors);
  const pixels = colors === 256 ? bytes : Buffer.alloc(bytes.length / 2);
  if (colors === 16) {
    for (let i = 0; i < pixels.length; ++i) pixels[i] = bytes[2 * i] | bytes[2 * i + 1] << 4;
  }
  const flags = Buffer.alloc(2);
  flags.writeUInt16LE(Number(hasAlpha));
  const data = Buffer.alloc(2 + count * 10);
  data.writeUInt16LE(count / 3);
  for (let i = 0; i < count; ++i) {
    const index = b.readUInt16LE(indices + 2 * i);
    if (index >= u(mesh + 4)) throw new Error('Invalid motorcycle index');
    const v = vertices + stride * index;
    const uv = [f(v + 24) * 256 - x, f(v + 28) * 256 - y];
    if (uv.some((n, axis) => n < 0 || n >= [width, height][axis])) throw new Error('UV outside motorcycle crop');
    const point = [f(v), f(v + 8) + offset, f(v + 4)].map(fixed);
    [...uv.map(n => Math.round(n * 16)), ...point]
      .forEach((n, k) => data.writeInt16LE(n, 2 + 10 * i + 2 * k));
  }
  console.log(`${name}: ${count / 3} original triangles, ${texture} ${width}×${height}`);
  return [flags, palette, pixels, data];
}
fs.writeFileSync(output, Buffer.concat([
  header,
  ...part('car_body', 48, 32, 192, 64, 64, 256, lift),
  ...part('wheel_front', 32, 224, 176, 32, 64, 16, 0),
]));
