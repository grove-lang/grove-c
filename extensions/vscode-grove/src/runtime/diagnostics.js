'use strict';
const vscode = require('vscode');
const { range, severity, uri } = require('../protocol/converters');
const { state } = require('./state');

function installDiagnostics(client) {
  client.onNotification('textDocument/publishDiagnostics', params => {
    const enabled = vscode.workspace.getConfiguration('grove').get('diagnostics.enable', true);
    if (state.client !== client || !enabled) return;
    const values = (params.diagnostics || []).map(item => {
      const diagnostic = new vscode.Diagnostic(range(item.range), item.message || 'Grove diagnostic', severity(item.severity));
      diagnostic.source = item.source || 'grove';
      diagnostic.code = item.code;
      return diagnostic;
    });
    state.diagnostics.set(uri(params.uri), values);
  });
}

module.exports = { installDiagnostics };
