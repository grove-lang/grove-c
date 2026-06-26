'use strict';
const { vscode, c, documentId, position, flush } = require('./common');

function registerNavigation(context, client, flushDocument, selector) {
  context.subscriptions.push(
    vscode.languages.registerHoverProvider(selector, { provideHover: (document, cursor) => { flush(flushDocument, document); return client.request('textDocument/hover', { textDocument: documentId(document), position: position(cursor) }).then(value => value ? new vscode.Hover(c.markdown(value.contents), value.range ? c.range(value.range) : undefined) : null); } }),
    vscode.languages.registerDefinitionProvider(selector, { provideDefinition: (document, cursor) => { flush(flushDocument, document); return client.request('textDocument/definition', { textDocument: documentId(document), position: position(cursor) }).then(values => (values || []).map(c.location)); } }),
    vscode.languages.registerDeclarationProvider(selector, { provideDeclaration: (document, cursor) => { flush(flushDocument, document); return client.request('textDocument/declaration', { textDocument: documentId(document), position: position(cursor) }).then(values => (values || []).map(c.location)); } }),
    vscode.languages.registerReferenceProvider(selector, { provideReferences: (document, cursor, options) => { flush(flushDocument, document); return client.request('textDocument/references', { textDocument: documentId(document), position: position(cursor), context: { includeDeclaration: !!options.includeDeclaration } }).then(values => (values || []).map(c.location)); } }),
    vscode.languages.registerRenameProvider(selector, {
      prepareRename: (document, cursor) => { flush(flushDocument, document); return client.request('textDocument/prepareRename', { textDocument: documentId(document), position: position(cursor) }).then(value => value?.range ? { range: c.range(value.range), placeholder: value.placeholder } : null); },
      provideRenameEdits: (document, cursor, newName) => { flush(flushDocument, document); return client.request('textDocument/rename', { textDocument: documentId(document), position: position(cursor), newName }).then(value => { const edit = new vscode.WorkspaceEdit(); for (const [uriString, edits] of Object.entries(value?.changes || {})) edit.set(c.uri(uriString), edits.map(c.edit)); return edit; }); }
    })
  );
}

module.exports = { registerNavigation };
