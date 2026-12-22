'use strict';

const fs = require('node:fs');
const path = require('node:path');
const { DatabaseSync } = require('node:sqlite');
const { COLORS } = require('./protocol');

const SCHEMA_PATH = path.resolve(__dirname, '../sql/schema.sql');

/** Open and initialize the SQLite order/inventory database. */
function openDatabase({ dbPath, initialStock = { RED: 3, GREEN: 3, BLUE: 3 } }) {
  if (!dbPath) throw new Error('dbPath가 필요합니다.');
  if (dbPath !== ':memory:') {
    fs.mkdirSync(path.dirname(dbPath), { recursive: true });
  }

  const db = new DatabaseSync(dbPath);
  if (dbPath !== ':memory:') {
    db.exec('PRAGMA journal_mode = WAL;');
  }
  db.exec('PRAGMA foreign_keys = ON;');
  db.exec('PRAGMA busy_timeout = 5000;');
  db.exec(fs.readFileSync(SCHEMA_PATH, 'utf8'));

  const now = new Date().toISOString();
  const seedStmt = db.prepare(
    'INSERT OR IGNORE INTO inventory (color, total_qty, reserved_qty, updated_at) VALUES (?, ?, 0, ?)',
  );
  for (const color of COLORS) {
    const qty = initialStock[color] ?? 0;
    if (!Number.isInteger(qty) || qty < 0) {
      throw new Error(`초기 재고 값이 올바르지 않습니다: ${color}=${qty}`);
    }
    seedStmt.run(color, qty, now);
  }

  function transaction(fn) {
    db.exec('BEGIN IMMEDIATE');
    try {
      const result = fn();
      db.exec('COMMIT');
      return result;
    } catch (err) {
      try { db.exec('ROLLBACK'); } catch {}
      throw err;
    }
  }

  const stmts = {
    getInventoryAll: db.prepare('SELECT color, total_qty, reserved_qty, updated_at FROM inventory ORDER BY color'),
    getInventoryColor: db.prepare('SELECT color, total_qty, reserved_qty, updated_at FROM inventory WHERE color = ?'),
    reserveInventory: db.prepare(
      'UPDATE inventory SET reserved_qty = reserved_qty + 1, updated_at = ? WHERE color = ? AND (total_qty - reserved_qty) > 0',
    ),
    deductInventory: db.prepare(
      'UPDATE inventory SET total_qty = total_qty - 1, reserved_qty = reserved_qty - 1, updated_at = ? WHERE color = ? AND reserved_qty > 0 AND total_qty > 0',
    ),
    getIdempotency: db.prepare(
      'SELECT kiosk_id, request_id, request_type, payload_json, order_id, response_json, created_at FROM idempotency_keys WHERE kiosk_id = ? AND request_id = ?',
    ),
    saveIdempotency: db.prepare(
      'INSERT INTO idempotency_keys (kiosk_id, request_id, request_type, payload_json, order_id, response_json, created_at) VALUES (?, ?, ?, ?, ?, ?, ?)',
    ),
    getMaxQueueSeq: db.prepare('SELECT COALESCE(MAX(queue_seq), 0) AS max_seq FROM orders'),
    insertOrder: db.prepare(
      `INSERT INTO orders (
        order_id, kiosk_id, color, state, seq, error_code, message,
        dispatched, receipt_confirmed, inventory_deducted, released, created_at, updated_at
      ) VALUES (?, ?, ?, 'QUEUED', 0, 'OK', '', 0, 0, 0, 0, ?, ?)`,
    ),
    getOrderById: db.prepare('SELECT * FROM orders WHERE order_id = ?'),
    getUnresolvedOrders: db.prepare(
      `SELECT * FROM orders
       WHERE state IN ('PICKING', 'TRANSFERRING', 'WAIT_DOCK', 'LOADING', 'DELIVERING', 'WAIT_RECEIPT', 'RETURNING', 'ERROR')
          OR (state = 'QUEUED' AND dispatched = 1)
       ORDER BY queue_seq ASC`,
    ),
    getUnreleasedCompletedOrders: db.prepare(
      "SELECT * FROM orders WHERE state = 'COMPLETED' AND released = 0 ORDER BY queue_seq ASC",
    ),
    getNextQueuedOrder: db.prepare(
      "SELECT * FROM orders WHERE state = 'QUEUED' AND dispatched = 0 ORDER BY queue_seq ASC LIMIT 1",
    ),
    markOrderDispatched: db.prepare(
      'UPDATE orders SET dispatched = 1, updated_at = ? WHERE order_id = ?',
    ),
    updateOrderState: db.prepare(
      `UPDATE orders
       SET state = ?, seq = ?, error_code = ?, message = ?, dispatched = ?,
           inventory_deducted = ?, released = ?, updated_at = ?
       WHERE order_id = ?`,
    ),
    markOrderReceiptConfirmed: db.prepare(
      'UPDATE orders SET receipt_confirmed = 1, updated_at = ? WHERE order_id = ?',
    ),
    markCompletedReleased: db.prepare(
      "UPDATE orders SET released = 1, updated_at = ? WHERE state = 'COMPLETED' AND released = 0",
    ),
    appendOrderEvent: db.prepare(
      'INSERT INTO order_events (order_id, seq, state, error_code, message, source, created_at) VALUES (?, ?, ?, ?, ?, ?, ?)',
    ),
    getOrderEvents: db.prepare('SELECT * FROM order_events WHERE order_id = ? ORDER BY id ASC'),
  };

  return {
    transaction,
    getInventory(color) {
      return color ? stmts.getInventoryColor.get(color) : stmts.getInventoryAll.all();
    },
    reserveInventory(color, nowTs) {
      return stmts.reserveInventory.run(nowTs, color).changes === 1;
    },
    deductInventory(color, nowTs) {
      const info = stmts.deductInventory.run(nowTs, color);
      if (info.changes !== 1) {
        throw new Error(`예약 재고 차감 실패: ${color}`);
      }
    },
    getIdempotency(kioskId, requestId) {
      return stmts.getIdempotency.get(kioskId, requestId) || null;
    },
    saveIdempotency({ kioskId, requestId, requestType, payloadJson, orderId = '', responseJson, nowTs }) {
      stmts.saveIdempotency.run(kioskId, requestId, requestType, payloadJson, orderId, responseJson, nowTs);
    },
    createOrderRecord({ kioskId, color, nowTs }) {
      const { max_seq: maxSeq } = stmts.getMaxQueueSeq.get();
      const orderId = `O-${String(maxSeq + 1).padStart(4, '0')}`;
      stmts.insertOrder.run(orderId, kioskId, color, nowTs, nowTs);
      return stmts.getOrderById.get(orderId);
    },
    getOrderById(orderId) {
      return stmts.getOrderById.get(orderId) || null;
    },
    getUnresolvedOrders() {
      return stmts.getUnresolvedOrders.all();
    },
    getUnreleasedCompletedOrders() {
      return stmts.getUnreleasedCompletedOrders.all();
    },
    getNextQueuedOrder() {
      return stmts.getNextQueuedOrder.get() || null;
    },
    markOrderDispatched(orderId, nowTs) {
      stmts.markOrderDispatched.run(nowTs, orderId);
      return stmts.getOrderById.get(orderId);
    },
    updateOrderState({ orderId, state, seq, errorCode, message, dispatched, inventoryDeducted, released, nowTs }) {
      stmts.updateOrderState.run(
        state, seq, errorCode, message, dispatched ? 1 : 0,
        inventoryDeducted ? 1 : 0, released ? 1 : 0, nowTs, orderId,
      );
      return stmts.getOrderById.get(orderId);
    },
    markOrderReceiptConfirmed(orderId, nowTs) {
      stmts.markOrderReceiptConfirmed.run(nowTs, orderId);
      return stmts.getOrderById.get(orderId);
    },
    markCompletedReleased(nowTs) {
      return stmts.markCompletedReleased.run(nowTs).changes;
    },
    appendOrderEvent({ orderId, seq, state, errorCode, message = '', source, nowTs }) {
      stmts.appendOrderEvent.run(orderId, seq, state, errorCode, message, source, nowTs);
    },
    getOrderEvents(orderId) {
      return stmts.getOrderEvents.all(orderId);
    },
    close() {
      db.close();
    },
  };
}

module.exports = { openDatabase };
