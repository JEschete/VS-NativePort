// three.js check of converted models (#203, #204, #200).
//
//   node three_models.mjs <node_modules> <models-dir> <out-dir> [model...]
//
// Loads every .gltf under <models-dir> (or only the named relative paths)
// with three.js's GLTFLoader in headless Edge, an implementation independent
// of VS.Content. For each model it checks that the skinned meshes, skeleton
// and texture images load and that the skeleton has the bones the model's
// asset.extras.vs payload declares, renders it to <out-dir>/<name>.png and
// writes <out-dir>/report.json. <node_modules> holds three and
// playwright-core. Exits 1 when any model fails a check.

import { mkdirSync, readdirSync, readFileSync, statSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { createRequire } from 'node:module';
import { extname, join, relative, resolve, sep } from 'node:path';

const [modulesArg, modelsArg, outArg, ...selected] = process.argv.slice(2);
if (!outArg) {
  console.error('usage: node three_models.mjs <node_modules> <models-dir> ' +
                '<out-dir> [model...]');
  process.exit(2);
}
const modules = resolve(modulesArg);
const models = resolve(modelsArg);
const out = resolve(outArg);
const { chromium } = createRequire(join(modules, 'noop.js'))('playwright-core');

function collect(directory, found) {
  for (const name of readdirSync(directory).sort()) {
    const path = join(directory, name);
    if (statSync(path).isDirectory()) collect(path, found);
    else if (name.toLowerCase().endsWith('.gltf')) found.push(path);
  }
  return found;
}
const files = (selected.length > 0
  ? selected.map((name) => resolve(models, name))
  : collect(models, [])).map((path) => relative(models, path).split(sep).join('/'));

const kSize = 256;
const page = `<!doctype html>
<script type="importmap">
{"imports": {"three": "/three/build/three.module.js",
             "three/addons/": "/three/examples/jsm/"}}
</script>
<script type="module">
import * as THREE from 'three';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';

const renderer = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true });
renderer.setSize(${kSize}, ${kSize});
document.body.style.margin = '0';
document.body.appendChild(renderer.domElement);
const camera = new THREE.PerspectiveCamera(35, 1);

window.check = async (name) => {
  const gltf = await new GLTFLoader().loadAsync('/models/' + name);
  const scene = gltf.scene;
  scene.updateMatrixWorld(true);
  const report = { model: name, meshes: 0, skinned: 0, triangles: 0, textures: 0,
                   bones: 0, declared_bones: null, problems: [] };
  const skeletons = new Set();
  scene.traverse((object) => {
    if (!object.isMesh) return;
    ++report.meshes;
    if (object.isSkinnedMesh) {
      ++report.skinned;
      skeletons.add(object.skeleton);
    }
    const geometry = object.geometry;
    report.triangles += (geometry.index ? geometry.index.count
                                        : geometry.attributes.position.count) / 3;
    const map = object.material.map;
    if (map) {
      ++report.textures;
      if (!map.image || !(map.image.width > 0)) report.problems.push('texture image did not load');
    }
  });
  for (const skeleton of skeletons) report.bones = Math.max(report.bones, skeleton.bones.length);
  const declared = gltf.asset?.extras?.vs?.bones;
  report.declared_bones = Array.isArray(declared) ? declared.length : null;
  if (report.meshes === 0) report.problems.push('no meshes');
  if (report.skinned !== report.meshes) report.problems.push('unskinned mesh');
  if (report.declared_bones === null) report.problems.push('asset.extras.vs.bones missing');
  else if (report.bones !== report.declared_bones) {
    report.problems.push('skeleton has ' + report.bones + ' bones, payload declares ' +
                         report.declared_bones);
  }
  const box = new THREE.Box3().setFromObject(scene, true);
  const center = box.getCenter(new THREE.Vector3());
  const size = Math.max(box.getSize(new THREE.Vector3()).length(), 1);
  camera.position.set(center.x + size * 0.8, center.y - size * 0.3, center.z + size * 1.6);
  camera.up.set(0, -1, 0);
  camera.near = size / 100;
  camera.far = size * 10;
  camera.updateProjectionMatrix();
  camera.lookAt(center);
  const view = new THREE.Scene();
  view.background = new THREE.Color(0x404850);
  view.add(new THREE.AmbientLight(0xffffff, 1.5));
  view.add(scene);
  renderer.render(view, camera);
  return report;
};
window.ready = true;
</script>`;

const types = { '.js': 'text/javascript', '.gltf': 'model/gltf+json',
                '.bin': 'application/octet-stream', '.png': 'image/png' };
function serve(response, root, path) {
  const full = resolve(root, `.${path}`);
  if (!full.startsWith(root + sep)) return response.writeHead(404).end();
  response.writeHead(200, { 'content-type': types[extname(full)] ?? 'text/plain' })
    .end(readFileSync(full));
}
const server = createServer((request, response) => {
  const url = decodeURIComponent(new URL(request.url, 'http://localhost').pathname);
  try {
    if (url === '/') response.writeHead(200, { 'content-type': 'text/html' }).end(page);
    else if (url.startsWith('/models/')) serve(response, models, url.slice('/models'.length));
    else if (url.startsWith('/three/')) serve(response, modules, url);
    else response.writeHead(404).end();
  } catch {
    response.writeHead(404).end();
  }
});
await new Promise((ready) => server.listen(0, '127.0.0.1', ready));
mkdirSync(out, { recursive: true });
const browser = await chromium.launch({
  channel: 'msedge',
  args: ['--enable-unsafe-swiftshader', '--use-angle=swiftshader'],
});
const reports = [];
try {
  const tab = await browser.newPage({ viewport: { width: kSize, height: kSize } });
  const errors = [];
  tab.on('pageerror', (error) => errors.push(String(error)));
  await tab.goto(`http://127.0.0.1:${server.address().port}/`);
  await tab.waitForFunction(() => window.ready === true);
  for (const name of files) {
    let report;
    try {
      report = await tab.evaluate((model) => window.check(model), name);
    } catch (error) {
      report = { model: name, problems: [String(error)] };
    }
    const png = join(out, `${name.replaceAll('/', '_').replace(/\.gltf$/i, '')}.png`);
    await tab.screenshot({ path: png });
    report.screenshot = relative(process.cwd(), png);
    reports.push(report);
    console.log(`${name}: meshes=${report.meshes} skinned=${report.skinned} ` +
                `bones=${report.bones}/${report.declared_bones} ` +
                `triangles=${report.triangles} textures=${report.textures}` +
                (report.problems.length ? ` PROBLEMS ${report.problems.join('; ')}` : ''));
  }
  const failed = reports.filter((report) => report.problems.length > 0).length;
  const summary = { three: null, models: reports.length, failed, page_errors: errors };
  summary.three = await tab.evaluate(() => import('three').then((THREE) => THREE.REVISION));
  writeFileSync(join(out, 'report.json'),
                `${JSON.stringify({ summary, models: reports }, null, 2)}\n`);
  console.log(JSON.stringify(summary));
  process.exitCode = failed > 0 || errors.length > 0 ? 1 : 0;
} finally {
  await browser.close();
  server.close();
}
