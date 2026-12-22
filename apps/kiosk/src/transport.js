// Reconnect the transport only. The session may query an order but never replays it.
function createTransport(url, session, Socket = WebSocket, initialDelay = 1000) {
  let socket;
  let reconnect;
  let deadline;
  let wait = initialDelay;
  let stopped = false;
  function connect() {
    clearTimeout(reconnect);
    if (stopped || socket) return;
    const ws = socket = new Socket(url);
    function lost() {
      if (socket !== ws) return;
      socket = null;
      clearTimeout(deadline);
      session.connection(false);
      reconnect = setTimeout(connect, wait);
      wait = Math.min(15000, wait * 2);
      ws.close();
    }
    deadline = setTimeout(lost, 8000);
    ws.onopen = () => {
      if (socket !== ws) return;
      clearTimeout(deadline);
      wait = initialDelay;
      session.connection(true);
    };
    ws.onmessage = event => {
      if (socket !== ws || typeof event.data !== 'string' || event.data.length > 16384) return;
      let frame;
      try { frame = JSON.parse(event.data); } catch { return; }
      session.frame(frame);
    };
    ws.onerror = lost;
    ws.onclose = lost;
  }
  return {
    connect,
    send(frame) {
      if (socket?.readyState !== 1) throw Error('연결 끊김');
      socket.send(JSON.stringify(frame));
    },
    close() {
      stopped = true;
      clearTimeout(reconnect);
      clearTimeout(deadline);
      const prev = socket;
      socket = null;
      prev?.close();
    },
  };
}

module.exports = { createTransport };
