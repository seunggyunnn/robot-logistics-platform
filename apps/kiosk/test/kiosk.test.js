const test = require('node:test');
const assert = require('node:assert/strict');
const { setTimeout: wait } = require('node:timers/promises');
const { createSession, stages } = require('../src/session');
const { createTransport } = require('../src/transport');
const { deviceRows } = require('../src/catalog');
const { createDemo } = require('../src/demo');

const base = { v: 1, kiosk_id: 'KIOSK_A', color: 'GREEN', order_id: 'O1' };
const accepted = { ...base, type: 'order.accepted', request_id: 'r1' };
const status = (seq, extra) => ({ ...base, type: 'order.status', seq, state: stages[seq],
  error_code: 'OK', message: '', ...extra });
function setup(t, options = {}) {
  const sent = [];
  let counter = 0;
  const s = createSession({ publish() {}, uuid: () => 'r' + ++counter,
    send: f => sent.push(f), ...options });
  t.after(() => s.close());
  s.connection(true);
  return { s, sent, state: () => s.snapshot().state };
}

test('한 건만 주문하고 도착 후에만 수령, 복귀 완료 후 초기화한다', t => {
  const { s, sent, state } = setup(t);
  s.create('PURPLE');
  s.create('GREEN');
  s.create('RED');
  assert.deepEqual(sent, [{ v: 1, type: 'order.create', kiosk_id: 'KIOSK_A', request_id: 'r1', color: 'GREEN' }]);
  s.frame(accepted);
  for (let i = 0; i <= 6; ++i) {
    s.receive();
    s.frame(status(i));
    assert.equal(state(), stages[i]);
  }
  assert.equal(sent.length, 1);
  s.receive();
  s.frame(status(6));
  s.receive();
  assert.deepEqual(sent.slice(1), [{ v: 1, type: 'order.received', request_id: 'r2', kiosk_id: 'KIOSK_A', order_id: 'O1' }]);
  s.frame(status(7));
  s.reset();
  assert.equal(state(), 'RETURNING');
  s.frame(status(8));
  assert.equal(state(), 'COMPLETED');
  s.reset();
  assert.equal(state(), 'IDLE');
});

test('다른 주문, 잘못된 키오스크와 버전, 오래된 상태를 무시한다', t => {
  const { s, state } = setup(t);
  s.create('GREEN');
  s.frame({ ...accepted, request_id: 'other' });
  assert.equal(state(), 'SUBMITTING');
  s.frame(accepted);
  s.frame(status(1));
  for (const extra of [{ v: 2 }, { order_id: 'o2' }, { kiosk_id: 'KIOSK_B' }, { color: 'BLUE' }]) {
    s.frame(status(2, extra));
  }
  s.frame(status(0));
  assert.equal(state(), 'PICKING');
});

test('수락 응답 유실 시 재전송이나 새 주문을 금지하고 늦은 응답을 처리한다', t => {
  const { s, sent, state } = setup(t);
  s.create('GREEN');
  s.connection(false);
  s.connection(true);
  s.reset();
  s.create('GREEN');
  assert.equal(sent.length, 1);
  assert.equal(state(), 'UNKNOWN');
  s.frame(accepted);
  assert.equal(state(), 'QUEUED');
});

test('재연결 시 order.get으로만 최신 상태를 복구한다', t => {
  const { s, sent, state } = setup(t);
  s.create('GREEN');
  s.frame(accepted);
  s.connection(false);
  s.connection(true);
  assert.deepEqual(sent[1], { v: 1, type: 'order.get', kiosk_id: 'KIOSK_A', request_id: 'r2', order_id: 'O1' });
  s.frame(status(6));
  s.receive();
  s.connection(false);
  s.connection(true);
  s.frame(status(6));
  s.receive();
  assert.equal(state(), 'UNKNOWN');
  assert.deepEqual(sent.map(f => f.type), ['order.create', 'order.get', 'order.received', 'order.get']);
  s.frame(status(7));
  assert.equal(state(), 'RETURNING');
});

test('상태 누락 시 대조를 요청하고 잘못된 단계로 수령을 열지 않는다', t => {
  const { s, sent, state } = setup(t);
  s.create('GREEN');
  s.frame(accepted);
  s.frame(status(5));
  assert.equal(state(), 'UNKNOWN');
  assert.equal(sent[1].type, 'order.get');
  s.frame(status(5, { state: 'WAIT_RECEIPT' }));
  s.receive();
  assert.equal(sent.length, 2);
  assert.equal(state(), 'UNKNOWN');
});

test('재고 부족과 장비 실패를 구분하고 장비 실패 후에는 재주문을 막는다', t => {
  const { s, sent, state } = setup(t);
  s.create('GREEN');
  s.frame({ v: 1, type: 'error', request_id: 'r1', order_id: '', error_code: 'OUT_OF_STOCK', message: '품절' });
  assert.equal(state(), 'REJECTED');
  s.reset();
  s.create('GREEN');
  s.frame({ ...accepted, request_id: 'r2' });
  s.frame(status(1));
  s.frame(status(2, { state: 'ERROR', error_code: 'PICK_FAILED', message: '집기 실패' }));
  s.reset();
  s.frame(status(2));
  s.create('BLUE');
  assert.equal(state(), 'ERROR');
  assert.equal(sent.length, 2);
});

test('재시작 시 저장된 주문 조회, 저장 실패 시 전송 차단', t => {
  let restored;
  const { s } = setup(t, { save: o => { restored = structuredClone(o); } });
  s.create('GREEN');
  s.frame(accepted);
  s.frame(status(1));
  const resumed = setup(t, { restored });
  assert.equal(resumed.sent[0].type, 'order.get');
  resumed.s.frame(status(1));
  assert.equal(resumed.state(), 'PICKING');
  const failed = setup(t, { save() { throw Error('disk'); } });
  failed.s.create('GREEN');
  assert.equal(failed.state(), 'UNKNOWN');
  assert.equal(failed.sent.length, 0);
});

test('응답 제한 시간이 지나도 원래 주문을 다시 보내지 않는다', async t => {
  const { s, sent, state } = setup(t, { timeout: 10 });
  s.create('GREEN');
  await wait(25);
  s.refresh();
  assert.equal(state(), 'UNKNOWN');
  assert.equal(sent.length, 1);
});

test('장비별 시각과 연결을 확인하고 유효 기간이 지난 정보는 숨긴다', () => {
  const rows = deviceRows({
    so_arm: { at: 9000, connected: true, state: 'BUSY' },
    conveyor: { at: 4000, connected: true, state: 'IDLE' },
    dobot: { at: 9999, connected: false, state: 'BUSY' },
    turtlebot: { at: 10000, connected: true, state: 'ERROR' },
  }, 10000);
  assert.deepEqual(rows.map(d => d.status), ['작업 중', '확인 불가', '확인 불가', '오류']);
  assert.equal(rows[2].connection, '연결 끊김');
  assert.ok(deviceRows().every(d => d.connection === '확인 불가'));
});

test('소켓 재연결 후 이전 연결의 이벤트와 잘못된 JSON을 버린다', async t => {
  const sockets = [], received = [];
  class Fake {
    constructor() { sockets.push(this); this.readyState = 1; }
    close() {}
    send(data) { this.data = data; }
  }
  const transport = createTransport('ws://test', {
    connection: up => received.push(up), frame: f => received.push(f),
  }, Fake, 5);
  t.after(() => transport.close());
  transport.connect();
  sockets[0].onopen();
  transport.send({ v: 1 });
  assert.equal(sockets[0].data, '{"v":1}');
  sockets[0].onclose();
  await wait(20);
  sockets[1].onopen();
  sockets[0].onmessage({ data: '{"old":1}' });
  sockets[1].onmessage({ data: 'invalid' });
  sockets[1].onmessage({ data: '{"new":1}' });
  assert.deepEqual(received, [true, false, true, { new: 1 }]);
});

test('데모는 수령 확인을 기다리고 복귀까지 진행한다', async t => {
  const events = [];
  const demo = createDemo(s => events.push(s.state), 2);
  t.after(() => demo.close());
  demo.create('RED');
  for (let i = 0; i < 50 && demo.snapshot().state !== 'WAIT_RECEIPT'; i++) await wait(4);
  assert.equal(demo.snapshot().state, 'WAIT_RECEIPT');
  assert.ok(!events.includes('RETURNING'));
  demo.receive();
  await wait(15);
  assert.equal(demo.snapshot().state, 'COMPLETED');
});

test('수령 기록이 없으면 복귀 또는 완료 응답을 자동 수락하지 않는다', t => {
  const { s, state } = setup(t);
  s.create('GREEN');
  s.frame(accepted);
  s.refresh();
  s.frame(status(7));
  assert.equal(state(), 'UNKNOWN');
  s.reset();
  assert.equal(state(), 'UNKNOWN');
});

test('수령 결과 미확인 시 조회는 허용하고 새 수령 명령은 보내지 않는다', t => {
  const { s, sent, state } = setup(t);
  s.create('GREEN');
  s.frame(accepted);
  s.refresh();
  s.frame(status(6));
  s.receive();
  s.connection(false);
  s.connection(true);
  s.frame(status(6));
  assert.equal(state(), 'UNKNOWN');
  assert.equal(s.snapshot().pending, false);
  s.refresh();
  s.frame(status(7));
  assert.equal(state(), 'RETURNING');
  assert.equal(sent.filter(f => f.type === 'order.received').length, 1);
});
