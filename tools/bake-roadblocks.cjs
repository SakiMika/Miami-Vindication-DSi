const fs = require('node:fs');
const path = require('node:path');
const {readMap} = require('./gmap.cjs');
const {localPoint} = require('./world-origin.cjs');
const {roadCollision} = require('./road-collision.cjs');

const [assets, city, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-roadblocks.cjs <original assets> <packed city> <output>');
const roads = fs.readFileSync(path.join(city, 'roads.bin'));
if (roads.toString('ascii', 0, 4) !== 'MRD1') throw new Error('Unsupported lane graph');
const count = roads.readUInt16LE(4), links = roads.readUInt16LE(6);
const nodes = Array.from({length: count}, (_, i) => {
  const at = 8 + 12 * i;
  return {x: roads.readInt32LE(at), y: roads.readInt32LE(at + 4), z: roads.readInt16LE(at + 8),
    first: roads.readUInt16LE(at + 10)};
});
const end = i => nodes[i + 1]?.first ?? links;
const deg = rad => ((Math.round(rad * 180 / Math.PI) % 360) + 360) % 360;
const angle = heading => heading * Math.PI / 180;
const sq = n => n * n;
const dist = (a, b) => sq(a.x - b.x) + sq(a.y - b.y);
const sites = readMap(assets, 'sidemission.gmap').filter(r => r.type === 12 && r.name.startsWith('SpawnRoadBlock_'))
  .map(r => {
    const [x, y, z] = localPoint(...[28, 32, 36].map(at => r.data.readInt32LE(at)));
    return {x, y, z, yaw: deg(Math.PI - angle(r.data.readInt32LE(48))), source: r.id};
  });
const collision = roadCollision(city);

function fit(spot) {
  const yaw = angle(spot.yaw);
  const z = collision.floor(spot.x, spot.y, spot.z, 120);
  if (z === undefined) return null;
  for (const stride of [-170, 0, 160]) {
    const x = spot.x + stride * Math.sin(yaw), y = spot.y + stride * Math.cos(yaw);
    const floor = collision.floor(x, y, z, 40);
    if (floor === undefined || !collision.clear(x, y, floor, 105)) return null;
  }
  return {...spot, z};
}

function intersects(car, point, padding) {
  const yaw = angle(car.yaw), dx = point.x - car.x, dy = point.y - car.y;
  const front = dx * Math.sin(yaw) + dy * Math.cos(yaw);
  const sideways = dx * Math.cos(yaw) - dy * Math.sin(yaw);
  return dist(car, point) <= sq(270 + padding) && front > -237 - padding && front < 201 + padding &&
         Math.abs(sideways) < 107 + padding;
}

const packed = [];
const retained = new Set();
for (let i = 0; i < nodes.length; ++i) {
  const origin = nodes[i];
  for (let lane = origin.first; lane < end(i); ++lane) {
    const at = 8 + count * 12 + lane * 4;
    const junction = roads.readUInt16LE(at);
    const width = roads.readUInt16LE(at + 2), destination = nodes[junction];
    if (end(junction) - destination.first < 3) continue;
    const dx = destination.x - origin.x, dy = destination.y - origin.y, length = Math.hypot(dx, dy);
    if (length < 620) continue;
    const sx = dx / length, sy = dy / length;
    const point = (along, side, yaw, source = 0xffff) => ({
      x: Math.round(origin.x + sx * along + sy * side),
      y: Math.round(origin.y + sy * along - sx * side),
      z: origin.z + (destination.z - origin.z) * along / length, yaw, source,
    });
    const along = p => (p.x - origin.x) * sx + (p.y - origin.y) * sy;
    const lateral = p => (p.x - origin.x) * sy - (p.y - origin.y) * sx;
    const covers = (cars, side) => cars.some(car => intersects(car, point(along(car), side, 0), 95));
    const canPair = (a, b) => a && b && dist(a, b) >= sq(365) && Math.abs(a.z - b.z) < 45 &&
                            Math.abs(along(a) - along(b)) < 1350 && covers([a, b], width) &&
                            covers([a, b], -width);
    const nearby = sites.filter(p => dist(p, destination) < sq(1650) && along(p) > 175 &&
      along(p) < length + 105 && Math.abs(lateral(p)) <= width + 340).map(fit).filter(Boolean);
    let pair;
    for (let first = 0; first < nearby.length && !pair; ++first) {
      for (let second = first + 1; second < nearby.length; ++second) {
        if (canPair(nearby[first], nearby[second])) { pair = [nearby[first], nearby[second]]; break; }
      }
    }
    if (!pair) {
      const heading = Math.atan2(sx, sy);
      const side = Math.min(270, Math.max(172, width));
      for (const original of nearby) {
        const opposite = lateral(original) > 0 ? -1 : 1;
        for (const delta of [-320, 320, -460, 460]) {
          const distance = along(original) + delta;
          if (distance < 210 || distance > length - 140) continue;
          const pad = fit(point(distance, opposite * side, deg(heading - opposite * .58)));
          if (canPair(original, pad)) { pair = [original, pad]; break; }
        }
        if (pair) break;
      }
      // A staggered pair at the approach keeps the intersection itself clear of initial placement.
      for (const depth of [510, 640, 365, 790]) {
        if (pair) break;
        const center = length - depth;
        if (center < 230) continue;
        const a = fit(point(center - 125, side, deg(heading - .58)));
        const b = fit(point(center + 125, -side, deg(heading + .58)));
        if (canPair(a, b)) { pair = [a, b]; break; }
      }
    }
    if (!pair) continue;
    const row = Buffer.alloc(32);
    pair.forEach((p, j) => {
      if (p.source !== 0xffff) retained.add(p.source);
      row.writeInt32LE(p.x, j * 12);
      row.writeInt32LE(p.y, j * 12 + 4);
      row.writeInt16LE(Math.round(p.z), j * 12 + 8);
      row.writeInt16LE(p.yaw, j * 12 + 10);
      row.writeUInt16LE(p.source, 28 + j * 2);
    });
    row.writeUInt16LE(lane, 24);
    row.writeUInt16LE(junction, 26);
    packed.push(row);
  }
}
if (!packed.length || packed.length > 4096) throw new Error('Unexpected number of roadblock layouts');
const header = Buffer.alloc(8);
header.write('MRK1');
header.writeUInt16LE(packed.length, 4);
fs.writeFileSync(output, Buffer.concat([header, ...packed]));
console.log(`${packed.length} collision-checked intersection approaches, ${retained.size}/${sites.length} original roadblock markers retained`);
