const fs = require('node:fs');

const [input, output] = process.argv.slice(2);
if (!input || !output) throw new Error('Usage: node tools/bake-mission.cjs <delivery.json> <output.bin>');

const {id, startCheckpoint, pickupCheckpoint, dropoffCheckpoint, secondsPerLeg} =
  JSON.parse(fs.readFileSync(input, 'utf8'));
const checkpoints = [startCheckpoint, pickupCheckpoint, dropoffCheckpoint];
const within = (value, low, high) => Number.isInteger(value) && value >= low && value <= high;
if (!within(id, 1, 65535) || !within(secondsPerLeg, 15, 300) ||
    !checkpoints.every(cp => within(cp, 1, 7)) || new Set(checkpoints).size !== checkpoints.length) {
  throw new Error('Invalid delivery mission');
}

const packed = Buffer.alloc(12);
packed.write('MDL1');
packed.writeUInt16LE(id, 4);
checkpoints.forEach((cp, i) => { packed[6 + i] = cp; });
packed.writeUInt16LE(secondsPerLeg, 10);
fs.writeFileSync(output, packed);
