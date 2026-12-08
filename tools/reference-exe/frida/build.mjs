import { build } from 'esbuild';
import { readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';

const here = dirname(fileURLToPath(import.meta.url));
const entryDir = join(here, 'src');

const entries = readdirSync(entryDir)
  .filter((f) => /^(m\d|eval|probe|r\d).*\.ts$/.test(f))
  .map((f) => join(entryDir, f));

await build({
  entryPoints: entries,
  outdir: join(here, 'out'),
  bundle: true,
  format: 'iife',
  target: 'es2020',
  platform: 'neutral',
  logLevel: 'info'
});
