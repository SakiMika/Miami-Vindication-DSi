const fs = require('node:fs');
const path = require('node:path');
const {encodeTextures, materials, planWorldTextures} = require('./city-textures.cjs');
const {readCityLod, readOceanLod} = require('./read-city-lod.cjs');
const {bakeMinimap} = require('./minimap.cjs');
const {origin: center} = require('./world-origin.cjs');
const {loadModel, transformModelPoint} = require('./roster-bdae.cjs');

const [archivePath, lodPath, output, atlasPath] = process.argv.slice(2);
if (!archivePath || !lodPath || !output || !atlasPath) {
  console.error('Usage: node tools/index-city.cjs <miami.bdae> <miami_lod.bdae> <nitrofiles/city> <original-data-directory>');
  process.exit(1);
}

function storedEntries(archive) {
  const entries = new Map();
  for (let pos = 0; pos + 30 < archive.length && archive.readUInt32LE(pos) === 0x04034b50;) {
    const flags = archive.readUInt16LE(pos + 6);
    const method = archive.readUInt16LE(pos + 8);
    const size = archive.readUInt32LE(pos + 18);
    const nameLength = archive.readUInt16LE(pos + 26);
    const offset = pos + 30 + nameLength + archive.readUInt16LE(pos + 28);
    if ((flags & 9) || method !== 0 || offset + size > archive.length) {
      throw new Error('Expected uncompressed BDAE entries with sizes in their headers');
    }
    const name = archive.toString('utf8', pos + 30, pos + 30 + nameLength);
    entries.set(name, {offset, bytes: archive.subarray(offset, offset + size)});
    pos = offset + size;
  }
  return entries;
}

function readPages(data, table, streaming) {
  if (table.length !== streaming.length || table.length % 8 !== 0) {
    throw new Error('Inconsistent BDAE streaming table');
  }
  const rows = [];
  for (let i = 0; i < table.length; i += 8) {
    rows.push({
      batch: table.readUInt32LE(i),
      vertex: streaming.readUInt32LE(i),
      index: streaming.readUInt32LE(i + 4)
    });
  }
  rows.sort((a, b) => a.index - b.index);
  const pages = [];
  for (const row of rows) {
    const previous = pages.at(-1);
    if (!previous || row.vertex > previous.rows.at(-1).index) {
      pages.push({vertex: row.vertex, index: row.index, rows: []});
    }
    pages.at(-1).rows.push(row);
  }
  for (const page of pages) {
    // The tail just before the indices records both triangle and index counts.
    const count = data.readUInt32LE(page.index - 12);
    const vertices = data.readUInt32LE(page.index - 4) + 1;
    const stride = 4 * Math.round((page.index - page.vertex) / (4 * vertices));
    if (![16, 20, 24].includes(stride) || data.readUInt32LE(page.index - 16) !== 3 * count ||
        page.index + 6 * count > data.length) {
      throw new Error('Invalid BDAE page layout at byte ' + page.vertex);
    }
    page.end = page.index + 6 * count;
    page.stride = stride;
    page.vertices = vertices;
    page.rows.forEach((row, i) => {
      row.end = page.rows[i + 1]?.index ?? page.end;
      if (row.end < row.index || (row.end - row.index) % 6) {
        throw new Error('Invalid triangle range at byte ' + row.index);
      }
    });
  }
  return pages;
}

function readMaterials(bdae) {
  const source = storedEntries(bdae).get('source.dae');
  if (!source) throw new Error('Missing original city material descriptions');
  const text = source.bytes.toString('utf8');
  const images = new Map([...text.matchAll(/<image id="([^"]+)"[^>]*>\s*<init_from>([^<]+)/g)]
    .map(match => [match[1], match[2].trim()]));
  return [...text.matchAll(/<material id="[^"]+"[^>]*>([\s\S]*?)<\/material>/g)]
    .map(match => images.get(match[1].match(/<init_from>([^<]+)/)?.[1]));
}

// Coordinates in the source are centimetres, with Z up.
const grid = {x: -42000, y: -56000, columns: 30, rows: 27, side: 6400};
const heading = 2 * Math.PI / 3;
const tileWidth = 800;
const tileLimit = 56;
const fifo = {begin: 0x40, color: 0x20, uv: 0x22, vertex: 0x23};
const command = (a, b, c, d = 0) => (a | (b << 8) | (c << 16) | (d << 24)) >>> 0;

function faceStyle(positions, pixels, batch) {
  const [a, b, c] = positions;
  const ab = b.map((v, j) => v - a[j]);
  const ac = c.map((v, j) => v - a[j]);
  const nx = ab[1] * ac[2] - ab[2] * ac[1];
  const ny = ab[2] * ac[0] - ab[0] * ac[2];
  const nz = ab[0] * ac[1] - ab[1] * ac[0];
  const area = Math.hypot(nx, ny, nz);
  if (area < 4) return null;
  const up = nz / area;
  const light = Math.abs((-.49 * nx + .38 * ny + .78 * nz) / area);
  const floor = up > .64 && batch === 0;
  const wall = Math.abs(up) < .60 && batch === 0;
  // Modulate each atlas with the stored vertex lighting, averaged per face.
  const shade = .88 + .12 * light;
  const channels = [0, 1, 2].map(j => {
    const original = (pixels[0][j] + pixels[1][j] + pixels[2][j]) / (3 * 255);
    return Math.round(31 * shade * original);
  });
  return {color: channels[0] | (channels[1] << 5) | (channels[2] << 10), flags: Number(floor) | (Number(wall) << 1)};
}

const archive = fs.readFileSync(archivePath);
const entries = storedEntries(archive);
for (const name of ['batch_data.bin', 'batch_info.bin', 'materials.bdae', 'segments_table.bin', 'segment_streaming_info.bin']) {
  if (!entries.has(name)) throw new Error('Missing ' + name);
}
const {bytes: data} = entries.get('batch_data.bin');
const pages = readPages(data, entries.get('segments_table.bin').bytes, entries.get('segment_streaming_info.bin').bytes);
const batchInfo = entries.get('batch_info.bin').bytes;
const textures = readMaterials(entries.get('materials.bdae').bytes);
if (batchInfo.length !== pages.length * 36 || textures.length !== pages.length) {
  throw new Error('BDAE material and geometry page counts differ');
}
function readLodPayload(filename) {
  const file = fs.readFileSync(filename);
  const data = file.toString('ascii', 0, 4) === 'BRES'
    ? file : storedEntries(file).get('little_endian_quantized.bdae')?.bytes;
  if (!data) throw new Error('Missing original LOD payload in ' + filename);
  return data;
}
const lod = readCityLod(readLodPayload(lodPath));
const ocean = readOceanLod(readLodPayload(path.join(atlasPath, 'ocean_lo.bdae')));
const inland = loadModel(atlasPath, 'miami_water');
const waters = [ocean];
for (const [label, material, texture] of [['swamp', 78, 'swamp_water.tga'], ['pond', 79, 'water.tga']]) {
  const faces = [];
  for (const mesh of inland.meshes.filter(mesh => mesh.name.startsWith(label))) {
    const node = inland.nodes.findIndex(node => node.reference === mesh.id);
    const data = inland.meshData(mesh);
    if (node < 0 || data.fileName !== texture) throw new Error('Unexpected inland water mesh ' + mesh.name);
    const points = data.points.map((point, i) => ({
      corner: [...transformModelPoint(inland, node, point), ...data.uv[i]],
      rgb: [255, 255, 255],
    }));
    for (let i = 0; i < data.indices.length; i += 3) faces.push(data.indices.slice(i, i + 3).map(j => points[j]));
  }
  if (!faces.length) throw new Error('Missing water surface ' + label);
  waters.push({page: {material, texture, faces: faces.length, ocean: true}, faces});
}
const indexed = [];
for (const [i, page] of pages.entries()) {
  const b = i * 36;
  if (batchInfo.toString('ascii', b, b + 4) !== 'ABAT' ||
      batchInfo.readUInt16LE(b + 4) !== page.rows.length) {
    throw new Error('BDAE batch does not match its geometry page: ' + i);
  }
  page.material = batchInfo.readUInt16LE(b + 10);
  if (page.material >= textures.length) throw new Error('BDAE material index out of range');
  page.texture = textures[page.material];
  page.faces = (page.end - page.index) / 6;
  // Opaque and cutout geometry is shared by both world views.
  if (page.texture && page.texture !== 'gloweffects.tga') indexed.push({page});
}
const atlasPages = indexed.concat(lod.pages.map(page => ({page})), waters.map(({page}) => ({page})));
planWorldTextures(atlasPath, atlasPages);
const cellCount = grid.columns * grid.rows;
const nearSectors = Array.from({length: cellCount}, () => new Map());
const farSectors = Array.from({length: cellCount}, () => new Map());

function clip(polygon, axis, limit, lower) {
  const out = [];
  const inside = p => lower ? p[axis] >= limit : p[axis] <= limit;
  for (let i = 0; i < polygon.length; ++i) {
    const a = polygon[i], b = polygon[(i + 1) % polygon.length];
    if (inside(a)) out.push(a);
    if (inside(a) !== inside(b)) {
      const [start, end] = a[axis] < b[axis] ? [a, b] : [b, a];
      const t = (limit - start[axis]) / (end[axis] - start[axis]);
      const point = start.map((v, j) => j === axis ? limit : v + t * (end[j] - v));
      out.push(point);
    }
  }
  return out;
}

function packCoords(vertices, material) {
  const [w, h, repeat] = materials.get(material);
  const fixed = (axis, size) => {
    const values = vertices.map(v => v[axis]);
    const base = repeat ? Math.floor((Math.min(...values) + Math.max(...values)) / 2) : 0;
    return values.map(v => {
      const scaled = Math.round((v - base) * size * 16);
      if (repeat && (scaled < -32768 || scaled > 32767)) throw new Error('UV exceeds DS range in ' + material);
      return (repeat ? scaled : Math.max(0, Math.min(size * 16 - 1, scaled))) & 0xffff;
    });
  };
  const u = fixed(3, w), v = fixed(4, h);
  return u.map((value, i) => (value | (v[i] << 16)) >>> 0);
}

function appendFace(sector, vertices, page, style, west, south, groupWidth) {
  const coords = packCoords(vertices, page.texture);
  const points = vertices.map(([x, y, z]) => [Math.round(x - west), Math.round(y - south), Math.round(z)]);
  const [a, b, c] = points;
  const ab = b.map((v, i) => v - a[i]), ac = c.map((v, i) => v - a[i]);
  const cross = [ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]];
  if (Math.hypot(...cross) < 4) return;
  const x = Math.floor((a[0] + b[0] + c[0]) / (3 * groupWidth));
  const y = Math.floor((a[1] + b[1] + c[1]) / (3 * groupWidth));
  const key = `${x},${y},${page.material}`;
  if (!sector.has(key)) sector.set(key, {material: page.material, faces: []});
  sector.get(key).faces.push({points, coords, ...style});
}

function placeTriangle(vertices, page, style, sectors, groupWidth, occupiedOnly = false) {
  const bounds = [0, 1].map(axis => [Math.min(...vertices.map(v => v[axis])), Math.max(...vertices.map(v => v[axis]))]);
  const [a, b] = bounds.map(([lo, hi], axis) => {
    const origin = axis === 0 ? grid.x : grid.y;
    const count = axis === 0 ? grid.columns : grid.rows;
    if (!page.ocean && (lo < origin || hi > origin + grid.side * count)) {
      throw new Error('A mesh extends past the full Miami grid');
    }
    return [Math.max(0, Math.floor((lo - origin) / grid.side)),
            Math.min(count - 1, Math.floor((hi - origin) / grid.side))];
  });
  for (let row = b[0]; row <= b[1]; ++row) {
    const south = grid.y + row * grid.side;
    for (let col = a[0]; col <= a[1]; ++col) {
      const west = grid.x + col * grid.side;
      // Clip large source triangles at the seam so collision and rendering
      // never need to wait for a non-adjacent sector to get their half.
      let poly = clip(vertices, 0, west, true);
      poly = clip(poly, 0, west + grid.side, false);
      poly = clip(poly, 1, south, true);
      poly = clip(poly, 1, south + grid.side, false);
      const sector = sectors[row * grid.columns + col];
      if (occupiedOnly && !sector.size) continue;
      for (let i = 1; i + 1 < poly.length; ++i) {
        appendFace(sector, [poly[0], poly[i], poly[i + 1]], page, style, west, south, groupWidth);
      }
    }
  }
}

let sourceFaces = 0;
for (const {page} of indexed) {
  const uScale = data.readFloatLE(page.vertex - 28), uBias = data.readFloatLE(page.vertex - 16);
  const vScale = data.readFloatLE(page.vertex - 24), vBias = data.readFloatLE(page.vertex - 12);
  for (const row of page.rows) {
    for (let i = row.index; i < row.end; i += 6) {
      const vertices = [0, 2, 4].map(n => {
        const id = data.readUInt16LE(i + n);
        if (id >= page.vertices) throw new Error('Bad vertex at byte ' + i);
        return page.vertex + id * page.stride;
      });
      const positions = vertices.map(p => [data.readFloatLE(p), data.readFloatLE(p + 4), data.readFloatLE(p + 8)]);
      if (positions.some(p => !p.every(Number.isFinite) || Math.abs(p[2] - center[2]) > 25300)) {
        throw new Error('A detailed vertex exceeds the DS height range');
      }
      const colors = vertices.map(p => page.stride === 24 ? data.subarray(p + 19, p + 22) : [255, 255, 255]);
      const style = faceStyle(positions, colors, row.batch);
      if (!style) continue;
      const corners = positions.map((p, j) => [
        ...p.map((v, axis) => v - center[axis]),
        data.readInt16LE(vertices[j] + 12) * uScale + uBias,
        data.readInt16LE(vertices[j] + 14) * vScale + vBias,
      ]);
      placeTriangle(corners, page, style, nearSectors, tileWidth);
      ++sourceFaces;
    }
  }
}
if (!sourceFaces || indexed.length > 73) throw new Error('No walkable district was found');
let originalLodFaces = 0;
for (const {page, faces} of lod.parts) {
  for (const perFace of faces) {
    const corners = perFace.map(p => p.map((v, i) => i < 3 ? v - center[i] : v));
    const style = faceStyle(corners.map(p => p.slice(0, 3)), Array(3).fill([255, 255, 255]), -1);
    if (!style) continue;
    placeTriangle(corners, page, style, farSectors, 3200);
    ++originalLodFaces;
  }
}
for (const {page, faces} of waters) for (const face of faces) {
  const corners = face.map(({corner}) => corner.map((v, i) => i < 3 ? v - center[i] : v));
  const style = faceStyle(corners.map(p => p.slice(0, 3)), face.map(p => p.rgb), -1);
  if (!style) continue;
  // The LOD collider stream retains water levels even outside the detail cache.
  placeTriangle(corners, page, {...style, flags: 0}, nearSectors, 3200, true);
  placeTriangle(corners, page, {...style, flags: 4}, farSectors, 3200);
}

function encodeSector(id, buckets) {
  const tiles = [];
  for (const {material, faces} of buckets.values()) {
    faces.sort((a, b) => (b.flags & 1) - (a.flags & 1));
    for (let i = 0; i < faces.length; i += tileLimit) {
      tiles.push({material, faces: faces.slice(i, i + tileLimit)});
    }
  }
  if (!tiles.length) return {faces: 0, data: Buffer.alloc(0)};
  const header = Buffer.alloc(16 + tiles.length * 24);
  header.write('MST1');
  header.writeUInt16LE(id, 4);
  header.writeUInt16LE(tiles.length, 6);
  const data = [header];
  let offset = header.length;
  let count = 0;
  tiles.forEach(({material, faces}, i) => {
    const colliders = faces.filter(f => f.flags);
    const points = faces.flatMap(f => f.points);
    const [xmin, xmax, ymin, ymax] = [0, 1].flatMap(axis =>
      [Math.min(...points.map(p => p[axis])), Math.max(...points.map(p => p[axis]))]);
    const radius = Math.ceil(Math.hypot(Math.ceil((xmax - xmin) / 2), Math.ceil((ymax - ymin) / 2)));
    const stream = Buffer.alloc((2 + faces.length * 12) * 4);
    let w = 0;
    const emit = value => { stream.writeUInt32LE(value >>> 0, w++ * 4); };
    const vertex = ([x, y, z]) => {
      const fixed = v => Math.round(v * 4096 / 3200) & 0xffff;
      emit(fixed(x) | (fixed(z) << 16));
      emit(fixed(-y));
    };
    emit(fifo.begin);
    emit(0);  // GL_TRIANGLES
    for (const face of faces) {
      emit(command(fifo.color, fifo.uv, fifo.vertex, fifo.uv));
      emit(face.color);
      emit(face.coords[0]);
      vertex(face.points[0]);
      emit(face.coords[1]);
      emit(command(fifo.vertex, fifo.uv, fifo.vertex));
      vertex(face.points[1]);
      emit(face.coords[2]);
      vertex(face.points[2]);
    }
    const collision = Buffer.alloc(colliders.length * 20);
    colliders.forEach((face, j) => {
      face.points.flat().forEach((value, k) => collision.writeInt16LE(value, 20 * j + 2 * k));
      collision.writeUInt8(face.flags, 20 * j + 18);
    });
    const h = 16 + 24 * i;
    header.writeUInt32LE(offset, h);
    header.writeUInt32LE(offset + stream.length, h + 4);
    [faces.length, colliders.length, material, radius].forEach((value, j) => header.writeUInt16LE(value, h + 8 + 2*j));
    [xmin, xmax, ymin, ymax].forEach((value, j) => header.writeInt16LE(value, h + 16 + 2*j));
    data.push(stream, collision);
    offset += stream.length + collision.length;
    count += faces.length;
  });
  header.writeUInt32LE(count, 8);
  return {faces: count, data: Buffer.concat(data)};
}

const packed = encodeTextures(atlasPath, atlasPages);
fs.mkdirSync(output, {recursive: true});
const index = Buffer.alloc(32 + 24 * cellCount);
index.write('MSW3');
index.writeInt32LE(grid.x, 4);
index.writeInt32LE(grid.y, 8);
[grid.columns, grid.rows, grid.side].forEach((value, i) => index.writeUInt16LE(value, 12 + 2*i));
index.writeFloatLE(heading, 20);
function packLayer(name, layer, sourceCount, layerIndex) {
  const file = fs.openSync(path.join(output, name), 'w');
  let offset = 0, largest = 0, triangles = 0, occupied = 0;
  try {
    layer.forEach((sector, id) => {
      const {faces, data} = encodeSector(id, sector);
      if (data.length > 512 * 1024) throw new Error('Sector exceeds the stream buffer');
      if (data.length) {
        ++occupied;
        if (fs.writeSync(file, data) !== data.length) throw new Error('Incomplete write to ' + name);
      }
      const row = 32 + 24 * id + 12 * layerIndex;
      index.writeUInt32LE(offset, row);
      index.writeUInt32LE(data.length, row + 4);
      index.writeUInt32LE(faces, row + 8);
      offset += data.length;
      triangles += faces;
      largest = Math.max(largest, data.length);
    });
  } finally {
    fs.closeSync(file);
  }
  index.writeUInt32LE(offset, 24 + 4 * layerIndex);
  console.log(`${name}: ${occupied}/${cellCount} occupied cells, ${sourceCount} source faces, ${triangles} in DS lists, ${offset} bytes; largest cell ${largest} bytes`);
}
packLayer('near.bin', nearSectors, sourceFaces, 0);
packLayer('lod.bin', farSectors, originalLodFaces, 1);
fs.writeFileSync(path.join(output, 'textures.bin'), packed);
fs.writeFileSync(path.join(output, 'world.idx'), index);
bakeMinimap(atlasPath, path.join(output, 'minimap.bin'), grid);
