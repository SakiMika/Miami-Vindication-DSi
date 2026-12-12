const {bakeWorldProp} = require('./world-prop.cjs');

const [assets, output] = process.argv.slice(2);
if (!output) throw new Error('Usage: node tools/bake-checkpoint.cjs <original asset directory> <output.bin>');

bakeWorldProp(assets, output, {
  file: 'checkpoint_arrow.bdae', magic: 'MCP1', meshes: 3, faces: 38,
  crop: {mip: 512, x: 207, y: 315, width: 32, height: 8},
  // Use the original arrow node's rotation, scale and pivot closer to the street.
  transform: (x, y, z) => [1.2 * x, 190 + (y - 59.14) * .72, (z - 50) * .48],
});
