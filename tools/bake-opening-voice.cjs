const {spawnSync} = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');

const [data, output, ffmpeg = 'ffmpeg'] = process.argv.slice(2);
if (!data || !output) throw new Error('Expected a Gangstar2 data directory and a voice pack path');

const rate = 22050;
const maxBytes = 512 * 1024;
const symbols = fs.readFileSync(path.join(data, 'Common_text.pycst'), 'ascii');
const voices = [...symbols.matchAll(/^\t(CH1_M00_TEXT_\d{2}) = 0x([a-f0-9]+)\s+#/gmi)]
  .map(([, name, key]) => ({name, key: Number.parseInt(key, 16)}))
  .sort((a, b) => a.key - b.key);
if (voices.length !== 9 || new Set(voices.map(voice => voice.key)).size !== voices.length ||
    voices.some(voice => (voice.key >> 12) !== 5)) throw new Error('Unexpected opening voice keys');

const header = Buffer.alloc(8 + 12 * voices.length);
header.write('OVA1');
header.writeUInt16LE(rate, 4);
header.writeUInt16LE(voices.length, 6);
const clips = [];
let offset = header.length;
for (const [i, voice] of voices.entries()) {
  const name = `cin_${voice.name}.ogg`;
  const result = spawnSync(ffmpeg, [
    '-nostdin', '-v', 'error', '-xerror', '-f', 'ogg', '-i', path.join(data, name),
    '-map', '0:a:0', '-ac', '1', '-ar', String(rate), '-c:a', 'pcm_s16le', '-f', 's16le', 'pipe:1',
  ], {maxBuffer: maxBytes});
  if (result.error) throw new Error(`Could not decode ${name}: ${result.error.message}`);
  if (result.status !== 0 || !result.stdout.length || (result.stdout.length & 1) ||
      result.stdout.length > maxBytes) {
    throw new Error(`Invalid opening audio in ${name}: ${result.stderr.toString().trim()}`);
  }
  // The sound channel reads complete 32-bit words.
  const clip = Buffer.alloc((result.stdout.length + 3) & ~3);
  result.stdout.copy(clip);
  const row = 8 + i * 12;
  header.writeUInt16LE(voice.key, row);
  header.writeUInt32LE(offset, row + 4);
  header.writeUInt32LE(clip.length, row + 8);
  clips.push(clip);
  offset += clip.length;
}
fs.mkdirSync(path.dirname(output), {recursive: true});
fs.writeFileSync(output, Buffer.concat([header, ...clips]));
console.log(`Opening voices: ${clips.length} original clips, mono PCM16 at ${rate} Hz`);
