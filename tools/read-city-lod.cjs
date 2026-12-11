function readCityLod(b) {
  const word = at => b.readUInt32LE(at);
  const number = at => b.readFloatLE(at);
  const string = at => b.toString('utf8', at, b.indexOf(0, at));
  if (b.toString('ascii', 0, 4) !== 'BRES' || b.readUInt16LE(4) !== 0xfffe) {
    throw new Error('Expected the original little-endian Miami LOD');
  }
  const library = word(0x20);
  const table = word(0x28);
  const geoCount = word(library + 100);
  const geometries = word(library + 104);
  const materials = word(library + 96);
  const materialsCount = word(library + 92);
  const images = word(library + 80);
  const imagesCount = word(library + 76);
  if (word(table + 4) - table !== geoCount * 16 || materialsCount !== 4 || imagesCount !== 4) {
    throw new Error('Unexpected LOD mesh and texture libraries');
  }
  const materialByName = new Map();
  for (let i = 0; i < materialsCount; ++i) {
    const row = materials + 36 * i;
    const sampler = word(row + 20);
    const image = word(word(word(sampler + 20)));
    if (image >= imagesCount) throw new Error('Invalid LOD texture binding');
    materialByName.set(string(word(row)), {
      material: 73 + image,
      texture: string(word(images + image * 20 + 8)),
      faces: 0,
    });
  }
  const scene = word(library + 144);
  const nodes = word(scene + 12);
  const transforms = new Map();
  for (let i = 0; i < word(scene + 8); ++i) {
    const at = nodes + 80 * i;
    const identity = [0, 0, 0, 1, 1, 1, 1];
    if (identity.some((value, j) => number(at + 24 + 4*j) !== value)) {
      throw new Error('Unsupported non-translation transform in the city LOD');
    }
    transforms.set(string(word(at + 4)), [number(at + 12), number(at + 16), number(at + 20)]);
  }
  const parts = [];
  for (let i = 0; i < geoCount; ++i) {
    const g = geometries + 16 * i;
    const mesh = word(g + 12);
    const translation = transforms.get(string(word(g + 4)));
    const triangles = word(mesh + 16);
    const page = materialByName.get(string(word(triangles + 4)));
    const descriptor = table + 16 * i;
    const length = word(descriptor);
    const vertices = word(descriptor + 4);
    const indexBytes = word(descriptor + 8);
    const indices = word(descriptor + 12);
    const count = word(mesh + 4);
    if (!page || !translation || word(mesh + 12) !== 1 || word(word(mesh + 8)) !== 20 ||
        length !== count * 20 || vertices !== word(mesh + 80) || indices !== vertices + length ||
        indices + indexBytes > b.length) throw new Error('Invalid LOD mesh ' + i);
    const quantization = word(mesh + 132);
    const uScale = number(quantization), vScale = number(quantization + 4);
    const uBias = number(quantization + 12), vBias = number(quantization + 16);
    const points = Array.from({length: count}, (_, j) => {
      const at = vertices + 20 * j;
      return [
        ...translation.map((v, axis) => v + number(at + 4 * axis)),
        b.readInt16LE(at + 12) * uScale + uBias,
        b.readInt16LE(at + 14) * vScale + vBias,
      ];
    });
    const faces = [];
    for (let k = 0; k + 6 <= indexBytes; k += 6) {
      const vertices = [0, 2, 4].map(n => points[b.readUInt16LE(indices + k + n)]);
      if (vertices.some(p => !p)) throw new Error('Invalid LOD triangle ' + i);
      faces.push(vertices);
    }
    page.faces += faces.length;
    parts.push({page, faces});
  }
  return {parts, pages: [...materialByName.values()]};
}

function readOceanLod(b) {
  const word = at => b.readUInt32LE(at);
  const number = at => b.readFloatLE(at);
  if (b.toString('ascii', 0, 4) !== 'BRES' || b.readUInt16LE(4) !== 0xfffe) {
    throw new Error('Expected the original little-endian ocean LOD');
  }
  const library = word(0x20);
  const mesh = word(word(library + 104) + 12);
  const table = word(0x28);
  const scene = word(library + 144);
  const node = word(scene + 12) + 80;
  const count = word(mesh + 4);
  const vertices = word(table + 4);
  const indices = word(table + 12);
  const indexBytes = word(table + 8);
  const name = word(word(library + 80) + 8);
  const texture = b.toString('utf8', name, b.indexOf(0, name));
  if (word(library + 100) !== 1 || word(scene + 8) !== 2 || texture !== 'water_lo.tga' ||
      word(mesh + 12) !== 1 || word(word(mesh + 8)) !== 36 || word(table) !== count * 36 ||
      indices !== vertices + count * 36 || indices + indexBytes > b.length ||
      [0, 0, 0, 1, 1, 1, 1].some((v, i) => number(node + 24 + 4*i) !== v)) {
    throw new Error('Unexpected ocean LOD geometry');
  }
  const translation = [12, 16, 20].map(n => number(node + n));
  const points = Array.from({length: count}, (_, j) => {
    const at = vertices + 36 * j;
    return {
      corner: [...translation.map((v, axis) => v + number(at + 4 * axis)), number(at + 24), number(at + 28)],
      rgb: [b[at + 32], b[at + 33], b[at + 34]],
    };
  });
  const faces = [];
  for (let k = 0; k + 6 <= indexBytes; k += 6) {
    const vertices = [0, 2, 4].map(n => points[b.readUInt16LE(indices + k + n)]);
    if (vertices.some(p => !p)) throw new Error('Invalid ocean LOD triangle');
    faces.push(vertices);
  }
  return {page: {material: 77, texture, faces: faces.length, ocean: true}, faces};
}

module.exports = {readCityLod, readOceanLod};
