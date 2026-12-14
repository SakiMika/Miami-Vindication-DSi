const fs = require('node:fs');
const path = require('node:path');
const {loadModel, packTexture, transformModelPoint} = require('./roster-bdae.cjs');
const {readRig, readClips, skinPose, poseMatrices, lerp} = require('./character-rig.cjs');
const {simplify} = require('./simplify-mesh.cjs');
const {readMap, modelName} = require('./gmap.cjs');

const [assets, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-roster.cjs <original asset directory> <output.bin>');

const names = fs.readdirSync(assets).filter(n => n.endsWith('.bdae')).map(n => n.slice(0, -5));
const sets = [
  names.filter(n => /^(car|boat|bike|heli)_/.test(n) && !n.startsWith('car_env_mat') && !names.includes(n + '_lo')),
  names.filter(n => n.startsWith('char_') && !/^char_(main_character|alligator|cutscenes_|pedestrians_)/.test(n)),
];
const extraPeople = [
  ['char_civ_oldman', 'char_pedestrians_male'],
  ['char_cubangang_3', 'char_pedestrians_male'],
  ['char_newcubancitizen', 'char_pedestrians_male'],
];
const humanAnim = readClips(loadModel(assets, 'anim_ingame').b);
const gatorAnim = readClips(loadModel(assets, 'anim_alligator').b);

function poses(rig, animations, name, count, loop, moveRoot = false) {
  const clip = animations.clips.get(name);
  if (!clip) throw new Error('Missing animation ' + name);
  const root = t => animations.pose(t).get('Bip01-node')?.translation ?? [0, 0, 0];
  const start = root(clip.start), end = root(clip.end - 1);
  return Array.from({length: count}, (_, frame) => {
    const t = count === 1 ? 0 : frame / (count - Number(!loop));
    const drift = !moveRoot ? [0, 0, 0] : lerp(start, end, t);
    drift[2] = 0;
    return skinPose(rig, animations.pose(clip.start + t * (clip.end - clip.start - 1)), drift);
  });
}

const fixed = cm => Math.round(cm * 4096 / 3200);
const ds = p => [p[0], p[2], p[1]];
const minus = (a, b) => a.map((x, i) => x - b[i]);
const bounds = points => [0, 1, 2].map(axis => {
  const v = points.map(p => p[axis]);
  return [Math.min(...v), Math.max(...v)];
});
const isWoman = name => /amelia|betty|bucketbertha|civ_woman|civ_trash_1|girl|hoochie|monique|tammie/.test(name);

function actor(name, file, gator = false) {
  const model = loadModel(assets, file);
  const mesh = (file === name ? model.meshes[0] : model.meshes.find(m => m.name === name));
  const rig = readRig(model.b, mesh.index, mesh.index);
  const points = rig.points.map(v => v.position);
  const base = skinPose(rig, new Map());
  const kind = gator ? 6 : 5;
  const anim = gator ? gatorAnim : humanAnim;
  const swat = name === 'char_swat';
  const officer = swat || name === 'char_fat_cop' || name === 'char_skinny_cop';
  const gender = isWoman(name) ? 'female' : 'male';
  const motion = (clip, count, loop = false, drift = false) => poses(rig, anim, clip, count, loop, drift);
  const frames = gator ? [
    ...motion('fl__alligator__swim', 12, true, true),
    ...motion('fl__alligator__swim_idle', 6, true),
    ...motion('fo__alligator__attack_01', 8),
    ...motion('fl__alligator__walk', 8, true, true),
  ] : [
    ...motion('ml__civilian_' + gender + '__walk', 16, true, true),
    ...motion('fo__player__melee_flinch_01', 7),
    ...motion('fo__player__melee_flinch_01_return', 5),
    ...motion('ml__civilian_' + gender + '__idle', 1),
  ];
  let grip = [0, 0, 0];
  let rifleGrip;
  if (officer) {
    const hand = rig.nodes.findIndex(node => node.name === 'r_h_weapon-node');
    if (hand < 0) throw new Error('Missing police handgun socket ' + name);
    const addAim = clipName => {
      const clip = anim.clips.get(clipName);
      if (!clip) throw new Error('Missing aiming clip ' + clipName);
      const aim = anim.pose(clip.start);
      const drift = aim.get('Bip01-node').translation.map((v, i) => i === 2 ? 0 : v);
      const matrices = poseMatrices(rig, aim, drift);
      frames.push(skinPose(rig, aim, drift, matrices));
      return ds(matrices[hand].slice(12, 15));
    };
    grip = addAim('wo__player__handgun9pts_front');
    frames.push(...motion('fo__player__car_exit_low_left', 6, false, true));
    frames.push(...motion('fo__player__idle_to_dead_01', 8, false, true));
    if (swat) {
      rifleGrip = addAim('wo__player__rifle9pts_front');
      const acquire = humanAnim.clips.get('fl__player__jumpdown_idle');
      if (!acquire) throw new Error('Missing SWAT descent animation');
      // Keep the right-hand socket on the rope that the runtime places at 190 cm.
      for (let i = 0; i < 8; ++i) {
        const frame = humanAnim.pose(acquire.start + i * (acquire.end - acquire.start - 1) / 8);
        const grip = poseMatrices(rig, frame, [0, 0, 0])[hand].slice(12, 15);
        grip[2] -= 190;
        frames.push(skinPose(rig, frame, grip));
      }
      frames.push(...motion('fo__player__jumpdown_land', 6, false, true));
    }
  }
  if (frames.flat().some(p => p.some(v => !Number.isFinite(v) || Math.abs(v) > 950))) {
    throw new Error('Invalid skinned pose');
  }
  const convert = (animation, pivotHeight = 0) => animation.map(pose => pose.map(p => ds([p[0], p[1], p[2] - pivotHeight])));
  const geom = model.meshData(mesh);
  const body = {...geom, points, pivot: [0, 0, 0], axis: 0, frames: convert(frames), limit: gator ? 150 : 112, low: gator ? 82 : 65};
  const parts = [body];
  if (!gator) {
    const seat = motion('fl__player__car_seated_idle_low', 1)[0];
    const indices = [];
    for (let i = 0; i < rig.indices.length; i += 3) {
      const face = rig.indices.slice(i, i + 3);
      if (face.every(j => seat[j][2] >= 38)) indices.push(...face);
    }
    if (indices.length) parts.push({...geom, points: seat, indices, pivot: [0, 0, 0], axis: 5,
      frames: convert([seat.map(([x, y, z]) => [x, y, z - 49])]), limit: 36, low: 28});
  }
  const extent = Math.max(...bounds(base).map(([a,b]) => Math.max(Math.abs(a), Math.abs(b))));
  return {name, kind, parts, seat: grip, rifleGrip, extent, female: !gator && isWoman(name)};
}

function vehicle(file) {
  const model = loadModel(assets, file);
  const kind = file.startsWith('car_') ? 0 : file.startsWith('bike_') ? 1 :
    file.startsWith('boat_') ? 2 : file.startsWith('heli_') ? 3 : 4;
  const meshes = new Map(model.meshes.map(m => [m.id, m]));
  const bodyId = model.meshes.find(m => m.name === 'car_body') ?? model.meshes[0];
  const bodyNode = model.nodes.findIndex(n => n.reference && /^car_body-node(_PIVOT)?$/.test(n.name));
  const body = model.meshData(bodyId);
  const bodyWorld = body.points.map(p => transformModelPoint(model, bodyNode, p));
  const bodyBounds = bounds(bodyWorld);
  const centerX = kind === 4 ? (bodyBounds[0][0] + bodyBounds[0][1]) / 2 : 0;
  const centerY = kind >= 2 ? (bodyBounds[1][0] + bodyBounds[1][1]) / 2 : 0;
  const nodeCenter = label => {
    const index = model.nodes.findIndex(n => n.name === label);
    return index >= 0 ? transformModelPoint(model, index, [0, 0, 0]) : null;
  };
  const waterLine = nodeCenter('dummy_p_water_boat_00-node')?.[2] ?? 0;
  const origin = [centerX, centerY, kind === 2 ? waterLine : kind >= 3 ? bodyBounds[2][0] : 0];
  const seat = minus(nodeCenter('player_sitting_position_00-node') ?? [0, 0, 76], origin);
  const parts = [{...body, pivot: [0, 0, 0], axis: 0, points: bodyWorld,
    frames: [bodyWorld.map(p => ds(minus(p, origin)))], limit: kind === 1 ? 145 : 138, low: 79}];
  model.nodes.forEach((node, i) => {
    if (!node.reference) return;
    const mesh = meshes.get(node.reference);
    if (!mesh || mesh === bodyId) return;
    const isWheel = kind <= 1 && /^wheel_/.test(node.name);
    const isRotor = kind === 3 && /^Helis_0[01]-/.test(node.name);
    const isPropeller = kind === 2 && /^propellor-/.test(node.name);
    if (!(isWheel || isRotor || isPropeller)) return;
    const part = model.meshData(mesh);
    const bodyPivot = transformModelPoint(model, i, [0, 0, 0]);
    const axis = isWheel ? node.name.includes('front') ? 2 : 1 : isRotor && node.name.includes('00') ? 3 : 4;
    const otherSide = isWheel && /right|left/.test(node.name) && /right|left/.test(mesh.name) &&
      node.name.includes('right') !== mesh.name.includes('right');
    const points = part.points.map(p => {
      const local = otherSide ? [-p[0], p[1], p[2]] : p;
      return ds(minus(transformModelPoint(model, i, local), bodyPivot));
    });
    parts.push({...part, points, frames: [points], pivot: ds(minus(bodyPivot, origin)), axis,
      limit: isWheel ? 36 : isPropeller ? 54 : 38, low: isWheel ? 18 : isPropeller ? 28 : 19});
  });
  if ((kind === 0 && parts.length !== 5) || ((kind === 1 || kind === 3) && parts.length !== 3)) {
    throw new Error('Vehicle is missing wheels or rotors');
  }
  const extent = Math.max(...bodyWorld.map(p => Math.hypot(...minus(p, origin))));
  return {name: file.replace(/_lo$/, ''), kind, parts, seat: [seat[0], -seat[1], seat[2]], extent};
}

function pickupWeapon(file) {
  const model = loadModel(assets, file);
  const meshes = model.meshes.map(mesh => {
    const part = model.meshData(mesh);
    const node = model.nodes.findIndex(n => n.reference === mesh.id);
    return {...part, points: part.points.map(p => transformModelPoint(model, node, p))};
  });
  const box = bounds(meshes.flatMap(mesh => mesh.points));
  const origin = box.map(([min, max]) => (max + min) / 2);
  const extent = Math.max(...box.map(([min, max]) => (max - min) / 2));
  const parts = meshes.map(part => ({
    ...part, pivot: [0, 0, 0], axis: 0, frames: [part.points.map(point => ds(minus(point, origin)))],
    limit: meshes.length > 1 ? 31 : 70, low: meshes.length > 1 ? 19 : 40,
  }));
  // The packed geometry is centered for pickups. Keep its source offset from the hand socket too.
  return {name: file, kind: 7, parts, seat: ds(origin), extent};
}

function limitFaces(part, target) {
  if (part.indices.length / 3 <= target) {
    return Array.from({length: part.indices.length / 3}, (_, i) =>
      part.indices.slice(i * 3, i * 3 + 3).map(source => ({source, rep: source})));
  }
  const box = bounds(part.points);
  const extent = Math.max(...box.map(([a,b]) => b - a));
  const movingPart = part.axis > 0 && part.axis < 5;
  return simplify(part.points, part.indices, target, Math.max(14, extent * (movingPart ? .8 : .48)), movingPart ? .33 : .7);
}

function encodeAsset(item) {
  const tex = packTexture(assets, item.parts);
  const header = Buffer.alloc(item.rifleGrip ? 20 : 14);
  header.write(item.rifleGrip ? 'RMD2' : 'RMD1');
  header[4] = item.parts.length;
  header[5] = item.parts[0].frames.length;
  item.seat.forEach((v, i) => header.writeInt16LE(Math.round(v), 6 + 2 * i));
  header.writeUInt16LE(Math.max(40, Math.ceil(item.extent)), 12);
  if (item.rifleGrip) item.rifleGrip.forEach((v, i) => header.writeInt16LE(Math.round(v), 14 + 2 * i));
  const encodePart = part => {
    const meta = Buffer.alloc(8);
    meta[0] = part.axis;
    meta[1] = part.frames.length;
    part.pivot.forEach((v, i) => meta.writeInt16LE(fixed(v), 2 + i * 2));
    const levels = [part.limit, part.low].map(limit => {
      const faces = limitFaces(part, limit);
      const corners = faces.flat();
      const buffer = Buffer.alloc(2 + corners.length * (4 + 6 * part.frames.length));
      buffer.writeUInt16LE(faces.length);
      let offset = 2;
      const write = x => { buffer.writeInt16LE(x, offset); offset += 2; };
      for (const {source} of corners) part.uv[source].forEach(write);
      for (const pose of part.frames) for (const {rep} of corners) pose[rep].map(fixed).forEach(write);
      return buffer;
    });
    return [meta, ...levels];
  };
  return Buffer.concat([header, ...tex, ...item.parts.flatMap(encodePart)]);
}

const inputs = [
  ...sets[0].map(n => [n, () => vehicle(n)]),
  ['metro_mover_00_00', () => vehicle('metro_mover_00_00')],
  ...sets[1].map(n => [n, () => actor(n, n)]),
  ...extraPeople.map(([n, f]) => [n, () => actor(n, f)]),
  ['char_alligator', () => actor('char_alligator', 'char_alligator', true)],
  ...[...new Set(readMap(assets, 'collectibles.gmap').filter(r => /Weapon_\d+$/.test(r.name)).map(modelName))]
    .map(n => [n, () => pickupWeapon(n)]),
];
const table = Buffer.alloc(8 + inputs.length * 40);
table.write('MRB1');
table.writeUInt16LE(inputs.length, 4);
const packed = [table];
let position = table.length;
inputs.forEach(([name, build], i) => {
  try {
    const item = build();
    const data = encodeAsset(item);
    const at = 8 + i * 40;
    table.writeUInt32LE(position, at);
    table.writeUInt32LE(data.length, at + 4);
    table[at + 8] = item.kind;
    table[at + 9] = Number(Boolean(item.female));
    table.write(item.name, at + 10, 29);
    packed.push(data);
    position += data.length;
    console.log(item.name, item.kind, item.parts.length, data.length);
  } catch (error) {
    throw new Error(name + ': ' + error.message, {cause: error});
  }
});
fs.writeFileSync(output, Buffer.concat(packed));
