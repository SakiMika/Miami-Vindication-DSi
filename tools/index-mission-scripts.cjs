const fs = require('node:fs');
const path = require('node:path');

const [data, output, openingOutput] = process.argv.slice(2);
if (!data || !output || !openingOutput) {
  throw new Error('Expected a Gangstar2 data directory, a script index path, and an opening index path');
}
const read = name => fs.readFileSync(path.join(data, name));

const map = read('Missions.gmap');
const script = read('allscripts_pyarray.bin');
const symbols = new Map();
for (const [, name, value] of read('Common_text.pycst').toString('ascii').matchAll(/^\t(\w+) = 0x([a-f0-9]+)\s+#/gmi)) {
  const key = Number.parseInt(value, 16);
  if (symbols.has(key)) throw new Error('Duplicate text key ' + value);
  symbols.set(key, name);
}

const count = map.readUInt32LE(0);
if (count !== 71 || script.readUInt32LE(0) !== 133) throw new Error('Unexpected Android v1.0.6 mission tables');
const anchors = new Map();
const followingCommands = new Set([0x58, 0x5b, 0x6e, 0xa6]);
for (let offset = 4; offset + 12 <= script.length; ++offset) {
  if (script.readUInt32LE(offset) !== 0x63) continue;
  const row = script.readUInt32LE(offset + 4);
  if (row >= count || !followingCommands.has(script.readUInt32LE(offset + 8))) continue;
  if (anchors.has(row)) throw new Error('Ambiguous script reference for mission row ' + row);
  anchors.set(row, offset);
}
if (anchors.size !== count) throw new Error('Missing mission script references');

// Scan each range once for the opcode that takes a text key as its first argument.
// The next mission anchor limits the scan. It is not the end of a script record.
const byOffset = [...anchors].sort((a, b) => a[1] - b[1]);
const textReferences = new Map();
const rangeEnds = new Map();
for (const [i, [row, start]] of byOffset.entries()) {
  const end = byOffset[i + 1]?.[1] ?? script.length;
  rangeEnds.set(row, end);
  const refs = new Map();
  for (let offset = start; offset + 8 <= end; ++offset) {
    if (script.readUInt32LE(offset) !== 0x65) continue;
    const key = script.readUInt32LE(offset + 4);
    if (symbols.has(key) && !refs.has(key)) refs.set(key, offset);
  }
  textReferences.set(row, refs);
}

const missions = Buffer.alloc(8 * count);
const objectives = [];
let cursor = 4;
let firstMission;
for (let row = 0; row < count; ++row) {
  const goal = map.readUInt32LE(cursor + 8);
  const metadata = cursor + 16 + map.readUInt32LE(cursor + 12);
  const title = map.readUInt32LE(metadata + 20);
  const goalName = symbols.get(goal);
  const prefix = goalName?.slice(0, -5);
  if (!goalName?.endsWith('_GOAL') || symbols.get(title) !== prefix + '_TITLE') {
    throw new Error('Unmatched title and goal keys for mission row ' + row);
  }
  const keys = [goal, ...[...symbols]
    .filter(([, symbol]) => symbol.startsWith(prefix + '_OBJECTIVE_'))
    .map(([key]) => key)
    .sort((a, b) => a - b)];
  if (prefix === 'CH1_M01') {
    if (firstMission) throw new Error('Duplicate first chapter mission');
    firstMission = {row, title, keys};
  }
  missions.writeUInt32LE(anchors.get(row), row * 8);
  missions.writeUInt16LE(objectives.length, row * 8 + 4);
  missions.writeUInt16LE(keys.length, row * 8 + 6);
  for (const key of keys) {
    const entry = Buffer.alloc(8);
    entry.writeUInt32LE(textReferences.get(row).get(key) ?? 0xffffffff);
    entry.writeUInt16LE(key, 4);
    objectives.push(entry);
  }
  cursor = metadata + 28;
}
if (cursor + 2 !== map.length || map.readUInt16LE(cursor) !== 0) throw new Error('Invalid mission map trailer');
if (!firstMission) throw new Error('Missing first chapter mission');

const opening = [];
const openingKind = {dialogue: 0, caption: 1, goal: 2, objective: 3, openingObjective: 4};
const expectedDialogue = new Set([...symbols]
  .filter(([, name]) => /^CH1_M00_TEXT_\d+$/.test(name))
  .map(([key]) => key));
const seenOpening = new Set();
const firstEnd = rangeEnds.get(firstMission.row);
for (let offset = anchors.get(firstMission.row); offset + 32 <= firstEnd; ++offset) {
  if (script.readUInt32LE(offset) !== 0x5d) continue;
  const speakerLength = script.readUInt32LE(offset + 12);
  if (speakerLength > 96 || offset + 32 + speakerLength > firstEnd) continue;
  const speaker = script.subarray(offset + 16, offset + 16 + speakerLength);
  if (!speaker.every(byte => byte >= 32 && byte < 127)) continue;
  const key = script.readUInt32LE(offset + 24 + speakerLength);
  const dialogue = speakerLength && expectedDialogue.has(key);
  const caption = !speakerLength && /^CH1_M00_OBJECTIVE_\d+$/.test(symbols.get(key) ?? '');
  if (!dialogue && !caption) continue;
  if (seenOpening.has(key)) throw new Error('Ambiguous opening text reference ' + key.toString(16));
  seenOpening.add(key);
  opening.push({offset, key, kind: dialogue ? openingKind.dialogue : openingKind.caption});
}
if (!expectedDialogue.size || [...expectedDialogue].some(key => !seenOpening.has(key)) ||
    opening.length !== expectedDialogue.size + 2) throw new Error('Incomplete opening text sequence');

const [goal, ...stages] = firstMission.keys;
const firstRefs = textReferences.get(firstMission.row);
const openingObjectives = [...firstRefs]
  .filter(([key]) => /^CH1_M00_OBJECTIVE_\d+$/.test(symbols.get(key) ?? ''));
if (openingObjectives.length !== 2) throw new Error('Unexpected opening objective references');
for (const [key, offset] of openingObjectives) {
  if (seenOpening.has(key)) throw new Error('Opening objective also appears as a caption');
  opening.push({offset, key, kind: openingKind.openingObjective});
}
opening.sort((a, b) => a.offset - b.offset);

if (!stages.length || stages.some(key => !firstRefs.has(key))) throw new Error('Missing first mission objective order');
stages.sort((a, b) => firstRefs.get(a) - firstRefs.get(b));
opening.push({key: goal, kind: openingKind.goal}, ...stages.map(key => ({key, kind: openingKind.objective})));

// Build a read-only list of original localization keys, preserving script offset order.
const openingIndex = Buffer.alloc(8 + 4 * opening.length);
openingIndex.write('MOP1');
openingIndex.writeUInt16LE(firstMission.title, 4);
openingIndex.writeUInt16LE(opening.length, 6);
for (const [i, {key, kind}] of opening.entries()) {
  openingIndex.writeUInt16LE(key, 8 + 4 * i);
  openingIndex.writeUInt8(kind, 10 + 4 * i);
}

const header = Buffer.alloc(12);
header.write('MSI1');
header.writeUInt32LE(script.length, 4);
header.writeUInt16LE(count, 8);
header.writeUInt16LE(objectives.length, 10);
fs.writeFileSync(output, Buffer.concat([header, missions, ...objectives]));
fs.writeFileSync(openingOutput, openingIndex);
console.log(`Mission script index: ${count} anchors and ${objectives.length} goal and objective keys`);
console.log(`Opening text index: ${opening.length} entries`);
