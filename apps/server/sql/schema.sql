PRAGMA foreign_keys = ON;

CREATE TABLE IF NOT EXISTS inventory (
  color TEXT PRIMARY KEY CHECK (color IN ('RED', 'GREEN', 'BLUE')),
  total_qty INTEGER NOT NULL CHECK (total_qty >= 0),
  reserved_qty INTEGER NOT NULL DEFAULT 0 CHECK (reserved_qty >= 0 AND reserved_qty <= total_qty),
  updated_at TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS orders (
  queue_seq INTEGER PRIMARY KEY AUTOINCREMENT,
  order_id TEXT NOT NULL UNIQUE,
  kiosk_id TEXT NOT NULL,
  color TEXT NOT NULL CHECK (color IN ('RED', 'GREEN', 'BLUE')),
  state TEXT NOT NULL CHECK (
    state IN (
      'QUEUED', 'PICKING', 'TRANSFERRING', 'WAIT_DOCK', 'LOADING',
      'DELIVERING', 'WAIT_RECEIPT', 'RETURNING', 'COMPLETED', 'ERROR'
    )
  ),
  seq INTEGER NOT NULL CHECK (seq >= 0 AND seq <= 4294967295),
  error_code TEXT NOT NULL,
  message TEXT NOT NULL DEFAULT '',
  dispatched INTEGER NOT NULL DEFAULT 0 CHECK (dispatched IN (0, 1)),
  receipt_confirmed INTEGER NOT NULL DEFAULT 0 CHECK (receipt_confirmed IN (0, 1)),
  inventory_deducted INTEGER NOT NULL DEFAULT 0 CHECK (inventory_deducted IN (0, 1)),
  released INTEGER NOT NULL DEFAULT 0 CHECK (released IN (0, 1)),
  created_at TEXT NOT NULL,
  updated_at TEXT NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_orders_state_queue
  ON orders (state, queue_seq);

CREATE TABLE IF NOT EXISTS idempotency_keys (
  kiosk_id TEXT NOT NULL,
  request_id TEXT NOT NULL,
  request_type TEXT NOT NULL CHECK (request_type IN ('order.create', 'order.received')),
  payload_json TEXT NOT NULL,
  order_id TEXT NOT NULL DEFAULT '',
  response_json TEXT NOT NULL,
  created_at TEXT NOT NULL,
  PRIMARY KEY (kiosk_id, request_id)
);

CREATE TABLE IF NOT EXISTS order_events (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  order_id TEXT NOT NULL,
  seq INTEGER NOT NULL,
  state TEXT NOT NULL,
  error_code TEXT NOT NULL,
  message TEXT NOT NULL DEFAULT '',
  source TEXT NOT NULL,
  created_at TEXT NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_order_events_order_id
  ON order_events (order_id, id);
