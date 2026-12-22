'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { WebSocket } = require('ws');
const { openDatabase } = require('../src/database');
const { createOrderService } = require('../src/order');
const { createServer } = require('../src/websocket');
const { startApp } = require('../src/index');

function connectClient(url) {
  return new Promise((resolve, reject) => {
    const ws = new WebSocket(url);
    const queue = [];
    const waiters = [];

    ws.on('message', (data) => {
      const frame = JSON.parse(data.toString('utf8'));
      if (waiters.length > 0) {
        waiters.shift().resolve(frame);
      } else {
        queue.push(frame);
      }
    });
    ws.on('close', () => {
      while (waiters.length > 0) {
        waiters.shift().reject(new Error('WebSocket closed before frame arrived'));
      }
    });
    ws.once('open', () => {
      resolve({
        ws,
        send(frame) {
          ws.send(typeof frame === 'string' ? frame : JSON.stringify(frame));
        },
        nextFrame(timeoutMs = 2000) {
          if (queue.length > 0) return Promise.resolve(queue.shift());
          return new Promise((res, rej) => {
            const timer = setTimeout(() => {
              const idx = waiters.indexOf(entry);
              if (idx >= 0) waiters.splice(idx, 1);
              rej(new Error(`Timed out waiting for WebSocket frame (${timeoutMs}ms)`));
            }, timeoutMs);
            const entry = {
              resolve(frame) {
                clearTimeout(timer);
                res(frame);
              },
              reject(err) {
                clearTimeout(timer);
                rej(err);
              },
            };
            waiters.push(entry);
          });
        },
        pendingCount() {
          return queue.length;
        },
        close() {
          return new Promise((res) => {
            if (ws.readyState === WebSocket.CLOSED) return res();
            ws.once('close', res);
            ws.close();
          });
        },
      });
    });
    ws.once('error', reject);
  });
}

async function setupServer(t, { dbPath = ':memory:', initialStock = { RED: 3, GREEN: 3, BLUE: 3 } } = {}) {
  const db = openDatabase({ dbPath, initialStock });
  const orderService = createOrderService({ db, registeredKiosks: ['KIOSK_A'] });
  const server = createServer({ host: '127.0.0.1', port: 0, orderService });
  const bound = await server.start();
  t.after(async () => {
    await server.close();
    db.close();
  });
  return {
    db,
    orderService,
    server,
    baseUrl: `ws://${bound.host}:${bound.port}`,
  };
}

function makeTaskStatus(order, seq, state, extra = {}) {
  return {
    v: 1,
    type: 'task.status',
    kiosk_id: order ? order.kiosk_id : '',
    order_id: order ? order.order_id : '',
    color: order ? order.color : '',
    seq,
    state,
    error_code: 'OK',
    message: '',
    ...extra,
  };
}

test('정상 주문 24개 프레임 E2E 왕복 및 재고 1회 차감', async (t) => {
  const { db, baseUrl } = await setupServer(t);
  const tm = await connectClient(`${baseUrl}/ws/task`);
  const kiosk = await connectClient(`${baseUrl}/ws/kiosk`);
  t.after(async () => {
    await kiosk.close();
    await tm.close();
  });

  tm.send(makeTaskStatus(null, 0, 'IDLE'));
  kiosk.send({ v: 1, type: 'order.create', request_id: 'REQ-001', kiosk_id: 'KIOSK_A', color: 'RED' });

  const accepted = await kiosk.nextFrame();
  assert.deepEqual(accepted, {
    v: 1,
    type: 'order.accepted',
    request_id: 'REQ-001',
    kiosk_id: 'KIOSK_A',
    order_id: 'O-0001',
    color: 'RED',
  });

  const taskStart = await tm.nextFrame();
  assert.deepEqual(taskStart, {
    v: 1,
    type: 'task.start',
    kiosk_id: 'KIOSK_A',
    order_id: 'O-0001',
    color: 'RED',
  });

  const stages = ['PICKING', 'TRANSFERRING', 'WAIT_DOCK', 'LOADING', 'DELIVERING', 'WAIT_RECEIPT'];
  for (let i = 0; i < stages.length; i += 1) {
    const seq = i + 1;
    const state = stages[i];
    tm.send(makeTaskStatus(taskStart, seq, state));
    const status = await kiosk.nextFrame();
    assert.deepEqual(status, {
      v: 1,
      type: 'order.status',
      kiosk_id: 'KIOSK_A',
      order_id: 'O-0001',
      color: 'RED',
      seq,
      state,
      error_code: 'OK',
      message: '',
    });
  }

  kiosk.send({
    v: 1,
    type: 'order.received',
    request_id: 'REQ-002',
    kiosk_id: 'KIOSK_A',
    order_id: 'O-0001',
  });
  assert.deepEqual(await tm.nextFrame(), {
    v: 1,
    type: 'task.received',
    kiosk_id: 'KIOSK_A',
    order_id: 'O-0001',
  });

  tm.send(makeTaskStatus(taskStart, 7, 'RETURNING'));
  assert.deepEqual(await kiosk.nextFrame(), {
    v: 1,
    type: 'order.status',
    kiosk_id: 'KIOSK_A',
    order_id: 'O-0001',
    color: 'RED',
    seq: 7,
    state: 'RETURNING',
    error_code: 'OK',
    message: '',
  });

  tm.send(makeTaskStatus(taskStart, 8, 'COMPLETED'));
  assert.deepEqual(await kiosk.nextFrame(), {
    v: 1,
    type: 'order.status',
    kiosk_id: 'KIOSK_A',
    order_id: 'O-0001',
    color: 'RED',
    seq: 8,
    state: 'COMPLETED',
    error_code: 'OK',
    message: '',
  });
  assert.deepEqual(await tm.nextFrame(), {
    v: 1,
    type: 'task.release',
    order_id: 'O-0001',
  });

  tm.send(makeTaskStatus(null, 0, 'IDLE'));
  const redStock = db.getInventory('RED');
  assert.equal(redStock.total_qty, 2);
  assert.equal(redStock.reserved_qty, 0);
});

test('order.create 멱등성, 동일 request_id 충돌 및 재고 부족 처리', async (t) => {
  const { db, orderService } = await setupServer(t, {
    initialStock: { RED: 1, GREEN: 0, BLUE: 2 },
  });

  const first = orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-1', kiosk_id: 'KIOSK_A', color: 'RED',
  });
  const duplicate = orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-1', kiosk_id: 'KIOSK_A', color: 'RED',
  });
  assert.deepEqual(duplicate.toKiosk[0].frame, first.toKiosk[0].frame);
  assert.equal(db.getInventory('RED').reserved_qty, 1);

  const conflict = orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-1', kiosk_id: 'KIOSK_A', color: 'BLUE',
  });
  assert.equal(conflict.toKiosk[0].frame.type, 'error');
  assert.equal(conflict.toKiosk[0].frame.error_code, 'INVALID_REQUEST');

  const outOfStock = orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-2', kiosk_id: 'KIOSK_A', color: 'RED',
  });
  assert.equal(outOfStock.toKiosk[0].frame.type, 'error');
  assert.equal(outOfStock.toKiosk[0].frame.error_code, 'OUT_OF_STOCK');

  const outOfStockReplay = orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-2', kiosk_id: 'KIOSK_A', color: 'RED',
  });
  assert.deepEqual(outOfStockReplay.toKiosk[0].frame, outOfStock.toKiosk[0].frame);
});

test('FIFO 대기열 순차 배정 및 대기 중 order.get 조회', async (t) => {
  const { orderService } = await setupServer(t);
  orderService.onTaskConnected();
  orderService.handleTaskFrame(makeTaskStatus(null, 0, 'IDLE'));

  const res1 = orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-1', kiosk_id: 'KIOSK_A', color: 'RED',
  });
  assert.equal(res1.toTask[0].order_id, 'O-0001');

  const res2 = orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-2', kiosk_id: 'KIOSK_A', color: 'GREEN',
  });
  assert.equal(res2.toKiosk[0].frame.order_id, 'O-0002');
  assert.equal(res2.toTask.length, 0);

  const query2 = orderService.handleKioskFrame({
    v: 1, type: 'order.get', request_id: 'REQ-3', kiosk_id: 'KIOSK_A', order_id: 'O-0002',
  });
  assert.equal(query2.toKiosk[0].frame.state, 'QUEUED');
  assert.equal(query2.toKiosk[0].frame.seq, 0);

  const o1 = { order_id: 'O-0001', kiosk_id: 'KIOSK_A', color: 'RED' };
  const seqStages = ['PICKING', 'TRANSFERRING', 'WAIT_DOCK', 'LOADING', 'DELIVERING', 'WAIT_RECEIPT'];
  seqStages.forEach((state, idx) => orderService.handleTaskFrame(makeTaskStatus(o1, idx + 1, state)));
  orderService.handleKioskFrame({
    v: 1, type: 'order.received', request_id: 'REQ-4', kiosk_id: 'KIOSK_A', order_id: 'O-0001',
  });
  orderService.handleTaskFrame(makeTaskStatus(o1, 7, 'RETURNING'));
  const comp = orderService.handleTaskFrame(makeTaskStatus(o1, 8, 'COMPLETED'));
  assert.equal(comp.toTask[0].type, 'task.release');
  assert.equal(comp.toTask.length, 1);

  const idleAfter = orderService.handleTaskFrame(makeTaskStatus(null, 0, 'IDLE'));
  assert.equal(idleAfter.toTask.length, 1);
  assert.deepEqual(idleAfter.toTask[0], {
    v: 1, type: 'task.start', kiosk_id: 'KIOSK_A', order_id: 'O-0002', color: 'GREEN',
  });
});

test('수령 확인 단계 검증 및 중복 수령·중복 완료 방어', async (t) => {
  const { db, orderService } = await setupServer(t);
  orderService.onTaskConnected();
  orderService.handleTaskFrame(makeTaskStatus(null, 0, 'IDLE'));
  orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-1', kiosk_id: 'KIOSK_A', color: 'BLUE',
  });

  const o1 = { order_id: 'O-0001', kiosk_id: 'KIOSK_A', color: 'BLUE' };
  orderService.handleTaskFrame(makeTaskStatus(o1, 1, 'PICKING'));

  const earlyReceipt = orderService.handleKioskFrame({
    v: 1, type: 'order.received', request_id: 'REQ-2', kiosk_id: 'KIOSK_A', order_id: 'O-0001',
  });
  assert.equal(earlyReceipt.toKiosk[0].frame.error_code, 'INVALID_STATE');

  const wrongOrder = orderService.handleKioskFrame({
    v: 1, type: 'order.received', request_id: 'REQ-3', kiosk_id: 'KIOSK_A', order_id: 'O-9999',
  });
  assert.equal(wrongOrder.toKiosk[0].frame.error_code, 'ORDER_MISMATCH');

  ['TRANSFERRING', 'WAIT_DOCK', 'LOADING', 'DELIVERING', 'WAIT_RECEIPT'].forEach((state, idx) => {
    orderService.handleTaskFrame(makeTaskStatus(o1, idx + 2, state));
  });

  const validReceipt = orderService.handleKioskFrame({
    v: 1, type: 'order.received', request_id: 'REQ-4', kiosk_id: 'KIOSK_A', order_id: 'O-0001',
  });
  assert.equal(validReceipt.toTask[0].type, 'task.received');

  const dupSameId = orderService.handleKioskFrame({
    v: 1, type: 'order.received', request_id: 'REQ-4', kiosk_id: 'KIOSK_A', order_id: 'O-0001',
  });
  assert.equal(dupSameId.toTask.length, 0);
  assert.equal(dupSameId.toKiosk[0].frame.state, 'WAIT_RECEIPT');

  const dupNewId = orderService.handleKioskFrame({
    v: 1, type: 'order.received', request_id: 'REQ-5', kiosk_id: 'KIOSK_A', order_id: 'O-0001',
  });
  assert.equal(dupNewId.toTask.length, 0);
  assert.equal(dupNewId.toKiosk[0].frame.state, 'WAIT_RECEIPT');

  orderService.handleTaskFrame(makeTaskStatus(o1, 7, 'RETURNING'));
  orderService.handleTaskFrame(makeTaskStatus(o1, 8, 'COMPLETED'));
  const dupCompleted = orderService.handleTaskFrame(makeTaskStatus(o1, 8, 'COMPLETED'));
  assert.deepEqual(dupCompleted.toTask, [{ v: 1, type: 'task.release', order_id: 'O-0001' }]);
  assert.equal(db.getInventory('BLUE').total_qty, 2);
  assert.equal(db.getInventory('BLUE').reserved_qty, 0);
});

test('TM 재연결 시 연결당 1회 동기화 확인 및 키오스크 order.get 복구', async (t) => {
  const { orderService } = await setupServer(t);
  orderService.onTaskConnected();
  orderService.handleTaskFrame(makeTaskStatus(null, 0, 'IDLE'));
  orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-1', kiosk_id: 'KIOSK_A', color: 'RED',
  });

  const o1 = { order_id: 'O-0001', kiosk_id: 'KIOSK_A', color: 'RED' };
  ['PICKING', 'TRANSFERRING', 'WAIT_DOCK', 'LOADING'].forEach((state, idx) => {
    orderService.handleTaskFrame(makeTaskStatus(o1, idx + 1, state));
  });

  orderService.onTaskDisconnected();
  orderService.onTaskConnected();

  const reconnectSync = orderService.handleTaskFrame(makeTaskStatus(o1, 5, 'DELIVERING'));
  assert.equal(reconnectSync.toTask.length, 1);
  assert.equal(reconnectSync.toTask[0].type, 'task.start');
  assert.equal(reconnectSync.toKiosk[0].frame.state, 'DELIVERING');

  const nextStatus = orderService.handleTaskFrame(makeTaskStatus(o1, 6, 'WAIT_RECEIPT'));
  assert.equal(nextStatus.toTask.length, 0);
  assert.equal(nextStatus.toKiosk[0].frame.state, 'WAIT_RECEIPT');

  const kioskGet = orderService.handleKioskFrame({
    v: 1, type: 'order.get', request_id: 'REQ-2', kiosk_id: 'KIOSK_A', order_id: 'O-0001',
  });
  assert.equal(kioskGet.toKiosk[0].frame.state, 'WAIT_RECEIPT');
  assert.equal(kioskGet.toKiosk[0].frame.seq, 6);
});

test('TM 재기동 IDLE 충돌 시 자동 재출고 차단 및 ERROR 시 예약 재고 보존', async (t) => {
  const { db, orderService } = await setupServer(t);
  orderService.onTaskConnected();
  orderService.handleTaskFrame(makeTaskStatus(null, 0, 'IDLE'));
  orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-1', kiosk_id: 'KIOSK_A', color: 'RED',
  });

  const o1 = { order_id: 'O-0001', kiosk_id: 'KIOSK_A', color: 'RED' };
  orderService.handleTaskFrame(makeTaskStatus(o1, 1, 'PICKING'));
  const errRes = orderService.handleTaskFrame(makeTaskStatus(o1, 2, 'ERROR', {
    error_code: 'PICK_FAILED',
    message: '블록 집기 실패',
  }));
  assert.equal(errRes.toKiosk[0].frame.state, 'ERROR');
  assert.equal(errRes.toKiosk[0].frame.error_code, 'PICK_FAILED');
  assert.equal(db.getInventory('RED').reserved_qty, 1);
  assert.equal(db.getInventory('RED').total_qty, 3);
  assert.equal(orderService.getState().operatorHold, true);

  const blocked = orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-2', kiosk_id: 'KIOSK_A', color: 'GREEN',
  });
  assert.equal(blocked.toKiosk[0].frame.error_code, 'NOT_READY');

  // Separate instance for TM IDLE conflict mid-flight
  const second = await setupServer(t);
  second.orderService.onTaskConnected();
  second.orderService.handleTaskFrame(makeTaskStatus(null, 0, 'IDLE'));
  second.orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-1', kiosk_id: 'KIOSK_A', color: 'GREEN',
  });
  second.orderService.handleTaskFrame(makeTaskStatus(
    { order_id: 'O-0001', kiosk_id: 'KIOSK_A', color: 'GREEN' }, 1, 'PICKING',
  ));
  second.orderService.onTaskDisconnected();
  second.orderService.onTaskConnected();
  const conflictIdle = second.orderService.handleTaskFrame(makeTaskStatus(null, 0, 'IDLE'));
  assert.equal(conflictIdle.toTask.length, 0);
  assert.equal(second.orderService.getState().operatorHold, true);
});

test('잘못된 프레임 거절, 순번 누락 차단 및 동시 /ws/task 연결 거절', async (t) => {
  const { orderService, baseUrl } = await setupServer(t);
  const kiosk = await connectClient(`${baseUrl}/ws/kiosk`);
  const tm1 = await connectClient(`${baseUrl}/ws/task`);
  t.after(async () => {
    await kiosk.close();
    await tm1.close();
  });

  kiosk.send('not-json');
  const malformed = await kiosk.nextFrame();
  assert.equal(malformed.error_code, 'INVALID_REQUEST');

  kiosk.send({ v: 2, type: 'order.create', request_id: 'R1', kiosk_id: 'KIOSK_A', color: 'RED' });
  const badVersion = await kiosk.nextFrame();
  assert.equal(badVersion.error_code, 'INVALID_REQUEST');

  // Non-empty message on normal state is rejected before mutating state
  const badTask = orderService.handleTaskFrame({
    v: 1, type: 'task.status', kiosk_id: 'KIOSK_A', order_id: 'O-0001',
    color: 'RED', seq: 1, state: 'PICKING', error_code: 'OK', message: 'unexpected',
  });
  assert.equal(badTask.toTask[0].error_code, 'INVALID_REQUEST');

  // Sequence/stage mismatch (seq 1 with TRANSFERRING) is rejected at protocol validation
  orderService.handleTaskFrame(makeTaskStatus(null, 0, 'IDLE'));
  orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-SEQ', kiosk_id: 'KIOSK_A', color: 'RED',
  });
  const o1 = { order_id: 'O-0001', kiosk_id: 'KIOSK_A', color: 'RED' };
  orderService.handleTaskFrame(makeTaskStatus(o1, 1, 'PICKING'));
  const stageMismatch = orderService.handleTaskFrame(makeTaskStatus(o1, 1, 'TRANSFERRING'));
  assert.equal(stageMismatch.toTask[0].error_code, 'INVALID_REQUEST');

  // Same-seq conflicting state (seq 1 ERROR after seq 1 PICKING) triggers operatorHold
  const sameSeqConflict = orderService.handleTaskFrame(makeTaskStatus(o1, 1, 'ERROR', {
    error_code: 'PICK_FAILED',
    message: '동일 seq 충돌',
  }));
  assert.equal(sameSeqConflict.toKiosk.length, 0);
  assert.equal(orderService.getState().operatorHold, true);

  const gapCheck = await setupServer(t);
  gapCheck.orderService.onTaskConnected();
  gapCheck.orderService.handleTaskFrame(makeTaskStatus(null, 0, 'IDLE'));
  gapCheck.orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-GAP', kiosk_id: 'KIOSK_A', color: 'BLUE',
  });
  gapCheck.orderService.handleTaskFrame(makeTaskStatus(
    { order_id: 'O-0001', kiosk_id: 'KIOSK_A', color: 'BLUE' }, 1, 'PICKING',
  ));
  gapCheck.orderService.handleTaskFrame(makeTaskStatus(
    { order_id: 'O-0001', kiosk_id: 'KIOSK_A', color: 'BLUE' }, 3, 'WAIT_DOCK',
  ));
  assert.equal(gapCheck.orderService.getState().operatorHold, true);

  // Concurrent second TM socket must be rejected with 409
  await assert.rejects(connectClient(`${baseUrl}/ws/task`), /409/);
});

test('SQLite 파일 재시작 후 주문·재고·멱등성 유지', async (t) => {
  const tempDir = fs.mkdtempSync(path.join(os.tmpdir(), 'rlp-server-'));
  const dbPath = path.join(tempDir, 'test.db');
  t.after(() => fs.rmSync(tempDir, { recursive: true, force: true }));

  const app1 = await startApp({
    HOST: '127.0.0.1',
    PORT: '0',
    DB_PATH: dbPath,
    INITIAL_STOCK_RED: '2',
    INITIAL_STOCK_GREEN: '2',
    INITIAL_STOCK_BLUE: '2',
  });
  app1.orderService.onTaskConnected();
  app1.orderService.handleTaskFrame(makeTaskStatus(null, 0, 'IDLE'));
  app1.orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-PERSIST', kiosk_id: 'KIOSK_A', color: 'RED',
  });
  const o1 = { order_id: 'O-0001', kiosk_id: 'KIOSK_A', color: 'RED' };
  app1.orderService.handleTaskFrame(makeTaskStatus(o1, 1, 'PICKING'));
  app1.orderService.handleTaskFrame(makeTaskStatus(o1, 2, 'TRANSFERRING'));
  await app1.shutdown();

  const app2 = await startApp({
    HOST: '127.0.0.1',
    PORT: '0',
    DB_PATH: dbPath,
  });
  t.after(() => app2.shutdown());

  const replayed = app2.orderService.handleKioskFrame({
    v: 1, type: 'order.create', request_id: 'REQ-PERSIST', kiosk_id: 'KIOSK_A', color: 'RED',
  });
  assert.equal(replayed.toKiosk[0].frame.order_id, 'O-0001');

  const queried = app2.orderService.handleKioskFrame({
    v: 1, type: 'order.get', request_id: 'REQ-GET', kiosk_id: 'KIOSK_A', order_id: 'O-0001',
  });
  assert.equal(queried.toKiosk[0].frame.state, 'TRANSFERRING');
  assert.equal(queried.toKiosk[0].frame.seq, 2);
  assert.equal(app2.db.getInventory('RED').total_qty, 1);
  assert.equal(app2.db.getInventory('RED').reserved_qty, 0);
});
