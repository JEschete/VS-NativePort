// three.js check of a glTF animation preview (#205, #206).
//
//   node three_preview.mjs <node_modules> <preview.glb> <preview.glb.joints.json>
//        <screenshot.png> <report.json>
//
// Loads the preview with three.js's GLTFLoader in headless Edge, plays every
// clip with an AnimationMixer and compares each joint's world matrix at every
// frame with the native joints sidecar (Combat Lab
// --export-animation-preview writes it), then renders the first clip's middle
// frame to the screenshot. <node_modules> holds three and playwright-core.

import { readFileSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { createRequire } from 'node:module';
import { extname, join, resolve } from 'node:path';

const [modules, glb, jointsPath, screenshot, reportPath] =
  process.argv.slice(2).map((path) => resolve(path));
if (!reportPath) {
  console.error('usage: node three_preview.mjs <node_modules> <glb> ' +
                '<joints.json> <screenshot.png> <report.json>');
  process.exit(2);
}
const { chromium } = createRequire(join(modules, 'noop.js'))('playwright-core');

const page = `<!doctype html>
<script type="importmap">
{"imports": {"three": "/three/build/three.module.js",
             "three/addons/": "/three/examples/jsm/"}}
</script>
<script type="module">
import * as THREE from 'three';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';

// Key times are float32; a hair later lands on the key, never before it.
const kAfterKey = 1e-5;
const kTranslation = [12, 13, 14];

function frameView(scene, camera, nodes) {
  const box = new THREE.Box3();
  for (const node of nodes) box.expandByPoint(node.getWorldPosition(new THREE.Vector3()));
  const center = box.getCenter(new THREE.Vector3());
  const size = box.getSize(new THREE.Vector3()).length();
  camera.position.set(center.x + size * 0.8, center.y + size * 0.3, center.z + size * 1.6);
  camera.near = size / 100;
  camera.far = size * 10;
  camera.updateProjectionMatrix();
  camera.lookAt(center);
}

window.check = async (joints) => {
  const gltf = await new GLTFLoader().loadAsync('/preview.glb');
  const scene = gltf.scene;
  const mixer = new THREE.AnimationMixer(scene);
  const nodes = joints.joints.map((name) => scene.getObjectByName(name));
  const report = {
    three: THREE.REVISION,
    clips: gltf.animations.length,
    marker: scene.userData.vs ?? null,
    missing_joints: joints.joints.filter((name, joint) => !nodes[joint]),
    missing_clips: [],
    frames: 0,
    worst_translation: { error: 0 },
    worst_basis: { error: 0 },
  };
  const play = (clip, time) => {
    mixer.stopAllAction();
    const action = mixer.clipAction(clip);
    action.setLoop(THREE.LoopOnce, 1);
    action.clampWhenFinished = true;
    action.reset().play();
    mixer.setTime(time + kAfterKey);
    scene.updateMatrixWorld(true);
  };
  for (const animation of joints.animations) {
    const clip = gltf.animations.find((item) => item.name === animation.name);
    if (!clip) {
      report.missing_clips.push(animation.name);
      continue;
    }
    animation.times.forEach((time, frame) => {
      play(clip, time);
      nodes.forEach((node, joint) => {
        if (!node) return;
        const actual = node.matrixWorld.elements;
        const expected = animation.frames[frame][joint];
        for (let element = 0; element < 16; ++element) {
          const error = Math.abs(actual[element] - expected[element]);
          const worst = kTranslation.includes(element)
            ? report.worst_translation : report.worst_basis;
          if (error > worst.error) {
            Object.assign(worst, { error, animation: animation.name, frame,
                                   joint: joints.joints[joint], element });
          }
        }
      });
      ++report.frames;
    });
  }
  const first = joints.animations[0];
  const shown = gltf.animations.find((item) => item.name === first.name);
  const frame = Math.floor(first.times.length / 2);
  play(shown, first.times[frame]);
  report.screenshot = { animation: first.name, frame };
  const renderer = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true });
  renderer.setSize(640, 480);
  document.body.style.margin = '0';
  document.body.appendChild(renderer.domElement);
  scene.add(new THREE.AmbientLight(0xffffff, 1.5));
  const light = new THREE.DirectionalLight(0xffffff, 2);
  light.position.set(1, 2, 3);
  scene.add(light);
  const view = new THREE.Scene();
  view.background = new THREE.Color(0x404850);
  view.add(scene);
  const camera = new THREE.PerspectiveCamera(35, 640 / 480);
  frameView(scene, camera, nodes.filter((node) => node));
  renderer.render(view, camera);
  return report;
};
window.ready = true;
</script>`;

const types = { '.js': 'text/javascript', '.glb': 'model/gltf-binary' };
const server = createServer((request, response) => {
  const url = decodeURIComponent(new URL(request.url, 'http://localhost').pathname);
  try {
    if (url === '/') {
      response.writeHead(200, { 'content-type': 'text/html' }).end(page);
    } else if (url === '/preview.glb') {
      response.writeHead(200, { 'content-type': types['.glb'] }).end(readFileSync(glb));
    } else if (url.startsWith('/three/') && !url.includes('..')) {
      const path = join(modules, url);
      response.writeHead(200, { 'content-type': types[extname(path)] ?? 'text/plain' })
        .end(readFileSync(path));
    } else {
      response.writeHead(404).end();
    }
  } catch {
    response.writeHead(404).end();
  }
});
await new Promise((ready) => server.listen(0, '127.0.0.1', ready));
const browser = await chromium.launch({
  channel: 'msedge',
  args: ['--enable-unsafe-swiftshader', '--use-angle=swiftshader'],
});
try {
  const tab = await browser.newPage({ viewport: { width: 640, height: 480 } });
  const errors = [];
  tab.on('pageerror', (error) => errors.push(String(error)));
  await tab.goto(`http://127.0.0.1:${server.address().port}/`);
  await tab.waitForFunction(() => window.ready === true);
  const joints = JSON.parse(readFileSync(jointsPath, 'utf8'));
  const report = await tab.evaluate((data) => window.check(data), joints);
  report.page_errors = errors;
  await tab.screenshot({ path: screenshot });
  writeFileSync(reportPath, `${JSON.stringify(report, null, 2)}\n`);
  console.log(JSON.stringify(report));
} finally {
  await browser.close();
  server.close();
}
