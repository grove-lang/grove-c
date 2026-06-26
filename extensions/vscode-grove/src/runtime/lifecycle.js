'use strict';
const vscode = require('vscode');
const { GroveLspClient } = require('../lsp/client');
const { registerProviders } = require('../providers');
const { state } = require('./state');
const { syncable, textDocument, safeNotify, flushDocument, installRuntime, disposeRuntime } = require('./documents');
const { installDiagnostics } = require('./diagnostics');

function installSharedResources(context) {
  if (state.sharedResourcesInstalled) return;
  state.sharedResourcesInstalled = true;
  context.subscriptions.push(state.output, state.diagnostics);
}

async function stopClient() {
  disposeRuntime();
  const client = state.client;
  state.client = null;
  client?.stop();
}

async function start(context) {
  if (state.client?.started) return state.client;
  state.output = state.output || vscode.window.createOutputChannel('Grove Language Server');
  state.diagnostics = state.diagnostics || vscode.languages.createDiagnosticCollection('grove');
  installSharedResources(context);

  const client = new GroveLspClient(state.output);
  state.client = client;
  installDiagnostics(client);
  client.onExit(error => restartAfterExit(context, client, error));

  try { await client.start(); }
  catch (error) {
    if (state.client === client) state.client = null;
    client.stop();
    throw error;
  }
  if (state.client !== client) {
    client.stop();
    return state.client;
  }

  installRuntime(client);
  registerProviders(context, client, document => flushDocument(client, document));
  for (const document of vscode.workspace.textDocuments.filter(syncable)) {
    safeNotify(client, 'textDocument/didOpen', { textDocument: textDocument(document) });
  }
  return client;
}

function restartAfterExit(context, client, error) {
  if (state.client !== client) return;
  state.output?.appendLine(`Grove LSP exited unexpectedly: ${error.message}`);
  disposeRuntime();
  state.client = null;
  setTimeout(() => {
    if (state.client) return;
    start(context).catch(restartError => {
      state.output?.appendLine(restartError.stack || String(restartError));
      vscode.window.showErrorMessage(`Could not restart Grove language server: ${restartError.message}`);
    });
  }, 500);
}

function runtimeConfigurationChanged(event) {
  return event.affectsConfiguration('grove.server.path') ||
    event.affectsConfiguration('grove.toolchain.runtimePath') ||
    event.affectsConfiguration('grove.toolchain.manifestPath');
}

async function restartForRuntimeConfiguration(context) {
  state.output?.appendLine('Grove runtime configuration changed; restarting the language server.');
  await stopClient();
  state.diagnostics?.clear();
  await start(context);
}

function activate(context) {
  context.subscriptions.push(
    vscode.workspace.onDidChangeConfiguration(event => {
      if (!runtimeConfigurationChanged(event)) return;
      restartForRuntimeConfiguration(context).catch(error => {
        state.output?.appendLine(error.stack || String(error));
        vscode.window.showErrorMessage(`Could not restart Grove language server: ${error.message}`);
      });
    }),
    vscode.commands.registerCommand('grove.restartServer', async () => {
      await stopClient();
      state.diagnostics?.clear();
      await start(context);
      vscode.window.showInformationMessage('Grove language server restarted.');
    }),
    vscode.commands.registerCommand('grove.showServerOutput', () => state.output?.show(true)),
    { dispose: () => { void stopClient(); } }
  );
  return start(context).catch(error => {
    vscode.window.showErrorMessage(`Could not start Grove language server: ${error.message}`);
    state.output?.appendLine(error.stack || String(error));
  });
}

function deactivate() {
  return stopClient();
}

module.exports = { activate, deactivate, start, stopClient };
