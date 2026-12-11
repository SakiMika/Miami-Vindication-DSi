const fs = require('node:fs');
const path = require('node:path');
const {bres} = require('./bdae-source.cjs');
const {readRig, readClips, skinPose, lerp} = require('./character-rig.cjs');
const {colors555, readMip} = require('./city-textures.cjs');
const {simplify} = require('./simplify-mesh.cjs');

const [assets, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-crowd.cjs <original asset directory> <output.bin>');
const original = name => bres(fs.readFileSync(path.join(assets, name + '.bdae')));
const atlas = readMip(path.join(assets, 'char_all.tga'), 256, 256);
const anim = readClips(original('anim_ingame'));
const fixed = n => Math.round(n * 4096 / 3200);

function frames(rig, name, count, loop) {
  const clip = anim.clips.get(name);
  if (!clip) throw new Error('Missing source clip ' + name);
  const root = t => anim.pose(t).get('Bip01-node').translation;
  const start = root(clip.start), end = root(clip.end - 1);
  return Array.from({length: count}, (_, i) => {
    const t = count === 1 ? 0 : i / (count - Number(!loop));
    const time = clip.start + t * (clip.end - clip.start - 1);
    const drift = lerp(start, end, t);
    drift[2] = 0;
    return skinPose(rig, anim.pose(time), drift);
  });
}

function model(file, gender, y) {
  const rig = readRig(original(file));
  if (!rig.indices.length || rig.indices.some(i => i >= rig.points.length)) throw new Error('Invalid civilian mesh');
  const crop = new Int32Array(64 * 32);
  for (let row = 0; row < 32; ++row) {
    const at = (y + row) * 256;
    crop.set(atlas.subarray(at, at + 64), row * 64);
  }
  const texture = colors555(crop);
  const uv = rig.points.map(p => [p.uv[0] * 256, p.uv[1] * 256 - y].map((value, axis) =>
    Math.round(Math.max(0, Math.min([64, 32][axis] - 1 / 16, value)) * 16)));
  const poses = [
    ...frames(rig, 'ml__civilian_' + gender + '__walk', 16, true),
    ...frames(rig, 'fo__player__melee_flinch_01', 7, false),
    ...frames(rig, 'fo__player__melee_flinch_01_return', 5, false),
    ...frames(rig, 'ml__civilian_' + gender + '__idle', 1, false),
  ];
  for (const pose of poses) {
    if (pose.some(p => p.some(v => !Number.isFinite(v) || Math.abs(v) > 300))) {
      throw new Error('Invalid civilian pose for ' + file);
    }
  }
  const mesh = rig.points.map(p => p.position);
  const levels = [simplify(mesh, rig.indices, 112, 32), simplify(mesh, rig.indices, 72, 36)];
  const flags = Buffer.alloc(2);
  flags.writeUInt16LE(Number(texture.hasAlpha));
  const pack = (faces, animation) => {
    const corners = faces.flat();
    const b = Buffer.alloc(2 + corners.length * (4 + animation.length * 6));
    b.writeUInt16LE(faces.length);
    let at = 2;
    const write = v => { b.writeInt16LE(v, at); at += 2; };
    for (const {source} of corners) uv[source].forEach(write);
    for (const pose of animation) {
      for (const {rep} of corners) {
        const [x, y, z] = pose[rep];
        [x, z, y].map(fixed).forEach(write);
      }
    }
    return b;
  };
  const seat = frames(rig, 'fl__player__car_seated_idle_low', 1, false)[0];
  const seatIndices = [];
  for (let i = 0; i < rig.indices.length; i += 3) {
    const triangle = rig.indices.slice(i, i + 3);
    if (triangle.every(j => seat[j][2] >= 33)) seatIndices.push(...triangle);
  }
  const driver = simplify(seat, seatIndices, 36, 21);
  const seated = seat.map(([x, y, z]) => [x + 29, y + 23, z + 63]);
  console.log(`${file}: ${levels.map(l => l.length).join('/')} triangles, ${poses.length} poses, ${driver.length} driver triangles`);
  return [flags, texture.palette, texture.indices, ...levels.map(f => pack(f, poses)), pack(driver, [seated])];
}

fs.writeFileSync(output, Buffer.concat([
  Buffer.from('MCP2'),
  ...model('char_civ_man', 'male', 0),
  ...model('char_civ_woman', 'female', 32),
]));
