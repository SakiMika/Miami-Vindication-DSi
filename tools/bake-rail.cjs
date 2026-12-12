const fs = require('node:fs');
const {readMap} = require('./gmap.cjs');
const {localPoint} = require('./world-origin.cjs');

const [assets, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-rail.cjs <original asset directory> <output.bin>');

const maps = new Map(readMap(assets, 'sidemission.gmap').map(record => [record.name, record]));
const routes = ['Path_metro01', 'Path_metro02'].map(name => {
  const record = maps.get(name);
  if (!record || record.type !== 23) throw new Error('Missing ' + name);
  const {data} = record;
  const words = data.readUInt32LE(56);
  if (words % 3 || words < 6 || words > 600 || 60 + words * 4 > data.length) {
    throw new Error('Unexpected rail point count');
  }
  const route = Buffer.alloc(words * 4);
  for (let i = 0; i < words / 3; ++i) {
    const p = i * 12;
    const xy = localPoint(...[0, 4, 8].map(axis => data.readInt32LE(60 + p + axis)));
    if (Math.abs(xy[0]) > 190000 || Math.abs(xy[1]) > 190000 || xy[2] < 0 || xy[2] > 5000) {
      throw new Error('Invalid rail point');
    }
    xy.forEach((value, axis) => route.writeInt32LE(value, p + axis * 4));
  }
  const count = Buffer.alloc(2);
  count.writeUInt16LE(words / 3);
  return [count, route];
});
fs.writeFileSync(output, Buffer.concat([Buffer.from('MRL1'), ...routes.flat()]));
