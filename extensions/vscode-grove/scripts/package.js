'use strict';

const { spawnSync } = require('child_process');

// VSCE's transient dependency graph currently includes an optional signing
// helper whose postinstall fetches a platform binary. Grove creates an unsigned
// VSIX and never calls that helper, so executing lifecycle hooks adds a network
// and platform dependency without contributing to the artifact. The overlay
// applies only to this spawned `npx`; it does not change the user's npm config.
const environment = { ...process.env, npm_config_ignore_scripts: 'true' };
const npx = process.platform === 'win32' ? 'npx.cmd' : 'npx';
const result = spawnSync(npx, ['--yes', '@vscode/vsce@3.9.2', 'package'], {
  stdio: 'inherit',
  env: environment
});

if (result.error) {
  console.error(`Grove VS Code packaging: cannot start ${npx}: ${result.error.message}`);
  process.exit(1);
}
process.exit(typeof result.status === 'number' ? result.status : 1);
