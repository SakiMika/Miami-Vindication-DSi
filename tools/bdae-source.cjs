const u32 = (b, at) => b.readUInt32LE(at);

function bres(file) {
  if (file.toString('ascii', 0, 4) === 'BRES') return file;
  for (let p = 0; p + 30 <= file.length && u32(file, p) === 0x04034b50;) {
    const n = file.readUInt16LE(p + 26);
    const offset = p + 30 + n + file.readUInt16LE(p + 28);
    const size = u32(file, p + 18);
    if (file.toString('ascii', p + 30, p + 30 + n) === 'little_endian_quantized.bdae') {
      if (file.readUInt16LE(p + 8) || offset + size > file.length) throw new Error('Invalid BDAE ZIP entry');
      return file.subarray(offset, offset + size);
    }
    p = offset + size;
  }
  throw new Error('BDAE payload is missing');
}

module.exports = {bres};
