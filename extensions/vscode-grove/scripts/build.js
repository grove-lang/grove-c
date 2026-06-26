'use strict';
const fs = require('fs');
const path = require('path');

const root = path.resolve(__dirname, '..');
const source = path.join(root, 'src');
const output = path.join(root, 'dist');
fs.rmSync(output, { recursive: true, force: true });
fs.cpSync(source, output, { recursive: true, filter: entry => path.basename(entry) !== 'README.md' });
console.log('Built VS Code extension files in dist/.');
