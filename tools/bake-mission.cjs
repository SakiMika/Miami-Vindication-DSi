const fs = require('node:fs');

const [input, output] = process.argv.slice(2);
if (!input || !output) throw new Error('Usage: node tools/bake-mission.cjs <campaign.json> <campaign.bin>');

const travel = ['any', 'foot', 'taxi', 'bike', 'boat', 'helicopter'];
const kinds = ['reach', 'board', 'evade'];
const within = (value, low, high) => Number.isInteger(value) && value >= low && value <= high;
const record = value => value && typeof value === 'object' && !Array.isArray(value);
function fields(value, allowed, label) {
  if (!record(value) || Object.keys(value).some(key => !allowed.includes(key))) {
    throw new Error(`Invalid fields in ${label}`);
  }
}

function writeText(buffer, value, offset, capacity, label) {
  if (typeof value !== 'string' || !/^[ -~]+$/.test(value) || !value.trim() || value.length >= capacity) {
    throw new Error(`${label} must be 1–${capacity - 1} ASCII characters`);
  }
  buffer.write(value, offset, 'ascii');
}

function target(value, label) {
  const buffer = Buffer.alloc(16);
  if (value === undefined) return buffer;
  if (record(value) && 'checkpoint' in value) {
    fields(value, ['checkpoint'], label);
    if (!within(value.checkpoint, 1, 7)) throw new Error(`Invalid checkpoint in ${label}`);
    buffer[12] = value.checkpoint;
    return buffer;
  }
  fields(value, ['x', 'y', 'height', 'radius'], label);
  const {x, y, height = 0, radius = 250} = value;
  if (!within(x, -300000, 300000) || !within(y, -300000, 300000) ||
      !within(height, -15000, 25000) || !within(radius, 60, 3500)) {
    throw new Error(`Invalid position in ${label}`);
  }
  buffer.writeInt32LE(x, 0);
  buffer.writeInt32LE(y, 4);
  buffer.writeInt16LE(height, 8);
  buffer.writeUInt16LE(radius, 10);
  return buffer;
}

const data = JSON.parse(fs.readFileSync(input, 'utf8').replace(/^\uFEFF/, ''));
fields(data, ['version', 'missions'], 'campaign');
if (data.version !== 1 || !Array.isArray(data.missions) || !within(data.missions.length, 1, 512)) {
  throw new Error('Expected campaign version 1 with 1–512 missions');
}

const missions = [];
const steps = [];
const ids = new Set();
for (const [i, mission] of data.missions.entries()) {
  const label = `mission ${i + 1}`;
  fields(mission, ['id', 'title', 'start', 'objectives'], label);
  if (!within(mission.id, 1, 65535) || ids.has(mission.id) || mission.start === undefined ||
      !Array.isArray(mission.objectives) || !within(mission.objectives.length, 1, 4096) ||
      steps.length + mission.objectives.length > 4096) {
    throw new Error(`Invalid ID, start or objective count in ${label}`);
  }
  ids.add(mission.id);
  const entry = Buffer.alloc(48);
  entry.writeUInt16LE(mission.id, 0);
  entry.writeUInt16LE(steps.length, 2);
  entry.writeUInt16LE(mission.objectives.length, 4);
  target(mission.start, `${label} start`).copy(entry, 8);
  writeText(entry, mission.title, 24, 24, `${label} title`);
  missions.push(entry);

  for (const [j, objective] of mission.objectives.entries()) {
    const name = `${label}, objective ${j + 1}`;
    fields(objective, ['kind', 'travel', 'target', 'seconds', 'minimumWanted', 'hint'], name);
    const {kind, travel: mode = 'any', seconds = 0, minimumWanted = kind === 'evade' ? 1 : 0} = objective;
    const type = kinds.indexOf(kind), vehicle = travel.indexOf(mode);
    if (type < 0 || vehicle < 0 || !within(seconds, 0, 900) ||
        (kind === 'reach' && objective.target === undefined) ||
        (kind === 'board' && vehicle < travel.indexOf('taxi')) ||
        (kind === 'evade' ? !within(minimumWanted, 1, 5) || objective.target !== undefined || vehicle !== 0 :
          minimumWanted !== 0)) throw new Error(`Invalid objective in ${name}`);
    const step = Buffer.alloc(64);
    target(objective.target, name).copy(step, 0);
    step.writeUInt16LE(seconds, 16);
    step[18] = type;
    step[19] = vehicle;
    step[20] = minimumWanted;
    writeText(step, objective.hint, 24, 40, `${name} hint`);
    steps.push(step);
  }
}
const contents = Buffer.concat([...missions, ...steps]);
let fingerprint = 2166136261;
for (const byte of contents) fingerprint = Math.imul(fingerprint ^ byte, 16777619);
const header = Buffer.alloc(12);
header.write('MCM1');
header.writeUInt16LE(missions.length, 4);
header.writeUInt16LE(steps.length, 6);
header.writeUInt32LE(fingerprint >>> 0, 8);
fs.writeFileSync(output, Buffer.concat([header, contents]));
console.log(`Campaign: ${missions.length} missions and ${steps.length} objectives`);
