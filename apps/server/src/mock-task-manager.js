'use strict';

const fs = require('node:fs');
const path = require('node:path');

const VERSION = 1;
const STAGES = [
  'IDLE',
  'PICKING',
  'TRANSFERRING',
  'WAIT_DOCK',
  'LOADING',
  'DELIVERING',
  'WAIT_RECEIPT',
  'RETURNING',
  'COMPLETED',
];
const ACTIVE_DEVICES = [
  null,
  'so_arm',
  'conveyor',
  'turtlebot',
  'dobot',
  'turtlebot',
  null,
  'turtlebot',
  null,
];
const DEVICE_IDS = ['so_arm', 'conveyor', 'dobot', 'turtlebot'];

function resolveWebSocketClass() {
  if (typeof globalThis.WebSocket === 'function') {
    return globalThis.WebSocket;
  }
  return require('ws').WebSocket;
}

function parseNonNegInt(raw, name) {
  const value = Number(raw);
  if (!Number.isInteger(value) || value < 0) {
    throw new Error(`${name} 설정값이 올바르지 않습니다: ${raw}`);
  }
  return value;
}

function usageText() {
  return [
    '사용법: node mock-task-manager.js [옵션]',
    '',
    '키오스크와 주문 서버 연동 검증을 위해 WebSocket v1 /ws/task 규격을 모의 실행합니다.',
    '실물 장비나 ROS 2 노드를 구동하지 않습니다.',
    '',
    '옵션:',
    '  --url <ws-url>          서버 Task 채널 주소 (기본: TASK_WS_URL 또는 ws://127.0.0.1:8080/ws/task)',
    '  --delay <ms>            단계별 진행 간격 ms (기본: STEP_DELAY_MS 또는 1800)',
    '  --reconnect <ms>        재연결 대기 ms (기본: RECONNECT_MS 또는 2000)',
    '  --device-file <path>    키오스크 장비 상태 JSON 출력 경로 (기본: KIOSK_DEVICE_FILE 또는 비활성)',
    '  -h, --help              도움말 출력',
  ].join('\n');
}

function parseCliArgs(argv = process.argv.slice(2), env = process.env) {
  const options = {
    url: env.TASK_WS_URL || 'ws://127.0.0.1:8080/ws/task',
    stepDelayMs: env.STEP_DELAY_MS !== undefined && env.STEP_DELAY_MS !== ''
      ? parseNonNegInt(env.STEP_DELAY_MS, 'STEP_DELAY_MS')
      : 1800,
    reconnectMs: env.RECONNECT_MS !== undefined && env.RECONNECT_MS !== ''
      ? parseNonNegInt(env.RECONNECT_MS, 'RECONNECT_MS')
      : 2000,
    deviceFile: env.KIOSK_DEVICE_FILE || '',
    help: false,
  };

  for (let i = 0; i < argv.length; i += 1) {
    const arg = argv[i];
    if (arg === '-h' || arg === '--help') {
      options.help = true;
      continue;
    }
    const next = argv[i + 1];
    if (arg === '--url') {
      if (!next) throw new Error('--url 인자가 필요합니다.');
      options.url = next;
      i += 1;
    } else if (arg === '--delay') {
      if (next === undefined) throw new Error('--delay 인자가 필요합니다.');
      options.stepDelayMs = parseNonNegInt(next, '--delay');
      i += 1;
    } else if (arg === '--reconnect') {
      if (next === undefined) throw new Error('--reconnect 인자가 필요합니다.');
      options.reconnectMs = parseNonNegInt(next, '--reconnect');
      i += 1;
    } else if (arg === '--device-file') {
      if (next === undefined) throw new Error('--device-file 인자가 필요합니다.');
      options.deviceFile = next;
      i += 1;
    } else {
      throw new Error(`알 수 없는 옵션입니다: ${arg}`);
    }
  }

  return options;
}

function messageDataToString(data) {
  if (typeof data === 'string') return data;
  if (Buffer.isBuffer(data)) return data.toString('utf8');
  if (data instanceof ArrayBuffer) return Buffer.from(data).toString('utf8');
  if (ArrayBuffer.isView(data)) {
    return Buffer.from(data.buffer, data.byteOffset, data.byteLength).toString('utf8');
  }
  return String(data);
}

/**
 * Simulates a WebSocket v1 Task Manager client so kiosk-to-server order flows
 * can be verified end-to-end without physical robots or ROS 2 nodes.
 */
function createMockTaskManager({
  url = 'ws://127.0.0.1:8080/ws/task',
  stepDelayMs = 1800,
  reconnectMs = 2000,
  deviceFile = '',
  deviceIntervalMs = 1000,
  logger = (msg) => console.log(`[mock-tm][SIM] ${msg}`),
  WebSocketImpl = resolveWebSocketClass(),
} = {}) {
  let socket = null;
  let stepTimer = null;
  let reconnectTimer = null;
  let deviceTimer = null;
  let closed = false;

  let currentOrder = null;
  let stageSeq = 0;

  if (deviceFile) {
    fs.mkdirSync(path.dirname(path.resolve(deviceFile)), { recursive: true });
  }

  function clearStepTimer() {
    if (stepTimer) {
      clearTimeout(stepTimer);
      stepTimer = null;
    }
  }

  function clearReconnectTimer() {
    if (reconnectTimer) {
      clearTimeout(reconnectTimer);
      reconnectTimer = null;
    }
  }

  function writeDeviceSnapshot() {
    if (!deviceFile) return;
    const now = Date.now();
    const activeDevice = ACTIVE_DEVICES[stageSeq] || null;
    const payload = {};
    for (const id of DEVICE_IDS) {
      payload[id] = {
        at: now,
        connected: true,
        state: activeDevice === id ? 'BUSY' : 'IDLE',
      };
    }
    const target = path.resolve(deviceFile);
    const tmp = `${target}.tmp.${process.pid}`;
    try {
      fs.writeFileSync(tmp, `${JSON.stringify(payload, null, 2)}\n`, 'utf8');
      fs.renameSync(tmp, target);
    } catch (err) {
      logger(`장비 상태 파일 기록 실패 path=${target} err=${err.message}`);
    }
  }

  function buildStatusFrame() {
    const state = STAGES[stageSeq];
    if (!currentOrder || stageSeq === 0) {
      return {
        v: VERSION,
        type: 'task.status',
        kiosk_id: '',
        order_id: '',
        color: '',
        seq: 0,
        state: 'IDLE',
        error_code: 'OK',
        message: '',
      };
    }
    return {
      v: VERSION,
      type: 'task.status',
      kiosk_id: currentOrder.kiosk_id,
      order_id: currentOrder.order_id,
      color: currentOrder.color,
      seq: stageSeq,
      state,
      error_code: 'OK',
      message: '',
    };
  }

  function isSocketOpen() {
    return socket && socket.readyState === WebSocketImpl.OPEN;
  }

  function sendFrame(frame) {
    if (!isSocketOpen()) return false;
    socket.send(JSON.stringify(frame));
    return true;
  }

  function sendError(orderId, errorCode, message) {
    logger(`오류 응답 order=${orderId || '-'} code=${errorCode} msg=${message}`);
    sendFrame({
      v: VERSION,
      type: 'error',
      request_id: '',
      order_id: orderId || '',
      error_code: errorCode,
      message,
    });
  }

  function publishStatus(note = '') {
    const frame = buildStatusFrame();
    writeDeviceSnapshot();
    const sent = sendFrame(frame);
    const elapsed = currentOrder ? Date.now() - currentOrder.startedAt : 0;
    const suffix = note ? ` (${note})` : '';
    logger(
      `상태 전송 sent=${sent} order=${frame.order_id || '-'} kiosk=${frame.kiosk_id || '-'} `
      + `color=${frame.color || '-'} seq=${frame.seq} state=${frame.state} elapsed_ms=${elapsed}${suffix}`,
    );
  }

  function shouldAutoAdvance(seq) {
    return (seq >= 1 && seq < 6) || seq === 7;
  }

  function scheduleNextStep() {
    clearStepTimer();
    if (closed || !isSocketOpen() || !currentOrder || !shouldAutoAdvance(stageSeq)) {
      return;
    }
    const targetSeq = stageSeq + 1;
    stepTimer = setTimeout(() => {
      stepTimer = null;
      if (closed || !isSocketOpen() || !currentOrder || stageSeq !== targetSeq - 1) {
        return;
      }
      stageSeq = targetSeq;
      publishStatus(stageSeq === 6 ? '수령 대기' : stageSeq === 8 ? '해제 대기' : '');
      scheduleNextStep();
    }, stepDelayMs);
  }

  function handleTaskStart(frame) {
    if (!currentOrder) {
      currentOrder = {
        order_id: frame.order_id,
        kiosk_id: frame.kiosk_id,
        color: frame.color,
        startedAt: Date.now(),
      };
      stageSeq = 1;
      publishStatus('주문 시작');
      scheduleNextStep();
      return;
    }

    if (currentOrder.order_id === frame.order_id) {
      publishStatus('동일 주문 동기화');
      if (!stepTimer && shouldAutoAdvance(stageSeq)) {
        scheduleNextStep();
      }
      return;
    }

    sendError(frame.order_id, 'BUSY', `다른 주문(${currentOrder.order_id})을 처리 중입니다.`);
  }

  function handleTaskReceived(frame) {
    if (!currentOrder || currentOrder.order_id !== frame.order_id || currentOrder.kiosk_id !== frame.kiosk_id) {
      sendError(frame.order_id, 'ORDER_MISMATCH', '수령 확인할 활성 주문과 일치하지 않습니다.');
      return;
    }
    if (stageSeq === 7 || stageSeq === 8) {
      publishStatus('중복 수령 응답');
      return;
    }
    if (stageSeq !== 6) {
      sendError(frame.order_id, 'INVALID_STATE', 'WAIT_RECEIPT 상태에서만 수령을 처리할 수 있습니다.');
      return;
    }

    stageSeq = 7;
    publishStatus('수령 확인 -> 복귀 시작');
    scheduleNextStep();
  }

  function handleTaskRelease(frame) {
    if (!currentOrder) {
      publishStatus('이미 해제됨');
      return;
    }
    if (currentOrder.order_id !== frame.order_id) {
      sendError(frame.order_id, 'ORDER_MISMATCH', '해제할 주문 ID가 일치하지 않습니다.');
      return;
    }
    if (stageSeq !== 8) {
      sendError(frame.order_id, 'INVALID_STATE', 'COMPLETED 상태에서만 해제할 수 있습니다.');
      return;
    }

    const finishedOrder = currentOrder;
    const elapsed = Date.now() - finishedOrder.startedAt;
    clearStepTimer();
    currentOrder = null;
    stageSeq = 0;
    publishStatus(`주문 완료 해제 prev_order=${finishedOrder.order_id} total_ms=${elapsed}`);
  }

  function handleServerMessage(rawData) {
    let frame;
    try {
      frame = JSON.parse(messageDataToString(rawData));
    } catch {
      logger('서버 메시지 JSON 파싱 실패');
      return;
    }

    if (!frame || frame.v !== VERSION || typeof frame.type !== 'string') {
      logger('올바르지 않은 서버 메시지 형식');
      return;
    }

    if (frame.type === 'task.start') {
      handleTaskStart(frame);
    } else if (frame.type === 'task.received') {
      handleTaskReceived(frame);
    } else if (frame.type === 'task.release') {
      handleTaskRelease(frame);
    } else if (frame.type === 'error') {
      logger(`서버 오류 수신 order=${frame.order_id || '-'} code=${frame.error_code} msg=${frame.message}`);
    } else {
      logger(`무시된 서버 메시지 type=${frame.type}`);
    }
  }

  function scheduleReconnect() {
    if (closed || reconnectTimer) return;
    reconnectTimer = setTimeout(() => {
      reconnectTimer = null;
      connect();
    }, reconnectMs);
  }

  function connect() {
    if (closed || socket) return;
    let ws;
    try {
      ws = new WebSocketImpl(url);
    } catch (err) {
      logger(`연결 생성 실패 url=${url} err=${err.message}`);
      scheduleReconnect();
      return;
    }
    socket = ws;

    ws.addEventListener('open', () => {
      if (socket !== ws || closed) return;
      logger(`서버 연결됨 url=${url}`);
      publishStatus('연결 동기화');
    });

    ws.addEventListener('message', (event) => {
      if (socket !== ws || closed) return;
      handleServerMessage(event.data);
    });

    ws.addEventListener('error', (event) => {
      if (socket !== ws || closed) return;
      const msg = event?.message || event?.error?.message || 'WebSocket 오류';
      logger(`소켓 오류 url=${url} err=${msg}`);
    });

    ws.addEventListener('close', (event) => {
      if (socket !== ws) return;
      socket = null;
      clearStepTimer();
      logger(`연결 종료 code=${event.code ?? '-'} reason=${event.reason || '-'}`);
      scheduleReconnect();
    });
  }

  function start() {
    closed = false;
    if (deviceFile) {
      writeDeviceSnapshot();
      if (!deviceTimer) {
        deviceTimer = setInterval(writeDeviceSnapshot, deviceIntervalMs);
      }
    }
    connect();
  }

  function close() {
    closed = true;
    clearStepTimer();
    clearReconnectTimer();
    if (deviceTimer) {
      clearInterval(deviceTimer);
      deviceTimer = null;
    }
    const ws = socket;
    socket = null;
    if (!ws) return Promise.resolve();
    if (ws.readyState === WebSocketImpl.CLOSED) return Promise.resolve();
    return new Promise((resolve) => {
      let settled = false;
      const done = () => {
        if (settled) return;
        settled = true;
        resolve();
      };
      ws.addEventListener('close', done, { once: true });
      try {
        ws.close();
      } catch {
        done();
      }
      setTimeout(done, 300).unref();
    });
  }

  function getState() {
    return {
      closed,
      connected: isSocketOpen(),
      stageSeq,
      state: STAGES[stageSeq],
      currentOrder: currentOrder ? { ...currentOrder } : null,
    };
  }

  return {
    start,
    close,
    getState,
  };
}

if (require.main === module) {
  let options;
  try {
    options = parseCliArgs();
  } catch (err) {
    console.error(`[mock-tm][SIM] ${err.message}`);
    console.error(usageText());
    process.exit(1);
  }

  if (options.help) {
    console.log(usageText());
    process.exit(0);
  }

  const manager = createMockTaskManager(options);
  manager.start();

  let shuttingDown = false;
  const onSignal = () => {
    if (shuttingDown) return;
    shuttingDown = true;
    manager.close().then(() => process.exit(0));
  };
  process.on('SIGINT', onSignal);
  process.on('SIGTERM', onSignal);
}

module.exports = {
  STAGES,
  ACTIVE_DEVICES,
  parseCliArgs,
  usageText,
  createMockTaskManager,
};
