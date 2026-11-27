import { cp, mkdir } from 'node:fs/promises';
import { build } from 'esbuild';

await mkdir('dist', { recursive: true });
await cp('frontend/index.html', 'dist/index.html');
await cp('frontend/style.css', 'dist/style.css');
await cp('frontend/loading.css', 'dist/loading.css');
await cp('frontend/third-party-notices.txt', 'dist/third-party-notices.txt');
await cp('frontend/assets', 'dist/assets', { recursive: true });
await build({ entryPoints: ['frontend/main.ts'], outfile: 'dist/main.js', bundle: true, minify: true, target: 'edge109' });
