const fs = require('node:fs');
const path = require('node:path');
const {readMip} = require('./city-textures.cjs');
const {roadCollision} = require('./road-collision.cjs');

const [assets, cityDir, output, preview] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-roads.cjs <original assets> <city pack directory> <roads.bin> [preview.ppm]');

const size = 1024;
const atlas = readMip(path.join(assets, 'minimap_map.bmp'), size, size);
const label = (x, y) => y * size + x;
const around = [-size, 1 - size, 1, size + 1, size, size - 1, -1, -1 - size];
const road = Uint8Array.from(atlas, p => Number(p >= 0 &&
  Math.min(p & 31, p >> 5 & 31, p >> 10 & 31) >= 26));

function morph(source, expand) {
  const result = new Uint8Array(source.length);
  const offsets = [0, ...around];
  for (let y = 1; y < size - 1; ++y) {
    for (let x = 1; x < size - 1; ++x) {
      const i = label(x, y);
      result[i] = Number(offsets.some(d => Boolean(source[i + d]) === expand) === expand);
    }
  }
  return result;
}

// Close single-pixel texture gaps, then thin the road silhouette to centerlines.
const line = morph(morph(road, true), false);
for (let changed = true; changed;) {
  changed = false;
  for (let pass = 0; pass < 2; ++pass) {
    const remove = [];
    for (let y = 1; y < size - 1; ++y) {
      for (let x = 1; x < size - 1; ++x) {
        const i = label(x, y);
        if (!line[i]) continue;
        const p = around.map(d => line[i + d]);
        const count = p.reduce((a, b) => a + b);
        if (count < 2 || count > 6) continue;
        const arcs = p.reduce((a, b, at) => a + Number(!b && p[(at + 1) & 7]), 0);
        if (arcs !== 1) continue;
        if (pass === 0 ? p[0] * p[2] * p[4] || p[2] * p[4] * p[6] :
                         p[0] * p[2] * p[6] || p[0] * p[4] * p[6]) continue;
        remove.push(i);
      }
    }
    for (const i of remove) line[i] = 0;
    if (remove.length) changed = true;
  }
}

function adjacent(i) {
  const result = [];
  for (let d = 0; d < 8; ++d) {
    if (!line[i + around[d]]) continue;
    if ((d & 1) && (line[i + around[d - 1]] || line[i + around[(d + 1) & 7]])) continue;
    result.push(i + around[d]);
  }
  return result;
}

// Short dead ends generated at the outside of intersections do not carry a lane.
for (let pass = 0; pass < 3; ++pass) {
  for (let i = 0; i < line.length; ++i) {
    if (!line[i] || adjacent(i).length !== 1) continue;
    const spur = [i];
    let last = i, next = adjacent(i)[0];
    while (spur.length <= 5 && adjacent(next).length === 2) {
      spur.push(next);
      const step = adjacent(next).find(n => n !== last);
      last = next;
      next = step;
    }
    if (spur.length <= 5) for (const pixel of spur) line[pixel] = 0;
  }
}

const vertexByPixel = new Map();
const vertices = [];
const edges = [];
function vertex(pixel, position) {
  if (!vertexByPixel.has(pixel)) {
    vertexByPixel.set(pixel, vertices.length);
    vertices.push(position);
  }
  return vertexByPixel.get(pixel);
}

const coordinates = i => [i % size, Math.floor(i / size)];
const degree = Uint8Array.from(line, (value, i) => value ? adjacent(i).length : 0);
const visited = new Set();
function trace(start, second) {
  const pixels = [start];
  let last = start, here = second;
  for (;;) {
    const key = Math.min(last, here) * atlas.length + Math.max(last, here);
    if (visited.has(key)) break;
    visited.add(key);
    pixels.push(here);
    if (here === start || degree[here] !== 2) break;
    const next = adjacent(here).find(p => p !== last);
    last = here;
    here = next;
  }
  if (pixels.length < 2) return;
  const positions = pixels.map(coordinates);
  // Smooth raster stair steps without moving either junction.
  const smooth = positions.map((p, i) => i && i + 1 < positions.length ?
    p.map((v, axis) => (positions[i - 1][axis] + v * 2 + positions[i + 1][axis]) / 4) : p);
  let first = 0;
  while (first + 1 < smooth.length) {
    let end = first + 1;
    for (; end + 1 < smooth.length && end < first + 9; ++end) {
      const a = smooth[first], b = smooth[end + 1];
      const dx = b[0] - a[0], dy = b[1] - a[1];
      const length = Math.hypot(dx, dy);
      if (length < 1 || smooth.slice(first + 1, end + 1).some(p =>
        Math.abs(dx * (p[1] - a[1]) - dy * (p[0] - a[0])) > .9 * length)) break;
    }
    const a = vertex(pixels[first], smooth[first]), b = vertex(pixels[end], smooth[end]);
    if (a !== b) edges.push([a, b]);
    first = end;
  }
}

// Trace junction-to-junction chains before picking up isolated loops.
for (const junctions of [true, false]) {
  for (let i = 0; i < line.length; ++i) {
    if (!degree[i] || (degree[i] !== 2) !== junctions) continue;
    for (const next of adjacent(i)) trace(i, next);
  }
}

// Unify sub-car-length junction fragments from the raster skeleton.
const groups = vertices.map((p, i) => ({parent: i, p: p.slice(), count: 1}));
function root(i) {
  while (groups[i].parent !== i) i = groups[i].parent;
  return i;
}
for (const [left, right] of edges) {
  const a = root(left), b = root(right);
  const from = groups[a], to = groups[b];
  const count = from.count + to.count;
  if (a === b || count > 5 || Math.hypot(from.p[0] - to.p[0], from.p[1] - to.p[1]) > 1.72) continue;
  from.p = from.p.map((value, i) => (value * from.count + to.p[i] * to.count) / count);
  from.count = count;
  to.parent = a;
}
const unique = new Set();
const merged = [];
for (const edge of edges) {
  const [a, b] = edge.map(root).sort((x, y) => x - y);
  const key = a * vertices.length + b;
  if (a === b || unique.has(key)) continue;
  unique.add(key);
  merged.push([a, b]);
}
groups.forEach((group, i) => { vertices[i] = group.p; });

const ground = roadCollision(cityDir);
const points = vertices.map(([px, py]) => {
  const x = Math.round(ground.west + 200 * (px - 13) / 1.028125);
  const y = Math.round(ground.south + 200 * (ground.height - 1 - (py - 52) / 1.02625));
  return {x, y, z: ground.floor(x, y, 0, 3800), links: []};
});

function laneWidth(from, to) {
  if (from.z === undefined || to.z === undefined) return 0;
  const dx = to.x - from.x, dy = to.y - from.y, length = Math.hypot(dx, dy);
  if (length < 80 || Math.abs(from.z - to.z) > length * .27 + 45) return 0;
  const steps = Math.ceil(length / 200);
  for (const width of [178, 146]) {
    let connected = true;
    for (let i = 0; i <= steps && connected; ++i) {
      const t = i / steps;
      const x = from.x + dx * t + dy * width / length;
      const y = from.y + dy * t - dx * width / length;
      const expected = from.z + (to.z - from.z) * t;
      const z = ground.floor(x, y, expected, 126);
      connected = z !== undefined && ground.clear(x, y, z, 118);
    }
    if (connected) return width;
  }
  return 0;
}

const visualEdges = [];
for (const [a, b] of merged) {
  const out = laneWidth(points[a], points[b]), back = laneWidth(points[b], points[a]);
  if (!out && !back) continue;
  visualEdges.push([a, b]);
  if (out) points[a].links.push({to: b, width: out});
  if (back) points[b].links.push({to: a, width: back});
}

const linked = new Set(visualEdges.flat());
const kept = [...linked].sort((a, b) => a - b);
const ids = new Map(kept.map((point, i) => [point, i]));
const count = kept.reduce((sum, i) => sum + points[i].links.length, 0);
if (kept.length < 200 || kept.length > 4096 || count > 8192) throw new Error('Unexpected road coverage');
const data = Buffer.alloc(8 + 12 * kept.length + 4 * count);
data.write('MRD1');
data.writeUInt16LE(kept.length, 4);
data.writeUInt16LE(count, 6);
let nextLink = 0;
kept.forEach((id, i) => {
  const p = points[id], at = 8 + 12 * i;
  data.writeInt32LE(p.x, at);
  data.writeInt32LE(p.y, at + 4);
  data.writeInt16LE(Math.round(p.z), at + 8);
  data.writeUInt16LE(nextLink, at + 10);
  for (const {to, width} of p.links) {
    const cursor = 8 + 12 * kept.length + 4 * nextLink++;
    data.writeUInt16LE(ids.get(to), cursor);
    data.writeUInt16LE(width, cursor + 2);
  }
});
fs.writeFileSync(output, data);
console.log(`${kept.length} nodes, ${count} lanes checked against the original city collision, ${data.length} bytes`);

if (preview) {
  const pixels = Buffer.alloc(size * size * 3);
  for (let i = 0; i < atlas.length; ++i) {
    const c = atlas[i];
    for (let k = 0; k < 3; ++k) pixels[i * 3 + k] = (c >> (k * 5) & 31) * 3;
  }
  for (const [a, b] of visualEdges) {
    const start = vertices[a], end = vertices[b];
    const steps = Math.ceil(Math.hypot(end[0] - start[0], end[1] - start[1]) * 2);
    for (let i = 0; i <= steps; ++i) {
      const x = Math.round(start[0] + (end[0] - start[0]) * i / steps);
      const y = Math.round(start[1] + (end[1] - start[1]) * i / steps);
      pixels.set([10, 225, 245], label(x, y) * 3);
    }
  }
  for (const p of vertices) pixels.set([255, 220, 50], label(...p.map(Math.round)) * 3);
  fs.writeFileSync(preview, Buffer.concat([Buffer.from('P6\n1024 1024\n255\n'), pixels]));
}
