'use strict';
const { vscode, documentId, position, toCompletion, flush } = require('./common');

function registerCompletion(context, client, flushDocument, selector) {
  context.subscriptions.push(vscode.languages.registerCompletionItemProvider(selector, {
    provideCompletionItems: (document, cursor) => {
      flush(flushDocument, document);
      return client.request('textDocument/completion', { textDocument: documentId(document), position: position(cursor) }).then(toCompletion);
    }
  }, '.', ':', '@', '[', ' ', '{', ','));
}

module.exports = { registerCompletion };
