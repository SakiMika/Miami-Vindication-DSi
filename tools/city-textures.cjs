const fs = require('node:fs');
const path = require('node:path');

const materials = new Map();
const repeatMaps = new Set([
  'parking_lot_blank.tga', 'sm_pool_inside.tga', 'ground_00.tga', 'ground_01.tga',
  'fence02.tga', 'MetroMover_00.tga', 'grafitti_tags_01_00.tga', 'fields_cap.tga',
  'concretepost.TGA', 'concrete_00.tga', 'concrete_01.tga', 'concrete_02.tga',
  'tile.tga', 'entrance.tga', 'fields.tga', 'water_lo.tga', 'swamp_water.tga', 'water.tga',
]);
const narrowMaps = new Set(['parking_lot_blank.tga', 'sm_pool_inside.tga', 'MetroMover_00.tga']);
const avatarBytes = 20480;
const vehicleBytes = 9216;
const boatBytes = 8192;
const helicopterBytes = 8192;
const motorcycleBytes = 5120;
const policeBytes = 5120;
const medkitBytes = 1024;
const checkpointBytes = 128;
const budget = 256 * 1024 - avatarBytes - vehicleBytes - boatBytes - helicopterBytes - motorcycleBytes -
  policeBytes - medkitBytes - checkpointBytes - 4096 - 512;

function planWorldTextures(atlasPath, pages) {
  let bytes = 0;
  const foreground = new Set(['atlas1.tga', 'atlas6.tga', 'atlas10.tga', 'atlas11.tga']);
  for (const {page} of pages) {
    const name = page.texture;
    const data = fs.readFileSync(path.join(atlasPath, name));
    let w = data.readUInt32LE(16), h = data.readUInt32LE(12);
    const longSide = /^lod_city_/.test(name) || foreground.has(name) ||
      name === 'ground_00.tga' || name === 'ground_01.tga' ? 128 : 64;
    const max = narrowMaps.has(name) && w === h ? 32 : longSide;
    while (Math.max(w, h) > max && Math.min(w, h) > 8) {
      w /= 2;
      h /= 2;
    }
    materials.set(name, [w, h, repeatMaps.has(name), 4]);
    bytes += w * h / 2;
  }
  const priority = ({page}) => /^lod_city_/.test(page.texture)
    ? Math.sqrt(page.faces)
    : page.faces + (page.localFaces || 0) * 3;
  for (const {page} of [...pages].sort((a, b) => priority(b) - priority(a))) {
    const settings = materials.get(page.texture);
    const extra = settings[0] * settings[1] / 2;
    if (bytes + extra > budget) continue;
    settings[3] = 8;
    bytes += extra;
  }
  if (bytes > budget) throw new Error('World texture atlas exceeds the available VRAM');
}

function expand565(value) {
  const r = value >> 11;
  const g = (value >> 5) & 63;
  const b = value & 31;
  return [(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)];
}

function mix(a, b, wa, wb) {
  return a.map((v, i) => Math.floor((v * wa + b[i] * wb) / (wa + wb)));
}

function rgb555([r, g, b]) {
  return (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10);
}

function readMip(filename, w, h, preserveAlpha = false) {
  const b = fs.readFileSync(filename);
  const format = b.toString('ascii', 84, 88);
  if (b.toString('ascii', 0, 4) !== 'DDS ' || b.readUInt32LE(4) !== 124 ||
      !['DXT1', 'DXT5'].includes(format)) {
    throw new Error('Unsupported original DDS: ' + filename);
  }
  const dxt5 = format === 'DXT5';
  const blockBytes = dxt5 ? 16 : 8;
  let offset = 128;
  let width = b.readUInt32LE(16);
  let height = b.readUInt32LE(12);
  let level = 0;
  while (width > w && height > h) {
    offset += Math.ceil(width / 4) * Math.ceil(height / 4) * blockBytes;
    width /= 2;
    height /= 2;
    ++level;
  }
  if (width !== w || height !== h || level >= b.readUInt32LE(28) ||
      offset + (w / 4) * (h / 4) * blockBytes > b.length) {
    throw new Error('Missing requested mip level: ' + filename);
  }
  const pixels = new Int32Array(w * h);
  for (let y = 0; y < h; y += 4) {
    for (let x = 0; x < w; x += 4, offset += blockBytes) {
      const color = offset + (dxt5 ? 8 : 0);
      const c0 = b.readUInt16LE(color);
      const c1 = b.readUInt16LE(color + 2);
      const a = expand565(c0);
      const c = expand565(c1);
      const full = dxt5 || c0 > c1;
      const lut = [a, c, full ? mix(a, c, 2, 1) : mix(a, c, 1, 1), full ? mix(a, c, 1, 2) : [0, 0, 0]].map(rgb555);
      const indices = b.readUInt32LE(color + 4);
      const alpha = [b[offset], b[offset + 1]];
      if (dxt5) {
        const steps = alpha[0] > alpha[1] ? 7 : 5;
        for (let i = 1; i < steps; ++i) alpha.push(Math.floor(((steps - i) * alpha[0] + i * alpha[1]) / steps));
        if (steps === 5) alpha.push(0, 255);
      }
      for (let i = 0; i < 16; ++i) {
        const k = (indices >>> (2 * i)) & 3;
        const ab = dxt5 ? b.readUIntLE(offset + 2 + 3 * (i >> 3), 3) : 0;
        const opacity = dxt5 ? alpha[(ab >>> (3 * (i & 7))) & 7] : (full || k !== 3 ? 255 : 0);
        pixels[(y + (i >> 2)) * w + x + (i & 3)] = preserveAlpha ? lut[k] | (opacity << 15) :
                                                   opacity >= 128 ? lut[k] : -1;
      }
    }
  }
  return pixels;
}

function colors555(pixels, limit = 256) {
  const histogram = new Uint32Array(32768);
  let hasAlpha = false;
  for (const rgb of pixels) {
    if (rgb < 0) hasAlpha = true;
    else ++histogram[rgb];
  }
  const colors = [];
  histogram.forEach((count, rgb) => {
    if (count) colors.push({count, rgb, c: [rgb & 31, (rgb >> 5) & 31, rgb >> 10]});
  });
  const start = hasAlpha ? 1 : 0;
  const palette = Buffer.alloc(2 * limit);
  if (!colors.length) return {palette, indices: Buffer.alloc(pixels.length), hasAlpha};

  function box(list) {
    const lo = [31, 31, 31], hi = [0, 0, 0];
    let count = 0;
    for (const item of list) {
      count += item.count;
      item.c.forEach((v, i) => {
        lo[i] = Math.min(lo[i], v);
        hi[i] = Math.max(hi[i], v);
      });
    }
    const range = hi.map((v, i) => v - lo[i]);
    const axis = range.indexOf(Math.max(...range));
    return {list, count, axis, score: range[axis] * Math.sqrt(count)};
  }

  const boxes = [box(colors)];
  while (boxes.length < Math.min(limit - start, colors.length)) {
    boxes.sort((a, b) => a.score - b.score);
    const largest = boxes.pop();
    const ordered = largest.list.sort((a, b) => a.c[largest.axis] - b.c[largest.axis]);
    let split = 1;
    let weight = ordered[0].count;
    while (split < ordered.length - 1 && weight < largest.count / 2) {
      weight += ordered[split++].count;
    }
    boxes.push(box(ordered.slice(0, split)), box(ordered.slice(split)));
  }
  const representatives = boxes.map(({list, count}, i) => {
    const sum = [0, 0, 0];
    for (const item of list) item.c.forEach((v, j) => { sum[j] += v * item.count; });
    const average = sum.map(v => Math.round(v / count));
    palette.writeUInt16LE(average[0] | (average[1] << 5) | (average[2] << 10), 2 * (i + start));
    return average;
  });
  const nearest = new Uint8Array(32768);
  for (const {rgb, c: [r, g, b]} of colors) {
    let best = Infinity;
    let index = 0;
    representatives.forEach(([R, G, B], i) => {
      const error = (r - R) ** 2 + 2 * (g - G) ** 2 + (b - B) ** 2;
      if (error < best) {
        best = error;
        index = i;
      }
    });
    nearest[rgb] = index + start;
  }
  return {palette, indices: Buffer.from(pixels.map(rgb => rgb < 0 ? 0 : nearest[rgb])), hasAlpha};
}

function encodeTextures(atlasPath, pages) {
  const textures = pages.map(({page}) => {
    const settings = materials.get(page.texture);
    if (!settings) throw new Error('Set a mip size for ' + page.texture);
    const [w, h, repeat, bits = 8] = settings;
    const file = path.join(atlasPath, page.texture);
    const {palette, indices, hasAlpha} = colors555(readMip(file, w, h), 1 << bits);
    let pixels = indices;
    if (bits === 4) {
      pixels = Buffer.alloc(indices.length / 2);
      for (let i = 0; i < pixels.length; ++i) pixels[i] = indices[2 * i] | (indices[2 * i + 1] << 4);
    }
    return {id: page.material, name: page.texture, w, h, repeat, bits, palette, pixels, hasAlpha};
  }).sort((a, b) => b.pixels.length - a.pixels.length);

  const bytes = textures.reduce((count, t) => count + t.pixels.length, 0);
  if (bytes > budget) throw new Error('City and avatar textures exceed two DS texture banks');
  const header = Buffer.alloc(8);
  header.write('CTX2', 0, 'ascii');
  header.writeUInt16LE(textures.length, 4);
  const blocks = textures.flatMap(t => {
    console.log(`  ${t.name} ${t.w}x${t.h} ${t.bits}bpp${t.hasAlpha ? ' cutout' : ''}`);
    const info = Buffer.alloc(8);
    info.writeUInt16LE(t.id, 0);
    info.writeUInt16LE(t.w, 2);
    info.writeUInt16LE(t.h, 4);
    info.writeUInt16LE(Number(t.hasAlpha) | (Number(Boolean(t.repeat)) << 1) | (t.bits === 4 ? 4 : 0), 6);
    return [info, t.palette, t.pixels];
  });
  console.log(`${textures.length} original textures, ${bytes} bytes of pixel data`);
  return Buffer.concat([header, ...blocks]);
}

module.exports = {encodeTextures, materials, planWorldTextures, readMip, colors555};
