const { createSession, stages } = require('./session');
const { devices, deviceRows } = require('./catalog');

// In-process test fixture. No network connection and no hardware commands.
function createDemo(publish, delay = 1800) {
  let current;
  let timer;
  let serial = 0;
  function advance(seq) {
    const state = stages[seq];
    session.frame({ ...current, type: 'order.status', state, seq, error_code: 'OK', message: '' });
    const active = [null, 'so_arm', 'conveyor', 'turtlebot', 'dobot', 'turtlebot', null, 'turtlebot'][seq];
    const samples = Object.fromEntries(devices.map(([id]) => [
      id, { at: Date.now(), connected: true, state: active === id ? 'BUSY' : 'IDLE' },
    ]));
    session.updateDevices(deviceRows(samples));
    if (state !== 'WAIT_RECEIPT' && state !== 'COMPLETED') {
      timer = setTimeout(() => advance(seq + 1), delay);
    }
  }
  function send(f) {
    if (f.type === 'order.create') {
      current = { v: 1, order_id: 'DEMO-' + (++serial), color: f.color, kiosk_id: f.kiosk_id };
      session.frame({ ...current, type: 'order.accepted', request_id: f.request_id });
      advance(0);
    } else if (f.type === 'order.received') advance(7);
  }
  const session = createSession({ send, publish, demo: true, uuid: () => 'req-' + (++serial) });
  session.updateDevices(deviceRows({
    so_arm: { at: Date.now(), connected: true, state: 'IDLE' },
    conveyor: { at: Date.now(), connected: true, state: 'BUSY' },
    dobot: { at: Date.now(), connected: true, state: 'ERROR' },
    turtlebot: { at: Date.now(), connected: false },
  }));
  session.connection(true);
  return { ...session, refresh: () => publish(session.snapshot()),
    close() { clearTimeout(timer); session.close(); } };
}

module.exports = { createDemo };
