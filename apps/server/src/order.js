'use strict';

const {
  makeError,
  makeOrderAccepted,
  makeOrderStatus,
  makeTaskReceived,
  makeTaskRelease,
  makeTaskStart,
  validateKioskFrame,
  validateTaskFrame,
} = require('./protocol');

/**
 * Coordinates order idempotency, inventory reservation/deduction, FIFO dispatch,
 * and Task Manager synchronization over WebSocket v1.
 */
function createOrderService({ db, registeredKiosks = ['KIOSK_A'], logger = () => {} }) {
  const kiosks = new Set(registeredKiosks);
  let tmConnected = false;
  let tmState = null;
  let tmSynced = false;
  let operatorHold = false;
  let holdReason = '';

  const unresolvedAtBoot = db.getUnresolvedOrders();
  if (unresolvedAtBoot.some((order) => order.state === 'ERROR')) {
    operatorHold = true;
    holdReason = '미해결 ERROR 주문이 있어 운영자 확인이 필요합니다.';
  }

  function nowIso() {
    return new Date().toISOString();
  }

  function setHold(reason) {
    operatorHold = true;
    holdReason = reason;
    logger(`operatorHold: ${reason}`);
  }

  function emptyActions() {
    return { toKiosk: [], toTask: [] };
  }

  function dispatchNextIfIdle(actions) {
    if (!tmConnected || tmState !== 'IDLE' || operatorHold) return;
    const nextOrder = db.transaction(() => {
      if (db.getUnresolvedOrders().length > 0) return null;
      const queued = db.getNextQueuedOrder();
      if (!queued) return null;
      const ts = nowIso();
      const dispatched = db.markOrderDispatched(queued.order_id, ts);
      db.appendOrderEvent({
        orderId: queued.order_id,
        seq: dispatched.seq,
        state: dispatched.state,
        errorCode: 'OK',
        source: 'server.dispatch',
        nowTs: ts,
      });
      return dispatched;
    });
    if (!nextOrder) return;
    tmState = 'DISPATCHING';
    actions.toTask.push(makeTaskStart(nextOrder));
  }

  function handleOrderCreate(frame, actions) {
    const payloadJson = JSON.stringify({ type: 'order.create', color: frame.color });
    const outcome = db.transaction(() => {
      const existing = db.getIdempotency(frame.kiosk_id, frame.request_id);
      if (existing) {
        if (existing.request_type !== 'order.create' || existing.payload_json !== payloadJson) {
          return {
            replay: true,
            response: makeError({
              requestId: frame.request_id,
              errorCode: 'INVALID_REQUEST',
              message: '같은 request_id로 다른 주문 내용을 보낼 수 없습니다.',
            }),
          };
        }
        return { replay: true, response: JSON.parse(existing.response_json) };
      }

      if (operatorHold) {
        return {
          replay: false,
          response: makeError({
            requestId: frame.request_id,
            errorCode: 'NOT_READY',
            message: holdReason || '장비 또는 미결 주문 확인이 필요합니다.',
          }),
        };
      }

      const ts = nowIso();
      if (!db.reserveInventory(frame.color, ts)) {
        const outOfStock = makeError({
          requestId: frame.request_id,
          errorCode: 'OUT_OF_STOCK',
          message: '요청한 색상의 재고가 부족합니다.',
        });
        db.saveIdempotency({
          kioskId: frame.kiosk_id,
          requestId: frame.request_id,
          requestType: 'order.create',
          payloadJson,
          responseJson: JSON.stringify(outOfStock),
          nowTs: ts,
        });
        return { replay: false, response: outOfStock };
      }

      const order = db.createOrderRecord({ kioskId: frame.kiosk_id, color: frame.color, nowTs: ts });
      db.appendOrderEvent({
        orderId: order.order_id,
        seq: 0,
        state: 'QUEUED',
        errorCode: 'OK',
        source: 'kiosk',
        nowTs: ts,
      });
      const accepted = makeOrderAccepted(frame.request_id, order);
      db.saveIdempotency({
        kioskId: frame.kiosk_id,
        requestId: frame.request_id,
        requestType: 'order.create',
        payloadJson,
        orderId: order.order_id,
        responseJson: JSON.stringify(accepted),
        nowTs: ts,
      });
      return { replay: false, accepted: true, response: accepted };
    });

    actions.toKiosk.push({ kioskId: frame.kiosk_id, frame: outcome.response });
    if (outcome.accepted) {
      dispatchNextIfIdle(actions);
    }
    return actions;
  }

  function handleOrderGet(frame, actions) {
    const order = db.getOrderById(frame.order_id);
    if (!order || order.kiosk_id !== frame.kiosk_id) {
      actions.toKiosk.push({
        kioskId: frame.kiosk_id,
        frame: makeError({
          requestId: frame.request_id,
          orderId: frame.order_id,
          errorCode: 'ORDER_MISMATCH',
          message: '조회할 주문을 찾을 수 없거나 키오스크가 일치하지 않습니다.',
        }),
      });
      return actions;
    }
    actions.toKiosk.push({ kioskId: frame.kiosk_id, frame: makeOrderStatus(order) });
    return actions;
  }

  function handleOrderReceived(frame, actions) {
    const payloadJson = JSON.stringify({ type: 'order.received', order_id: frame.order_id });
    const outcome = db.transaction(() => {
      const existing = db.getIdempotency(frame.kiosk_id, frame.request_id);
      if (existing) {
        if (existing.request_type !== 'order.received' || existing.payload_json !== payloadJson) {
          return {
            response: makeError({
              requestId: frame.request_id,
              orderId: frame.order_id,
              errorCode: 'INVALID_REQUEST',
              message: '같은 request_id로 다른 수령 요청을 보낼 수 없습니다.',
            }),
          };
        }
        const current = db.getOrderById(frame.order_id);
        return {
          response: current ? makeOrderStatus(current) : JSON.parse(existing.response_json),
        };
      }

      const order = db.getOrderById(frame.order_id);
      if (!order || order.kiosk_id !== frame.kiosk_id) {
        return {
          response: makeError({
            requestId: frame.request_id,
            orderId: frame.order_id,
            errorCode: 'ORDER_MISMATCH',
            message: '수령 확인할 주문을 찾을 수 없거나 키오스크가 일치하지 않습니다.',
          }),
        };
      }

      const ts = nowIso();
      if (order.receipt_confirmed === 1) {
        const currentStatus = makeOrderStatus(order);
        db.saveIdempotency({
          kioskId: frame.kiosk_id,
          requestId: frame.request_id,
          requestType: 'order.received',
          payloadJson,
          orderId: order.order_id,
          responseJson: JSON.stringify(currentStatus),
          nowTs: ts,
        });
        return { response: currentStatus };
      }

      if (order.state !== 'WAIT_RECEIPT') {
        return {
          response: makeError({
            requestId: frame.request_id,
            orderId: frame.order_id,
            errorCode: 'INVALID_STATE',
            message: '수령 확인은 WAIT_RECEIPT 상태에서만 가능합니다.',
          }),
        };
      }

      if (!tmConnected || operatorHold) {
        return {
          response: makeError({
            requestId: frame.request_id,
            orderId: frame.order_id,
            errorCode: 'NOT_READY',
            message: 'Task Manager 연결 또는 상태 확인이 필요합니다.',
          }),
        };
      }

      const confirmed = db.markOrderReceiptConfirmed(order.order_id, ts);
      db.appendOrderEvent({
        orderId: order.order_id,
        seq: order.seq,
        state: order.state,
        errorCode: 'OK',
        source: 'kiosk.receipt',
        nowTs: ts,
      });
      const cached = makeOrderStatus(confirmed);
      db.saveIdempotency({
        kioskId: frame.kiosk_id,
        requestId: frame.request_id,
        requestType: 'order.received',
        payloadJson,
        orderId: order.order_id,
        responseJson: JSON.stringify(cached),
        nowTs: ts,
      });
      return { forwardOrder: confirmed };
    });

    if (outcome.forwardOrder) {
      actions.toTask.push(makeTaskReceived(outcome.forwardOrder));
    } else if (outcome.response) {
      actions.toKiosk.push({ kioskId: frame.kiosk_id, frame: outcome.response });
    }
    return actions;
  }

  function handleKioskFrame(rawFrame) {
    const actions = emptyActions();
    const validation = validateKioskFrame(rawFrame, kiosks);
    if (!validation.ok) {
      if (rawFrame?.kiosk_id && kiosks.has(rawFrame.kiosk_id)) {
        actions.toKiosk.push({
          kioskId: rawFrame.kiosk_id,
          frame: makeError({
            requestId: validation.requestId,
            orderId: validation.orderId,
            errorCode: 'INVALID_REQUEST',
            message: validation.message,
          }),
        });
      } else {
        actions.replyCurrentSocket = makeError({
          requestId: validation.requestId,
          orderId: validation.orderId,
          errorCode: 'INVALID_REQUEST',
          message: validation.message,
        });
      }
      return actions;
    }

    const { frame } = validation;
    if (frame.type === 'order.create') return handleOrderCreate(frame, actions);
    if (frame.type === 'order.get') return handleOrderGet(frame, actions);
    return handleOrderReceived(frame, actions);
  }

  function handleTaskIdle(actions) {
    const conflict = db.transaction(() => {
      db.markCompletedReleased(nowIso());
      return db.getUnresolvedOrders();
    });
    tmState = 'IDLE';
    tmSynced = true;
    if (conflict.length > 0) {
      setHold(`TM IDLE 보고와 서버 미결 주문(${conflict[0].order_id}:${conflict[0].state})이 충돌합니다.`);
      return actions;
    }
    if (!operatorHold) {
      dispatchNextIfIdle(actions);
    }
    return actions;
  }

  function handleTaskCompleted(frame, order, actions) {
    if (order.state === 'COMPLETED') {
      tmState = 'COMPLETED';
      tmSynced = true;
      actions.toTask.push(makeTaskRelease(order.order_id));
      return actions;
    }
    if (order.state !== 'RETURNING' || order.seq !== 7 || order.receipt_confirmed !== 1) {
      setHold(`COMPLETED 전이 조건 불일치(${order.order_id}:${order.state}:${order.seq})`);
      return actions;
    }

    const ts = nowIso();
    const updated = db.transaction(() => {
      const next = db.updateOrderState({
        orderId: order.order_id,
        state: 'COMPLETED',
        seq: 8,
        errorCode: 'OK',
        message: '',
        dispatched: true,
        inventoryDeducted: order.inventory_deducted === 1,
        released: false,
        nowTs: ts,
      });
      db.appendOrderEvent({
        orderId: order.order_id,
        seq: 8,
        state: 'COMPLETED',
        errorCode: 'OK',
        source: 'task',
        nowTs: ts,
      });
      return next;
    });

    tmState = 'COMPLETED';
    tmSynced = true;
    actions.toKiosk.push({ kioskId: updated.kiosk_id, frame: makeOrderStatus(updated) });
    actions.toTask.push(makeTaskRelease(updated.order_id));
    return actions;
  }

  function handleTaskError(frame, order, actions) {
    if (frame.seq < order.seq) return actions;
    if (frame.seq === order.seq) {
      if (order.state === 'ERROR' && order.error_code === frame.error_code && order.message === frame.message) {
        tmState = 'ERROR';
        tmSynced = true;
        return actions;
      }
      setHold(`동일 seq(${frame.seq})에서 다른 ERROR 상태가 보고되었습니다.`);
      return actions;
    }

    const ts = nowIso();
    const updated = db.transaction(() => {
      const next = db.updateOrderState({
        orderId: order.order_id,
        state: 'ERROR',
        seq: frame.seq,
        errorCode: frame.error_code,
        message: frame.message,
        dispatched: true,
        inventoryDeducted: order.inventory_deducted === 1,
        released: false,
        nowTs: ts,
      });
      db.appendOrderEvent({
        orderId: order.order_id,
        seq: frame.seq,
        state: 'ERROR',
        errorCode: frame.error_code,
        message: frame.message,
        source: 'task',
        nowTs: ts,
      });
      return next;
    });

    setHold(`장비 작업 오류(${updated.order_id}:${updated.error_code})`);
    tmState = 'ERROR';
    tmSynced = true;
    actions.toKiosk.push({ kioskId: updated.kiosk_id, frame: makeOrderStatus(updated) });
    return actions;
  }

  function handleTaskActiveStage(frame, order, actions) {
    if (order.state === 'COMPLETED' || order.state === 'ERROR') {
      setHold(`종료 또는 오류 주문(${order.order_id}:${order.state})에 진행 상태가 수신되었습니다.`);
      return actions;
    }
    const unresolved = db.getUnresolvedOrders();
    const otherActive = unresolved.find((item) => item.order_id !== order.order_id);
    if (otherActive) {
      setHold(`다른 미결 주문(${otherActive.order_id}) 진행 중 주문(${order.order_id}) 상태가 수신되었습니다.`);
      return actions;
    }

    if (frame.seq < order.seq) return actions;

    if (frame.seq === order.seq) {
      if (frame.state !== order.state || frame.error_code !== order.error_code || frame.message !== order.message) {
        setHold(`동일 seq(${frame.seq})에서 다른 상태(${frame.state})가 보고되었습니다.`);
        return actions;
      }
      tmState = frame.state;
      if (!tmSynced) {
        tmSynced = true;
        actions.toTask.push(makeTaskStart(order));
      }
      return actions;
    }

    if (frame.seq !== order.seq + 1) {
      setHold(`주문(${order.order_id}) seq 누락: 현재 ${order.seq}, 수신 ${frame.seq}`);
      return actions;
    }

    if (frame.state === 'RETURNING' && order.receipt_confirmed !== 1) {
      setHold(`수령 확인 없이 RETURNING 상태(${order.order_id})가 수신되었습니다.`);
      return actions;
    }

    const ts = nowIso();
    const updated = db.transaction(() => {
      let deducted = order.inventory_deducted === 1;
      if (frame.seq >= 2 && !deducted) {
        db.deductInventory(order.color, ts);
        deducted = true;
      }
      const next = db.updateOrderState({
        orderId: order.order_id,
        state: frame.state,
        seq: frame.seq,
        errorCode: 'OK',
        message: '',
        dispatched: true,
        inventoryDeducted: deducted,
        released: false,
        nowTs: ts,
      });
      db.appendOrderEvent({
        orderId: order.order_id,
        seq: frame.seq,
        state: frame.state,
        errorCode: 'OK',
        source: 'task',
        nowTs: ts,
      });
      return next;
    });

    actions.toKiosk.push({ kioskId: updated.kiosk_id, frame: makeOrderStatus(updated) });
    tmState = updated.state;
    if (!tmSynced) {
      tmSynced = true;
      actions.toTask.push(makeTaskStart(updated));
    }
    return actions;
  }

  function handleTaskFrame(rawFrame) {
    const actions = emptyActions();
    const validation = validateTaskFrame(rawFrame, kiosks);
    if (!validation.ok) {
      actions.toTask.push(makeError({
        requestId: validation.requestId,
        orderId: validation.orderId,
        errorCode: 'INVALID_REQUEST',
        message: validation.message,
      }));
      return actions;
    }

    const { frame } = validation;
    if (frame.type === 'error') {
      logger(`task error: order=${frame.order_id} code=${frame.error_code} msg=${frame.message}`);
      const order = frame.order_id ? db.getOrderById(frame.order_id) : null;
      if (order && order.state === 'QUEUED' && order.dispatched === 1) {
        setHold(`Task Manager가 작업 시작을 거절했습니다(${frame.error_code}).`);
      }
      return actions;
    }

    if (frame.state === 'IDLE') return handleTaskIdle(actions);

    const order = db.getOrderById(frame.order_id);
    if (!order || order.kiosk_id !== frame.kiosk_id || order.color !== frame.color) {
      setHold(`Task Manager 주문 불일치(${frame.order_id})`);
      return actions;
    }

    if (frame.state === 'COMPLETED') return handleTaskCompleted(frame, order, actions);
    if (frame.state === 'ERROR') return handleTaskError(frame, order, actions);
    return handleTaskActiveStage(frame, order, actions);
  }

  return {
    onTaskConnected() {
      tmConnected = true;
      tmState = null;
      tmSynced = false;
    },
    onTaskDisconnected() {
      tmConnected = false;
      tmState = null;
      tmSynced = false;
    },
    handleKioskFrame,
    handleTaskFrame,
    getState() {
      return { tmConnected, tmState, tmSynced, operatorHold, holdReason };
    },
  };
}

module.exports = { createOrderService };
