'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { DatabaseSync } = require('node:sqlite');

const REPO_ROOT = path.resolve(__dirname, '../..');
const SERVER_ENTRY = path.join(REPO_ROOT, 'apps/server/src/index.js');
const ROS_DOMAIN = process.env.ROS_DOMAIN_ID || '87';

function spawnProcessGroup(command, args, { env = process.env, cwd = REPO_ROOT } = {}) {
  const child = spawn(command, args, {
    cwd,
    env,
    detached: true,
    stdio: ['ignore', 'pipe', 'pipe'],
  });
  let logs = '';
  const listeners = [];
  const onData = (chunk) => {
    const text = chunk.toString('utf8');
    logs += text;
    for (const listener of [...listeners]) {
      listener(logs);
    }
  };
  child.stdout.on('data', onData);
  child.stderr.on('data', onData);

  return {
    child,
    getLogs: () => logs,
    waitForLog(pattern, timeoutMs = 10000) {
      if (pattern.test(logs)) return Promise.resolve(logs);
      return new Promise((resolve, reject) => {
        const timer = setTimeout(() => {
          cleanup();
          reject(new Error(`Timed out waiting for log ${pattern}. Logs:\n${logs}`));
        }, timeoutMs);
        const onExit = (code) => {
          cleanup();
          reject(new Error(`Process exited (${code}) before log ${pattern}. Logs:\n${logs}`));
        };
        const check = (full) => {
          if (pattern.test(full)) {
            cleanup();
            resolve(full);
          }
        };
        const cleanup = () => {
          clearTimeout(timer);
          child.off('exit', onExit);
          const idx = listeners.indexOf(check);
          if (idx >= 0) listeners.splice(idx, 1);
        };
        listeners.push(check);
        child.once('exit', onExit);
      });
    },
    async stop() {
      if (child.exitCode !== null || child.signalCode !== null) return;
      try {
        process.kill(-child.pid, 'SIGTERM');
      } catch {}
      const exited = await new Promise((resolve) => {
        const timer = setTimeout(() => resolve(false), 3000);
        child.once('exit', () => {
          clearTimeout(timer);
          resolve(true);
        });
      });
      if (!exited) {
        try {
          process.kill(-child.pid, 'SIGKILL');
        } catch {}
      }
    },
  };
}

function connectKiosk(url) {
  return new Promise((resolve, reject) => {
    const ws = new globalThis.WebSocket(url);
    const queue = [];
    const waiters = [];

    ws.addEventListener('message', (event) => {
      const frame = JSON.parse(String(event.data));
      if (waiters.length > 0) {
        waiters.shift().resolve(frame);
      } else {
        queue.push(frame);
      }
    });
    ws.addEventListener('close', () => {
      while (waiters.length > 0) {
        waiters.shift().reject(new Error('WebSocket closed before frame arrived'));
      }
    });
    ws.addEventListener('open', () => {
      resolve({
        send(frame) {
          ws.send(JSON.stringify(frame));
        },
        nextFrame(timeoutMs = 15000) {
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
            if (ws.readyState === globalThis.WebSocket.CLOSED) return res();
            ws.addEventListener('close', () => res(), { once: true });
            ws.close();
            setTimeout(res, 300).unref();
          });
        },
      });
    }, { once: true });
    ws.addEventListener('error', () => reject(new Error('Failed to connect kiosk WebSocket')), { once: true });
  });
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

async function startStack(t, scenario = 'normal') {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'rlp-e2e-'));
  const dbPath = path.join(tmpDir, 'logistics.db');
  const mockYaml = path.join(tmpDir, 'mock.yaml');
  const tmYaml = path.join(tmpDir, 'tm.yaml');

  fs.writeFileSync(
    mockYaml,
    [
      'logistics_mock:',
      '  ros__parameters:',
      `    scenario: "${scenario}"`,
      '    vision_rate_hz: 20.0',
      '    vision_frame_id: "workcell"',
      '    pick_duration_sec: 0.15',
      '    transfer_duration_sec: 0.15',
      '    load_duration_sec: 0.15',
      '    deliver_duration_sec: 0.20',
      '    return_duration_sec: 0.20',
      '    loading_station_x: 0.0',
      '    loading_station_y: 0.0',
      '    dock_tolerance_m: 0.25',
      '',
    ].join('\n'),
    'utf8',
  );

  const serverProc = spawnProcessGroup(process.execPath, [SERVER_ENTRY], {
    env: {
      ...process.env,
      HOST: '127.0.0.1',
      PORT: '0',
      DB_PATH: dbPath,
      KIOSK_IDS: 'KIOSK_A',
      INITIAL_STOCK_RED: '3',
      INITIAL_STOCK_GREEN: '3',
      INITIAL_STOCK_BLUE: '3',
    },
  });
  t.after(() => serverProc.stop());

  const serverLogs = await serverProc.waitForLog(/listening on ws:\/\/127\.0\.0\.1:(\d+)/);
  const port = serverLogs.match(/listening on ws:\/\/127\.0\.0\.1:(\d+)/)[1];

  fs.writeFileSync(
    tmYaml,
    [
      'task_manager:',
      '  ros__parameters:',
      '    execution_mode: "MOCK"',
      `    ws_url: "ws://127.0.0.1:${port}/ws/task"`,
      '    reconnect_interval_ms: 200',
      '    tick_interval_ms: 25',
      '    action_accept_timeout_ms: 3000',
      '    picking_timeout_ms: 10000',
      '    transferring_timeout_ms: 10000',
      '    wait_dock_timeout_ms: 10000',
      '    loading_timeout_ms: 10000',
      '    delivering_timeout_ms: 15000',
      '    returning_timeout_ms: 15000',
      '    vision_frame_id: "workcell"',
      '    vision_max_age_ms: 500',
      '    vision_max_future_skew_ms: 100',
      '    dock_hold_ms: 200',
      '    require_block_position_valid: false',
      '    destination_ids:',
      '      - "KIOSK_A"',
      '      - "LOADING_STATION"',
      '    destinations:',
      '      KIOSK_A:',
      '        frame_id: "map"',
      '        x: 2.0',
      '        y: 1.0',
      '        z: 0.0',
      '        qx: 0.0',
      '        qy: 0.0',
      '        qz: 0.0',
      '        qw: 1.0',
      '        valid: true',
      '      LOADING_STATION:',
      '        frame_id: "map"',
      '        x: 0.0',
      '        y: 0.0',
      '        z: 0.0',
      '        qx: 0.0',
      '        qy: 0.0',
      '        qz: 0.0',
      '        qw: 1.0',
      '        valid: true',
      '',
    ].join('\n'),
    'utf8',
  );

  const rosEnv = { ...process.env, ROS_DOMAIN_ID: ROS_DOMAIN };
  const mockProc = spawnProcessGroup(
    'ros2',
    ['run', 'logistics_mock', 'mock_equipment', '--ros-args', '--params-file', mockYaml],
    { env: rosEnv },
  );
  t.after(() => mockProc.stop());
  await mockProc.waitForLog(/모의 장비 노드 시작/);

  const tmProc = spawnProcessGroup(
    'ros2',
    ['run', 'logistics_task_manager', 'task_manager', '--ros-args', '--params-file', tmYaml],
    { env: rosEnv },
  );
  t.after(() => tmProc.stop());
  await tmProc.waitForLog(/WebSocket 연결됨/);

  // Allow DDS endpoint discovery for all 4 action servers before dispatching order.create.
  await new Promise((resolve) => setTimeout(resolve, 400));

  t.after(() => fs.rmSync(tmpDir, { recursive: true, force: true }));

  const kiosk = await connectKiosk(`ws://127.0.0.1:${port}/ws/kiosk`);
  t.after(() => kiosk.close());
  return { kiosk, dbPath, mockProc, tmProc };
}

test('서버 ↔ C++ Task Manager ↔ ROS 2 Mock 정상 주문 완주 및 FIFO 다음 주문 자동 실행', async (t) => {
  const { kiosk, dbPath } = await startStack(t, 'normal');

  kiosk.send({ v: 1, type: 'order.create', request_id: 'E2E-1', kiosk_id: 'KIOSK_A', color: 'RED' });
  const accepted1 = await kiosk.nextFrame();
  assert.equal(accepted1.type, 'order.accepted');

  kiosk.send({ v: 1, type: 'order.create', request_id: 'E2E-2', kiosk_id: 'KIOSK_A', color: 'GREEN' });
  const accepted2 = await kiosk.nextFrame();
  assert.equal(accepted2.type, 'order.accepted');

  const firstRun = await collectUntilState(kiosk, accepted1.order_id, 'WAIT_RECEIPT');
  assert.deepEqual(
    firstRun.map((f) => [f.seq, f.state]),
    [
      [1, 'PICKING'],
      [2, 'TRANSFERRING'],
      [3, 'WAIT_DOCK'],
      [4, 'LOADING'],
      [5, 'DELIVERING'],
      [6, 'WAIT_RECEIPT'],
    ],
  );

  kiosk.send({
    v: 1,
    type: 'order.received',
    request_id: 'E2E-REC-1',
    kiosk_id: 'KIOSK_A',
    order_id: accepted1.order_id,
  });
  const returnRun = await collectUntilState(kiosk, accepted1.order_id, 'COMPLETED');
  assert.deepEqual(
    returnRun.map((f) => [f.seq, f.state]),
    [
      [7, 'RETURNING'],
      [8, 'COMPLETED'],
    ],
  );

  const secondRun = await collectUntilState(kiosk, accepted2.order_id, 'WAIT_RECEIPT');
  assert.deepEqual(
    secondRun.map((f) => [f.seq, f.state]),
    [
      [1, 'PICKING'],
      [2, 'TRANSFERRING'],
      [3, 'WAIT_DOCK'],
      [4, 'LOADING'],
      [5, 'DELIVERING'],
      [6, 'WAIT_RECEIPT'],
    ],
  );

  kiosk.send({
    v: 1,
    type: 'order.received',
    request_id: 'E2E-REC-2',
    kiosk_id: 'KIOSK_A',
    order_id: accepted2.order_id,
  });
  await collectUntilState(kiosk, accepted2.order_id, 'COMPLETED');

  const db = new DatabaseSync(dbPath, { readOnly: true });
  const inv = Object.fromEntries(
    db.prepare('SELECT color, total_qty, reserved_qty FROM inventory').all().map((r) => [r.color, r]),
  );
  db.close();
  assert.equal(inv.RED.total_qty, 2);
  assert.equal(inv.RED.reserved_qty, 0);
  assert.equal(inv.GREEN.total_qty, 2);
  assert.equal(inv.GREEN.reserved_qty, 0);
  assert.equal(inv.BLUE.total_qty, 3);
});

test('LOADING 중 정차 상실 시 Goal 취소 및 DOCK_INVALID 오류 전파 후 후속 주문을 차단한다', async (t) => {
  const { kiosk, mockProc } = await startStack(t, 'dock_loss_during_load');

  kiosk.send({ v: 1, type: 'order.create', request_id: 'E2E-DOCK-1', kiosk_id: 'KIOSK_A', color: 'BLUE' });
  const accepted = await kiosk.nextFrame();
  assert.equal(accepted.type, 'order.accepted');

  const frames = await collectUntilState(kiosk, accepted.order_id, 'ERROR');
  const errFrame = frames.at(-1);
  assert.equal(errFrame.error_code, 'DOCK_INVALID');
  assert.equal(frames.some((f) => f.state === 'DELIVERING'), false);
  await mockProc.waitForLog(/device=dobot .* result=CANCELED/);

  kiosk.send({ v: 1, type: 'order.create', request_id: 'E2E-DOCK-2', kiosk_id: 'KIOSK_A', color: 'RED' });
  const rejected = await kiosk.nextFrame();
  assert.equal(rejected.type, 'error');
  assert.equal(rejected.error_code, 'NOT_READY');
});

test('SO-ARM arm_clear 누락 모순 응답 시 RESULT_UNKNOWN으로 전이하고 이송을 차단한다', async (t) => {
  const { kiosk } = await startStack(t, 'pick_arm_not_clear');

  kiosk.send({ v: 1, type: 'order.create', request_id: 'E2E-ARM-1', kiosk_id: 'KIOSK_A', color: 'RED' });
  const accepted = await kiosk.nextFrame();
  assert.equal(accepted.type, 'order.accepted');

  const frames = await collectUntilState(kiosk, accepted.order_id, 'ERROR');
  const errFrame = frames.at(-1);
  assert.equal(errFrame.error_code, 'RESULT_UNKNOWN');
  assert.equal(frames.some((f) => f.state === 'TRANSFERRING'), false);
});
