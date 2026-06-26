'use strict';
const { vscode, c, legend, documentId, toSymbols, toWorkspaceSymbols, flush } = require('./common');

function registerStructure(context, client, flushDocument, selector) {
  context.subscriptions.push(
    vscode.languages.registerDocumentSymbolProvider(selector, { provideDocumentSymbols: document => { flush(flushDocument, document); return client.request('textDocument/documentSymbol', { textDocument: documentId(document) }).then(toSymbols); } }),
    vscode.languages.registerWorkspaceSymbolProvider({ provideWorkspaceSymbols: query => client.request('workspace/symbol', { query }).then(toWorkspaceSymbols) }),
    vscode.languages.registerFoldingRangeProvider(selector, { provideFoldingRanges: document => { flush(flushDocument, document); return client.request('textDocument/foldingRange', { textDocument: documentId(document) }).then(values => (values || []).map(value => new vscode.FoldingRange(value.startLine, value.endLine, value.kind))); } }),
    vscode.languages.registerDocumentSemanticTokensProvider(selector, {
      provideDocumentSemanticTokens: async document => {
        flush(flushDocument, document);
        const result = await client.request('textDocument/semanticTokens/full', { textDocument: documentId(document) });
        const builder = new vscode.SemanticTokensBuilder(legend);
        const data = result?.data || [];
        let line = 0;
        let character = 0;
        for (let index = 0; index + 4 < data.length; index += 5) {
          line += data[index];
          character = data[index] ? data[index + 1] : character + data[index + 1];
          builder.push(line, character, data[index + 2], data[index + 3], data[index + 4]);
        }
        return builder.build();
      }
    }, legend)
  );
}

module.exports = { registerStructure };
