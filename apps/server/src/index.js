'use strict';

const path = require('node:path');
const { openDatabase } = require('./database');
const { createOrderService } = require('./order');
const { createServer } = require('./websocket');

function parseNonNegInt(raw, fallback) {
  if (raw === undefined || raw === '') return fallback;
  const value = Number(raw);
  if (!Number.isInteger(value) || value < 0) {
    throw new Error(`올바르지 않은 정수 설정값: ${raw}`);
  }
  return value;
}

/** Start the order server with SQLite persistence and WebSocket v1 endpoints. */
async function startApp(env = process.env) {
  const host = env.HOST || '127.0.0.1';
  const port = parseNonNegInt(env.PORT, 8080);
  const dbPath = env.DB_PATH || path.resolve(__dirname, '../../../data/db/logistics.db');
  const registeredKiosks = (env.KIOSK_IDS || 'KIOSK_A')
    .split(',')
    .map((item) => item.trim())
    .filter(Boolean);
  const initialStock = {
    RED: parseNonNegInt(env.INITIAL_STOCK_RED, 3),
    GREEN: parseNonNegInt(env.INITIAL_STOCK_GREEN, 3),
    BLUE: parseNonNegInt(env.INITIAL_STOCK_BLUE, 3),
  };

  const logger = (msg) => console.error(`[rlp-server] ${msg}`);
  const db = openDatabase({ dbPath, initialStock });
  const orderService = createOrderService({ db, registeredKiosks, logger });
  const server = createServer({ host, port, orderService, logger });

  const bound = await server.start();
  console.log(`[rlp-server] listening on ws://${bound.host}:${bound.port} (db=${dbPath})`);

  async function shutdown() {
    await server.close();
    db.close();
  }

  return { db, orderService, server, bound, shutdown };
}

if (require.main === module) {
  startApp()
    .then(({ shutdown }) => {
      let closing = false;
      const onSignal = () => {
        if (closing) return;
        closing = true;
        shutdown()
          .then(() => process.exit(0))
          .catch((err) => {
            console.error(err);
            process.exit(1);
          });
      };
      process.on('SIGINT', onSignal);
      process.on('SIGTERM', onSignal);
    })
    .catch((err) => {
      console.error(err);
      process.exit(1);
    });
}

module.exports = { startApp };
