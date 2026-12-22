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
const { createMockTaskManager, parseCliArgs } = require('../src/mock-task-manager');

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
        nextFrame(timeoutMs = 3000) {
          if (queue.length > 0) return Promise.resolve(queue.shift());
          return new Promise((res, rej) => {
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
            const timer = setTimeout(() => {
              const idx = waiters.indexOf(entry);
              if (idx >= 0) waiters.splice(idx, 1);
              rej(new Error(`Timed out waiting for WebSocket frame (${timeoutMs}ms)`));
            }, timeoutMs);
            waiters.push(entry);
          });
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

async function waitForCondition(predicate, timeoutMs = 3000, intervalMs = 15) {
  const deadline = Date.now() + timeoutMs;
  while (Date.now() < deadline) {
    if (predicate()) return;
    await new Promise((resolve) => setTimeout(resolve, intervalMs));
  }
  throw new Error(`Condition not met within ${timeoutMs}ms`);
}

async function collectUntilState(kiosk, orderId, targetState) {
  const frames = [];
  while (true) {
    const frame = await kiosk.nextFrame();
    frames.push(frame);
    if (frame.type === 'order.status' && frame.order_id === orderId && frame.state === targetState) {
      return frames;
    }
  }
}

test('CLI 옵션 및 환경 변수를 올바르게 파싱한다', () => {
  const parsed = parseCliArgs(
    ['--url', 'ws://192.168.0.10:8080/ws/task', '--delay', '500', '--reconnect', '1000', '--device-file', '/tmp/dev.json'],
    {},
  );
  assert.deepEqual(parsed, {
    url: 'ws://192.168.0.10:8080/ws/task',
    stepDelayMs: 500,
    reconnectMs: 1000,
    deviceFile: '/tmp/dev.json',
    help: false,
  });
  assert.throws(() => parseCliArgs(['--delay', '-1'], {}), /올바르지 않습니다/);
});

test('모의 Task Manager가 주문 1건을 완주하고 FIFO 대기 주문을 자동 시작한다', async (t) => {
  const db = openDatabase({ dbPath: ':memory:', initialStock: { RED: 3, GREEN: 3, BLUE: 3 } });
  const orderService = createOrderService({ db, registeredKiosks: ['KIOSK_A'] });
  const server = createServer({ host: '127.0.0.1', port: 0, orderService });
  const bound = await server.start();
  const baseUrl = `ws://${bound.host}:${bound.port}`;

  const mockTm = createMockTaskManager({
    url: `${baseUrl}/ws/task`,
    stepDelayMs: 25,
    reconnectMs: 50,
    logger: () => {},
  });
  t.after(async () => {
    await mockTm.close();
    await server.close();
    db.close();
  });

  mockTm.start();
  await waitForCondition(() => orderService.getState().tmState === 'IDLE');

  const kiosk = await connectClient(`${baseUrl}/ws/kiosk`);
  t.after(() => kiosk.close());

  kiosk.send({ v: 1, type: 'order.create', request_id: 'REQ-M1', kiosk_id: 'KIOSK_A', color: 'RED' });
  const accepted1 = await kiosk.nextFrame();
  assert.equal(accepted1.type, 'order.accepted');

  kiosk.send({ v: 1, type: 'order.create', request_id: 'REQ-M2', kiosk_id: 'KIOSK_A', color: 'GREEN' });
  const accepted2 = await kiosk.nextFrame();
  assert.equal(accepted2.type, 'order.accepted');

  const firstRun = await collectUntilState(kiosk, accepted1.order_id, 'WAIT_RECEIPT');
  assert.deepEqual(
    firstRun.map((f) => [f.order_id, f.seq, f.state]),
    [
      [accepted1.order_id, 1, 'PICKING'],
      [accepted1.order_id, 2, 'TRANSFERRING'],
      [accepted1.order_id, 3, 'WAIT_DOCK'],
      [accepted1.order_id, 4, 'LOADING'],
      [accepted1.order_id, 5, 'DELIVERING'],
      [accepted1.order_id, 6, 'WAIT_RECEIPT'],
    ],
  );

  // WAIT_RECEIPT에서 수령 확인 전까지 자동으로 넘어가지 않는지 확인한다.
  await new Promise((resolve) => setTimeout(resolve, 60));
  assert.equal(mockTm.getState().state, 'WAIT_RECEIPT');

  kiosk.send({
    v: 1,
    type: 'order.received',
    request_id: 'REQ-M3',
    kiosk_id: 'KIOSK_A',
    order_id: accepted1.order_id,
  });

  const completedRun = await collectUntilState(kiosk, accepted1.order_id, 'COMPLETED');
  assert.deepEqual(
    completedRun.map((f) => [f.order_id, f.seq, f.state]),
    [
      [accepted1.order_id, 7, 'RETURNING'],
      [accepted1.order_id, 8, 'COMPLETED'],
    ],
  );

  // task.release 후 IDLE로 돌아오면 대기 중이던 두 번째 주문이 자동 시작되어야 한다.
  const nextOrderFrames = await collectUntilState(kiosk, accepted2.order_id, 'PICKING');
  assert.equal(nextOrderFrames.at(-1).color, 'GREEN');
  assert.equal(nextOrderFrames.at(-1).seq, 1);
  assert.equal(db.getInventory('RED').total_qty, 2);
  assert.equal(db.getInventory('RED').reserved_qty, 0);
  assert.equal(db.getInventory('GREEN').total_qty, 3);
  assert.equal(db.getInventory('GREEN').reserved_qty, 1);
});

test('deviceFile 옵션 지정 시 단계에 맞는 장비 상태 JSON을 원자적으로 기록한다', async (t) => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'rlp-mock-tm-'));
  const deviceFile = path.join(dir, 'devices.json');
  const db = openDatabase({ dbPath: ':memory:', initialStock: { RED: 2, GREEN: 2, BLUE: 2 } });
  const orderService = createOrderService({ db, registeredKiosks: ['KIOSK_A'] });
  const server = createServer({ host: '127.0.0.1', port: 0, orderService });
  const bound = await server.start();
  const baseUrl = `ws://${bound.host}:${bound.port}`;

  const mockTm = createMockTaskManager({
    url: `${baseUrl}/ws/task`,
    stepDelayMs: 60,
    reconnectMs: 50,
    deviceFile,
    deviceIntervalMs: 50,
    logger: () => {},
  });
  t.after(async () => {
    await mockTm.close();
    await server.close();
    db.close();
    fs.rmSync(dir, { recursive: true, force: true });
  });

  mockTm.start();
  await waitForCondition(() => fs.existsSync(deviceFile) && orderService.getState().tmState === 'IDLE');

  const idleSnapshot = JSON.parse(fs.readFileSync(deviceFile, 'utf8'));
  assert.deepEqual(Object.keys(idleSnapshot).sort(), ['conveyor', 'dobot', 'so_arm', 'turtlebot']);
  for (const entry of Object.values(idleSnapshot)) {
    assert.equal(entry.connected, true);
    assert.equal(entry.state, 'IDLE');
    assert.equal(Number.isSafeInteger(entry.at), true);
  }

  const kiosk = await connectClient(`${baseUrl}/ws/kiosk`);
  t.after(() => kiosk.close());
  kiosk.send({ v: 1, type: 'order.create', request_id: 'REQ-DEV1', kiosk_id: 'KIOSK_A', color: 'BLUE' });
  const accepted = await kiosk.nextFrame();
  const picking = await kiosk.nextFrame();
  assert.equal(picking.order_id, accepted.order_id);
  assert.equal(picking.state, 'PICKING');

  await waitForCondition(() => {
    const snap = JSON.parse(fs.readFileSync(deviceFile, 'utf8'));
    return snap.so_arm.state === 'BUSY';
  });
  const pickingSnap = JSON.parse(fs.readFileSync(deviceFile, 'utf8'));
  assert.equal(pickingSnap.so_arm.state, 'BUSY');
  assert.equal(pickingSnap.conveyor.state, 'IDLE');
});

test('연결이 끊겼다가 재연결되면 기존 주문 상태를 유지해 동기화 후 이어서 완료한다', async (t) => {
  const db = openDatabase({ dbPath: ':memory:', initialStock: { RED: 3, GREEN: 3, BLUE: 3 } });
  const orderService = createOrderService({ db, registeredKiosks: ['KIOSK_A'] });
  let server = createServer({ host: '127.0.0.1', port: 0, orderService });
  const bound = await server.start();
  const port = bound.port;
  const baseUrl = `ws://127.0.0.1:${port}`;

  const mockTm = createMockTaskManager({
    url: `${baseUrl}/ws/task`,
    stepDelayMs: 60,
    reconnectMs: 40,
    logger: () => {},
  });

  let kiosk1 = null;
  let kiosk2 = null;
  t.after(async () => {
    if (kiosk1) await kiosk1.close();
    if (kiosk2) await kiosk2.close();
    await mockTm.close();
    await server.close();
    db.close();
  });

  mockTm.start();
  await waitForCondition(() => orderService.getState().tmState === 'IDLE');

  kiosk1 = await connectClient(`${baseUrl}/ws/kiosk`);
  kiosk1.send({ v: 1, type: 'order.create', request_id: 'REQ-REC1', kiosk_id: 'KIOSK_A', color: 'RED' });
  const accepted = await kiosk1.nextFrame();
  await collectUntilState(kiosk1, accepted.order_id, 'TRANSFERRING');

  // 서버 일시 중단을 모의해 Task Manager 연결을 끊었다가 같은 포트로 다시 연다.
  await kiosk1.close();
  kiosk1 = null;
  await server.close();

  server = createServer({ host: '127.0.0.1', port, orderService });
  await server.start();
  kiosk2 = await connectClient(`${baseUrl}/ws/kiosk`);
  kiosk2.send({
    v: 1,
    type: 'order.get',
    request_id: 'REQ-REC-GET',
    kiosk_id: 'KIOSK_A',
    order_id: accepted.order_id,
  });

  const snapshot = await kiosk2.nextFrame();
  assert.equal(snapshot.type, 'order.status');
  if (snapshot.state !== 'WAIT_RECEIPT') {
    await collectUntilState(kiosk2, accepted.order_id, 'WAIT_RECEIPT');
  }
  await waitForCondition(() => orderService.getState().tmSynced === true);

  kiosk2.send({
    v: 1,
    type: 'order.received',
    request_id: 'REQ-REC2',
    kiosk_id: 'KIOSK_A',
    order_id: accepted.order_id,
  });
  await collectUntilState(kiosk2, accepted.order_id, 'COMPLETED');
  await waitForCondition(() => orderService.getState().tmState === 'IDLE');
  assert.deepEqual(
    db.getOrderEvents(accepted.order_id).filter((e) => e.source === 'task').map((e) => e.state),
    ['PICKING', 'TRANSFERRING', 'WAIT_DOCK', 'LOADING', 'DELIVERING', 'WAIT_RECEIPT', 'RETURNING', 'COMPLETED'],
  );
  assert.equal(db.getInventory('RED').total_qty, 2);
  assert.equal(db.getInventory('RED').reserved_qty, 0);
});
