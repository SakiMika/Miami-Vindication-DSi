const fs = require('node:fs');
const path = require('node:path');
const {readMip, colors555} = require('./city-textures.cjs');

function bakeMinimap(assets, output, grid) {
  const step = 200;
  const width = grid.columns * grid.side / step;
  const height = grid.rows * grid.side / step;
  const size = 1024;
  const original = readMip(path.join(assets, 'minimap_map.bmp'), size, size);
  const pixels = new Int32Array(width * height);

  // Register the north-up atlas to the BDAE world by the coastline and bridge positions.
  for (let y = 0; y < height; ++y) {
    const sourceY = Math.round((height - 1 - y) * 1.02625 + 52);
    for (let x = 0; x < width; ++x) {
      const sourceX = Math.round(x * 1.028125 + 13);
      const color = original[sourceY * size + sourceX];
      pixels[y * width + x] = color >= 0 ? color : original[0];
    }
  }
  const {palette, indices} = colors555(pixels, 256);
  const header = Buffer.alloc(20);
  header.write('MMP3');
  header.writeInt32LE(grid.x, 4);
  header.writeInt32LE(grid.y, 8);
  header.writeUInt16LE(width, 12);
  header.writeUInt16LE(height, 14);
  header.writeUInt16LE(step, 16);
  header.writeUInt16LE(original[0] & 0x7fff, 18);
  fs.writeFileSync(output, Buffer.concat([header, palette, indices]));
}

module.exports = {bakeMinimap};
