const fs = require('node:fs');
const path = require('node:path');
const {spawnSync} = require('node:child_process');

if (!process.argv[2]) throw new Error('Usage: node tools/prepare-assets.cjs <Gangstar2 data directory>');
const data = path.resolve(process.argv[2]);
const root = path.resolve(__dirname, '..');
const originalFiles = {
  'miami.bdae': 'city-assets/miami.bdae',
  'miami_lod.bdae': 'city-assets/miami_lod.bdae',
  'char_main_character.bdae': 'nitrofiles/models/char_main_character.bdae',
  'char_all.tga': 'nitrofiles/textures/char_all.tga',
  'props_alpha_02.tga': 'nitrofiles/textures/props_alpha_02.tga',
};
for (const source of [...Object.keys(originalFiles), 'anim_ingame.bdae', 'collectibles.gmap', 'sidemission.gmap']) {
  if (!fs.existsSync(path.join(data, source))) throw new Error(`Missing original asset: ${source}`);
}
for (const directory of ['city-assets', 'nitrofiles/city', 'nitrofiles/models', 'nitrofiles/textures']) {
  fs.mkdirSync(path.join(root, directory), {recursive: true});
}
for (const [source, target] of Object.entries(originalFiles)) {
  fs.copyFileSync(path.join(data, source), path.join(root, target));
}

const models = [
  ['car', 'taxi'],
  ['car', 'police', 'police'],
  ['crowd', 'civilians'],
  ['boat', 'speedboat'],
  ['helicopter', 'helicopter'],
  ['motorcycle', 'motorcycle'],
];
for (const [baker, file, ...args] of models) {
  const result = spawnSync(process.execPath, [`tools/bake-${baker}.cjs`, data, `nitrofiles/models/${file}.bin`, ...args],
    {cwd: root, stdio: 'inherit'});
  if (result.status !== 0) throw new Error(`Could not prepare ${file}`, {cause: result.error});
}
