'use strict';

const VERSION = 1;
const ID_RE = /^[A-Za-z0-9_-]{1,64}$/;
const COLORS = ['RED', 'GREEN', 'BLUE'];
const ORDER_STAGES = [
  'QUEUED', 'PICKING', 'TRANSFERRING', 'WAIT_DOCK', 'LOADING',
  'DELIVERING', 'WAIT_RECEIPT', 'RETURNING', 'COMPLETED',
];
const ERROR_CODES = new Set([
  'INVALID_REQUEST', 'OUT_OF_STOCK', 'BUSY', 'NOT_READY', 'ORDER_MISMATCH',
  'INVALID_STATE', 'PICK_FAILED', 'TRANSFER_FAILED', 'DOCK_INVALID',
  'VISION_INVALID', 'LOAD_FAILED', 'NAV_FAILED', 'GOAL_REJECTED',
  'TIMEOUT', 'CANCELED', 'RESULT_UNKNOWN', 'CONNECTION_LOST',
]);

function isPlainObject(value) {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function hasExactKeys(obj, keys) {
  const actual = Object.keys(obj);
  return actual.length === keys.length && keys.every((key) => Object.hasOwn(obj, key));
}

function isValidId(value) {
  return typeof value === 'string' && ID_RE.test(value);
}

function safeId(value) {
  return isValidId(value) ? value : '';
}

function makeOrderAccepted(requestId, order) {
  return {
    v: VERSION,
    type: 'order.accepted',
    request_id: requestId,
    kiosk_id: order.kiosk_id,
    order_id: order.order_id,
    color: order.color,
  };
}

function makeOrderStatus(order) {
  const isError = order.state === 'ERROR';
  return {
    v: VERSION,
    type: 'order.status',
    kiosk_id: order.kiosk_id,
    order_id: order.order_id,
    color: order.color,
    seq: order.seq,
    state: order.state,
    error_code: isError ? order.error_code : 'OK',
    message: isError ? order.message : '',
  };
}

function makeTaskStart(order) {
  return {
    v: VERSION,
    type: 'task.start',
    kiosk_id: order.kiosk_id,
    order_id: order.order_id,
    color: order.color,
  };
}

function makeTaskReceived(order) {
  return {
    v: VERSION,
    type: 'task.received',
    kiosk_id: order.kiosk_id,
    order_id: order.order_id,
  };
}

function makeTaskRelease(orderId) {
  return {
    v: VERSION,
    type: 'task.release',
    order_id: orderId,
  };
}

function makeError({ requestId = '', orderId = '', errorCode, message }) {
  return {
    v: VERSION,
    type: 'error',
    request_id: requestId,
    order_id: orderId,
    error_code: errorCode,
    message,
  };
}

function invalidKiosk(frame, message) {
  return {
    ok: false,
    requestId: safeId(frame?.request_id),
    orderId: safeId(frame?.order_id),
    message,
  };
}

function validateKioskFrame(frame, registeredKiosks) {
  if (!isPlainObject(frame) || frame.v !== VERSION || typeof frame.type !== 'string') {
    return invalidKiosk(frame, '메시지 버전 또는 형식이 올바르지 않습니다.');
  }
  const requestId = frame.request_id;
  const kioskId = frame.kiosk_id;
  if (!isValidId(requestId) || !isValidId(kioskId) || !registeredKiosks.has(kioskId)) {
    return invalidKiosk(frame, '유효하지 않은 request_id 또는 kiosk_id입니다.');
  }

  if (frame.type === 'order.create') {
    if (!hasExactKeys(frame, ['v', 'type', 'request_id', 'kiosk_id', 'color'])
        || !COLORS.includes(frame.color)) {
      return invalidKiosk(frame, '주문 생성 필드 또는 색상이 올바르지 않습니다.');
    }
    return { ok: true, frame };
  }

  if (frame.type === 'order.received' || frame.type === 'order.get') {
    if (!hasExactKeys(frame, ['v', 'type', 'request_id', 'kiosk_id', 'order_id'])
        || !isValidId(frame.order_id)) {
      return invalidKiosk(frame, '주문 조회 또는 수령 확인 필드가 올바르지 않습니다.');
    }
    return { ok: true, frame };
  }

  return invalidKiosk(frame, '지원하지 않는 키오스크 메시지 유형입니다.');
}

function invalidTask(frame, message) {
  return {
    ok: false,
    requestId: safeId(frame?.request_id),
    orderId: safeId(frame?.order_id),
    message,
  };
}

function validateTaskFrame(frame, registeredKiosks) {
  if (!isPlainObject(frame) || frame.v !== VERSION || typeof frame.type !== 'string') {
    return invalidTask(frame, 'Task Manager 메시지 버전 또는 형식이 올바르지 않습니다.');
  }

  if (frame.type === 'error') {
    if (!hasExactKeys(frame, ['v', 'type', 'request_id', 'order_id', 'error_code', 'message'])
        || (frame.request_id !== '' && !isValidId(frame.request_id))
        || (frame.order_id !== '' && !isValidId(frame.order_id))
        || !ERROR_CODES.has(frame.error_code)
        || typeof frame.message !== 'string' || frame.message.length === 0) {
      return invalidTask(frame, 'Task Manager error 메시지 형식이 올바르지 않습니다.');
    }
    return { ok: true, frame };
  }

  if (frame.type !== 'task.status') {
    return invalidTask(frame, '지원하지 않는 Task Manager 메시지 유형입니다.');
  }

  const keys = ['v', 'type', 'kiosk_id', 'order_id', 'color', 'seq', 'state', 'error_code', 'message'];
  if (!hasExactKeys(frame, keys) || !Number.isInteger(frame.seq)
      || frame.seq < 0 || frame.seq > 0xffffffff
      || typeof frame.state !== 'string' || typeof frame.error_code !== 'string'
      || typeof frame.message !== 'string') {
    return invalidTask(frame, 'task.status 필드 자료형이 올바르지 않습니다.');
  }

  if (frame.state === 'IDLE') {
    if (frame.order_id !== '' || frame.kiosk_id !== '' || frame.color !== ''
        || frame.seq !== 0 || frame.error_code !== 'OK' || frame.message !== '') {
      return invalidTask(frame, 'IDLE 상태의 필드가 규격과 다릅니다.');
    }
    return { ok: true, frame };
  }

  if (!isValidId(frame.order_id) || !isValidId(frame.kiosk_id)
      || !registeredKiosks.has(frame.kiosk_id) || !COLORS.includes(frame.color)) {
    return invalidTask(frame, 'task.status의 주문 또는 키오스크 정보가 올바르지 않습니다.');
  }

  if (frame.state === 'ERROR') {
    if (frame.seq < 1 || !ERROR_CODES.has(frame.error_code) || frame.message.length === 0) {
      return invalidTask(frame, 'ERROR 상태의 seq, error_code 또는 message가 올바르지 않습니다.');
    }
    return { ok: true, frame };
  }

  const stageSeq = ORDER_STAGES.indexOf(frame.state);
  if (stageSeq < 1 || stageSeq !== frame.seq || frame.error_code !== 'OK' || frame.message !== '') {
    return invalidTask(frame, '진행 상태의 state, seq, error_code 또는 message가 올바르지 않습니다.');
  }
  return { ok: true, frame };
}

module.exports = {
  VERSION,
  ID_RE,
  COLORS,
  ORDER_STAGES,
  ERROR_CODES,
  isValidId,
  makeOrderAccepted,
  makeOrderStatus,
  makeTaskStart,
  makeTaskReceived,
  makeTaskRelease,
  makeError,
  validateKioskFrame,
  validateTaskFrame,
};
