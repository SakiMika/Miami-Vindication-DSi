const fs = require('node:fs');
const path = require('node:path');
const {bres} = require('./bdae-source.cjs');
const {readMip, colors555} = require('./city-textures.cjs');
const {poseMatrices, transformPoint} = require('./character-rig.cjs');

const u = (b, n) => b.readUInt32LE(n);
const fs3 = (b, n) => [0, 4, 8].map(i => b.readFloatLE(n + i));

function loadModel(directory, file) {
  const b = bres(fs.readFileSync(path.join(directory, file + '.bdae')));
  const str = at => at ? b.toString('utf8', at, b.indexOf(0, at)) : '';
  const library = u(b, 32), raw = u(b, 40), geometry = u(b, library + 104);
  const materials = new Map();
  for (let i = 0; i < u(b, library + 92); ++i) {
    const at = u(b, library + 96) + 36 * i;
    for (let j = 0; j < u(b, at + 16); ++j) {
      const param = u(b, at + 20) + 24 * j;
      const name = str(u(b, param));
      if (name !== 'diffuse-sampler' && !/^Map__.*\.tga_-sampler$/i.test(name)) continue;
      const id = u(b, u(b, u(b, param + 20)));
      if (id < u(b, library + 76)) {
        materials.set(str(u(b, at)), str(u(b, u(b, library + 80) + id * 20 + 8)));
      }
    }
  }
  const meshes = Array.from({length: u(b, library + 100)}, (_, index) => {
    const at = geometry + 16 * index;
    return {index, id: str(u(b, at)), name: str(u(b, at + 4)), mesh: u(b, at + 12), blob: raw + index * 16};
  });
  const nodes = [];
  function visit(count, offset, parent) {
    for (let i = 0; i < count; ++i) {
      const at = offset + i * 80;
      const instance = u(b, at + 64) ? u(b, at + 68) : 0;
      const node = {parent, name: str(u(b, at)), sid: str(u(b, at + 8)), translation: fs3(b, at + 12),
        rotation: [...fs3(b, at + 24), b.readFloatLE(at + 36)], scale: fs3(b, at + 40),
        reference: instance ? str(u(b, instance + 12)).replace(/^#/, '') : ''};
      const index = nodes.push(node) - 1;
      visit(u(b, at + 56), u(b, at + 60), index);
    }
  }
  const scene = u(b, library + 144);
  if (scene) visit(u(b, scene + 8), u(b, scene + 12), -1);
  const matrices = poseMatrices({nodes}, new Map());
  function meshData({mesh, blob, name}) {
    const declaration = u(b, mesh + 8), stride = u(b, declaration), vertices = u(b, blob + 4), start = u(b, blob + 12);
    const count = u(b, mesh + 4), group = u(b, mesh + 16), indices = u(b, group + 32);
    const fileName = materials.get(str(u(b, group + 4)));
    if (!fileName || u(b, mesh + 12) !== 1 || !indices || indices % 3 ||
        indices * 2 > u(b, blob + 8) || count * stride !== u(b, blob)) throw new Error('Unsupported mesh ' + name);
    const id = Array.from({length: indices}, (_, i) => b.readUInt16LE(start + 2 * i));
    if (id.some(i => i >= count)) throw new Error('Triangle index outside ' + name);
    const points = Array.from({length: count}, (_, i) => fs3(b, vertices + i * stride));
    const quant = stride === 20 ? u(b, mesh + 132) : stride === 24 ? u(b, mesh + 148) : 0;
    const uv = Array.from({length: count}, (_, i) => {
      const at = vertices + i * stride;
      return quant ? [b.readInt16LE(at + 12) * b.readFloatLE(quant) + b.readFloatLE(quant + 12),
                      b.readInt16LE(at + 14) * b.readFloatLE(quant + 4) + b.readFloatLE(quant + 16)] :
                             [b.readFloatLE(at + 24), b.readFloatLE(at + 28)];
    });
    return {fileName, uv, points, indices: id};
  }
  return {b, meshes, nodes, matrices, meshData};
}

const images = new Map();
function image(directory, name) {
  const file = path.join(directory, name);
  if (!images.has(file)) {
    const dds = fs.readFileSync(file);
    let w = dds.readUInt32LE(16), h = dds.readUInt32LE(12), level = 0;
    while (Math.max(w, h) > 512 && level + 1 < dds.readUInt32LE(28)) {
      w /= 2;
      h /= 2;
      ++level;
    }
    images.set(file, {w, h, pixels: readMip(file, w, h)});
  }
  return images.get(file);
}

function packTexture(directory, parts) {
  const groups = new Map();
  for (const part of parts) {
    // Wheels get their own crop even if the original body and wheels share an atlas.
    const key = part.fileName + (part.axis === 1 || part.axis === 2 ? ':wheel' : '');
    const group = groups.get(key) ?? {parts: [], fileName: part.fileName};
    group.parts.push(part);
    groups.set(key, group);
  }
  if (groups.size > 4) throw new Error('Too many diffuse regions');
  const pixels = new Int32Array(64 * 32);
  pixels.fill(-1);
  let partX = 0;
  for (const group of groups.values()) {
    const {w, h, pixels: source} = image(directory, group.fileName);
    const getRange = axis => {
      const length = axis ? h : w;
      const values = group.parts.flatMap(p => p.indices.map(i => p.uv[i][axis] * length));
      if (values.some(v => !Number.isFinite(v) || Math.abs(v) > length * 8)) throw new Error('Invalid texture coordinates');
      const min = Math.floor(Math.min(...values)), max = Math.ceil(Math.max(...values));
      return [min, Math.max(1, max - min)];
    };
    const [minX, width] = getRange(0), [minY, height] = getRange(1);
    const columns = groups.size === 2 ? (partX ? 16 : 48) : Math.floor(64 / groups.size);
    const wrap = (n, size) => ((n % size) + size) % size;
    for (let y = 0; y < 32; ++y) {
      const sy = wrap(minY + Math.floor((y + .5) * height / 32), h);
      for (let x = 0; x < columns; ++x) {
        const sx = wrap(minX + Math.floor((x + .5) * width / columns), w);
        pixels[y * 64 + partX + x] = source[sy * w + sx];
      }
    }
    const texel = (value, size) => Math.round(Math.min(size - 1 / 16, Math.max(0, value)) * 16);
    for (const part of group.parts) {
      part.uv = part.uv.map(([x, y]) => [16 * partX + texel((x * w - minX) * columns / width, columns),
        texel((y * h - minY) * 32 / height, 32)]);
    }
    partX += columns;
  }
  const {palette, indices, hasAlpha} = colors555(pixels);
  const header = Buffer.alloc(2);
  header.writeUInt16LE(Number(hasAlpha));
  return [header, palette, indices];
}

function transformModelPoint(model, index, point) {
  return index >= 0 ? transformPoint(model.matrices[index], point) : point;
}

module.exports = {loadModel, packTexture, transformModelPoint};
