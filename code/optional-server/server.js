// PIPIT SERVER: carries messages between trackers and phones, and sends push alerts.
// It never has a tracker's secret key, so it cannot read positions or commands.
import { Aedes } from 'aedes';
import crypto from 'node:crypto';
import fs from 'node:fs';
import http from 'node:http';
import http2 from 'node:http2';
import net from 'node:net';
import path from 'node:path';
import { WebSocketServer, createWebSocketStream } from 'ws';

const env = process.env;
const DATA = env.DATA_DIR || './data';
const FILE = path.join(DATA, 'trackers.json');
const log = (...a) => console.log(new Date().toISOString(), ...a);

// ---------- Saved trackers: { id: { salt, hash, phones: [token] } } ----------
fs.mkdirSync(DATA, { recursive: true });
let trackers = {};
if (fs.existsSync(FILE)) trackers = JSON.parse(fs.readFileSync(FILE, 'utf8'));
function save() {
  fs.writeFileSync(FILE + '.tmp', JSON.stringify(trackers), { mode: 0o600 });
  fs.renameSync(FILE + '.tmp', FILE);
}
const isId = (s) => typeof s === 'string' && /^[0-9a-f]{16}$/.test(s);
const isPassword = (s) => typeof s === 'string' && /^[0-9a-f]{32}$/.test(s);
const isToken = (s) => typeof s === 'string' && /^[0-9a-f]{64,200}$/i.test(s);
// The password is already 128 random bits, so one salted hash is enough
const hash = (password, salt) => crypto.createHash('sha256').update(salt + password).digest('hex');
function check(id, password) {
  const t = isId(id) && isPassword(password) && Object.hasOwn(trackers, id) ? trackers[id] : null;
  return !!t && crypto.timingSafeEqual(Buffer.from(hash(password, t.salt), 'hex'), Buffer.from(t.hash, 'hex'));
}

// ---------- Messages (MQTT) ----------
const broker = await Aedes.createBroker({ connectTimeout: 30000, maxClientsIdLength: 64 });
broker.authenticate = (client, username, password, done) => {
  const ok = check(username, password?.toString());
  if (ok) client.tracker = username;
  done(ok ? null : Object.assign(new Error('Not allowed'), { returnCode: 4 }), ok);
};
const mine = (client, topic) => client?.tracker && topic.startsWith(`pipit/${client.tracker}/`) && !/[+#]/.test(topic);
broker.authorizePublish = (client, packet, done) =>
  done(mine(client, packet.topic) && packet.payload.length <= 2048 ? null : new Error('Not allowed'));
broker.authorizeSubscribe = (client, sub, done) => done(null, mine(client, sub.topic) ? sub : null);
broker.on('publish', (packet, client) => {
  if (client?.tracker && packet.topic === `pipit/${client.tracker}/alert` && packet.payload.length) pushAll(client.tracker, packet.payload);
});
const mqtt = net.createServer(broker.handle);
mqtt.on('error', (e) => { log('MQTT port:', e.message); process.exit(1); });

// ---------- Push alerts (Apple) ----------
const APNS = env.APNS_URL || (env.APNS_SANDBOX === '1' ? 'https://api.sandbox.push.apple.com' : 'https://api.push.apple.com');
const pushKey = env.APNS_KEY_FILE ? crypto.createPrivateKey(fs.readFileSync(env.APNS_KEY_FILE)) : null;
let badge = { made: 0, jwt: '' };
function appleToken() {  // Apple wants a fresh one at least every hour
  if (Date.now() - badge.made > 40 * 60000) {
    const part = (o) => Buffer.from(JSON.stringify(o)).toString('base64url');
    const text = part({ alg: 'ES256', kid: env.APNS_KEY_ID }) + '.' + part({ iss: env.APNS_TEAM_ID, iat: Math.floor(Date.now() / 1000) });
    badge = { made: Date.now(), jwt: text + '.' + crypto.sign('sha256', Buffer.from(text), { key: pushKey, dsaEncoding: 'ieee-p1363' }).toString('base64url') };
  }
  return badge.jwt;
}
let apple = null;
function appleConnection() {
  if (!apple || apple.closed || apple.destroyed) {
    apple = http2.connect(APNS);
    apple.on('error', (e) => log('Apple push:', e.message));
    apple.on('goaway', () => apple?.close());
  }
  return apple;
}
function push(id, token, payload) {
  return new Promise((resolve) => {
    const req = appleConnection().request({
      ':method': 'POST', ':path': `/3/device/${token}`, authorization: `bearer ${appleToken()}`,
      'apns-topic': env.APNS_BUNDLE_ID, 'apns-push-type': 'alert', 'apns-priority': '10',
    });
    let status = 0, body = '';
    req.setTimeout(10000, () => req.close());
    req.on('response', (h) => { status = h[':status']; });
    req.on('data', (d) => { body += d; });
    req.on('error', (e) => log('Push failed:', e.message));
    req.on('close', () => resolve({ token, status, body }));
    // The phone unscrambles "m" and rewrites the words before showing them
    req.end(JSON.stringify({
      aps: { alert: { title: 'Pipit', body: 'One of your things needs a look.' }, sound: 'default', 'mutable-content': 1 },
      id, m: payload.toString('base64'),
    }));
  });
}
async function pushAll(id, payload) {
  const phones = trackers[id]?.phones || [];
  if (!pushKey || !phones.length) return;
  const results = await Promise.all(phones.map((t) => push(id, t, payload)));
  // Apple says 410, or BadDeviceToken, when an app was removed
  const gone = results.filter((r) => r.status === 410 || r.body.includes('BadDeviceToken')).map((r) => r.token);
  if (gone.length && trackers[id]) { trackers[id].phones = trackers[id].phones.filter((t) => !gone.includes(t)); save(); }
  log(`Alert from ${id}: ${results.filter((r) => r.status === 200).length} of ${phones.length} phones`);
}

// ---------- Web address for the app ----------
const visits = new Map();
setInterval(() => visits.clear(), 60000).unref();
function tooMany(req) {
  const ip = (env.BEHIND_PROXY === '1' && req.headers['x-forwarded-for']?.split(',').pop().trim()) || req.socket.remoteAddress;
  visits.set(ip, (visits.get(ip) || 0) + 1);
  return visits.get(ip) > 60;
}
async function readJson(req) {
  let text = '';
  for await (const d of req) { text += d; if (text.length > 2000) throw new Error('too big'); }
  const v = JSON.parse(text || '{}');
  if (!v || typeof v !== 'object') throw new Error('not an object');
  return v;
}
async function api(req) {
  const { pathname } = new URL(req.url, 'http://x');
  if (req.method === 'GET' && pathname === '/health') return [200, { ok: true }];
  if (tooMany(req)) return [429, { error: 'Too many requests. Wait a minute.' }];

  if (req.method === 'POST' && pathname === '/v1/trackers') {  // right after pairing
    const { id, password } = await readJson(req);
    if (!isId(id) || !isPassword(password)) return [400, { error: 'Bad id or password' }];
    if (Object.hasOwn(trackers, id)) return check(id, password) ? [200, { ok: true }] : [409, { error: 'Already claimed' }];
    const salt = crypto.randomBytes(16).toString('hex');
    trackers[id] = { salt, hash: hash(password, salt), phones: [] };
    save();
    return [201, { ok: true }];
  }

  const m = pathname.match(/^\/v1\/trackers\/([0-9a-f]{16})(\/phones)?$/);
  if (!m) return [404, { error: 'Not found' }];
  const [user, pass] = Buffer.from((req.headers.authorization || '').replace(/^Basic /, ''), 'base64').toString().split(':');
  if (user !== m[1] || !check(user, pass)) return [401, { error: 'Not allowed' }];
  const t = trackers[user];
  if (m[2]) {
    const { token } = await readJson(req);
    if (!isToken(token)) return [400, { error: 'Bad token' }];
    if (!trackers[user]) return [404, { error: 'Not found' }];
    t.phones = t.phones.filter((x) => x !== token);
    if (req.method === 'PUT') t.phones = [...t.phones, token].slice(-20);
    else if (req.method !== 'DELETE') return [405, { error: 'Use PUT or DELETE' }];
    save();
    return [200, { phones: t.phones.length }];
  }
  if (req.method === 'DELETE') {
    delete trackers[user];
    save();
    for (const c of Object.values(broker.clients)) if (c.tracker === user) c.close();
    for (const kind of ['cmd', 'status', 'info']) broker.publish({ topic: `pipit/${user}/${kind}`, payload: '', retain: true, qos: 0 }, () => {});
    return [200, { ok: true }];
  }
  return [405, { error: 'Use DELETE' }];
}
const web = http.createServer(async (req, res) => {
  let answer;
  try { answer = await api(req); } catch { answer = [400, { error: 'Bad request' }]; }
  res.writeHead(answer[0], { 'content-type': 'application/json', 'cache-control': 'no-store' });
  res.end(JSON.stringify(answer[1]));
});
web.requestTimeout = 15000;
// Phones get their messages here too, at /mqtt, so one secure address does it all
new WebSocketServer({ server: web, path: '/mqtt', maxPayload: 8192, handleProtocols: (p) => (p.has('mqtt') ? 'mqtt' : false) })
  .on('connection', (socket, req) => {
    const stream = createWebSocketStream(socket);
    stream.on('error', () => socket.terminate());
    broker.handle(stream, req);
  });

mqtt.listen(env.MQTT_PORT || 1883, () => log('Messages on port', mqtt.address().port));
web.listen(env.WEB_PORT || 8080, () => log('Web on port', web.address().port, pushKey ? '' : '(push alerts are off, no Apple key)'));
for (const s of ['SIGTERM', 'SIGINT']) process.on(s, () => { web.close(); broker.close(() => process.exit(0)); setTimeout(() => process.exit(0), 2000).unref(); });
