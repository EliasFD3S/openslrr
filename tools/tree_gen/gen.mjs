// Generates the map trees from EZ-Tree presets (MIT, github.com/dgreenheck/ez-tree).
// Writes one JSON file per mesh into the folder given as the first argument;
// scripts/build_trees.py turns them into SCX v4 meshes and DDS textures.
//
//   node gen.mjs <out folder>
//
// Each tree: the preset, a lighter build for the triangle budget (fewer
// branch rings and sides, fewer but larger leaf cards), scaled to the stock
// tree's height, with the leaves' normals bent toward the canopy's outside
// ("rounded normals") so the crown shades as one volume.
import { mkdirSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';

// EZ-Tree's texture loader touches the DOM at import; the geometry does not
// need it.
const element = () => ({
  style: {}, addEventListener() {}, removeEventListener() {}, setAttribute() {},
  getContext() { return null; }, appendChild() {},
});
globalThis.document = { createElementNS: element, createElement: element };
globalThis.self = globalThis;
const { Tree } = await import('@dgreenheck/ez-tree');

const out = process.argv[2];
if (!out) throw new Error('usage: node gen.mjs <out folder>');
mkdirSync(out, { recursive: true });

// file: stock mesh name; preset; height in metres (stock bounds); triangle
// budget; seed; lod: the far mesh (coarser branches, bigger cards);
// leafArea: extra leaf area (the ash preset's crown is sparse).
const TREES = [
  { file: 'fa03a', preset: 'Oak Medium', height: 3.4, budget: 1800, seed: 1103 },
  { file: 'fa06a_03', preset: 'Oak Medium', height: 6.4, budget: 2800, seed: 2206 },
  { file: 'fa06a_04', preset: 'Ash Medium', height: 6.4, budget: 2800, seed: 3306, leafArea: 3 },
  { file: 'fa12a_03', preset: 'Oak Medium', height: 10.6, budget: 4500, seed: 4412 },
  { file: 'fa12a_04', preset: 'Ash Medium', height: 10.6, budget: 4500, seed: 5512, leafArea: 3 },
  { file: 'lod_fa3', preset: 'Oak Small', height: 3.4, budget: 360, seed: 1103, lod: true },
  { file: 'lod_fa6', preset: 'Oak Medium', height: 6.4, budget: 300, seed: 2206, lod: true },
  { file: 'lod_fa12', preset: 'Oak Medium', height: 10.6, budget: 400, seed: 4412, lod: true },
];

function build(spec, leafScale, childScale = 1) {
  const tree = new Tree();
  tree.loadPreset(spec.preset);
  const o = tree.options;
  o.seed = spec.seed;
  const b = o.branch;
  for (const level of Object.keys(b.children))
    b.children[level] = Math.max(1, Math.round(b.children[level] * childScale));
  for (const level of Object.keys(b.sections)) {
    b.sections[level] = Math.max(2, Math.round(b.sections[level] * (spec.lod ? 0.35 : 0.5)));
    b.segments[level] = Math.max(3, Math.round(b.segments[level] * (spec.lod ? 0.5 : 0.6)));
  }
  // The finest twigs hide behind the leaves: drop that level and let the
  // leaves grow on the level above.
  b.levels = Math.max(1, b.levels - 1);
  o.leaves.count = Math.max(1, Math.round(o.leaves.count / leafScale));
  // Larger cards than the plain area match: the cutout leaves gaps, and a
  // sparse crown reads as a dead tree from the road.
  o.leaves.size *= Math.sqrt(leafScale) * (spec.lod ? 5 : 1.5) * Math.sqrt(spec.leafArea ?? 1);
  tree.generate();
  return tree;
}

function triangles(tree) {
  return tree.branchesMesh.geometry.index.count / 3 + tree.leavesMesh.geometry.index.count / 3;
}

function arrays(geometry) {
  return {
    positions: Array.from(geometry.attributes.position.array),
    normals: Array.from(geometry.attributes.normal.array),
    uvs: Array.from(geometry.attributes.uv.array),
    indices: Array.from(geometry.index.array),
  };
}

for (const spec of TREES) {
  // Fewer branches until they take at most half the budget, then fewer,
  // larger leaf cards until the tree fits.
  let children = 1, scale = 0.25;
  const branchTris = (t) => t.branchesMesh.geometry.index.count / 3;
  let tree = build(spec, 64, children);
  while (branchTris(tree) > spec.budget * 0.3 && children > 0.1) {
    children *= 0.85;
    tree = build(spec, 64, children);
  }
  tree = build(spec, scale, children);
  while (triangles(tree) > spec.budget && scale < 64) {
    scale *= 1.15;
    tree = build(spec, scale, children);
  }
  const branches = arrays(tree.branchesMesh.geometry);
  const leaves = arrays(tree.leavesMesh.geometry);
  // Metres: the stock height, base on the ground.
  let minY = Infinity, maxY = -Infinity;
  for (const part of [branches, leaves])
    for (let i = 1; i < part.positions.length; i += 3) {
      minY = Math.min(minY, part.positions[i]);
      maxY = Math.max(maxY, part.positions[i]);
    }
  const unit = spec.height / (maxY - minY);
  for (const part of [branches, leaves])
    for (let i = 0; i < part.positions.length; i += 3) {
      part.positions[i] *= unit;
      part.positions[i + 1] = (part.positions[i + 1] - minY) * unit;
      part.positions[i + 2] *= unit;
    }
  // Rounded normals: from the canopy's centre, scaled by its extent.
  const lo = [Infinity, Infinity, Infinity], hi = [-Infinity, -Infinity, -Infinity];
  for (let i = 0; i < leaves.positions.length; i += 3)
    for (let a = 0; a < 3; ++a) {
      lo[a] = Math.min(lo[a], leaves.positions[i + a]);
      hi[a] = Math.max(hi[a], leaves.positions[i + a]);
    }
  const centre = lo.map((v, a) => (v + hi[a]) / 2);
  const radius = lo.map((v, a) => Math.max((hi[a] - v) / 2, 0.01));
  for (let i = 0; i < leaves.normals.length; i += 3) {
    const n = [0, 1, 2].map((a) => (leaves.positions[i + a] - centre[a]) / radius[a]);
    n[1] += 0.25;  // a little sky-facing: the crown's top catches the sun
    const len = Math.hypot(...n) || 1;
    for (let a = 0; a < 3; ++a) leaves.normals[i + a] = n[a] / len;
  }
  const result = {
    file: spec.file, preset: spec.preset, seed: spec.seed, lod: !!spec.lod,
    leafType: tree.options.leaves.type, barkType: tree.options.bark.type,
    barkScale: tree.options.bark.textureScale,
    triangles: triangles(tree), branches, leaves,
  };
  writeFileSync(join(out, `${spec.file}.json`), JSON.stringify(result));
  console.log(`${spec.file.padEnd(9)} ${spec.preset.padEnd(11)} ${String(result.triangles).padStart(5)} tris ` +
              `(branches ${branches.indices.length / 3}, leaves ${leaves.indices.length / 3}), leaf scale ${scale.toFixed(2)}`);
}
