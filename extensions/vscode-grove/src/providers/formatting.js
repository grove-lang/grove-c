'use strict';
const { vscode, c, documentId, position, settings, flush } = require('./common');

function registerFormatting(context, client, flushDocument, selector) {
  context.subscriptions.push(
    vscode.languages.registerDocumentFormattingEditProvider(selector, { provideDocumentFormattingEdits: document => { flush(flushDocument, document); return client.request('textDocument/formatting', { textDocument: documentId(document), options: settings() }).then(values => (values || []).map(c.edit)); } }),
    vscode.languages.registerDocumentRangeFormattingEditProvider(selector, { provideDocumentRangeFormattingEdits: (document, range) => { flush(flushDocument, document); return client.request('textDocument/rangeFormatting', { textDocument: documentId(document), range: c.range({ start: position(range.start), end: position(range.end) }), options: settings() }).then(values => (values || []).map(c.edit)); } })
  );
}

module.exports = { registerFormatting };
