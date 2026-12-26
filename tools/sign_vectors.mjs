// SPDX-License-Identifier: MPL-2.0
// The dev key's signatures for app/tests/c/crypto_test.c (node's Ed25519): node tools/sign_vectors.mjs > app/tests/c/crypto_vectors.h
import { createPrivateKey, createPublicKey, sign, createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
const t = readFileSync(new URL('./hubkey-dev.txt', import.meta.url), 'utf8');
const seed = Buffer.from(t.match(/^seed (\w+)/m)[1], 'hex');
const key = createPrivateKey({ key: Buffer.concat([Buffer.from('302e020100300506032b657004220420', 'hex'), seed]), format: 'der', type: 'pkcs8' });
const pub = createPublicKey(key).export({ format: 'der', type: 'spki' }).subarray(12).toString('hex');
const msgs = [Buffer.alloc(0), Buffer.from('SLS1\nindex|12000|9|minor|x|0\n' + createHash('sha256').update('page').digest('hex')),
  Buffer.from('SLS1\nslk|AbC123xyz|9600|-3|139264\n' + createHash('sha256').update('kit').digest('hex'))];
for (let n = 1; n <= 5; n++) msgs.push(createHash('sha512').update('v' + n).digest().subarray(0, n * 13));
console.log('/* tools/sign_vectors.mjs: the loop hub dev key (tools/hubkey-dev.txt, a test key) */');
console.log(`static const char DEV_PUB[] = "${pub}";`);
console.log('static const struct { const char *msg, *sig; } DEV_VECTORS[] = {');
for (const m of msgs) console.log(`    {"${m.toString('hex')}", "${sign(null, m, key).toString('hex')}"},`);
console.log('};');
