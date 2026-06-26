'use strict';
const vscode = require('vscode');
const { state } = require('./state');

const CHANGE_DEBOUNCE_MS = 120;

function syncable(document) {
  return document.languageId === 'grove';
}

function textDocument(document) {
  return { uri: document.uri.toString(), languageId: document.languageId, version: document.version, text: document.getText() };
}

function safeNotify(client, method, params) {
  if (state.client !== client || !client?.started) return false;
  try { client.notify(method, params); return true; }
  catch (error) { state.output?.appendLine(`Grove LSP notification ${method} failed: ${error.message}`); return false; }
}

function clearPendingChanges(client) {
  for (const [key, pending] of state.pendingChanges) {
    if (client && pending.client !== client) continue;
    clearTimeout(pending.timer);
    state.pendingChanges.delete(key);
  }
}

function flushChange(client, key) {
  const pending = state.pendingChanges.get(key);
  if (!pending || pending.client !== client) return false;
  clearTimeout(pending.timer);
  state.pendingChanges.delete(key);
  return safeNotify(client, 'textDocument/didChange', {
    textDocument: { uri: pending.uri, version: pending.version },
    contentChanges: [{ text: pending.text }]
  });
}

function queueChange(client, document) {
  const key = document.uri.toString();
  const old = state.pendingChanges.get(key);
  if (old) clearTimeout(old.timer);
  const pending = {
    client,
    uri: key,
    version: document.version,
    text: document.getText(),
    timer: setTimeout(() => flushChange(client, key), CHANGE_DEBOUNCE_MS)
  };
  state.pendingChanges.set(key, pending);
}

function flushDocument(client, document) {
  return flushChange(client, document.uri.toString());
}

function disposeRuntime() {
  clearPendingChanges();
  for (const subscription of state.runtimeSubscriptions.splice(0)) subscription.dispose();
}

function installRuntime(client) {
  disposeRuntime();
  state.runtimeSubscriptions.push(
    vscode.workspace.onDidOpenTextDocument(document => {
      if (syncable(document)) safeNotify(client, 'textDocument/didOpen', { textDocument: textDocument(document) });
    }),
    vscode.workspace.onDidChangeTextDocument(event => {
      if (syncable(event.document)) queueChange(client, event.document);
    }),
    vscode.workspace.onDidSaveTextDocument(document => {
      if (!syncable(document)) return;
      flushDocument(client, document);
      safeNotify(client, 'textDocument/didSave', { textDocument: { uri: document.uri.toString() } });
    }),
    vscode.workspace.onDidCloseTextDocument(document => {
      if (!syncable(document)) return;
      const pending = state.pendingChanges.get(document.uri.toString());
      if (pending) { clearTimeout(pending.timer); state.pendingChanges.delete(document.uri.toString()); }
      state.diagnostics?.delete(document.uri);
      safeNotify(client, 'textDocument/didClose', { textDocument: { uri: document.uri.toString() } });
    })
  );
}

module.exports = { syncable, textDocument, safeNotify, clearPendingChanges, flushDocument, installRuntime, disposeRuntime };
