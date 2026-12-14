const fs = require('node:fs');
const {bres} = require('./bdae-source.cjs');
const {readMip, colors555} = require('./city-textures.cjs');
const {simplify} = require('./simplify-mesh.cjs');

const [modelPath, animationPath, texturePath, outputPath] = process.argv.slice(2);
if (!outputPath) {
  console.error('Usage: node tools/bake-avatar.cjs <character.bdae> <animations.bdae> <diffuse.tga> <output.bin>');
  process.exit(1);
}

const {readRig, readClips, poseMatrices, skinPose, lerp, subtract} = require('./character-rig.cjs');

const model = fs.readFileSync(modelPath);
const rig = readRig(bres(model));
const animations = readClips(bres(fs.readFileSync(animationPath)));
const bind = skinPose(rig, new Map());
if (bind.some((point, i) => Math.hypot(...subtract(point, rig.points[i].position)) > 7)) {
  throw new Error('Inverse-bind matrices do not match the character');
}

const atlasSize = 512, cropSize = 128, origin = atlasSize - cropSize;
const original = readMip(texturePath, atlasSize, atlasSize);
const crop = new Int32Array(cropSize * cropSize);
for (let y = 0; y < cropSize; ++y) {
  const at = (origin + y) * atlasSize + origin;
  crop.set(original.subarray(at, at + cropSize), y * cropSize);
}
if (rig.points.some(point => point.uv.some(v => v * atlasSize < origin || v > 1))) {
  throw new Error('Diffuse atlas crop does not cover the character UVs');
}
const {palette, indices, hasAlpha} = colors555(crop);
const clips = [
  ...['idle', 'walk', 'run', 'backwalk', 'backrun'].map(name =>
    ({names: ['ml__player__' + name], travel: name !== 'idle'})),
  {names: ['fo__player__melee_hit_01', 'fo__player__melee_hit_01_return'], action: true},
  {names: ['fo__player__jump_run'], action: true, jump: true},
  {names: ['fl__player__swim_idle'], depth: 150},
  {names: ['fl__player__swim'], depth: 121, travel: true},
  {names: ['fo__player__climb_from_water'], depth: 136, rise: 22, action: true},
  {names: ['fl__player__boat_seated_idle']},
  {names: ['bo__player__bike_dirt_idle'], still: true},
  {names: ['fl__player__bike_dirt_reverse']},
  ...['gun_1handed_reload', 'gun_rifle_reload', 'gun_rifle_hi_reload', 'gun_flame_thrower_reload', 'gun_bazooka_reload']
    .map(name => ({names: ['so__player__' + name], action: true, grip: true})),
  {names: ['wo__player__grenade_throw_front'], action: true, grip: true},
];
const aimClip = animations.clips.get('wo__player__handgun9pts_front');
if (!aimClip) throw new Error('Missing original aim pose');
const aim = animations.pose(aimClip.start);
const aimRoot = aim.get('Bip01-node').translation;
const aimDrift = [aimRoot[0], aimRoot[1], 0];
const aimPoints = skinPose(rig, aim, aimDrift);
const handNode = rig.nodes.findIndex(node => node.name === 'r_h_weapon-node');
if (handNode < 0) throw new Error('Missing right-hand weapon socket');
const aimHand = poseMatrices(rig, aim, aimDrift)[handNode];
const positionScale = 4096 / 3200;
const aimGrip = aimPoints[429].map((value, axis) => value + [0, -7, 3][axis] / positionScale);
const gripOffset = subtract(aimGrip, aimHand.slice(12, 15));
const actionGrips = [];

function bakeGrip(hand) {
  // Convert the animated weapon socket relative to its existing aim alignment.
  const axes = [0, 2, 1];
  const rotation = (row, col) => [0, 4, 8].reduce((sum, axis) =>
    sum + hand[axis + row] * aimHand[axis + col], 0);
  const matrix = axes.flatMap(col => axes.map(row => Math.round(rotation(row, col) * 4096)));
  for (const row of axes) {
    const position = gripOffset.reduce((sum, value, col) => sum + rotation(row, col) * value, hand[12 + row]);
    matrix.push(Math.round(position * positionScale));
  }
  const data = Buffer.alloc(24);
  matrix.forEach((value, i) => data.writeInt16LE(value, 2 * i));
  return data;
}

const header = Buffer.alloc(24 + 8 * clips.length);
header.write('MVAA');
[rig.points.length, clips.length, cropSize, cropSize, atlasSize, atlasSize, origin, origin]
  .forEach((v, i) => header.writeUInt16LE(v, 4 + 2 * i));
header.writeUInt16LE(Number(hasAlpha), 20);
const baked = [];
clips.forEach(({names: clipNames, action = false, travel: moves = false, jump = false, still = false,
                grip = false, depth = 0, rise = 0}, index) => {
  const parts = clipNames.map(name => {
    const clip = animations.clips.get(name);
    if (!clip || clip.end < clip.start || (!still && clip.end === clip.start)) {
      throw new Error('Missing source clip ' + name);
    }
    return clip;
  });
  const duration = still ? 1000 : parts.reduce((total, clip) => total + clip.end - clip.start, 0);
  const frames = still ? 1 : Math.round(duration * 30 / 1000) + Number(action);
  const root = time => animations.pose(time).get('Bip01-node').translation;
  const first = root(parts[0].start), last = root(parts.at(-1).end - Number(action || depth > 0));
  const travel = moves ? Math.abs(last[1] - first[1]) : 0;
  const data = Buffer.alloc(frames * rig.points.length * 6);
  let at = 0;
  for (let i = 0; i < frames; ++i) {
    const t = i / (frames - Number(action));
    let time = Math.min(t * duration, duration - 1);
    for (const clip of parts) {
      if (time < clip.end - clip.start) {
        time += clip.start;
        break;
      }
      time -= clip.end - clip.start;
    }
    const pose = animations.pose(still ? parts[0].start : time);
    const drift = lerp(first, last, t);
    // The runtime handles jump height. Keep the source pose and leg motion.
    drift[2] = jump ? root(time)[2] - first[2] : depth + rise * t;
    const matrices = poseMatrices(rig, pose, drift);
    if (grip) actionGrips.push(bakeGrip(matrices[handNode]));
    for (const [x, y, z] of skinPose(rig, pose, drift, matrices)) {
      if (![x, y, z].every(n => Number.isFinite(n) && Math.abs(n) <= 300)) throw new Error('Invalid pose');
      for (const value of [x, z, y]) {
        data.writeInt16LE(Math.round(value * 4096 / 3200), at);
        at += 2;
      }
    }
  }
  header.writeUInt16LE(frames, 24 + 8 * index);
  header.writeUInt16LE(duration, 26 + 8 * index);
  header.writeUInt32LE(Math.round(travel * 256), 28 + 8 * index);
  console.log(`${clipNames.join(" + ")}: ${frames} poses, ${duration} ms, ${travel.toFixed(1)} cm per cycle`);
  baked.push(data);
});
const reduced = simplify(rig.points.map(p => p.position), rig.indices, 345, 24);
const lod = Buffer.alloc(2 + 12 * reduced.length);
lod.writeUInt16LE(reduced.length);
reduced.flat().forEach(({source, rep}, i) => {
  lod.writeUInt16LE(source, 2 + 4 * i);
  lod.writeUInt16LE(rep, 4 + 4 * i);
});
console.log(`Character LOD: ${reduced.length} body triangles`);
function bakeAim(name) {
  const clip = animations.clips.get('wo__player__' + name);
  if (!clip) throw new Error('Missing aim pose ' + name);
  const pose = animations.pose(clip.start);
  const drift = pose.get('Bip01-node').translation.map((n, i) => i === 2 ? 0 : n);
  const matrices = poseMatrices(rig, pose, drift);
  const data = Buffer.alloc(rig.points.length * 6);
  skinPose(rig, pose, drift, matrices).forEach(([x, y, z], i) => {
    [x, z, y].forEach((n, j) => data.writeInt16LE(Math.round(n * positionScale), i * 6 + j * 2));
  });
  return [data, bakeGrip(matrices[handNode])];
}
const guns = ['handgun9pts', 'rifle9pts', 'rifle_hi_9pts'];
const aims = [...guns, 'flame_thrower', 'grenade_aim'].flatMap(name => bakeAim(name + '_front'));
const raisedAims = guns.flatMap(name => bakeAim(name + '_up'));
fs.writeFileSync(outputPath, Buffer.concat([header, palette, indices, ...baked, lod, ...aims, ...raisedAims, ...actionGrips]));
