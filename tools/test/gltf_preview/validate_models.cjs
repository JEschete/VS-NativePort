// Khronos glTF validation of converted models (#203, #204, #200).
//
//   node validate_models.cjs <node_modules> <model.gltf | directory>...
//
// Validates every .gltf (directories are searched recursively) with the
// gltf-validator package in <node_modules>, resolving each file's .bin and
// image URIs next to it. Prints one line per file and the totals; exits 1 when
// any file has an error or a warning.

'use strict';

const fs = require('node:fs');
const path = require('node:path');

const [modules, ...inputs] = process.argv.slice(2);
if (!modules || inputs.length === 0) {
  console.error('usage: node validate_models.cjs <node_modules> ' +
                '<model.gltf | directory>...');
  process.exit(2);
}
const validator = require(path.resolve(modules, 'gltf-validator'));

function collect(input, out) {
  const stat = fs.statSync(input);
  if (stat.isDirectory()) {
    for (const name of fs.readdirSync(input).sort()) {
      collect(path.join(input, name), out);
    }
  } else if (input.toLowerCase().endsWith('.gltf')) {
    out.push(input);
  }
}

async function validate(file) {
  const directory = path.dirname(file);
  return validator.validateBytes(new Uint8Array(fs.readFileSync(file)), {
    uri: path.basename(file),
    maxIssues: 50,
    externalResourceFunction: async (uri) =>
      new Uint8Array(fs.readFileSync(
          path.join(directory, decodeURIComponent(uri)))),
  });
}

(async () => {
  const files = [];
  for (const input of inputs) collect(path.resolve(input), files);
  const totals = {files: 0, skinned: 0, errors: 0, warnings: 0, infos: 0,
                  hints: 0};
  for (const file of files) {
    const report = await validate(file);
    const issues = report.issues;
    totals.files += 1;
    totals.skinned += report.info.hasSkins === true ? 1 : 0;
    totals.errors += issues.numErrors;
    totals.warnings += issues.numWarnings;
    totals.infos += issues.numInfos;
    totals.hints += issues.numHints;
    console.log(`${path.relative(process.cwd(), file)}: ` +
                `errors=${issues.numErrors} warnings=${issues.numWarnings} ` +
                `infos=${issues.numInfos} hints=${issues.numHints} ` +
                `skins=${report.info.hasSkins === true} ` +
                `triangles=${report.info.totalTriangleCount} ` +
                `animations=${report.info.animationCount}`);
    for (const message of issues.messages.slice(0, 8)) {
      console.log(`  ${message.severity} ${message.code} ` +
                  `${message.pointer || ''} ${message.message}`);
    }
  }
  console.log(`validator ${validator.version()}: files=${totals.files} ` +
              `skinned=${totals.skinned} ` +
              `errors=${totals.errors} warnings=${totals.warnings} ` +
              `infos=${totals.infos} hints=${totals.hints}`);
  process.exit(totals.errors + totals.warnings > 0 ? 1 : 0);
})();
