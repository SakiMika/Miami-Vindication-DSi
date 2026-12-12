const fs = require('node:fs');
const path = require('node:path');
const {readMip} = require('./city-textures.cjs');

const [assets, output] = process.argv.slice(2);
if (!assets || !output) throw new Error('Usage: node tools/bake-hud.cjs <original-data-directory> <output.bin>');

const modules = fs.readFileSync(path.join(assets, 'huds.bsprite'));
const version = modules.readUInt32LE(0);
const count = modules.readUInt32LE(4);
const start = modules.readUInt32LE(32);
const atlasSize = modules.readUInt32LE(56);
if (version !== 1 || atlasSize !== 1024 || modules.readUInt32LE(60) !== atlasSize ||
    start + count * 10 > modules.length) throw new Error('Unsupported original HUD module table');
const atlas = readMip(path.join(assets, 'huds.bmp'), atlasSize, atlasSize);
const skyline = readMip(path.join(assets, 'backgroundtex.tga'), 512, 512);

function sprite(image, pitch, x, y, width, height, targetWidth, targetHeight) {
  if (!width || !height || x + width > pitch || (y + height) * pitch > image.length) {
    throw new Error('HUD sprite extends outside its source image');
  }
  const bytes = Buffer.alloc(4 + 2 * targetWidth * targetHeight);
  bytes.writeUInt16LE(targetWidth);
  bytes.writeUInt16LE(targetHeight, 2);
  for (let row = 0; row < targetHeight; ++row) {
    for (let col = 0; col < targetWidth; ++col) {
      const srcX = x + Math.floor((col + 0.5) * width / targetWidth);
      const srcY = y + Math.floor((row + 0.5) * height / targetHeight);
      const src = image[srcY * pitch + srcX];
      bytes.writeUInt16LE(src < 0 ? 0 : src | 0x8000, 4 + 2 * (row * targetWidth + col));
    }
  }
  return bytes;
}

function moduleSprite(id, label, targetWidth, targetHeight) {
  if (id >= count) throw new Error('Missing original HUD module for ' + label);
  const at = start + id * 10;
  const sheet = modules.readUInt16LE(at);
  const [x, y, w, h] = Array.from({length: 4}, (_, n) => modules.readUInt16LE(at + (n + 1) * 2));
  if (sheet !== 0) throw new Error('Unexpected atlas for ' + label);
  return sprite(atlas, atlasSize, x, y, w, h, targetWidth ?? w, targetHeight ?? h);
}

function weaponSprite(id, label) {
  const size = start + id * 10 + 6;
  const w = modules.readUInt16LE(size), h = modules.readUInt16LE(size + 2);
  const scale = Math.min(65 / w, 37 / h, 1.6);
  return moduleSprite(id, label, Math.round(w * scale), Math.round(h * scale));
}

// Records follow TouchHud::Art. The source module IDs come from huds.bsprite.
fs.writeFileSync(output, Buffer.concat([
  Buffer.from('MHS4'),
  moduleSprite(118, 'fists', 46, 42),
  moduleSprite(119, 'pistol', 49, 41),
  moduleSprite(32, 'wanted shield', 10, 8),
  moduleSprite(35, 'player arrow'),
  moduleSprite(34, 'map frame'),
  moduleSprite(29, 'target', 9, 9),
  sprite(skyline, 512, 0, 150, 512, 106, 150, 31),
  moduleSprite(27, 'health heart'),
  moduleSprite(21, 'health bar', 69, 8),
  ...Array.from({length: 10}, (_, digit) => moduleSprite(digit === 0 ? 97 : 87 + digit,
    'ammo digit ' + digit, digit === 1 ? 6 : 8, 11)),
  moduleSprite(63, 'ammo slash', 6, 11),
  moduleSprite(111, 'empty ammo digit', 8, 11),
  moduleSprite(38, 'mission flag', 11, 12),
  weaponSprite(121, 'AK47'),
  weaponSprite(120, 'Uzi'),
  weaponSprite(124, 'shotgun'),
  weaponSprite(123, 'sniper'),
  weaponSprite(128, 'flamethrower'),
  weaponSprite(130, 'grenade'),
  weaponSprite(131, 'Molotov'),
  weaponSprite(122, 'RPG'),
]));
