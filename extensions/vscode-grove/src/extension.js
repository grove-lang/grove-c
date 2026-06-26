'use strict';
const runtime = require('./runtime/lifecycle');

function activate(context) {
  return runtime.activate(context);
}

function deactivate() {
  return runtime.deactivate();
}

module.exports = { activate, deactivate };
