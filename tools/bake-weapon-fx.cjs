const fs = require('node:fs');
const path = require('node:path');
const {readMip, colors555} = require('./city-textures.cjs');

const [assets, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-weapon-fx.cjs <original assets> <effects.bin>');

const fire = readMip(path.join(assets, 'fire.tga'), 32, 32);
const {palette, indices, hasAlpha} = colors555(fire.map(pixel => pixel === 0 ? -1 : pixel), 16);
const packed = Buffer.alloc(512);
for (let i = 0; i < packed.length; ++i) packed[i] = indices[2 * i] | (indices[2 * i + 1] << 4);
const flags = Buffer.alloc(2);
flags.writeUInt16LE(Number(hasAlpha));

// The original smoke is mostly below 50% opacity. Preserve it with the DS A3I5 format.
const smoke = readMip(path.join(assets, 'smoke.tga'), 32, 32, true);
const opacity = Uint8Array.from(smoke, pixel => Math.round((pixel >>> 15) * 7 / 255));
if (new Set(opacity).size < 2) throw new Error('Smoke texture has no varying opacity');
const smokeColors = colors555(smoke.map((pixel, i) => opacity[i] ? pixel & 0x7fff : -1), 32);
const smokePixels = Buffer.from(opacity.map((alpha, i) => (alpha << 5) | smokeColors.indices[i]));
fs.writeFileSync(output, Buffer.concat([Buffer.from('MWF3'), flags, palette, packed, smokeColors.palette, smokePixels]));
