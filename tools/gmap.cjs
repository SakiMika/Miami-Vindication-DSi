const fs = require('node:fs');
const path = require('node:path');

function readMap(directory, filename) {
  const data = fs.readFileSync(path.join(directory, filename));
  const count = data.readUInt32LE(0);
  const records = [];
  let position = 4;
  for (let i = 0; i < count; ++i) {
    if (position + 12 > data.length) throw new Error('Truncated map: ' + filename);
    const end = position + 4 + data.readUInt32LE(position);
    const type = data.readUInt32LE(position + 4);
    if (end > data.length || end < position + 8) throw new Error('Invalid size in ' + filename);
    if (type === 0xffffffff) {
      records.push({id: i, type, name: '', data: data.subarray(position + 8, end)});
      position = end;
      continue;
    }
    const length = data.readUInt32LE(position + 8);
    const start = position + 12;
    if (end > data.length || start + length > end) throw new Error('Invalid map record ' + i + ' in ' + filename);
    const name = data.toString('ascii', start, start + length);
    records.push({id: i, type, name, data: data.subarray(start + length, end)});
    position = end;
  }
  if (position !== data.length) throw new Error('Unexpected data at end of ' + filename);
  return records;
}

function modelName(record) {
  const length = record.data.readUInt32LE(16);
  if (length > 96 || 20 + length > record.data.length) throw new Error('Invalid model on ' + record.name);
  return path.basename(record.data.toString('ascii', 20, 20 + length), '.bdae');
}

module.exports = {readMap, modelName};
