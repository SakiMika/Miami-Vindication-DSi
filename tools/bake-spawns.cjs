const fs = require('node:fs');
const {readMap, modelName} = require('./gmap.cjs');
const {localPoint} = require('./world-origin.cjs');

const [assets, models, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-spawns.cjs <original assets> <models.bin> <spawns.bin>');

const bank = fs.readFileSync(models);
if (bank.toString('ascii', 0, 4) !== 'MRB1') throw new Error('Invalid roster');
const modelIds = new Map();
for (let i = 0; i < bank.readUInt16LE(4); ++i) {
  const at = 8 + i * 40;
  const name = bank.toString('ascii', at + 10, at + 40).split('\0', 1)[0];
  modelIds.set(name, i);
}

const metatypes = readMap(assets, 'metatypes.gmap');
const city = readMap(assets, 'sidemission.gmap');
const pools = [];
const poolTable = new Map();
const is = (n, prefix) => n.startsWith(prefix);
const xyz = (data, at) => localPoint(...[0, 4, 8].map(offset => data.readInt32LE(at + offset)));
function poolAt(record, allowed) {
  const {data, name} = record;
  const count = data.readUInt32LE(60), offset = 64;
  if (!count || count > 40 || offset + count * 4 > data.length) throw new Error('Invalid model pool: ' + name);
  const entries = [];
  for (let i = 0; i < count; ++i) {
    const type = metatypes[data.readUInt32LE(offset + i * 4)];
    if (!type || !allowed.includes(type.type)) throw new Error('Unexpected metatype: ' + name);
    const name = modelName(type).replace(/^char_northcuban([12])$/, 'char_northcuban_$1');
    const asset = modelIds.get(name);
    if (!Number.isInteger(asset)) throw new Error('Missing roster model ' + name + ' on ' + record.name);
    entries.push(asset);
  }
  const key = entries.join(',');
  if (!poolTable.has(key)) {
    poolTable.set(key, pools.length);
    pools.push(...entries);
  }
  return {start: poolTable.get(key), size: entries.length};
}

const items = readMap(assets, 'collectibles.gmap')
  .filter(r => r.type === 24 && (/^HealthCrate_\d+$/.test(r.name) || /Weapon_\d+$/.test(r.name)))
  .map(r => {
    const {data} = r;
    const position = xyz(data, 28 + data.readUInt32LE(16));
    const health = is(r.name, 'HealthCrate'), id = health ? 255 : modelIds.get(modelName(r));
    const amount = data.readUInt32LE(data.length - 8), milliseconds = data.readUInt32LE(data.length - 4);
    if (id === undefined || !amount || amount > 1000 || milliseconds < 1000 || milliseconds > 180000) {
      throw new Error('Invalid collectible ' + r.name);
    }
    const b = Buffer.alloc(20);
    b.writeInt32LE(position[0], 0);
    b.writeInt32LE(position[1], 4);
    b.writeInt16LE(position[2], 8);
    b.writeUInt16LE(r.id, 10);
    b.writeUInt16LE(Math.round(milliseconds * 60 / 1000), 12);
    b.writeUInt16LE(amount, 14);
    b[16] = id;
    return b;
  });

const pointKind = name => is(name, 'SpawnParked') ? 0 : is(name, 'SpawnBoat_') ? 1 : is(name, 'SpawnRoadBlock') ? 2 : -1;
const points = city.filter(r => r.type === 12 && pointKind(r.name) >= 0).map(r => {
  const position = xyz(r.data, 28), originalYaw = r.data.readInt32LE(48);
  if (Math.abs(originalYaw) > 360) throw new Error('Invalid rotation: ' + r.name);
  const pool = poolAt(r, [3, 4, 5, 6]);
  const b = Buffer.alloc(20);
  b.writeInt32LE(position[0], 0);
  b.writeInt32LE(position[1], 4);
  b.writeInt16LE(position[2], 8);
  // Original rotations are Z-up around a mesh with its nose towards -Y.
  const yaw = ((360 + 180 - originalYaw) % 360 + 360) % 360;
  b.writeInt16LE(yaw, 10);
  b.writeUInt16LE(r.id, 12);
  b.writeUInt16LE(pool.start, 14);
  b[16] = pool.size;
  b[17] = pointKind(r.name);
  return b;
});

const zoneKind = name => is(name, 'SpawnZoneCar') ? 0 : is(name, 'SpawnZonePed') ? 1 :
  is(name, 'SpawnZoneAlligator') ? 2 : is(name, 'SpawnZoneBoat') ? 3 : -1;
const zones = city.filter(r => r.type === 13 && zoneKind(r.name) >= 0).map(r => {
  const kind = zoneKind(r.name);
  const pool = poolAt(r, kind === 0 ? [3, 4] : kind === 3 ? [5] : [8]);
  const max = xyz(r.data, r.data.length - 24), min = xyz(r.data, r.data.length - 12);
  if (min.some((value, axis) => value >= max[axis])) throw new Error('Invalid spawn volume: ' + r.name);
  const b = Buffer.alloc(28);
  [min[0], min[1], max[0], max[1]].forEach((v, i) => b.writeInt32LE(v, i * 4));
  b.writeInt16LE(min[2], 16);
  b.writeInt16LE(max[2], 18);
  b.writeUInt16LE(r.id, 20);
  b.writeUInt16LE(pool.start, 22);
  b[24] = pool.size;
  b[25] = kind;
  return b;
});

const header = Buffer.alloc(12);
header.write('MSP1');
[items.length, points.length, zones.length, pools.length].forEach((n, i) => header.writeUInt16LE(n, 4 + i * 2));
fs.writeFileSync(output, Buffer.concat([header, ...items, ...points, ...zones, Buffer.from(pools)]));
console.log(`${items.length} collectibles, ${points.length} vehicle markers, ${zones.length} original volumes, ${poolTable.size} model pools`);
