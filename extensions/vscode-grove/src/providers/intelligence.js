'use strict';
const { vscode, c, documentId, position, flush } = require('./common');

function workspaceEdit(changes) {
  const edit = new vscode.WorkspaceEdit();
  for (const [uriString, edits] of Object.entries(changes || {})) {
    edit.set(c.uri(uriString), (edits || []).map(c.edit));
  }
  return edit;
}

function codeActionKind(kind) {
  if (kind === 'quickfix') return vscode.CodeActionKind.QuickFix;
  if (kind === 'source.format') return vscode.CodeActionKind.Source.append('format');
  return undefined;
}

function toCodeActions(values) {
  return (values || []).map(value => {
    const action = new vscode.CodeAction(value.title || 'Grove action', codeActionKind(value.kind));
    if (value.edit?.changes) action.edit = workspaceEdit(value.edit.changes);
    if (typeof value.isPreferred === 'boolean') action.isPreferred = value.isPreferred;
    return action;
  });
}

function toSignatureHelp(value) {
  if (!value || !Array.isArray(value.signatures) || !value.signatures.length) return null;
  const help = new vscode.SignatureHelp();
  help.activeSignature = value.activeSignature || 0;
  help.activeParameter = value.activeParameter || 0;
  help.signatures = value.signatures.map(signature => {
    const information = new vscode.SignatureInformation(signature.label || '', c.markdown(signature.documentation));
    information.parameters = (signature.parameters || []).map(parameter =>
      new vscode.ParameterInformation(parameter.label || '', c.markdown(parameter.documentation))
    );
    return information;
  });
  return help;
}

function registerIntelligence(context, client, flushDocument, selector) {
  context.subscriptions.push(
    vscode.languages.registerSignatureHelpProvider(selector, {
      provideSignatureHelp: (document, cursor) => {
        flush(flushDocument, document);
        return client.request('textDocument/signatureHelp', {
          textDocument: documentId(document), position: position(cursor)
        }).then(toSignatureHelp);
      }
    }, '(', ','),
    vscode.languages.registerTypeDefinitionProvider(selector, {
      provideTypeDefinition: (document, cursor) => {
        flush(flushDocument, document);
        return client.request('textDocument/typeDefinition', {
          textDocument: documentId(document), position: position(cursor)
        }).then(values => (values || []).map(c.location));
      }
    }),
    vscode.languages.registerImplementationProvider(selector, {
      provideImplementation: (document, cursor) => {
        flush(flushDocument, document);
        return client.request('textDocument/implementation', {
          textDocument: documentId(document), position: position(cursor)
        }).then(values => (values || []).map(c.location));
      }
    }),
    vscode.languages.registerDocumentHighlightProvider(selector, {
      provideDocumentHighlights: (document, cursor) => {
        flush(flushDocument, document);
        return client.request('textDocument/documentHighlight', {
          textDocument: documentId(document), position: position(cursor)
        }).then(values => (values || []).map(value =>
          new vscode.DocumentHighlight(c.range(value.range), value.kind || vscode.DocumentHighlightKind.Text)
        ));
      }
    }),
    vscode.languages.registerCodeActionsProvider(selector, {
      provideCodeActions: (document, range, context) => {
        flush(flushDocument, document);
        return client.request('textDocument/codeAction', {
          textDocument: documentId(document),
          range: { start: position(range.start), end: position(range.end) },
          context: { diagnostics: (context.diagnostics || []).map(diagnostic => ({ message: diagnostic.message })) }
        }).then(toCodeActions);
      }
    }, {
      providedCodeActionKinds: [vscode.CodeActionKind.QuickFix, vscode.CodeActionKind.Source.append('format')]
    })
  );
}

module.exports = { registerIntelligence };
