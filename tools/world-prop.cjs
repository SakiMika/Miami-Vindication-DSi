const fs = require('node:fs');
const path = require('node:path');
const {bres} = require('./bdae-source.cjs');
const {colors555, readMip} = require('./city-textures.cjs');

function bakeWorldProp(assets, output, spec) {
  const b = bres(fs.readFileSync(path.join(assets, spec.file)));
  const u = offset => b.readUInt32LE(offset);
  const f = offset => b.readFloatLE(offset);
  const library = u(0x20), raw = u(0x28), mesh = u(u(library + 104) + 12);
  const vertices = u(raw + 4), indices = u(raw + 12), quant = u(mesh + 148);
  const texture = u(u(library + 80) + 8);
  const textureName = b.toString('utf8', texture, b.indexOf(0, texture));
  const count = u(u(mesh + 16) + 32);
  if (u(library + 100) !== spec.meshes || u(mesh + 12) !== 1 || u(u(mesh + 8)) !== 24 ||
      u(raw) !== 24 * u(mesh + 4) || count !== spec.faces * 3 || u(raw + 8) !== 2 * count ||
      textureName !== 'prop_gun_col.tga') throw new Error('Unexpected asset layout: ' + spec.file);

  const {mip, x, y, width, height} = spec.crop;
  const atlas = readMip(path.join(assets, textureName), mip, mip);
  const crop = new Int32Array(width * height);
  for (let row = 0; row < height; ++row) {
    const start = (y + row) * mip + x;
    crop.set(atlas.subarray(start, start + width), row * width);
  }
  const {palette, indices: pixels, hasAlpha} = colors555(crop, 16);
  const textureBytes = Buffer.alloc(crop.length / 2);
  for (let i = 0; i < textureBytes.length; ++i) textureBytes[i] = pixels[2 * i] | pixels[2 * i + 1] << 4;

  const geometry = Buffer.alloc(2 + count * 10);
  geometry.writeUInt16LE(count / 3);
  for (let i = 0; i < count; ++i) {
    const index = b.readUInt16LE(indices + 2 * i);
    if (index >= u(mesh + 4)) throw new Error('Invalid vertex: ' + spec.file);
    const v = vertices + 24 * index;
    const uv = [x, y].map((origin, axis) =>
      mip * (b.readInt16LE(v + 12 + 2 * axis) * f(quant + 4 * axis) + f(quant + 12 + 4 * axis)) - origin);
    if (uv.some((value, axis) => !(value >= 0 && value < [width, height][axis]))) {
      throw new Error('UV outside texture crop: ' + spec.file);
    }
    const xyz = spec.transform(f(v), f(v + 4), f(v + 8));
    [...uv.map(value => Math.round(value * 16)), ...xyz.map(value => Math.round(value * 4096 / 3200))]
      .forEach((value, j) => geometry.writeInt16LE(value, 2 + 10 * i + 2 * j));
  }
  const header = Buffer.alloc(6);
  header.write(spec.magic, 0, 4);
  header.writeUInt16LE(Number(hasAlpha), 4);
  fs.writeFileSync(output, Buffer.concat([header, palette, textureBytes, geometry]));
  console.log(`${spec.file}: ${spec.faces} triangles, ${width}×${height} palette texture`);
}

module.exports = {bakeWorldProp};
