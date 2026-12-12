const fs = require('node:fs');
const path = require('node:path');
const {readMip, colors555} = require('./city-textures.cjs');

const [assets, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-weapon-fx.cjs <original assets> <fire.bin>');

const source = readMip(path.join(assets, 'fire.tga'), 32, 32);
const {palette, indices, hasAlpha} = colors555(source.map(pixel => pixel === 0 ? -1 : pixel), 16);
const packed = Buffer.alloc(512);
for (let i = 0; i < packed.length; ++i) packed[i] = indices[2 * i] | (indices[2 * i + 1] << 4);
const flags = Buffer.alloc(2);
flags.writeUInt16LE(Number(hasAlpha));
fs.writeFileSync(output, Buffer.concat([Buffer.from('MWF1'), flags, palette, packed]));
