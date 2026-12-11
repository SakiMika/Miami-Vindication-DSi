const fs = require('node:fs');
const path = require('node:path');
const {simplify} = require('./simplify-mesh.cjs');
const {bres} = require('./bdae-source.cjs');
const {readMip, colors555} = require('./city-textures.cjs');

const [assets, output, kind = 'taxi'] = process.argv.slice(2);
if (!output || !['taxi', 'police'].includes(kind)) {
  throw new Error('Usage: node tools/bake-car.cjs <original asset directory> <output.bin> [taxi|police]');
}

const police = kind === 'police';
const b = bres(fs.readFileSync(path.join(assets, police ? 'car_police_rich_lo.bdae' : 'car_taxi_lo.bdae')));
const u = at => b.readUInt32LE(at);
const f = at => b.readFloatLE(at);
const str = at => at ? b.toString('utf8', at, b.indexOf(0, at)) : '';
const library = u(0x20);
const raw = u(0x28);
const geometry = u(library + 104);
const geometryCount = u(library + 100);
if (geometryCount !== (u(raw + 4) - raw) / 16) throw new Error('Unexpected car geometry table');

function diffuse(symbol) {
  const materials = u(library + 96);
  for (let i = 0; i < u(library + 92); ++i) {
    const at = materials + 36 * i;
    if (str(u(at)) !== symbol) continue;
    for (let j = 0; j < u(at + 16); ++j) {
      const p = u(at + 20) + 24 * j;
      if (str(u(p)) === 'diffuse-sampler') {
        const id = u(u(u(p + 20)));
        if (id >= u(library + 76)) break;
        return str(u(u(library + 80) + 20 * id + 8));
      }
    }
  }
  throw new Error('Missing diffuse texture for ' + symbol);
}

function part(name, mip, x, y, width, height, colors, sourceWidth = width, sourceHeight = height) {
  let i = 0;
  while (i < geometryCount && str(u(geometry + 16 * i + 4)) !== name) ++i;
  if (i === geometryCount) throw new Error('Missing car mesh ' + name);
  const mesh = u(geometry + 16 * i + 12), blob = raw + i * 16;
  const vertexCount = u(mesh + 4), vertices = u(blob + 4), indices = u(blob + 12);
  const triangles = Math.floor(u(u(mesh + 16) + 32) / 3);
  if (u(mesh + 12) !== 1 || u(u(mesh + 8)) !== 32 || u(blob) !== 32 * vertexCount ||
      !triangles || triangles * 6 > u(blob + 8)) throw new Error('Unexpected car mesh ' + name);

  const filename = diffuse(str(u(u(mesh + 16) + 4)));
  const original = readMip(path.join(assets, filename), mip, mip);
  const crop = new Int32Array(width * height);
  for (let row = 0; row < height; ++row) {
    const start = (y + Math.floor((row + 0.5) * sourceHeight / height)) * mip + x;
    for (let column = 0; column < width; ++column) {
      crop[row * width + column] = original[start + Math.floor((column + 0.5) * sourceWidth / width)];
    }
  }
  const texture = colors555(crop, colors);
  const pixels = colors === 256 ? texture.indices : Buffer.alloc(width * height / 2);
  if (colors === 16) {
    for (let j = 0; j < pixels.length; ++j) pixels[j] = texture.indices[2 * j] | texture.indices[2 * j + 1] << 4;
  }
  const source = Array.from({length: triangles * 3}, (_, j) => b.readUInt16LE(indices + 2 * j));
  if (source.some(index => index >= vertexCount)) throw new Error('Invalid car mesh index');
  const points = Array.from({length: vertexCount}, (_, j) => {
    const p = vertices + 32 * j;
    const scale = police && name !== 'car_body' ? wheelScale : 1;
    return [f(p), f(p + 8), f(p + 4)].map(n => n * scale);
  });
  const low = simplify(points, source, name === 'car_body' ? 113 : 12, name === 'car_body' ? 80 : 48);
  const glass = new Set(!police && name === 'car_body' ?
    [13, 14, 17, 18, 47, 48, 50, 51, 69, 70, 73, 74, 103, 104, 106, 107, 149, 150, 155, 156] : []);
  const originalFaces = [];
  for (let j = 0; j < triangles; ++j) {
    originalFaces.push(source.slice(3 * j, 3 * j + 3).map(index => ({source: index, rep: index})));
  }
  const key = face => face.map(v => v.source).join(',');
  const glassKeys = new Set(originalFaces.filter((_, i) => glass.has(i)).map(key));
  function encodeFaces(faces) {
    const vertexData = Buffer.alloc(2 + faces.length * 30);
    vertexData.writeUInt16LE(faces.length);
    for (const [j, corner] of faces.flat().entries()) {
      const p = vertices + 32 * corner.source;
      const uv = [(f(p + 24) * mip - x) * width / sourceWidth,
                  (f(p + 28) * mip - y) * height / sourceHeight];
      if (uv.some((n, axis) => !Number.isFinite(n) || n < 0 || n >= [width, height][axis])) {
        throw new Error('Car texture crop does not cover ' + name);
      }
      const point = points[corner.rep].map(n => Math.round(n * 4096 / 3200));
      [...uv.map(n => Math.round(n * 16)), ...point].forEach((n, k) => vertexData.writeInt16LE(n, 2 + j * 10 + k * 2));
    }
    return vertexData;
  }
  const flags = Buffer.alloc(2);
  flags.writeUInt16LE(Number(texture.hasAlpha));
  console.log(name + ': ' + triangles + ' full triangles, ' + low.length + ' LOD, ' + glass.size + ' glass');
  return [
    flags, texture.palette, pixels,
    encodeFaces(originalFaces.filter((_, i) => !glass.has(i))),
    encodeFaces(low.filter(face => !glassKeys.has(key(face)))),
    ...(glass.size ? [
      encodeFaces(originalFaces.filter((_, i) => glass.has(i))),
      encodeFaces(low.filter(face => glassKeys.has(key(face)))),
    ] : []),
  ];
}

const scene = u(library + 144);
const wheelNames = ['wheel_front_left', 'wheel_front_right', 'wheel_back_left', 'wheel_back_right'];
const wheels = Buffer.alloc(24);
let wheelScale;
for (let i = 0; i < wheelNames.length; ++i) {
  const root = u(scene + 12);
  let axle = 0;
  for (let j = 0; j < u(scene + 8); ++j) {
    const at = root + 80 * j;
    for (let k = 0; k < u(at + 56); ++k) {
      const node = u(at + 60) + 80 * k;
      if (str(u(node + 4)) === wheelNames[i]) axle = node;
    }
  }
  if (!axle || u(axle + 56) !== 1) throw new Error('Missing node ' + wheelNames[i]);
  const pivot = u(axle + 60);
  wheelScale ??= f(axle + 40);
  for (const node of [axle, pivot]) {
    const scale = node === axle && police ? wheelScale : 1;
    if ([0, 0, 0, 1, scale, scale, scale].some((n, k) => Math.abs(f(node + 24 + 4 * k) - n) > 0.0001)) {
      throw new Error('Unexpected wheel orientation');
    }
  }
  [0, 8, 4].forEach((offset, k) => {
    const cm = f(axle + 12 + offset) + f(pivot + 12 + offset) * (police ? wheelScale : 1);
    wheels.writeInt16LE(Math.round(cm * 4096 / 3200), i * 6 + 2 * k);
  });
}

fs.writeFileSync(output, Buffer.concat([
  Buffer.from(police ? 'MPC1' : 'MTX2'), wheels,
  ...(police ? [
    ...part('car_body', 128, 44, 18, 64, 64, 256, 77, 110),
    ...part('wheel_back_left', 256, 223, 179, 32, 64, 16),
  ] : [
    ...part('car_body', 128, 0, 64, 128, 64, 256),
    ...part('wheel_back_right', 512, 480, 356, 32, 64, 16),
  ]),
]));
