const {bakeWorldProp} = require('./world-prop.cjs');

const [assets, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-medkit.cjs <original asset directory> <output.bin>');

bakeWorldProp(assets, output, {
  file: 'col_health_crate.bdae', magic: 'MHK1', meshes: 1, faces: 12,
  crop: {mip: 256, x: 0, y: 144, width: 64, height: 32},
  transform: (x, y, z) => [x, z, -y],
});
