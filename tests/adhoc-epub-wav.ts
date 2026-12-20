import {writeFileSync} from "node:fs";
function makeWave(): Buffer {
  const rate = 16000;
  const samples = 14 * rate;
  const wave = Buffer.alloc(44 + samples * 2);
  wave.write("RIFF", 0);
  wave.writeUInt32LE(wave.length - 8, 4);
  wave.write("WAVEfmt ", 8);
  wave.writeUInt32LE(16, 16);
  wave.writeUInt16LE(1, 20);
  wave.writeUInt16LE(1, 22);
  wave.writeUInt32LE(rate, 24);
  wave.writeUInt32LE(rate * 2, 28);
  wave.writeUInt16LE(2, 32);
  wave.writeUInt16LE(16, 34);
  wave.write("data", 36);
  wave.writeUInt32LE(samples * 2, 40);
  for (let i = 0; i < samples; i++) {
    wave.writeInt16LE(Math.round(400 * Math.sin((i * 440 * 2 * Math.PI) / rate)), 44 + i * 2);
  }
  return wave;
}
const wave = makeWave();
writeFileSync("narration-probe.wav", wave);
console.log("Synthetic EPUB WAV fixture bytes:", wave.length);
