'use strict';

const state = {
  client: null,
  diagnostics: null,
  output: null,
  runtimeSubscriptions: [],
  sharedResourcesInstalled: false,
  pendingChanges: new Map()
};

module.exports = { state };
