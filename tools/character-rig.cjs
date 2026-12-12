const u32 = (b, offset) => b.readUInt32LE(offset);
const floats = (b, offset, count) =>
  Array.from({length: count}, (_, i) => b.readFloatLE(offset + 4 * i));
const string = (b, offset) => offset ? b.toString('utf8', offset, b.indexOf(0, offset)) : '';
const add = (a, b) => a.map((v, i) => v + b[i]);
const subtract = (a, b) => a.map((v, i) => v - b[i]);
const scale = (a, k) => a.map(v => v * k);
const lerp = (a, b, t) => a.map((v, i) => v + t * (b[i] - v));
const dot = (a, b) => a.reduce((sum, v, i) => sum + v * b[i], 0);
const normalize = a => scale(a, 1 / Math.hypot(...a));

function matrixProduct(a, b) {
  return Array.from({length: 16}, (_, i) => {
    const row = i % 4;
    const column = i - row;
    return a[row] * b[column] + a[row + 4] * b[column + 1] +
      a[row + 8] * b[column + 2] + a[row + 12] * b[column + 3];
  });
}

function transformPoint(m, [x, y, z]) {
  return [
    m[0] * x + m[4] * y + m[8] * z + m[12],
    m[1] * x + m[5] * y + m[9] * z + m[13],
    m[2] * x + m[6] * y + m[10] * z + m[14],
  ];
}

function transform(position, rotation, [a, b, c]) {
  // BDAE stores quaternions in the inverse convention relative to the
  // column-vector transform used for the inverse-bind matrices below.
  const [x, y, z, w] = normalize([-rotation[0], -rotation[1], -rotation[2], rotation[3]]);
  return [
    (1 - 2 * y*y - 2 * z*z) * a, 2 * (x*y + z*w) * a, 2 * (x*z - y*w) * a, 0,
    2 * (x*y - z*w) * b, (1 - 2 * x*x - 2 * z*z) * b, 2 * (y*z + x*w) * b, 0,
    2 * (x*z + y*w) * c, 2 * (y*z - x*w) * c, (1 - 2 * x*x - 2 * y*y) * c, 0,
    ...position, 1,
  ];
}

function readRig(b, geometryIndex = 0, controllerIndex = 0) {
  const header = u32(b, 0x20);
  const mesh = u32(b, 0x28) + 16 * geometryIndex;
  const geometry = u32(b, header + 104) + 16 * geometryIndex;
  const primitive = u32(b, geometry + 12);
  const stride = u32(b, u32(b, primitive + 8));
  const controller = u32(b, header + 112) + 12 * controllerIndex;
  const skin = u32(b, controller + 8);
  const scene = u32(b, header + 144);
  const vertexCount = u32(b, mesh) / stride;
  const vertices = u32(b, mesh + 4);
  const jointCount = u32(b, skin + 116);
  const influencesPerVertex = u32(b, skin + 124) / vertexCount;
  if (![32, 36].includes(stride) || !vertexCount || vertexCount > 1000 || jointCount < 16 || jointCount > 32 ||
      u32(b, skin) !== jointCount * 16 ||
      ![2, 4].includes(influencesPerVertex)) {
    throw new Error('Unexpected character skin layout');
  }
  const inverse = u32(b, skin + 4);
  const joints = u32(b, skin + 120);
  const bones = Array.from({length: jointCount}, (_, i) => ({
    name: string(b, u32(b, joints + 4 * i)),
    inverse: floats(b, inverse + 64 * i, 16),
  }));
  const points = Array.from({length: vertexCount}, (_, i) => {
    const vertex = vertices + stride * i;
    const record = u32(b, skin + 128) + 4 * influencesPerVertex * i;
    const weights = floats(b, record + 4, influencesPerVertex - 1);
    weights.push(1 - weights.reduce((sum, w) => sum + w, 0));
    const influences = weights.map((weight, j) => ({joint: b[record + j], weight}))
      .filter(influence => influence.weight > .000001);
    if (influences.some(i => i.joint >= jointCount)) throw new Error('Invalid skin weight');
    return {position: floats(b, vertex, 3), uv: floats(b, vertex + 24, 2), influences};
  });
  const nodes = [];
  function addNodes(count, offset, parent) {
    for (let i = 0; i < count; ++i) {
      const at = offset + 80 * i;
      const node = {
        parent, name: string(b, u32(b, at)), sid: string(b, u32(b, at + 8)),
        translation: floats(b, at + 12, 3), rotation: floats(b, at + 24, 4), scale: floats(b, at + 40, 3),
      };
      const index = nodes.push(node) - 1;
      addNodes(u32(b, at + 56), u32(b, at + 60), index);
    }
  }
  addNodes(u32(b, scene + 8), u32(b, scene + 12), -1);
  for (const bone of bones) {
    bone.node = nodes.findIndex(node => node.sid === bone.name);
    if (bone.node < 0) throw new Error('Missing joint ' + bone.name);
  }
  const materialGroup = u32(b, primitive + 16);
  const count = u32(b, materialGroup + 32);
  if (count % 3 || count * 2 > u32(b, mesh + 8)) throw new Error('Invalid rig triangle list');
  const start = u32(b, mesh + 12);
  const indices = Array.from({length: count}, (_, i) => b.readUInt16LE(start + 2 * i));
  return {nodes, bones, points, indices};
}

function readClips(b) {
  const header = u32(b, 0x20);
  const table = u32(b, header + 48);
  const segments = Array.from({length: u32(b, table)}, (_, i) => {
    const at = u32(b, table + 4) + 24 * i;
    return {start: u32(b, at), end: u32(b, at + 4), offset: u32(b, at + 12), bytes: u32(b, at + 16)};
  });
  const tracks = Array.from({length: u32(b, header + 36)}, (_, i) => {
    const name = string(b, u32(b, u32(b, header + 40) + 32 * i));
    const sep = name.lastIndexOf('-');
    const type = name.slice(sep + 1);
    if (type !== 'rotation' && type !== 'translation') throw new Error('Unknown animation channel ' + name);
    return {node: name.slice(0, sep), type, components: type === 'rotation' ? 4 : 3};
  });
  const clips = new Map();
  for (let i = 0; i < u32(b, header + 52); ++i) {
    const at = u32(b, header + 56) + 12 * i;
    const name = string(b, u32(b, at));
    clips.set(name, {start: u32(b, at + 4), end: u32(b, at + 8)});
  }

  function pose(timeMs) {
    const segment = segments.find(s => timeMs >= s.start && timeMs < s.end);
    if (!segment || u32(b, segment.offset) !== tracks.length * 2) throw new Error('Invalid animation page');
    const key = timeMs * 30 / 1000;
    const values = new Map();
    tracks.forEach(({node, type, components}, i) => {
      // The ground decal is drawn separately. Its track does not deform the rig.
      if (node === 'shadow-node') return;
      const at = segment.offset + 4 + 16 * i;
      const count = u32(b, at);
      const times = at + 4 + u32(b, at + 4);
      const samples = at + 12 + u32(b, at + 12);
      const end = segment.offset + segment.bytes;
      if (!count || count !== u32(b, at + 8) || times + count * 2 > end ||
          samples + count * components * 4 > end) throw new Error('Invalid keys for ' + node);
      const time = j => b.readUInt16LE(times + 2 * j);
      const sample = j => floats(b, samples + 4 * components * j, components);
      let left = 0;
      while (left < count - 1 && time(left + 1) < key) ++left;
      const right = Math.min(left + 1, count - 1);
      const span = time(right) - time(left);
      const weight = span ? Math.max(0, Math.min(1, (key - time(left)) / span)) : 0;
      const a = sample(left);
      let z = sample(right);
      if (type === 'rotation' && dot(a, z) < 0) z = scale(z, -1);
      const mixed = lerp(a, z, weight);
      const state = values.get(node) ?? {};
      state[type] = type === 'rotation' ? normalize(mixed) : mixed;
      values.set(node, state);
    });
    return values;
  }
  return {clips, pose};
}

function poseMatrices(rig, pose, drift = [0, 0, 0]) {
  const matrices = [];
  rig.nodes.forEach((node, i) => {
    const change = pose.get(node.name) ?? {};
    const t = change.translation ?? node.translation;
    const local = transform(
      node.name === 'Bip01-node' ? subtract(t, drift) : t,
      change.rotation ?? node.rotation, node.scale,
    );
    matrices[i] = node.parent < 0 ? local : matrixProduct(matrices[node.parent], local);
  });
  return matrices;
}

function skinPose(rig, pose, drift = [0, 0, 0], matrices = poseMatrices(rig, pose, drift)) {
  const jointMatrices = rig.bones.map(bone => matrixProduct(matrices[bone.node], bone.inverse));
  return rig.points.map(vertex => vertex.influences.reduce((sum, {joint, weight}) =>
    add(sum, scale(transformPoint(jointMatrices[joint], vertex.position), weight)), [0, 0, 0]));
}

module.exports = {readRig, readClips, poseMatrices, skinPose, lerp, subtract, transformPoint};
