const fs = require('node:fs');
const {readMap} = require('./gmap.cjs');
const {localPoint} = require('./world-origin.cjs');
const {roadCollision} = require('./road-collision.cjs');

const [assets, city, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-hospital.cjs <original assets> <packed city> <output>');
const records = readMap(assets, 'mainMenu.gmap');
const medic = records.find(r => r.type === 23 && r.name === 'Path_DOWNTOWN_medic_00')?.data;
const ambulance = records.find(r => r.type === 14 && r.name === 'Marker_MML_DOWNTOWN_AMBULANCE_00')?.data;
if (!medic || medic.length < 72 || !ambulance || ambulance.length < 52) throw new Error('Missing Downtown ambulance scene');

const position = (b, at) => localPoint(...[0, 4, 8].map(i => b.readInt32LE(at + i)));
const arrival = position(medic, medic.length - 12);
const firstResponder = position(medic, 28);
const van = position(ambulance, 28);
const bearing = (from, to) => Math.round(Math.atan2(to[0] - from[0], to[1] - from[1]) * 180 / Math.PI);
const scene = [[arrival, bearing(arrival, van)], [firstResponder, bearing(firstResponder, arrival)],
               [van, 180 - ambulance.readInt32LE(48)]];
const collision = roadCollision(city);
const data = Buffer.alloc(4 + scene.length * 12);
data.write('MHP1');
scene.forEach(([[x, y, z], heading], i) => {
  const floor = collision.floor(x, y, z, 39);
  if (!Number.isFinite(floor) || !collision.clear(x, y, floor, 44)) throw new Error('Hospital marker needs a walkable surface');
  const at = 4 + i * 12;
  data.writeInt32LE(x, at);
  data.writeInt32LE(y, at + 4);
  data.writeInt16LE(z, at + 8);
  data.writeInt16LE((heading % 360 + 360) % 360, at + 10);
});
fs.writeFileSync(output, data);
console.log(`Downtown hospital arrival at ${arrival.join(', ')}`);
