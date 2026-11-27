import { cp, mkdir, readdir, unlink } from 'node:fs/promises';
import { build } from 'esbuild';

await mkdir('dist/chunks', { recursive: true });
// This directory is owned by esbuild; do not embed obsolete hashed bundles.
for (const entry of await readdir('dist/chunks', { withFileTypes: true })) {
  if (entry.isFile() && entry.name.endsWith('.js')) await unlink('dist/chunks/' + entry.name);
}
await cp('frontend/index.html', 'dist/index.html');
await cp('frontend/style.css', 'dist/style.css');
await cp('frontend/loading.css', 'dist/loading.css');
await cp('frontend/third-party-notices.txt', 'dist/third-party-notices.txt');
await cp('frontend/assets', 'dist/assets', { recursive: true });
await build({ entryPoints: ['frontend/main.ts'], outdir: 'dist', format: 'esm', splitting: true, chunkNames: 'chunks/[name]-[hash]', bundle: true, minify: true, target: 'edge109' });
