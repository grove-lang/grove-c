'use strict';

const MAX_MESSAGE_BYTES = 64 * 1024 * 1024;

function encodeMessage(payload) {
  const body = Buffer.from(JSON.stringify(payload), 'utf8');
  const header = Buffer.from(`Content-Length: ${body.length}\r\n\r\n`, 'ascii');
  return { body, frame: Buffer.concat([header, body]) };
}

function readFrame(buffer) {
  const separator = buffer.indexOf('\r\n\r\n');
  if (separator < 0) return { incomplete: true, buffer };

  const header = buffer.subarray(0, separator).toString('ascii');
  const match = /(?:^|\r\n)content-length\s*:\s*(\d+)/i.exec(header);
  if (!match) return { error: new Error('Invalid LSP frame header.'), buffer: Buffer.alloc(0) };

  const length = Number(match[1]);
  if (!Number.isSafeInteger(length) || length < 0 || length > MAX_MESSAGE_BYTES) {
    return { error: new Error('Grove language server sent an invalid response size.'), buffer: Buffer.alloc(0) };
  }

  const start = separator + 4;
  if (buffer.length < start + length) return { incomplete: true, buffer };
  const body = buffer.subarray(start, start + length);
  const rest = buffer.subarray(start + length);
  try {
    return { body, message: JSON.parse(body.toString('utf8')), buffer: rest };
  } catch (error) {
    return { jsonError: error, body, buffer: rest };
  }
}

module.exports = { encodeMessage, readFrame };
