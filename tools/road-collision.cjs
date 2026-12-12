const fs = require('node:fs');
const path = require('node:path');

function roadCollision(dir) {
  const index = fs.readFileSync(path.join(dir, 'world.idx'));
  const data = fs.readFileSync(path.join(dir, 'near.bin'));
  const west = index.readInt32LE(4), south = index.readInt32LE(8);
  const columns = index.readUInt16LE(12), rows = index.readUInt16LE(14), side = index.readUInt16LE(16);
  const tiles = new Map();

  function sector(col, row) {
    if (col < 0 || row < 0 || col >= columns || row >= rows) return [];
    const id = row * columns + col;
    if (tiles.has(id)) return tiles.get(id);
    const ref = 32 + 24 * id, start = index.readUInt32LE(ref);
    const packed = [];
    if (index.readUInt32LE(ref + 4)) {
      const x = west + col * side, y = south + row * side;
      for (let i = 0; i < data.readUInt16LE(start + 6); ++i) {
        const tile = start + 16 + i * 24;
        const begin = start + data.readUInt32LE(tile + 4);
        const count = data.readUInt16LE(tile + 10);
        if (!count) continue;
        const faces = [];
        for (let j = 0; j < count; ++j) {
          const at = begin + 20 * j;
          const p = Array.from({length: 9}, (_, k) => data.readInt16LE(at + 2 * k) + [x, y, 0][k % 3]);
          const box = [0, 1, 2].map(k => [Math.min(p[k], p[k + 3], p[k + 6]), Math.max(p[k], p[k + 3], p[k + 6])]);
          faces.push({p, box, flags: data[at + 18]});
        }
        packed.push({faces, left: x + data.readInt16LE(tile + 16), right: x + data.readInt16LE(tile + 18),
          bottom: y + data.readInt16LE(tile + 20), top: y + data.readInt16LE(tile + 22)});
      }
    }
    tiles.set(id, packed);
    return packed;
  }

  function floor(x, y, expected, tolerance = 80) {
    const col = Math.floor((x - west) / side), row = Math.floor((y - south) / side);
    let found, score = tolerance;
    for (const tile of sector(col, row)) {
      if (x < tile.left - 1 || x > tile.right + 1 || y < tile.bottom - 1 || y > tile.top + 1) continue;
      for (const {p, box, flags} of tile.faces) {
        if (!(flags & 1) || x < box[0][0] || x > box[0][1] || y < box[1][0] || y > box[1][1]) continue;
        const a = p[3] - p[0], b = p[4] - p[1], c = p[6] - p[0], d = p[7] - p[1];
        const det = a * d - b * c;
        if (Math.abs(det) < .01) continue;
        const u = ((x - p[0]) * d - (y - p[1]) * c) / det;
        const v = ((y - p[1]) * a - (x - p[0]) * b) / det;
        if (u < -.0001 || v < -.0001 || u + v > 1.0001) continue;
        const z = p[2] + u * (p[5] - p[2]) + v * (p[8] - p[2]);
        const difference = Math.abs(z - expected);
        if (difference < score) { found = z; score = difference; }
      }
    }
    return found;
  }

  function clear(x, y, ground, radius) {
    const waist = ground + 63;
    for (let row = Math.floor((y - radius - south) / side); row <= Math.floor((y + radius - south) / side); ++row) {
      for (let col = Math.floor((x - radius - west) / side); col <= Math.floor((x + radius - west) / side); ++col) {
        for (const tile of sector(col, row)) {
          if (x < tile.left - radius || x > tile.right + radius || y < tile.bottom - radius || y > tile.top + radius) continue;
          for (const {p, box, flags} of tile.faces) {
            if (!(flags & 2) || waist <= box[2][0] || waist >= box[2][1] ||
                x < box[0][0] - radius || x > box[0][1] + radius ||
                y < box[1][0] - radius || y > box[1][1] + radius) continue;
            const ends = [];
            for (let i = 0; i < 9; i += 3) {
              const j = (i + 3) % 9;
              if ((p[i + 2] < waist) === (p[j + 2] < waist)) continue;
              const t = (waist - p[i + 2]) / (p[j + 2] - p[i + 2]);
              ends.push([p[i] + t * (p[j] - p[i]), p[i + 1] + t * (p[j + 1] - p[i + 1])]);
            }
            if (ends.length !== 2) continue;
            const [[a, b], [c, d]] = ends;
            const dx = c - a, dy = d - b, length = dx * dx + dy * dy;
            const t = length ? Math.max(0, Math.min(1, ((x - a) * dx + (y - b) * dy) / length)) : 0;
            if ((x - a - t * dx) ** 2 + (y - b - t * dy) ** 2 < radius ** 2) return false;
          }
        }
      }
    }
    return true;
  }

  return {west, south, height: rows * side / 200, floor, clear};
}

module.exports = {roadCollision};
