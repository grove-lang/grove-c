'use strict';
const vscode = require('vscode');
const c = require('../protocol/converters');

const legend = new vscode.SemanticTokensLegend(
  ['namespace', 'type', 'class', 'struct', 'parameter', 'variable', 'property', 'function', 'method', 'keyword', 'comment', 'string', 'number', 'operator', 'enumMember', 'macro'],
  ['declaration', 'readonly']
);

function documentId(document) { return { uri: document.uri.toString() }; }
function position(value) { return { line: value.line, character: value.character }; }
function settings() { return { tabSize: 4, insertSpaces: true, trimTrailingWhitespace: true, insertFinalNewline: true, trimFinalNewlines: true }; }
function completionKind(kind) {
  return ({ 3: vscode.CompletionItemKind.Module, 12: vscode.CompletionItemKind.Function, 6: vscode.CompletionItemKind.Method, 7: vscode.CompletionItemKind.Field, 23: vscode.CompletionItemKind.Struct, 10: vscode.CompletionItemKind.Enum, 11: vscode.CompletionItemKind.Interface, 14: vscode.CompletionItemKind.Constant, 13: vscode.CompletionItemKind.Variable, 20: vscode.CompletionItemKind.EnumMember, 25: vscode.CompletionItemKind.Snippet, 26: vscode.CompletionItemKind.TypeParameter })[kind] ?? vscode.CompletionItemKind.Text;
}
function toCompletion(result) {
  const values = Array.isArray(result) ? result : (result?.items || []);
  return values.map(item => {
    const completion = new vscode.CompletionItem(item.label || '', completionKind(item.kind));
    completion.detail = item.detail;
    completion.documentation = c.markdown(item.documentation);
    completion.insertText = item.insertTextFormat === 2 ? new vscode.SnippetString(item.insertText || item.label) : (item.insertText || item.label);
    completion.sortText = item.sortText;
    completion.filterText = item.filterText;
    return completion;
  });
}
function toSymbols(items) { return (items || []).map(item => new vscode.DocumentSymbol(item.name, item.detail || '', item.kind || vscode.SymbolKind.Variable, c.range(item.range), c.range(item.selectionRange || item.range))); }
function toWorkspaceSymbols(items) { return (items || []).map(item => new vscode.SymbolInformation(item.name, item.kind || vscode.SymbolKind.Variable, item.containerName || '', c.location(item.location))); }
function flush(flushDocument, document) { try { flushDocument?.(document); } catch (_) {} }

module.exports = { vscode, c, legend, documentId, position, settings, toCompletion, toSymbols, toWorkspaceSymbols, flush };
