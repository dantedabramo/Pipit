// PIPIT UPDATES: makes your update key, and signs new firmware with it.
//   node sign.js key               makes update.pem and prints the UPDATE_KEY line
//   node sign.js Pipit.ino.bin     makes Pipit.pipit, the file your app sends
// Keep update.pem secret and backed up. If you lose it, trackers you already
// built can never be updated again.
import crypto from 'node:crypto';
import fs from 'node:fs';

const arg = process.argv[2];
if (arg === 'key') {
  if (fs.existsSync('update.pem')) { console.error('update.pem already exists. Not replacing it.'); process.exit(1); }
  const { privateKey } = crypto.generateKeyPairSync('ec', { namedCurve: 'P-256' });
  fs.writeFileSync('update.pem', privateKey.export({ type: 'pkcs8', format: 'pem' }), { mode: 0o600 });
}
if (!arg || !fs.existsSync('update.pem')) { console.error('Use: node sign.js key   or   node sign.js Pipit.ino.bin'); process.exit(1); }
const key = crypto.createPrivateKey(fs.readFileSync('update.pem'));

if (arg === 'key') {
  const { x, y } = crypto.createPublicKey(key).export({ format: 'jwk' });
  const hex = (s) => Buffer.from(s, 'base64url').toString('hex').padStart(64, '0');
  console.log(`const char UPDATE_KEY[]     = "04${hex(x)}${hex(y)}";`);
} else {
  const program = fs.readFileSync(arg);
  if (program[0] !== 0xe9) { console.error('That is not an ESP32 program file.'); process.exit(1); }
  const signature = crypto.sign('sha256', program, key);
  const head = Buffer.alloc(81);  // "PIPT", size, signature length, signature
  head.write('PIPT');
  head.writeUInt32LE(program.length, 4);
  head[8] = signature.length;
  signature.copy(head, 9);
  fs.writeFileSync('Pipit.pipit', Buffer.concat([head, program]));
  console.log(`Pipit.pipit is ready, ${program.length + 81} bytes`);
}
