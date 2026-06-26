'use strict';
const { registerCompletion } = require('./completion');
const { registerNavigation } = require('./navigation');
const { registerFormatting } = require('./formatting');
const { registerStructure } = require('./structure');
const { registerIntelligence } = require('./intelligence');

function registerProviders(context, client, flushDocument) {
  const selector = { language: 'grove', scheme: 'file' };
  registerCompletion(context, client, flushDocument, selector);
  registerNavigation(context, client, flushDocument, selector);
  registerFormatting(context, client, flushDocument, selector);
  registerStructure(context, client, flushDocument, selector);
  registerIntelligence(context, client, flushDocument, selector);
}

module.exports = { registerProviders };
