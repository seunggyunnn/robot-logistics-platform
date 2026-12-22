'use strict';

const http = require('node:http');
const { WebSocketServer, WebSocket } = require('ws');
const { makeError } = require('./protocol');

const MAX_FRAME_BYTES = 16384;

function sendJson(socket, frame) {
  if (socket && socket.readyState === WebSocket.OPEN) {
    socket.send(JSON.stringify(frame));
  }
}

function parseJsonFrame(raw) {
  const text = typeof raw === 'string' ? raw : raw.toString('utf8');
  if (Buffer.byteLength(text, 'utf8') > MAX_FRAME_BYTES) {
    return { error: '프레임 크기가 허용 한도를 초과했습니다.' };
  }
  try {
    return { value: JSON.parse(text) };
  } catch {
    return { error: '올바른 JSON 형식이 아닙니다.' };
  }
}

/**
 * Serves WebSocket v1 endpoints `/ws/kiosk` and `/ws/task` on a single HTTP server.
 */
function createServer({ host = '127.0.0.1', port = 8080, orderService, logger = () => {} }) {
  const kioskSockets = new Set();
  const socketKioskMap = new Map();
  let taskSocket = null;

  const kioskWss = new WebSocketServer({ noServer: true, maxPayload: MAX_FRAME_BYTES });
  const taskWss = new WebSocketServer({ noServer: true, maxPayload: MAX_FRAME_BYTES });

  function dispatchActions(actions, currentKioskSocket = null) {
    if (actions.replyCurrentSocket && currentKioskSocket) {
      sendJson(currentKioskSocket, actions.replyCurrentSocket);
    }
    for (const item of actions.toKiosk) {
      for (const socket of kioskSockets) {
        if (socketKioskMap.get(socket) === item.kioskId) {
          sendJson(socket, item.frame);
        }
      }
    }
    for (const frame of actions.toTask) {
      sendJson(taskSocket, frame);
    }
  }

  kioskWss.on('connection', (socket) => {
    kioskSockets.add(socket);
    socket.on('message', (data, isBinary) => {
      if (isBinary) {
        sendJson(socket, makeError({ errorCode: 'INVALID_REQUEST', message: '텍스트 프레임만 허용됩니다.' }));
        return;
      }
      const parsed = parseJsonFrame(data);
      if (parsed.error) {
        sendJson(socket, makeError({ errorCode: 'INVALID_REQUEST', message: parsed.error }));
        return;
      }
      if (typeof parsed.value?.kiosk_id === 'string' && parsed.value.kiosk_id) {
        socketKioskMap.set(socket, parsed.value.kiosk_id);
      }
      const actions = orderService.handleKioskFrame(parsed.value);
      dispatchActions(actions, socket);
    });
    socket.on('close', () => {
      kioskSockets.delete(socket);
      socketKioskMap.delete(socket);
    });
    socket.on('error', (err) => logger(`kiosk socket error: ${err.message}`));
  });

  taskWss.on('connection', (socket) => {
    taskSocket = socket;
    orderService.onTaskConnected();
    socket.on('message', (data, isBinary) => {
      if (isBinary) {
        sendJson(socket, makeError({ errorCode: 'INVALID_REQUEST', message: '텍스트 프레임만 허용됩니다.' }));
        return;
      }
      const parsed = parseJsonFrame(data);
      if (parsed.error) {
        sendJson(socket, makeError({ errorCode: 'INVALID_REQUEST', message: parsed.error }));
        return;
      }
      const actions = orderService.handleTaskFrame(parsed.value);
      dispatchActions(actions);
    });
    socket.on('close', () => {
      if (taskSocket === socket) {
        taskSocket = null;
        orderService.onTaskDisconnected();
      }
    });
    socket.on('error', (err) => logger(`task socket error: ${err.message}`));
  });

  const httpServer = http.createServer((_req, res) => {
    res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
    res.end('Not Found');
  });

  httpServer.on('upgrade', (req, socket, head) => {
    let pathname = '';
    try {
      pathname = new URL(req.url, 'http://localhost').pathname;
    } catch {
      socket.write('HTTP/1.1 400 Bad Request\r\n\r\n');
      socket.destroy();
      return;
    }

    if (pathname === '/ws/kiosk') {
      kioskWss.handleUpgrade(req, socket, head, (ws) => kioskWss.emit('connection', ws, req));
      return;
    }

    if (pathname === '/ws/task') {
      if (taskSocket && taskSocket.readyState === WebSocket.OPEN) {
        socket.write('HTTP/1.1 409 Conflict\r\n\r\n');
        socket.destroy();
        return;
      }
      taskWss.handleUpgrade(req, socket, head, (ws) => taskWss.emit('connection', ws, req));
      return;
    }

    socket.write('HTTP/1.1 404 Not Found\r\n\r\n');
    socket.destroy();
  });

  return {
    start() {
      return new Promise((resolve, reject) => {
        httpServer.once('error', reject);
        httpServer.listen(port, host, () => {
          httpServer.off('error', reject);
          const addr = httpServer.address();
          resolve({ host: addr.address, port: addr.port });
        });
      });
    },
    close() {
      for (const socket of kioskSockets) {
        socket.terminate();
      }
      kioskSockets.clear();
      socketKioskMap.clear();
      if (taskSocket) {
        taskSocket.terminate();
        taskSocket = null;
      }
      return Promise.all([
        new Promise((resolve) => kioskWss.close(resolve)),
        new Promise((resolve) => taskWss.close(resolve)),
        new Promise((resolve) => (httpServer.listening ? httpServer.close(resolve) : resolve())),
      ]);
    },
  };
}

module.exports = { createServer };
