'use strict';
const vscode = require('vscode');

function position(value) { return new vscode.Position(value.line || 0, value.character || 0); }
function range(value) { return new vscode.Range(position(value.start), position(value.end)); }
function uri(value) { return vscode.Uri.parse(value); }
function severity(value) {
  return ({ 1: vscode.DiagnosticSeverity.Error, 2: vscode.DiagnosticSeverity.Warning, 3: vscode.DiagnosticSeverity.Information, 4: vscode.DiagnosticSeverity.Hint })[value] ?? vscode.DiagnosticSeverity.Error;
}
function location(value) { return new vscode.Location(uri(value.uri), range(value.range)); }
function edit(value) { return new vscode.TextEdit(range(value.range), value.newText || ''); }
function markdown(contents) {
  if (typeof contents === 'string') return new vscode.MarkdownString(contents);
  if (Array.isArray(contents)) return new vscode.MarkdownString(contents.map(value => typeof value === 'string' ? value : (value.value || '')).join('\\n\\n'));
  return new vscode.MarkdownString(contents?.value || '');
}

module.exports = { position, range, uri, severity, location, edit, markdown };
