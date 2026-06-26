'use strict';
const cp = require('child_process');
const vscode = require('vscode');
const { encodeMessage, readFrame } = require('./framing');
const { resolveToolchainEnvironment } = require('./runtime-config');

class GroveLspClient {
  constructor(output) {
    this.output = output;
    this.process = null;
    this.buffer = Buffer.alloc(0);
    this.nextId = 1;
    this.pending = new Map();
    this.notificationHandlers = new Map();
    this.exitHandlers = new Set();
    this.started = false;
    this.stopping = false;
  }

  trace(message) {
    const level = vscode.workspace.getConfiguration('grove').get('server.trace', 'off');
    if (level !== 'off') this.output.appendLine(message);
  }

  onExit(handler) {
    this.exitHandlers.add(handler);
    return { dispose: () => this.exitHandlers.delete(handler) };
  }

  async start() {
    if (this.started) return;
    this.stopping = false;
    const configuration = vscode.workspace.getConfiguration('grove');
    const command = configuration.get('server.path', 'grove');
    const toolchain = vscode.workspace.getConfiguration('grove.toolchain');
    const runtimePath = String(toolchain.get('runtimePath', '') || '').trim();
    const manifestPath = String(toolchain.get('manifestPath', '') || '').trim();
    const resolvedRuntime = resolveToolchainEnvironment({ runtimePath, manifestPath });
    // The executable owns default runtime discovery. A stale GROVE_HOME from
    // the extension-host process can point at an uninstalled checkout and
    // override that reliable path, so clear discovery overrides unless the
    // user selected a validated runtime/manifest setting in this extension.
    const environment = { ...process.env };
    delete environment.GROVE_HOME;
    delete environment.GROVE_TOOLCHAIN;
    delete environment.GROVE_CORE_MANIFEST;
    Object.assign(environment, resolvedRuntime.environment);
    if (resolvedRuntime.notice) this.output.appendLine(resolvedRuntime.notice);

    const runtimeDescription = resolvedRuntime.description ? ` (${resolvedRuntime.description})` : ' (executable runtime discovery)';
    this.output.appendLine(`Starting Grove language server: ${command} server --stdio${runtimeDescription}`);
    const processHandle = cp.spawn(command, ['server', '--stdio'], { stdio: ['pipe', 'pipe', 'pipe'], env: environment });
    this.process = processHandle;
    processHandle.on('error', error => {
      if (this.process === processHandle) this.failAll(error);
    });
    processHandle.on('exit', (code, signal) => this.handleExit(processHandle, code, signal));
    processHandle.stderr.on('data', data => this.output.append(data.toString()));
    processHandle.stdout.on('data', data => this.receive(data));

    const folders = vscode.workspace.workspaceFolders || [];
    const initialize = await this.request('initialize', {
      processId: process.pid,
      rootUri: folders.length ? folders[0].uri.toString() : null,
      workspaceFolders: folders.map(folder => ({ uri: folder.uri.toString(), name: folder.name })),
      capabilities: {
        general: { positionEncodings: ['utf-16'] },
        textDocument: {
          synchronization: { dynamicRegistration: false, didSave: true },
          completion: { completionItem: { documentationFormat: ['markdown', 'plaintext'] } },
          hover: { contentFormat: ['markdown', 'plaintext'] },
          semanticTokens: { requests: { full: true, range: true }, tokenTypes: [], tokenModifiers: [], formats: ['relative'] },
          rename: { prepareSupport: true },
          formatting: {}, rangeFormatting: {}, definition: {}, declaration: {}, typeDefinition: {}, implementation: {},
          references: {}, documentHighlight: {}, signatureHelp: { signatureInformation: { documentationFormat: ['markdown', 'plaintext'] } },
          codeAction: { codeActionLiteralSupport: { codeActionKind: { valueSet: ['quickfix', 'source.format'] } } },
          documentSymbol: {}, foldingRange: {}
        },
        workspace: { symbol: {} }
      }
    });
    this.capabilities = initialize?.capabilities || {};
    this.notify('initialized', {});
    this.started = true;
  }

  handleExit(processHandle, code, signal) {
    if (this.process !== processHandle) return;
    const deliberate = this.stopping;
    this.process = null;
    this.started = false;
    const error = new Error(`Grove language server exited (${code ?? signal ?? 'unknown'}).`);
    this.output.appendLine(`Grove language server stopped (code=${code}, signal=${signal || 'none'}).`);
    this.failAll(error);
    if (!deliberate) {
      for (const handler of [...this.exitHandlers]) {
        try { handler(error); } catch (_) {}
      }
    }
  }

  stop() {
    const processHandle = this.process;
    if (!processHandle) return;
    this.stopping = true;
    try { this.request('shutdown', null).catch(() => {}); this.notify('exit', null); } catch (_) {}
    try { processHandle.kill(); } catch (_) {}
    this.process = null;
    this.started = false;
    this.failAll(new Error('Grove language server stopped.'));
  }

  failAll(error) {
    for (const [, pending] of this.pending) pending.reject(error);
    this.pending.clear();
  }

  onNotification(method, handler) {
    this.notificationHandlers.set(method, handler);
  }

  send(payload) {
    if (!this.process?.stdin?.writable) throw new Error('Grove language server is not running.');
    const { body, frame } = encodeMessage(payload);
    this.trace(`→ ${payload.method || 'response'} ${body.toString('utf8')}`);
    this.process.stdin.write(frame);
  }

  request(method, params) {
    if (this.pending.size >= 128) return Promise.reject(new Error('Grove language server request queue is saturated.'));
    const id = this.nextId++;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject });
      try { this.send({ jsonrpc: '2.0', id, method, params }); }
      catch (error) { this.pending.delete(id); reject(error); }
    });
  }

  notify(method, params) {
    this.send({ jsonrpc: '2.0', method, params });
  }

  receive(chunk) {
    this.buffer = Buffer.concat([this.buffer, chunk]);
    for (;;) {
      const frame = readFrame(this.buffer);
      this.buffer = frame.buffer;
      if (frame.incomplete) return;
      if (frame.error) {
        this.output.appendLine(frame.error.message);
        this.failAll(frame.error);
        return;
      }
      if (frame.jsonError) {
        this.output.appendLine(`Invalid LSP JSON: ${frame.jsonError.message}`);
        continue;
      }
      this.trace(`← ${frame.message.method || 'response'} ${frame.body.toString('utf8')}`);
      this.dispatch(frame.message);
    }
  }

  dispatch(message) {
    if (Object.prototype.hasOwnProperty.call(message, 'id') && !message.method) {
      const pending = this.pending.get(message.id);
      if (!pending) return;
      this.pending.delete(message.id);
      if (message.error) pending.reject(new Error(message.error.message || 'LSP error'));
      else pending.resolve(message.result);
      return;
    }
    if (message.method) this.notificationHandlers.get(message.method)?.(message.params);
  }
}

module.exports = { GroveLspClient };
