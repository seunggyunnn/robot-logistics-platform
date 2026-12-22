const { products, deviceRows } = require('./catalog');
const stages = [
  'QUEUED', 'PICKING', 'TRANSFERRING', 'WAIT_DOCK', 'LOADING',
  'DELIVERING', 'WAIT_RECEIPT', 'RETURNING', 'COMPLETED',
];
const validId = value => typeof value === 'string' && /^[A-Za-z0-9_-]{1,64}$/.test(value);
const knownColor = color => products.some(p => p.color === color);
const unresolved = '요청 결과를 확인할 수 없어요. 중복 요청을 피하려면 담당자에게 문의해 주세요.';
const rejected = {
  OUT_OF_STOCK: '재고가 없어요. 다른 물품을 선택해 주세요.',
  BUSY: '다른 주문을 처리하고 있어요. 잠시 후 다시 시도해 주세요.',
  NOT_READY: '장비가 아직 준비되지 않았어요.',
  INVALID_REQUEST: '주문 정보를 확인해 주세요.',
  INVALID_STATE: '지금은 요청을 처리할 수 없어요.',
  ORDER_MISMATCH: '주문 정보를 확인할 수 없어요.',
};

function createSession({ send, publish, save = () => {}, restored = null, demo = false,
  uuid = () => crypto.randomUUID(), timeout = 10000, kioskId = 'KIOSK_A' }) {
  if (!/^KIOSK_[A-Z0-9]{1,24}$/.test(kioskId)) throw Error('KIOSK_ID 형식 오류');
  let connected = false;
  let devices = deviceRows();
  let order = null;
  let state = 'IDLE';
  let message = '';
  let queryId = null;
  let timer;
  let storageFault = false;
  const snapshot = () => ({
    connected, demo, products, devices, kioskName: kioskId.replace('KIOSK_', '키오스크 '),
    state, message, orderId: order?.id || null, color: order?.color || null,
    pending: Boolean(queryId || (state === 'WAIT_RECEIPT' && order?.receipt) || state === 'SUBMITTING'),
  });
  const emit = () => publish(snapshot());
  function hold(reason = unresolved) {
    clearTimeout(timer);
    queryId = null;
    state = 'UNKNOWN';
    message = reason;
    emit();
  }
  function persist() {
    try {
      save(order);
      return true;
    } catch {
      storageFault = true;
      hold('주문 기록을 저장할 수 없어요. 담당자에게 문의해 주세요.');
      return false;
    }
  }
  if (restored) {
    state = 'UNKNOWN';
    message = unresolved;
    if (restored.kioskId === kioskId && validId(restored.create) && knownColor(restored.color)
        && (restored.id === null || validId(restored.id))
        && (restored.receipt === null || validId(restored.receipt))
        && Number.isInteger(restored.seq) && restored.seq >= -1) {
      order = restored;
      if (order.last === 'COMPLETED') state = 'COMPLETED';
      if (order.last === 'ERROR') {
        state = 'ERROR';
        message = '이전 주문의 오류가 해결되지 않았어요. 담당자에게 문의해 주세요.';
      }
    } else storageFault = true;
  }
  function request(type, request_id, body) {
    clearTimeout(timer);
    timer = setTimeout(() => hold(), timeout);
    emit();
    try {
      send({ v: 1, type, request_id, kiosk_id: kioskId, ...body });
    } catch {
      hold();
    }
  }
  function refresh() {
    if (connected && !storageFault && order?.id && !queryId && !['ERROR', 'COMPLETED'].includes(state)) {
      queryId = uuid();
      request('order.get', queryId, { order_id: order.id });
    } else emit();
  }
  function connection(up) {
    connected = up;
    if (!up && order && !['COMPLETED', 'ERROR'].includes(state)) {
      hold(order.id ? '서버에 다시 연결한 뒤 배송 상태를 확인할게요.' : unresolved);
    } else if (up && order?.id && state !== 'COMPLETED') refresh();
    else emit();
  }
  function create(color) {
    if (state !== 'IDLE' || !connected || !knownColor(color) || storageFault) return;
    order = { kioskId, color, create: uuid(), id: null, seq: -1, receipt: null };
    state = 'SUBMITTING';
    if (persist()) request('order.create', order.create, { color });
  }
  function receive() {
    if (state !== 'WAIT_RECEIPT' || !connected || queryId || order.receipt || storageFault) return;
    order.receipt = uuid();
    if (persist()) request('order.received', order.receipt, { order_id: order.id });
  }
  function reset() {
    if (state !== 'COMPLETED' && state !== 'REJECTED') return;
    clearTimeout(timer);
    order = null;
    queryId = null;
    state = 'IDLE';
    message = '';
    if (persist()) emit();
  }
  function frame(f) {
    if (!connected || storageFault || !order || f?.v !== 1 || ['ERROR', 'COMPLETED'].includes(state)) return;
    if (f.type === 'error') {
      if (!validId(f.request_id) || typeof f.message !== 'string' || typeof f.error_code !== 'string'
          || (f.order_id !== '' && f.order_id !== order.id)) return;
      if (!order.id && f.request_id === order.create && f.order_id === '') {
        if (!Object.hasOwn(rejected, f.error_code)) return hold();
        clearTimeout(timer);
        state = 'REJECTED';
        message = rejected[f.error_code];
        order = null;
        if (persist()) emit();
      } else if (f.request_id === queryId || f.request_id === order.receipt) hold();
      return;
    }
    if (f.kiosk_id !== kioskId || f.color !== order.color || !validId(f.order_id)) return;
    if (f.type === 'order.accepted' && !order.id && f.request_id === order.create) {
      clearTimeout(timer);
      order.id = f.order_id;
      state = 'QUEUED';
      message = '';
      if (persist()) emit();
      return;
    }
    if (f.type !== 'order.status' || f.order_id !== order.id || !Number.isInteger(f.seq)
        || f.seq < 0 || f.seq > 0xffffffff || f.seq < order.seq || typeof f.message !== 'string') return;
    const failure = f.state === 'ERROR';
    if (failure ? (!validId(f.error_code) || f.error_code === 'OK' || !f.message || f.seq === 0)
      : (stages.indexOf(f.state) !== f.seq || f.error_code !== 'OK' || f.message !== '')) return hold();
    if (f.seq === order.seq && f.state !== order.last) return hold();
    if (f.seq >= 7 && !failure && !order.receipt && order.last !== 'RETURNING') {
      return hold('수령 기록과 배송 상태가 달라요. 담당자에게 문의해 주세요.');
    }
    if (f.seq === order.seq && !queryId && state !== 'UNKNOWN') return;
    if (!queryId && !failure && f.seq > Math.max(0, order.seq) + 1) {
      hold('배송 단계가 누락되어 현재 상태를 확인하고 있어요.');
      return refresh();
    }
    clearTimeout(timer);
    queryId = null;
    if (order.receipt && f.state === 'WAIT_RECEIPT') return hold();
    order.seq = f.seq;
    order.last = f.state;
    if (failure || f.seq >= 7) order.receipt = null;
    state = f.state;
    message = failure ? f.message.slice(0, 160) : '';
    if (!persist()) return;
    emit();
  }
  return {
    create, receive, refresh, frame, connection, snapshot, reset,
    updateDevices(rows) {
      if (JSON.stringify(devices) === JSON.stringify(rows)) return;
      devices = rows;
      emit();
    },
    close() { clearTimeout(timer); },
  };
}

module.exports = { createSession, stages };
