'use strict';

const fs = require('fs');
const path = require('path');

function normalizedPath(value) {
  const text = String(value || '').trim();
  return text ? path.resolve(text) : '';
}

function readableFile(candidate) {
  try { return fs.statSync(candidate).isFile(); } catch (_) { return false; }
}

function readableDirectory(candidate) {
  try { return fs.statSync(candidate).isDirectory(); } catch (_) { return false; }
}

/* The runtime registry is the sole owner of the default profile name. The
 * extension intentionally does not embed an architecture or target triple:
 * that would make it stale when a runtime installs a new default. */
function registryDefaultProfile(registryPath) {
  let source = '';
  try { source = fs.readFileSync(registryPath, 'utf8'); } catch (_) { return ''; }
  for (const rawLine of source.split(/\r?\n/)) {
    const line = rawLine.replace(/#.*/, '').trim();
    const match = /^default\s*=\s*"([^"]+)"\s*$/.exec(line);
    if (!match) continue;
    const profile = match[1];
    // A registry profile is one directory name, never a relative path.
    if (profile && profile !== '.' && profile !== '..' && !/[\\/]/.test(profile)) return profile;
    return '';
  }
  return '';
}

function defaultManifestForRuntime(runtimeRoot) {
  const registry = path.join(runtimeRoot, 'toolchain', 'DEFAULT.conf');
  const profile = registryDefaultProfile(registry);
  if (!profile) return { profile: '', manifest: '' };
  const toolchainRoot = path.resolve(runtimeRoot, 'toolchain');
  const profileRoot = path.resolve(toolchainRoot, profile);
  const relative = path.relative(toolchainRoot, profileRoot);
  if (!relative || relative.startsWith('..') || path.isAbsolute(relative)) return { profile: '', manifest: '' };
  const manifest = path.join(profileRoot, 'core', 'CORE-MANIFEST.conf');
  return readableFile(manifest) ? { profile, manifest } : { profile: '', manifest: '' };
}

function resolveToolchainEnvironment({ runtimePath = '', manifestPath = '' } = {}) {
  const environment = {};
  const explicitManifest = normalizedPath(manifestPath);
  if (explicitManifest) {
    if (!readableFile(explicitManifest) || path.basename(explicitManifest) !== 'CORE-MANIFEST.conf') {
      return {
        environment,
        description: '',
        source: 'invalid-manifest',
        notice: `Grove manifest setting ignored: expected a readable CORE-MANIFEST.conf: ${explicitManifest}`
      };
    }
    return {
      environment: { GROVE_CORE_MANIFEST: explicitManifest },
      description: `manifest: ${explicitManifest}`,
      source: 'manifest',
      notice: ''
    };
  }

  const runtimeRoot = normalizedPath(runtimePath);
  if (!runtimeRoot) return { environment, description: '', source: 'executable', notice: '' };
  if (!readableDirectory(runtimeRoot)) {
    return {
      environment,
      description: '',
      source: 'missing-runtime',
      notice: `Grove runtime setting ignored: directory does not exist: ${runtimeRoot}`
    };
  }

  const registry = path.join(runtimeRoot, 'toolchain', 'DEFAULT.conf');
  if (!readableFile(registry)) {
    return {
      environment,
      description: '',
      source: 'invalid-runtime',
      notice: `Grove runtime setting ignored: expected toolchain/DEFAULT.conf below ${runtimeRoot}`
    };
  }

  const selected = defaultManifestForRuntime(runtimeRoot);
  if (!selected.manifest) {
    return {
      environment,
      description: '',
      source: 'invalid-runtime-profile',
      notice: `Grove runtime setting ignored: DEFAULT.conf does not select an installed core manifest below ${runtimeRoot}`
    };
  }

  return {
    environment: { GROVE_HOME: runtimeRoot, GROVE_CORE_MANIFEST: selected.manifest },
    description: `runtime: ${runtimeRoot} (toolchain: ${selected.profile})`,
    source: 'runtime',
    notice: ''
  };
}

module.exports = {
  readableFile,
  readableDirectory,
  normalizedPath,
  registryDefaultProfile,
  defaultManifestForRuntime,
  resolveToolchainEnvironment
};
