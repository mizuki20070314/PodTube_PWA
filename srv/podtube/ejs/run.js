'use strict';
// run.js -- runs the bundled solver (ytsolver.js, yt-dlp-ejs 0.9.0 lowered by Tools/make_solver.py) on one request.
// stdin: the request JSON text for PodTubeSolve(); stdout: PodTubeSolve's answer (JSON text). Started by ejs.py with
// `node --jitless`. A failure is printed as {"type":"error","error":"..."} so the caller always gets JSON.
const fs = require('fs');
const path = require('path');
const vm = require('vm');

function fail(message) {
  process.stdout.write(JSON.stringify({ type: 'error', error: String(message) }));
  process.exitCode = 1;
}

const chunks = [];
process.stdin.on('data', (c) => chunks.push(c));
process.stdin.on('error', (e) => fail('stdin: ' + e.message));
process.stdin.on('end', () => {
  let src;
  try {
    src = fs.readFileSync(path.join(__dirname, 'ytsolver.js'), 'utf8');
  } catch (e) {
    fail('solver missing: ' + e.message);
    return;
  }
  const input = Buffer.concat(chunks).toString('utf8');
  const sandbox = Object.create(null);
  try {
    vm.createContext(sandbox);
    vm.runInContext(src, sandbox, { filename: 'ytsolver.js' });
    if (typeof sandbox.PodTubeSolve !== 'function') {
      fail('PodTubeSolve not found');
      return;
    }
    process.stdout.write(String(sandbox.PodTubeSolve(input)));
  } catch (e) {
    fail(e && e.message ? e.message : e);
  }
});
